#include "live_audio.h"
#include <chrono>
#include "app_log.h"
#include "../../core/audio/audio_mixer.h"
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QDateTime>
#include <QMediaDevices>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cmath>
#include <cstring>

namespace dcore::studio {

namespace { constexpr int kBlock = 512; }   // ~10 ms por bloque de mezcla

LiveAudio::LiveAudio() : mixer_(std::make_unique<AudioMixer>()) {
    mixer_->setPathLookup([this](SourceId id) {
        std::lock_guard lk(mtx_);
        auto it = paths_.find(id);
        return it == paths_.end() ? std::string() : it->second;
    });
    meter_ = std::make_unique<dcore::LoudnessMeter>(48000);
}

LiveAudio::~LiveAudio() { stopOutput(); }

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

void LiveAudio::setTimeline(std::shared_ptr<const Timeline> tl) { std::lock_guard lk(mtx_); tl_ = std::move(tl); }
void LiveAudio::setPaths(std::map<SourceId, std::string> paths) { std::lock_guard lk(mtx_); paths_ = std::move(paths); }
void LiveAudio::setDucking(bool enabled, float amount) { mixer_->setDucking(enabled, amount); }

void LiveAudio::play(TimeUs fromUs) {
    playFrom_.store(fromUs);
    playSeq_.fetch_add(1);
    playing_.store(true);
    // La sonoridad integrada es de ESTA reproducción: al volver a dar play
    // se mide de nuevo.
    std::lock_guard lk(loudMtx_);
    meter_->reset();
    lastLoudReport_ = 0;
}

void LiveAudio::pause() {
    if (!playing_.exchange(false)) return;
    double sum, peak; int64_t frames;
    { std::lock_guard lk(statMtx_); sum = sumSq_; peak = peak_; frames = statFrames_; sumSq_ = peak_ = 0; statFrames_ = 0; }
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
    if (const uint64_t s = playSeq_.load(); s != seenSeq_) { seenSeq_ = s; base_ = cursor_ = playFrom_.load(); framesSince_ = 0; }
    std::shared_ptr<const Timeline> tl;
    { std::lock_guard lk(mtx_); tl = tl_; }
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
            std::lock_guard lk(statMtx_);
            sumSq_ += s; peak_ = std::max(peak_, pk); statFrames_ += n;
        }
        // Medidor de sonoridad (EBU R128): la mezcla ya está hecha, así que
        // solo hay que medirla. Se avisa del valor a ritmo de pantalla (no
        // en cada bloque: el medidor es de 400 ms y no cambia tan rápido).
        {
            std::lock_guard lk(loudMtx_);
            meter_->push(block_.data(), size_t(n));
            const TimeUs now = QDateTime::currentMSecsSinceEpoch() * 1000;
            if (now - lastLoudReport_ > 200'000) {   // 5 veces por segundo
                lastLoudReport_ = now;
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
        }
        // Posición exacta desde el inicio del play: sumar n·10⁶/rate bloque a
        // bloque perdía ~0.7 µs por bloque (≈ 0.2 s por hora de desfase).
        framesSince_ += n;
        cursor_ = base_ + TimeUs(framesSince_ * 1'000'000 / rate_);
        done += n;
    }
    // Lo recién mezclado suena dentro de latency_: ése es el reloj.
    if (const TimeUs heard = cursor_ - latency_.load(); heard >= base_) {
        std::lock_guard lk(clockMtx_);
        clockSeq_ = seenSeq_;
        clockPos_ = heard;
        clockStampNs_ = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    return frames * frameBytes;
}

bool LiveAudio::clock(TimeUs* nowUs) const {
    if (!playing_.load() || !available_.load()) return false;
    std::lock_guard lk(clockMtx_);
    if (clockSeq_ != playSeq_.load() || clockStampNs_ == 0) return false;
    const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    *nowUs = clockPos_ + (now - clockStampNs_) / 1000;
    return true;
}

} // namespace dcore::studio
