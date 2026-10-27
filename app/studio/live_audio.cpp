#include "live_audio.h"
#include <chrono>
#include "app_log.h"
#include "../../core/audio/audio_mixer.h"
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace dcore::studio {

namespace { constexpr int kBlock = 512; }   // ~10 ms por bloque de mezcla

namespace {
int64_t steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

LiveAudio::LiveAudio() : mixer_(std::make_unique<AudioMixer>()) {
    // El mezclador pide rutas solo desde readData (hilo de audio), así que lee
    // la instantánea que ese hilo ya adoptó: sin cerrojo.
    mixer_->setPathLookup([this](SourceId id) {
        if (!current_) return std::string();
        auto it = current_->paths.find(id);
        return it == current_->paths.end() ? std::string() : it->second;
    });
    meter_ = std::make_unique<dcore::LoudnessMeter>(48000, dcore::LoudnessMeter::History::Live);
}

LiveAudio::~LiveAudio() {
    stopOutput();                       // a partir de aquí no hay hilo de audio
    delete incoming_.exchange(nullptr);
    delete outgoing_.exchange(nullptr);
    delete current_;
    delete deferred_;
}

void LiveAudio::startOutput() {
    if (thread_) return;
    thread_ = new QThread;
    thread_->setObjectName(QStringLiteral("dcore-audio"));
    moveToThread(thread_);
    thread_->start(QThread::TimeCriticalPriority);
    QMetaObject::invokeMethod(this, [this] { openSink(); }, Qt::QueuedConnection);
}

void LiveAudio::stopOutput() {
    if (!thread_) return;
    QThread* t = thread_;
    QMetaObject::invokeMethod(this, [this] {
        if (sink_) { sink_->stop(); delete sink_; sink_ = nullptr; }
        close();
        moveToThread(nullptr);   // el objeto vuelve a no pertenecer a ningún hilo
    }, Qt::BlockingQueuedConnection);
    t->quit();
    t->wait();
    delete t;
    thread_ = nullptr;
}

QString LiveAudio::deviceName() const { return device_; }

void LiveAudio::openSink() {
    const QAudioDevice dev = QMediaDevices::defaultAudioOutput();
    if (dev.isNull()) {
        AppLog::post(AppLog::Warning, QStringLiteral("Audio"), QStringLiteral("No hay salida de audio: el visor queda en silencio."));
        return;
    }
    QAudioFormat fmt;
    fmt.setSampleRate(48000);
    fmt.setChannelCount(2);
    fmt.setSampleFormat(QAudioFormat::Float);
    if (!dev.isFormatSupported(fmt)) { fmt.setSampleFormat(QAudioFormat::Int16); floatOut_ = false; }
    if (!dev.isFormatSupported(fmt)) {
        fmt = dev.preferredFormat();
        floatOut_ = fmt.sampleFormat() == QAudioFormat::Float;
    }
    rate_ = fmt.sampleRate();
    channels_ = std::max(1, fmt.channelCount());
    // Los filtros de ponderación K dependen de la frecuencia: antes el medidor
    // se creaba siempre a 48 kHz aunque el sistema diera 44,1 kHz.
    meter_ = std::make_unique<dcore::LoudnessMeter>(rate_, dcore::LoudnessMeter::History::Live);
    device_ = dev.description();
    sink_ = new QAudioSink(dev, fmt);
    // ~50 ms de búfer: poca latencia sin cortes.
    sink_->setBufferSize(qsizetype(fmt.bytesForDuration(50'000)));
    open(QIODevice::ReadOnly);
    sink_->start(this);
    const qint64 bytes = sink_->bufferSize();
    latency_.store(fmt.durationForBytes(bytes > 0 ? bytes : fmt.bytesForDuration(50'000)));
    available_.store(sink_->error() == QAudio::NoError);
    AppLog::post(available_ ? AppLog::Info : AppLog::Warning, QStringLiteral("Audio"),
                 QStringLiteral("Salida de audio: %1 · %2 Hz · %3 canales · %4 · latencia %5 ms")
                     .arg(device_).arg(rate_).arg(channels_).arg(floatOut_ ? QStringLiteral("float") : QStringLiteral("16 bits"))
                     .arg(latency_.load() / 1000));
}

void LiveAudio::setTimeline(std::shared_ptr<const Timeline> tl) {
    std::lock_guard lk(pubMtx_);
    pubTl_ = std::move(tl);
    publish();
}

void LiveAudio::setPaths(std::map<SourceId, std::string> paths) {
    std::lock_guard lk(pubMtx_);
    pubPaths_ = std::move(paths);
    publish();
}

// (con pubMtx_ tomado) Libera lo que el audio ya devolvió y deja la nueva
// instantánea en el buzón. Si el audio no recogió la anterior, se libera aquí.
void LiveAudio::publish() {
    delete outgoing_.exchange(nullptr, std::memory_order_acq_rel);
    auto* snap = new Snapshot{pubTl_, pubPaths_};
    delete incoming_.exchange(snap, std::memory_order_acq_rel);
}

// Hilo de audio: adopta la instantánea nueva, si la hay, y devuelve la vieja.
void LiveAudio::adoptSnapshot() {
    Snapshot* next = incoming_.exchange(nullptr, std::memory_order_acq_rel);
    if (!next) return;
    Snapshot* old = current_;
    current_ = next;
    if (!old) return;
    // Casi siempre el buzón de salida está vacío (el publicador lo vacía antes
    // de cada publicación). En la carrera rara en que no, se guarda una más;
    // solo si también hay una guardada se libera aquí (nunca dos seguidas).
    if (Snapshot* notCollected = outgoing_.exchange(old, std::memory_order_acq_rel)) {
        delete deferred_;
        deferred_ = notCollected;
    }
}
void LiveAudio::setDucking(bool enabled, float amount) { mixer_->setDucking(enabled, amount); }

void LiveAudio::play(TimeUs fromUs) {
    playFrom_.store(fromUs);
    playSeq_.fetch_add(1);
    playing_.store(true);
    // La sonoridad integrada y las estadísticas son de ESTA reproducción: las
    // reinicia el hilo de audio al ver el play nuevo (readData).
}

void LiveAudio::pause() {
    if (!playing_.exchange(false)) return;
    // Lectura informativa (para el registro): el hilo de audio puede estar
    // terminando su último bloque; un bloque de diferencia no importa aquí.
    const double sum = sumSq_.load(std::memory_order_relaxed);
    const double peak = peak_.load(std::memory_order_relaxed);
    const int64_t frames = statFrames_.load(std::memory_order_relaxed);
    if (frames <= 0) return;
    auto db = [](double v) { return v > 1e-9 ? 20.0 * std::log10(v) : -120.0; };
    AppLog::post(AppLog::Debug, QStringLiteral("Audio"), QStringLiteral("Sonaron %1 s · nivel medio %2 dB · pico %3 dB")
        .arg(double(frames) / rate_, 0, 'f', 2).arg(db(std::sqrt(sum / double(frames * 2))), 0, 'f', 1).arg(db(peak), 0, 'f', 1));
}

// Hilo de audio: el sistema pide `maxlen` bytes. En pausa, silencio (la salida
// sigue abierta: al dar play suena al instante).
qint64 LiveAudio::readData(char* data, qint64 maxlen) {
    const int bytesPerSample = floatOut_ ? 4 : 2;
    const qint64 frameBytes = qint64(bytesPerSample) * channels_;
    const qint64 frames = maxlen / frameBytes;
    if (frames <= 0) return 0;
    if (!playing_.load()) { std::memset(data, 0, size_t(frames * frameBytes)); return frames * frameBytes; }
    if (const uint64_t s = playSeq_.load(); s != seenSeq_) {
        seenSeq_ = s;
        base_ = cursor_ = playFrom_.load();
        framesSince_ = 0;
        // Play nuevo: la medida empieza de cero (solo este hilo toca el medidor).
        meter_->reset();
        lastLoudReportNs_ = 0;
        sumSq_.store(0, std::memory_order_relaxed);
        peak_.store(0, std::memory_order_relaxed);
        statFrames_.store(0, std::memory_order_relaxed);
    }
    adoptSnapshot();
    const Timeline* tl = current_ ? current_->tl.get() : nullptr;
    qint64 done = 0;
    while (done < frames) {
        const int n = int(std::min<qint64>(kBlock, frames - done));
        if (tl) {
            mixer_->updateActiveClips(*tl, cursor_);
            mixer_->renderInto(*tl, block_, size_t(n), cursor_, rate_);
        } else {
            block_.assign(size_t(n) * 2, 0.f);
        }
        char* out = data + done * frameBytes;
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < channels_; ++c) {
                const float v = block_[size_t(i) * 2 + size_t(std::min(c, 1))];
                if (floatOut_) std::memcpy(out + (i * channels_ + c) * 4, &v, 4);
                else {
                    const int16_t q = int16_t(std::clamp(v, -1.f, 1.f) * 32767.f);
                    std::memcpy(out + (i * channels_ + c) * 2, &q, 2);
                }
            }
        {
            double s = 0, pk = 0;
            for (int i = 0; i < n * 2; ++i) { const double v = block_[size_t(i)]; s += v * v; pk = std::max(pk, std::fabs(v)); }
            // Un solo escritor (este hilo): cargar y guardar basta.
            sumSq_.store(sumSq_.load(std::memory_order_relaxed) + s, std::memory_order_relaxed);
            peak_.store(std::max(peak_.load(std::memory_order_relaxed), pk), std::memory_order_relaxed);
            statFrames_.store(statFrames_.load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
        }
        // Medidor de sonoridad (EBU R128): la mezcla ya está hecha, así que
        // solo hay que medirla. Se avisa del valor a ritmo de pantalla (no en
        // cada bloque: el medidor es de 400 ms y no cambia tan rápido). El
        // medidor está en modo en vivo: preguntar cuesta lo mismo a los 10 s
        // que a la hora de reproducción.
        meter_->push(block_.data(), size_t(n));
        if (const int64_t now = steadyNs(); now - lastLoudReportNs_ > 200'000'000) {   // 5 veces por segundo
            lastLoudReportNs_ = now;
            const double momentary = meter_->momentaryLufs();
            const double integrated = meter_->integratedLufs();
            if (std::isfinite(momentary) || std::isfinite(integrated)) {
                // -inf no se propaga al QML como algo útil: se avisa
                // "sin señal" con un NaN.
                const double m = std::isfinite(momentary) ? momentary
                                  : (std::isfinite(integrated) ? integrated : std::nan(""));
                const double i = std::isfinite(integrated) ? integrated : std::nan("");
                emit loudnessMeasured(m, i);
            }
        }
        // Posición exacta desde el inicio del play: sumar n·10⁶/rate bloque a
        // bloque perdía ~0.7 µs por bloque (≈ 0.2 s por hora de desfase).
        framesSince_ += n;
        cursor_ = base_ + TimeUs(framesSince_ * 1'000'000 / rate_);
        done += n;
    }
    // Lo recién mezclado suena dentro de latency_: ése es el reloj. Seqlock:
    // versión impar mientras se escribe; el lector reintenta si la ve cambiar.
    if (const TimeUs heard = cursor_ - latency_.load(); heard >= base_) {
        const uint32_t v = clockVer_.load(std::memory_order_relaxed);
        clockVer_.store(v + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        clockSeq_.store(seenSeq_, std::memory_order_relaxed);
        clockPos_.store(heard, std::memory_order_relaxed);
        clockStampNs_.store(steadyNs(), std::memory_order_relaxed);
        clockVer_.store(v + 2, std::memory_order_release);
    }
    return frames * frameBytes;
}

bool LiveAudio::clock(TimeUs* nowUs) const {
    if (!playing_.load() || !available_.load()) return false;
    uint64_t seq;
    TimeUs pos;
    int64_t stamp;
    for (;;) {
        const uint32_t v1 = clockVer_.load(std::memory_order_acquire);
        if (v1 & 1u) continue;                       // escribiendo: reintentar
        seq = clockSeq_.load(std::memory_order_relaxed);
        pos = clockPos_.load(std::memory_order_relaxed);
        stamp = clockStampNs_.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (clockVer_.load(std::memory_order_relaxed) == v1) break;
    }
    if (seq != playSeq_.load() || stamp == 0) return false;
    *nowUs = pos + (steadyNs() - stamp) / 1000;
    return true;
}

} // namespace dcore::studio
