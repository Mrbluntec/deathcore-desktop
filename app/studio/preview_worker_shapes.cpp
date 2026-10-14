// ESCRITORIO · Estudio: formas animadas en el motor (shape_render.h).
// Igual que los títulos: el estilo vive en el clip y la imagen es una fuente
// generada que se pinta en cada fotograma. Cada orden = un paso de deshacer.
#include "preview_worker.h"
#include "app_log.h"
#include "shape_render.h"
#include <algorithm>

using namespace dcore;
using namespace dcore::studio;

static QString shapeName(const QString& type) {
    if (type == QLatin1String("ellipse")) return QObject::tr("Elipse");
    if (type == QLatin1String("line")) return QObject::tr("Línea");
    if (type == QLatin1String("star")) return QObject::tr("Estrella");
    if (type == QLatin1String("polygon")) return QObject::tr("Polígono");
    if (type == QLatin1String("arrow")) return QObject::tr("Flecha");
    return QObject::tr("Rectángulo");
}

SourceId PreviewWorker::shapeSource(const ShapeStyle& s, SourceId reuse) {
    const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
    const ShapeStyle copy = s;
    renderer_->setGenerator(id, [copy](TimeUs local, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
        return renderShapeFrame(copy, double(local) / 1e6, int(W), int(H), out.data());
    });
    sources_[id] = {shapeName(s.type), "shape", 0, tr("Forma"), QString()};
    return id;
}

// Forma nueva en una capa libre desde el cabezal (o donde diga opts).
void PreviewWorker::addShape(const QVariantMap& opts) {
    if (!session_) return;
    ShapeStyle s = ShapeStyle::fromMap(opts.value(QStringLiteral("style")).toMap());
    if (opts.contains(QStringLiteral("type"))) s.type = opts.value(QStringLiteral("type")).toString();
    if (opts.contains(QStringLiteral("anim"))) s.anim = AnimSpec::fromMap(opts.value(QStringLiteral("anim")).toMap(), s.anim);
    const TimeUs at = opts.contains(QStringLiteral("startUs")) ? std::max<TimeUs>(0, opts.value(QStringLiteral("startUs")).toLongLong()) : position_;
    const TimeUs dur = std::clamp<TimeUs>(opts.value(QStringLiteral("durationUs"), qlonglong(3'000'000)).toLongLong(), 200'000, 600'000'000);
    s.clipDur = double(dur) / 1e6;
    const SourceId src = shapeSource(s, 0);
    auto snap = session_->snapshot();
    // primera capa (≥ 1) libre en el tramo
    TrackId track = 1;
    if (snap->videoTracks().empty()) track = 0;
    else {
        const auto& v = snap->videoTracks();
        track = TrackId(v.size());
        for (size_t i = 1; i < v.size(); ++i) {
            bool busy = false;
            for (auto& c : v[i]->clips_) if (c->start < at + dur && c->end() > at) { busy = true; break; }
            if (!busy) { track = TrackId(i); break; }
        }
    }
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = src;
        c->sourceType = SourceType::Video;          // avanza en el tiempo (trazo animado)
        c->start = at;
        c->duration = dur;
        if (opts.contains(QStringLiteral("pos_x"))) c->px.setKeys({{0, float(opts.value(QStringLiteral("pos_x")).toDouble()), Interp::Linear}});
        if (opts.contains(QStringLiteral("pos_y"))) c->py.setKeys({{0, float(opts.value(QStringLiteral("pos_y")).toDouble()), Interp::Linear}});
        c->text.bitmapPath = s.toClipString();
        applyAnimation(*c, s.anim, ctx_.get());
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Forma nueva (%1) en %2 s (pista V%3)").arg(shapeName(s.type)).arg(double(at) / 1e6, 0, 'f', 2).arg(track + 1));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::setShapeStyle(quint32 clipId, const QVariantMap& changes) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    ShapeStyle s;
    if (!c || !ShapeStyle::fromClip(*c, &s)) return;
    s = ShapeStyle::fromMap(changes, s);
    s.clipDur = double(c->duration) / 1e6;
    // dentro de un gesto (deslizador) la fuente se rehace en su sitio; fuera, una nueva (deshacer limpio)
    const SourceId reuse = inGesture_ && gestureTextSource_ && c->sourceId == gestureTextSource_ ? gestureTextSource_ : 0;
    const SourceId src = shapeSource(s, reuse);
    if (inGesture_) gestureTextSource_ = src;
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->sourceId = src;
        m->text.bitmapPath = s.toClipString();
        applyAnimation(*m, s.anim, ctx_.get());
        return true;
    });
    if (inGesture_) { ++gestureSteps_; gestureWhat_ = QStringLiteral("Forma %1").arg(clipLabel(clipId)); }
    else logEdit(QStringLiteral("Forma %1: %2").arg(clipLabel(clipId), changes.keys().join(QStringLiteral(", "))));
    publish();
}

// Tras recortar o al abrir: la salida del trazo se cuenta desde el final.
bool PreviewWorker::refreshShape(Clip& c, bool force) {
    ShapeStyle s;
    if (!ShapeStyle::fromClip(c, &s)) return false;
    const double d = double(c.duration) / 1e6;
    if (force || std::fabs(s.clipDur - d) > 1e-3) {
        s.clipDur = d;
        if (const SourceId src = shapeSource(s, 0)) c.sourceId = src;
        c.text.bitmapPath = s.toClipString();
    }
    applyAnimation(c, s.anim, ctx_.get());
    return true;
}
