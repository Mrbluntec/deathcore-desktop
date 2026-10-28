// ESCRITORIO · Estudio: subtítulos. Importar un .srt/.vtt como clips de
// texto (para corregirlos con el resto de herramientas) y exportar los textos
// del proyecto a .srt. El analizador vive en el núcleo
// (core/interchange/subtitles.*) porque es texto puro y se prueba sin GPU.
#include "preview_worker.h"
#include "app_log.h"
#include "text_render.h"
#include "../../core/interchange/subtitles.h"
#include <QDir>
#include <QFile>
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
