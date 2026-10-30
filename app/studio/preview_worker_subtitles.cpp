// ESCRITORIO · Estudio: subtítulos. Importar un .srt/.vtt como clips de
// texto (para corregirlos con el resto de herramientas) y exportar los textos
// del proyecto a .srt. El analizador vive en el núcleo
// (core/interchange/subtitles.*) porque es texto puro y se prueba sin GPU.
#include "preview_worker.h"
#include "app_log.h"
#include "text_render.h"
#include "../../core/interchange/subtitles.h"
#include "../../platform/desktop/audio_pcm.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QProcess>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>

namespace dcore::studio {

namespace {

void logSubs(AppLog::Level lv, const QString& text) { AppLog::post(lv, QStringLiteral("Subtítulos"), text); }

int visibleLetters(const QString& t) {
    int n = 0;
    for (QChar ch : t) if (!ch.isSpace()) ++n;
    return n;
}

} // namespace

void PreviewWorker::importSubtitles(const QString& path) {
    if (!session_) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        emit notice(tr("No se pudo abrir %1.").arg(QFileInfo(path).fileName()), true);
        return;
    }
    if (f.size() > 16 * 1024 * 1024) {
        emit notice(tr("El archivo de subtítulos es demasiado grande (más de 16 MB)."), true);
        return;
    }
    const QByteArray bytes = f.readAll();
    std::vector<dcore::SubtitleCue> cues;
    std::string error;
    if (!dcore::parseSubtitles(std::string(bytes.constData(), size_t(bytes.size())), &cues, &error)) {
        emit notice(tr("No se pudo leer %1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(error)), true);
        publish();
        return;
    }
    std::stable_sort(cues.begin(), cues.end(), [](const auto& a, const auto& b) { return a.startUs < b.startUs; });

    // Se dibuja cada título ANTES del paso de deshacer (la GPU no se toca
    // dentro de edit()). Así la importación entera es UN paso de deshacer.
    struct Prepared { dcore::SubtitleCue cue; SourceId src = 0; QRectF uv; TextStyle style; };
    std::vector<Prepared> prepared;
    prepared.reserve(cues.size());
    for (const dcore::SubtitleCue& cue : cues) {
        TextStyle s = subtitleStyle_;      // el estilo del proyecto ✓
        s.text = QString::fromStdString(cue.text);
        const TimeUs dur = std::max<TimeUs>(cue.endUs - cue.startUs, 100'000);
        s.letters.clipDur = double(dur) / 1e6;
        s.clipDur = s.letters.clipDur;
        QRectF uv;
        const SourceId src = textSource(s, &uv, 0);
        if (src) prepared.push_back({cue, src, uv, s});
    }
    if (prepared.empty()) {
        emit notice(tr("No se pudo dibujar ningún subtítulo de %1.").arg(QFileInfo(path).fileName()), true);
        return;
    }

    int added = 0;
    const bool ok = session_->edit([&](Timeline& tl) {
        for (const Prepared& p : prepared) {
            const TimeUs start = std::max<TimeUs>(0, p.cue.startUs);
            const TimeUs dur = std::clamp<TimeUs>(p.cue.endUs - p.cue.startUs, 100'000, 600'000'000);
            const TimeUs end = start + dur;
            // Primera pista (por encima de la principal) donde no choque con
            // lo que ya hay ni con los subtítulos anteriores. Si no cabe en
            // ninguna, una capa nueva: los subtítulos nunca pisan el video.
            TrackId track = 1;
            for (;;) {
                bool busy = false;
                if (track < TrackId(tl.videoTracks().size()))
                    for (const auto& c : tl.videoTracks()[track]->clips_)
                        if (c->start < end && c->end() > start) { busy = true; break; }
                if (!busy) break;
                ++track;
            }
            while (TrackId(tl.videoTracks().size()) <= track)
                tl.addVideoTrack(track == 0 ? TrackType::Main : TrackType::Secondary);
            auto c = std::make_unique<Clip>();
            c->id = tl.nextClipId();
            c->sourceId = p.src;
            c->sourceType = SourceType::Image;
            c->start = start;
            c->duration = dur;
            c->px.setKeys({{0, 0.f, Interp::Linear}});
            c->py.setKeys({{0, 0.72f, Interp::Linear}});   // abajo, con margen
            c->text.text = p.style.text.toStdString();
            c->text.fontFamily = p.style.family.toStdString();
            c->text.bitmapPath = p.style.toClipString();
            c->text.isCaption = true;      // es un subtítulo, no un título ✓
            applyAnimation(*c, p.style.anim, ctx_.get(), p.uv, visibleLetters(p.style.text));
            if (tl.addClip(track, std::move(c))) ++added;
        }
        return added > 0;
    });
    if (!ok || added == 0) {
        emit notice(tr("No se pudo importar ningún subtítulo."), true);
        return;
    }
    logSubs(AppLog::Info, QStringLiteral("%1: %2 subtítulos en %3").arg(QFileInfo(path).fileName()).arg(added)
                                .arg(session_ == mainSession_.get() ? tr("el proyecto") : tr("la precomposición")));
    emit notice(tr("%1 subtítulos importados de %2.").arg(added).arg(QFileInfo(path).fileName()), false);
    publish();
}

// El estilo de los subtítulos: el que comparten. Se guarda en el proyecto
// (app.subtitleStyle ✓) y se puede aplicar a todos los subtítulos de golpe ✓.
void PreviewWorker::setSubtitleStyle(const QVariantMap& changes) {
    subtitleStyle_ = TextStyle::fromMap(changes, subtitleStyle_);
    logSubs(AppLog::Info, QStringLiteral("Estilo de los subtítulos: %1").arg(changes.keys().join(", ")));
    emit subtitleStyleChanged();
    dirty_ = true;
    publish();
}

QVariantMap PreviewWorker::subtitleStyleMap() const { return subtitleStyle_.toMap(); }

// Aplicar el estilo a todos los subtítulos (los clips marcados como tal ✓):
// se redibujan con el estilo nuevo, en UN paso de deshacer ✓.
void PreviewWorker::applySubtitleStyleToAll() {
    if (!session_) return;
    auto snap = session_->snapshot();
    if (!snap) return;
    // Se dibujan ANTES del paso (la GPU no se toca dentro de edit() ✓).
    struct Prepared { quint32 id; SourceId src; QRectF uv; TextStyle style; };
    std::vector<Prepared> prepared;
    for (auto* tracks : {&snap->videoTracks()})
        for (auto& t : *tracks)
            for (auto& c : t->clips_) {
                if (!c->text.isCaption) continue;
                TextStyle s;
                if (!TextStyle::fromClip(*c, &s)) continue;
                s = TextStyle::fromMap(subtitleStyle_.toMap(), s);
                s.text = QString::fromStdString(c->text.text);
                s.letters.clipDur = double(c->duration) / 1e6;
                s.clipDur = s.letters.clipDur;
                QRectF uv;
                const SourceId src = textSource(s, &uv, 0);
                if (src) prepared.push_back({c->id, src, uv, s});
            }
    if (prepared.empty()) {
        emit notice(tr("No hay subtítulos a los que aplicar el estilo."), true);
        return;
    }
    int applied = 0;
    const bool ok = session_->edit([&](Timeline& tl) {
        for (const Prepared& p : prepared) {
            Clip* m = EditSession::findClipMut(tl, p.id);
            if (!m) continue;
            m->sourceId = p.src;
            setTextKind(*m, p.style);
            m->text.bitmapPath = p.style.toClipString();
            m->text.fontFamily = p.style.family.toStdString();
            applyAnimation(*m, p.style.anim, ctx_.get(), p.uv, visibleLetters(p.style.text));
            ++applied;
        }
        return applied > 0;
    });
    if (!ok || applied == 0) {
        emit notice(tr("No se pudo aplicar el estilo a los subtítulos."), true);
        return;
    }
    logSubs(AppLog::Info, QStringLiteral("Estilo aplicado a %1 subtítulos").arg(applied));
    emit notice(tr("Estilo aplicado a %1 subtítulos.").arg(applied), false);
    dirty_ = true;
    publish();
}

// ── la transcripción ─────────────────────────────────────────────────────
// El audio del clip elegido pasa por el reconocedor de voz (Vosk ✓, sin
// conexión ✓) y sale en subtítulos ✓. El trabajo pesado va a un hilo aparte ✓
// (el visor sigue responding ✗ — el hilo del worker es el del render ✓ hmm).
void PreviewWorker::transcribeMedia(quint32 clipId, const QString& lang) {
    if (!session_ || transcribing_) return;
    auto snap = session_->snapshot();
    if (!snap) return;
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) {
        emit notice(tr("No hay ningún clip que transcribir."), true);
        return;
    }
    const auto it = sources_.find(c->sourceId);
    if (it == sources_.end() || it->second.path.isEmpty()) {
        emit notice(tr("Este clip no viene de un archivo: no se puede transcribir."), true);
        return;
    }
    const QString path = it->second.path;
    const TimeUs start = c->start;
    transcribing_ = true;
    emit transcribeStarted(lang);
    emit notice(tr("Transcribiendo… (el motor de voz puede tardar)"), false);

    // El audio se decodifica aquí (FFmpeg ✓) y se transcribe en un PROCESO
    // APARTE ✓: el motor de voz es una biblioteca de terceros y, si peta, no
    // puede tumbar la app ✓.
    std::string err;
    const std::vector<int16_t> pcm = dcore::desktop::decodePcm16kMono(path.toStdString(), &err);
    if (pcm.empty()) {
        transcribing_ = false;
        emit notice(err.empty() ? tr("El medio no tiene audio.") : QString::fromStdString(err), true);
        publish();
        return;
    }
    const QString tmp = QDir(QDir::tempPath()).filePath(QStringLiteral("dcore-vosk-%1.pcm").arg(clipId));
    {
        QFile f(tmp);
        if (!f.open(QIODevice::WriteOnly)) {
            transcribing_ = false;
            emit notice(tr("No se pudo preparar el audio para la transcripción."), true);
            publish();
            return;
        }
        f.write(reinterpret_cast<const char*>(pcm.data()), qint64(pcm.size() * sizeof(int16_t)));
        f.close();
    }
    QProcess proc;
    proc.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--vosk-transcribe"),
                                                       QStringLiteral("%1,%2").arg(lang, tmp)});
    if (!proc.waitForStarted(10000)) {
        QFile::remove(tmp);
        transcribing_ = false;
        emit notice(tr("No se pudo lanzar el motor de voz."), true);
        publish();
        return;
    }
    if (!proc.waitForFinished(30 * 60 * 1000)) {   // 30 min de margen ✓
        proc.kill();
        proc.waitForFinished(2000);
    }
    const QByteArray salida = proc.readAllStandardOutput();
    const QByteArray salidaErr = proc.readAllStandardError();
    QFile::remove(tmp);
    const bool ok = proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
    QVector<TranscribedCue> cues;
    QString error;
    if (ok) {
        const QJsonDocument d = QJsonDocument::fromJson(salida.trimmed());
        if (d.isArray())
            for (const QJsonValue& v : d.array()) {
                const QJsonObject o = v.toObject();
                TranscribedCue c;
                c.startSec = o.value("start").toDouble();
                c.endSec = o.value("end").toDouble();
                c.text = o.value("text").toString();
                cues.append(c);
            }
    } else {
        // El hijo muere o avisa: su mensaje ✓ (y si peta, lo dice el código ✗).
        error = QString::fromUtf8(salidaErr.trimmed());
        const QJsonDocument d = QJsonDocument::fromJson(salida.trimmed());
        if (d.isObject() && d.object().contains("error")) error = d.object().value("error").toString();
        if (error.isEmpty()) error = tr("El motor de voz falló (código %1).").arg(proc.exitCode());
    }
    {
        std::lock_guard<std::mutex> lock(transcribeMutex_);
        transcribeResult_ = cues;
    }
    emit transcribeFinished(ok && !cues.isEmpty(), error);
}

// Los subtítulos transcritos se vuelven clips de texto (como los importados
// ✓), en la pista de los subtítulos ✓.
void PreviewWorker::onTranscribeFinished(bool ok, const QString& message) {
    transcribing_ = false;
    if (!ok) {
        emit notice(message.isEmpty() ? tr("No se pudo transcribir.") : message, true);
        publish();
        return;
    }
    QVector<TranscribedCue> cues;
    {
        std::lock_guard<std::mutex> lock(transcribeMutex_);
        cues = transcribeResult_;
    }
    if (cues.isEmpty()) {
        emit notice(tr("No se reconoció ninguna palabra."), true);
        publish();
        return;
    }
    // Se dibuja cada subtítulo ANTES del paso de deshacer (la GPU no se toca
    // dentro de edit() ✓).
    struct Prepared { TranscribedCue cue; SourceId src; QRectF uv; TextStyle style; };
    std::vector<Prepared> prepared;
    prepared.reserve(size_t(cues.size()));
    for (const TranscribedCue& cue : cues) {
        TextStyle s = subtitleStyle_;
        s.text = cue.text;
        s.letters.clipDur = std::max(0.1, cue.endSec - cue.startSec);
        s.clipDur = s.letters.clipDur;
        QRectF uv;
        const SourceId src = textSource(s, &uv, 0);
        if (src) prepared.push_back({cue, src, uv, s});
    }
    if (prepared.empty()) {
        emit notice(tr("No se pudo dibujar ningún subtítulo transcrito."), true);
        publish();
        return;
    }
    int added = 0;
    const bool okEdit = session_->edit([&](Timeline& tl) {
        for (const Prepared& p : prepared) {
            const TimeUs ini = p.cue.startSec > 0 ? TimeUs(p.cue.startSec * 1e6) : 0;
            const TimeUs dur = std::clamp<TimeUs>(TimeUs((p.cue.endSec - p.cue.startSec) * 1e6), 200'000, 600'000'000);
            const TimeUs fin = ini + dur;
            TrackId track = 1;
            for (;;) {
                bool busy = false;
                if (track < TrackId(tl.videoTracks().size()))
                    for (const auto& c : tl.videoTracks()[track]->clips_)
                        if (c->start < fin && c->end() > ini) { busy = true; break; }
                if (!busy) break;
                ++track;
            }
            while (TrackId(tl.videoTracks().size()) <= track)
                tl.addVideoTrack(track == 0 ? TrackType::Main : TrackType::Secondary);
            auto c = std::make_unique<Clip>();
            c->id = tl.nextClipId();
            c->sourceId = p.src;
            c->sourceType = SourceType::Image;
            c->start = ini;
            c->duration = dur;
            c->px.setKeys({{0, 0.f, Interp::Linear}});
            c->py.setKeys({{0, 0.72f, Interp::Linear}});   // abajo, con margen ✓
            c->text.text = p.style.text.toStdString();
            c->text.fontFamily = p.style.family.toStdString();
            c->text.bitmapPath = p.style.toClipString();
            c->text.isCaption = true;      // es un subtítulo ✓
            applyAnimation(*c, p.style.anim, ctx_.get(), p.uv, visibleLetters(p.style.text));
            if (tl.addClip(track, std::move(c))) ++added;
        }
        return added > 0;
    });
    if (!okEdit || added == 0) {
        emit notice(tr("No se pudieron crear los subtítulos transcritos."), true);
        publish();
        return;
    }
    logSubs(AppLog::Info, tr("%1 subtítulos transcritos").arg(added));
    emit notice(tr("%1 subtítulos transcritos.").arg(added), false);
    publish();
}

// La descarga del modelo de voz (o del motor, si no está en la máquina ✓).
void PreviewWorker::downloadVoiceModel(const QString& lang) {
    if (!voskDownload_) return;
    if (lang.isEmpty()) {
        // Sin idioma: el motor ✓ (lo necesita todo ✓).
        voskDownload_->fetchLibrary();
        return;
    }
    voskDownload_->fetchModel(lang);
}

void PreviewWorker::exportSubtitles(const QString& path) {
    if (!session_) return;
    auto snap = mainSession_ ? mainSession_->snapshot() : session_->snapshot();
    std::vector<dcore::SubtitleCue> cues;
    if (snap)
        for (const auto& track : snap->videoTracks())
            for (const auto& c : track->clips_) {
                if (c->muted) continue;
                TextStyle s;
                if (!TextStyle::fromClip(*c, &s) || s.text.trimmed().isEmpty()) continue;
                cues.push_back({c->start, c->end(), s.text.toStdString()});
            }
    if (cues.empty()) {
        emit notice(tr("No hay textos que exportar: cree títulos o importe subtítulos primero."), true);
        return;
    }
    std::stable_sort(cues.begin(), cues.end(), [](const auto& a, const auto& b) { return a.startUs < b.startUs; });
    const QByteArray srt = QByteArray::fromStdString(dcore::writeSrt(cues));
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(srt) != srt.size() || !f.commit()) {
        emit notice(tr("No se pudo escribir %1.").arg(QFileInfo(path).fileName()), true);
        return;
    }
    logSubs(AppLog::Info, QStringLiteral("%1 subtítulos exportados a %2").arg(cues.size()).arg(path));
    emit notice(tr("%1 subtítulos exportados a %2.").arg(cues.size()).arg(QFileInfo(path).fileName()), false);
}

} // namespace dcore::studio
