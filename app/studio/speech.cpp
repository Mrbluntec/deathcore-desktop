#include "speech.h"
#include "../../platform/desktop/audio_decoder.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

namespace {
// Audio del tramo, mono y a 16 kHz (lo que piden whisper y el detector).
bool decodeMono16k(const QString& path, int64_t inUs, int64_t outUs, std::vector<float>& out, QString* error) {
    AudioDecoder dec;
    if (!dec.open(path.toLocal8Bit().constData())) { if (error) *error = QObject::tr("el archivo no tiene audio"); return false; }
    if (outUs <= inUs) outUs = dec.durationUs() > 0 ? dec.durationUs() : inUs + 3'600'000'000LL;
    dec.seek(inUs);
    std::vector<int16_t> pcm;
    pcm.reserve(size_t(double(outUs - inUs) / 1e6 * dec.sampleRate() * dec.channelCount()) + 4096);
    // decodeUpTo devuelve true también al LLEGAR al destino (deja guardado el
    // fotograma siguiente): sin avance, se terminó. Antes esto giraba sin fin
    // con cualquier tramo que no llegara al final del archivo.
    for (;;) {
        const size_t before = pcm.size();
        if (!dec.decodeUpTo(outUs, pcm) || pcm.size() == before) break;
        if (pcm.size() > size_t(4) * 3600 * 48000 * 2) break;   // tope: una hora estéreo
    }
    const int ch = std::max(1, int(dec.channelCount())), rate = std::max(1, int(dec.sampleRate()));
    const size_t frames = pcm.size() / size_t(ch);
    const double step = double(rate) / 16000.0;                   // promedio por ventana: filtro y diezmado
    out.clear();
    out.reserve(size_t(double(frames) / step) + 1);
    for (double pos = 0; pos + step <= double(frames); pos += step) {
        const size_t a = size_t(pos), b = std::min(frames, size_t(pos + step));
        double acc = 0;
        for (size_t i = a; i < b; ++i)
            for (int c = 0; c < ch; ++c) acc += pcm[i * size_t(ch) + size_t(c)];
        out.push_back(float(acc / double(std::max<size_t>(1, (b - a) * size_t(ch))) / 32768.0));
    }
    if (out.empty()) { if (error) *error = QObject::tr("no se pudo leer el audio"); return false; }
    return true;
}

bool writeWav16k(const QString& file, const std::vector<float>& s) {
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly)) return false;
    const uint32_t n = uint32_t(s.size()), bytes = n * 2;
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF"); u32(36 + bytes); f.write("WAVE");
    f.write("fmt "); u32(16); u16(1); u16(1); u32(16000); u32(32000); u16(2); u16(16);
    f.write("data"); u32(bytes);
    std::vector<int16_t> pcm(n);
    for (uint32_t i = 0; i < n; ++i) pcm[i] = int16_t(std::clamp(s[i] * 32767.f, -32768.f, 32767.f));
    f.write(reinterpret_cast<const char*>(pcm.data()), qint64(bytes));
    return true;
}
}

// ── ¿dónde se habla? ──────────────────────────────────────────────────
std::vector<SpeechRange> detectSpeech(const QString& path, int64_t inUs, int64_t outUs, int64_t minSilenceUs, int64_t padUs, QString* error) {
    std::vector<float> s;
    if (!decodeMono16k(path, inUs, outUs, s, error)) return {};
    constexpr size_t win = 320;                                   // 20 ms a 16 kHz
    const size_t nw = s.size() / win;
    if (nw == 0) return {};
    std::vector<float> db(nw);
    for (size_t w = 0; w < nw; ++w) {
        double e = 0;
        for (size_t i = 0; i < win; ++i) { const double v = s[w * win + i]; e += v * v; }
        db[w] = float(10.0 * std::log10(e / win + 1e-12));
    }
    // ruido de fondo = percentil 15; voz = 12 dB sobre él (y nunca por debajo de -48 dB)
    std::vector<float> sorted = db;
    std::nth_element(sorted.begin(), sorted.begin() + long(sorted.size() * 15 / 100), sorted.end());
    const float floorDb = sorted[sorted.size() * 15 / 100];
    std::nth_element(sorted.begin(), sorted.begin() + long(sorted.size() * 95 / 100), sorted.end());
    const float peakDb = sorted[sorted.size() * 95 / 100];
    const float thr = std::max({floorDb + 12.f, -48.f, peakDb - 35.f});
    // ventanas con voz → tramos; los silencios cortos no cortan la frase
    std::vector<SpeechRange> r;
    const int64_t winUs = 20'000;
    for (size_t w = 0; w < nw;) {
        if (db[w] < thr) { ++w; continue; }
        size_t e = w;
        while (e < nw && db[e] >= thr) ++e;
        const int64_t a = inUs + int64_t(w) * winUs, b = inUs + int64_t(e) * winUs;
        if (!r.empty() && a - r.back().b < minSilenceUs) r.back().b = b;
        else r.push_back({a, b});
        w = e;
    }
    // fuera los chasquidos (< 150 ms) y margen alrededor de cada frase
    std::vector<SpeechRange> out;
    const int64_t end = inUs + int64_t(nw) * winUs;
    for (auto x : r) {
        if (x.b - x.a < 150'000) continue;
        x.a = std::max(inUs, x.a - padUs);
        x.b = std::min(end, x.b + padUs);
        if (!out.empty() && x.a <= out.back().b) out.back().b = std::max(out.back().b, x.b);
        else out.push_back(x);
    }
    return out;
}

// ── whisper.cpp ───────────────────────────────────────────────────────
QString whisperModelsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Deathcore Studio/models");
}

QString whisperProgram() {
    const QString bundled = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("whisper-cli"));
    if (QFileInfo(bundled).isExecutable()) return bundled;
    for (const QString& dir : {QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin")})
        if (QFileInfo(dir + QStringLiteral("/whisper-cli")).isExecutable()) return dir + QStringLiteral("/whisper-cli");
    return QStandardPaths::findExecutable(QStringLiteral("whisper-cli"));
}

QString whisperModel() {
    // el mejor que haya, de más preciso a más rápido
    for (const char* m : {"ggml-large-v3-turbo.bin", "ggml-medium.bin", "ggml-small.bin", "ggml-base.bin", "ggml-tiny.bin"}) {
        const QString f = whisperModelsDir() + QLatin1Char('/') + QString::fromLatin1(m);
        if (QFileInfo(f).size() > 1'000'000) return f;
    }
    return {};
}

bool whisperReady(QString* why) {
    if (whisperProgram().isEmpty()) { if (why) *why = QObject::tr("falta whisper.cpp (en macOS: brew install whisper-cpp)"); return false; }
    if (whisperModel().isEmpty()) { if (why) *why = QObject::tr("falta un modelo de whisper en %1 (p. ej. ggml-small.bin)").arg(whisperModelsDir()); return false; }
    return true;
}

std::vector<SpeechText> transcribe(const QString& path, int64_t inUs, int64_t outUs, const QString& language, QString* error) {
    QString why;
    if (!whisperReady(&why)) { if (error) *error = why; return {}; }
    std::vector<float> s;
    if (!decodeMono16k(path, inUs, outUs, s, error)) return {};
    QTemporaryDir tmp;
    if (!tmp.isValid()) { if (error) *error = QObject::tr("sin carpeta temporal"); return {}; }
    const QString wav = tmp.filePath(QStringLiteral("audio.wav")), base = tmp.filePath(QStringLiteral("out"));
    if (!writeWav16k(wav, s)) { if (error) *error = QObject::tr("no se pudo preparar el audio"); return {}; }
    QProcess p;
    p.start(whisperProgram(), {QStringLiteral("-m"), whisperModel(), QStringLiteral("-f"), wav,
                               QStringLiteral("-l"), language.isEmpty() ? QStringLiteral("auto") : language,
                               QStringLiteral("-oj"), QStringLiteral("-of"), base, QStringLiteral("-np"),
                               QStringLiteral("-ml"), QStringLiteral("1"), QStringLiteral("-sow"),   // una palabra por segmento
                               QStringLiteral("-t"), QString::number(std::max(2, QThread::idealThreadCount() - 2))});
    if (!p.waitForStarted(5000)) { if (error) *error = QObject::tr("no arrancó whisper-cli"); return {}; }
    const int timeoutMs = int(std::clamp<double>(double(s.size()) / 16000.0 * 1000.0 * 2.0, 60'000.0, 1'800'000.0));
    if (!p.waitForFinished(timeoutMs)) { p.kill(); if (error) *error = QObject::tr("whisper tardó demasiado"); return {}; }
    QFile jf(base + QStringLiteral(".json"));
    if (!jf.open(QIODevice::ReadOnly)) {
        if (error) *error = QObject::tr("whisper no devolvió resultado: %1").arg(QString::fromUtf8(p.readAllStandardError()).right(300));
        return {};
    }
    const QJsonArray segs = QJsonDocument::fromJson(jf.readAll()).object().value(QStringLiteral("transcription")).toArray();
    std::vector<SpeechText> out;
    for (const QJsonValue& v : segs) {
        const QJsonObject o = v.toObject(), off = o.value(QStringLiteral("offsets")).toObject();
        const QString text = o.value(QStringLiteral("text")).toString().trimmed();
        if (text.isEmpty()) continue;
        // signos sueltos (",", "?"): van pegados a la palabra anterior
        if (!out.empty() && std::none_of(text.begin(), text.end(), [](QChar c) { return c.isLetterOrNumber(); })) {
            out.back().text += text;
            continue;
        }
        out.push_back({inUs + int64_t(off.value(QStringLiteral("from")).toDouble() * 1000.0),
                       inUs + int64_t(off.value(QStringLiteral("to")).toDouble() * 1000.0), text});
    }
    return out;
}

std::vector<SpeechText> groupPhrases(const std::vector<SpeechText>& words, int64_t maxGapUs, int maxWords) {
    std::vector<SpeechText> out;
    int count = 0;
    bool close = true;
    for (const auto& w : words) {
        if (!out.empty() && !close && w.a - out.back().b <= maxGapUs && count < maxWords) {
            out.back().b = std::max(out.back().b, w.b);
            out.back().text += QLatin1Char(' ') + w.text;
            ++count;
        } else {
            out.push_back(w);
            count = 1;
        }
        const QChar last = w.text.isEmpty() ? QChar() : w.text.back();
        close = last == QLatin1Char('.') || last == QLatin1Char('?') || last == QLatin1Char('!') || last == QLatin1Char(',')
             || last == QLatin1Char(';') || last == QLatin1Char(':') || last == QChar(0x2026);
    }
    return out;
}

} // namespace dcore::studio
