// ESCRITORIO · Estudio: formas animadas en el motor (shape_render.h).
// Igual que los títulos: el estilo vive en el clip y la imagen es una fuente
// generada que se pinta en cada fotograma. Cada orden = un paso de deshacer.
#include "preview_worker.h"
#include "app_log.h"
#include "../../platform/desktop/gpu_transfer.h"
#include "model3d_render.h"
#include "path_painter.h"
#include "shader_elements.h"
#include "shape_render.h"
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>

using namespace dcore;
using namespace dcore::studio;

static QString shapeName(const QString& type) {
    if (type == QLatin1String("ellipse")) return QObject::tr("Elipse");
    if (type == QLatin1String("line")) return QObject::tr("Línea");
    if (type == QLatin1String("star")) return QObject::tr("Estrella");
    if (type == QLatin1String("polygon")) return QObject::tr("Polígono");
    if (type == QLatin1String("arrow")) return QObject::tr("Flecha");
    if (type == QLatin1String("path")) return QObject::tr("Camino");
    return QObject::tr("Rectángulo");
}

// La forma que se edita ahora mismo: la parte elegida del grupo (o la
// principal ✓). La ELECCIÓN vive en el propio estilo (partIndex ✓), así que
// el lienzo, el panel y la IA se mueven por la misma referencia ✓.
static ShapeStyle* editedShape(ShapeStyle& s) {
    if (s.partIndex >= 0 && s.partIndex < int(s.parts.size()))
        return &s.parts[size_t(s.partIndex)];
    return &s;
}

static void evalTrimNode(const Clip& c, TimeUs evalT, const std::string& pfx, ShapeStyle& node) {
    if (auto it = c.customProps.find(pfx + "start"); it != c.customProps.end())
        node.trimStart = std::clamp(double(it->second.evaluate(evalT)), 0.0, 1.0);
    if (auto it = c.customProps.find(pfx + "end"); it != c.customProps.end())
        node.trimEnd = std::clamp(double(it->second.evaluate(evalT)), 0.0, 1.0);
    if (auto it = c.customProps.find(pfx + "offset"); it != c.customProps.end())
        node.trimOffset = std::clamp(double(it->second.evaluate(evalT)), -360.0, 360.0);
}

static void applyTrimProps(const Clip& c, TimeUs evalT, ShapeStyle& out) {
    evalTrimNode(c, evalT, "trim_", out);
    for (size_t i = 0; i < out.parts.size(); ++i)
        evalTrimNode(c, evalT, "trim_p" + std::to_string(i) + "_", out.parts[i]);
}

static void ensureTrimNodeDefaults(Clip& c, const std::string& pfx, const ShapeStyle& node) {
    c.customProps.try_emplace(pfx + "start", Property<float>{float(node.trimStart)});
    c.customProps.try_emplace(pfx + "end", Property<float>{float(node.trimEnd)});
    c.customProps.try_emplace(pfx + "offset", Property<float>{float(node.trimOffset)});
}

static void ensureAllTrimDefaults(Clip& c, const ShapeStyle& s) {
    ensureTrimNodeDefaults(c, "trim_", s);
    for (size_t i = 0; i < s.parts.size(); ++i)
        ensureTrimNodeDefaults(c, "trim_p" + std::to_string(i) + "_", s.parts[i]);
}

void PreviewWorker::seedTrimCustomProps(quint32 clipId, const QString& prop) {
    if (!session_ || !prop.startsWith(QLatin1String("trim_"))) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;
    ShapeStyle s;
    if (!ShapeStyle::fromClip(*c, &s)) return;
    const std::string key = prop.toStdString();
    if (c->customProps.count(key)) return;
    session_->edit([&](Timeline& tl) {
        Clip* mc = EditSession::findClipMut(tl, clipId);
        if (!mc) return false;
        ensureAllTrimDefaults(*mc, s);
        return true;
    });
}

SourceId PreviewWorker::shapeSource(const ShapeStyle& s, SourceId reuse) {
    const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
    const ShapeStyle copy = s;
    auto resolveEffective = [this, id, copy](ClipId clipId, TimeUs local) -> ShapeStyle {
        ShapeStyle eff = copy;
        auto findIn = [&](const Timeline& tl, TimeUs& outEval) -> const Clip* {
            if (clipId) {
                if (const Clip* c = EditSession::findClip(tl, clipId)) {
                    outEval = c->start + local;
                    return c;
                }
            }
            for (const auto& trk : tl.videoTracks()) {
                for (const auto& cp : trk->clips_) {
                    if (cp && cp->sourceId == id) {
                        outEval = cp->start + local;
                        return cp.get();
                    }
                }
            }
            return nullptr;
        };
        TimeUs evalT = local;
        if (session_) {
            auto snap = session_->snapshot();
            if (const Clip* cp = findIn(*snap, evalT)) {
                applyTrimProps(*cp, evalT, eff);
                return eff;
            }
        }
        for (const auto& [compId, comp] : comps_) {
            if (!comp.session) continue;
            auto snap = comp.session->snapshot();
            if (const Clip* cp = findIn(*snap, evalT)) {
                applyTrimProps(*cp, evalT, eff);
                return eff;
            }
        }
        return eff;
    };
    if (renderer_->hasPathRenderer()) {
        // La FORMA se dibuja en la GPU ✓: el motor recibe su geometría (los
        // caminos y el estilo ✓, los mismos del núcleo que usan las máscaras ✓)
        // y la rasteriza con el renderizador de caminos ✓, a la resolución de
        // SU lienzo ✓ (la del visor o la de la exportación ✓).
        renderer_->setClipShapeGenerator(id, [resolveEffective](ClipId clipId, TimeUs local, uint32_t W, uint32_t H,
                                                                std::vector<dcore::ShapeDraw>& out) {
            const ShapeStyle eff = resolveEffective(clipId, local);
            out = shapeDraws(eff, double(local) / 1e6, int(W), int(H));
            return true;
        });
    } else {
        // Plan B (esta GPU no tiene rasterizador de caminos): la forma se
        // rasteriza en CPU, como antes ✓.
        renderer_->setGenerator(id, [resolveEffective](TimeUs local, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
            const ShapeStyle eff = resolveEffective(0, local);
            return renderShapeFrame(eff, double(local) / 1e6, int(W), int(H), out.data());
        }, shapeDependsOnTime(s) || s.trim);
    }
    sources_[id] = {shapeName(s.type), "shape", 0, tr("Forma"), QString()};
    return id;
}

// Forma nueva en una capa libre desde el cabezal (o donde diga opts).
void PreviewWorker::addShape(const QVariantMap& opts) {
    if (!session_) return;
    ShapeStyle s = ShapeStyle::fromMap(opts.value(QStringLiteral("style")).toMap());
    if (opts.contains(QStringLiteral("type"))) s.type = opts.value(QStringLiteral("type")).toString();
    // Un camino libre sin trazado nace con el triángulo editable: una forma
    // vacía no se podría ni seleccionar en el lienzo.
    if (s.type == QLatin1String("path") && s.path.vertices.size() < 2) s.path = defaultFreePath();
    if (opts.contains(QStringLiteral("anim"))) s.anim = AnimSpec::fromMap(opts.value(QStringLiteral("anim")).toMap(), s.anim);
    const TimeUs at = opts.contains(QStringLiteral("startUs")) ? std::max<TimeUs>(0, opts.value(QStringLiteral("startUs")).toLongLong()) : position_;
    const TimeUs dur = std::clamp<TimeUs>(opts.value(QStringLiteral("durationUs"), qlonglong(3'000'000)).toLongLong(), 200'000, 600'000'000);
    s.clipDur = double(dur) / 1e6;
    const SourceId src = shapeSource(s, 0);
    auto snap = session_->snapshot();
    // Primera capa vacía (≥ 1): cada forma nueva nace en su propia capa para
    // no quedar unida en modo Capas con otra figura existente.
    TrackId track = 1;
    if (snap->videoTracks().empty()) track = 0;
    else {
        const auto& v = snap->videoTracks();
        track = TrackId(v.size());
        for (size_t i = 1; i < v.size(); ++i) {
            if (v[i]->clips_.empty()) { track = TrackId(i); break; }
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
        ensureAllTrimDefaults(*c, s);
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
    // «Convertir en camino»: al pasar a camino libre sin dar el trazado, la
    // forma paramétrica se convierte con sus curvas (las tangentes Bézier) —
    // también la PARTE elegida del grupo ✓ (la que se edita ✓).
    if (changes.contains(QStringLiteral("type")) &&
        changes.value(QStringLiteral("type")).toString() == QLatin1String("path") &&
        !changes.contains(QStringLiteral("path"))) {
        ShapeStyle* e = editedShape(s);
        if (e->type != QLatin1String("path")) {
            dcore::Path fp;
            e->path = e->toFreePath(&fp) ? fp : defaultFreePath();
        }
    }
    // ── GRUPOS de formas ──────────────────────────────────────────────
    // «addPart» añade una forma al grupo (y la deja seleccionada),
    // «removePart» la quita, «partIndex» elige cuál se edita, «movePart»
    // cambia el ORDEN (el z) y «merge» pone el booleano del GRUPO (de la
    // forma que lleva las partes ✓; el booleano de un SUB-grupo va dentro de
    // la definición de esa parte ✓).
    if (changes.contains(QStringLiteral("addPart"))) {
        ShapeStyle np;
        const QVariantMap def = changes.value(QStringLiteral("addPart")).toMap();
        if (!def.isEmpty()) np = ShapeStyle::fromMap(def, ShapeStyle());
        s.parts.push_back(np);
        s.partIndex = int(s.parts.size()) - 1;
    } else if (changes.contains(QStringLiteral("removePart"))) {
        const int i = changes.value(QStringLiteral("removePart")).toInt();
        if (i >= 0 && i < int(s.parts.size())) s.parts.erase(s.parts.begin() + i);
        s.partIndex = s.parts.empty() ? -1 : std::min(s.partIndex, int(s.parts.size()) - 1);
    } else if (changes.contains(QStringLiteral("movePart"))) {
        // El ORDEN Z: las partes se dibujan en el orden del vector, así que
        // mover una parte en el vector es moverla en la pila (la última es la
        // de encima). «movePart» = {from, to}.
        const QVariantMap mv = changes.value(QStringLiteral("movePart")).toMap();
        s.movePart(mv.value(QStringLiteral("from")).toInt(), mv.value(QStringLiteral("to")).toInt());
    }
    if (changes.contains(QStringLiteral("partIndex")))
        s.partIndex = std::clamp(changes.value(QStringLiteral("partIndex")).toInt(), -1, int(s.parts.size()) - 1);
    // El booleano del grupo: de la forma raíz, SIEMPRE (el panel lo muestra
    // en el apartado del grupo ✓); los que no se dibujan (el resto del
    // catálogo… y el vacío), al de siempre ✓ (el lector normaliza igual ✓).
    if (changes.contains(QStringLiteral("merge"))) {
        const QString mv = changes.value(QStringLiteral("merge")).toString();
        s.merge = mv == QLatin1String("subtract") || mv == QLatin1String("intersect")
                      ? mv : QStringLiteral("none");
    }
    // Los cambios de estilo van a la parte seleccionada.
    if (s.partIndex >= 0 && s.partIndex < int(s.parts.size())) {
        QVariantMap solo = changes;
        solo.remove(QStringLiteral("addPart"));
        solo.remove(QStringLiteral("removePart"));
        solo.remove(QStringLiteral("movePart"));
        solo.remove(QStringLiteral("partIndex"));
        solo.remove(QStringLiteral("merge"));
        s.parts[size_t(s.partIndex)] = ShapeStyle::fromMap(solo, s.parts[size_t(s.partIndex)]);
    } else {
        s = ShapeStyle::fromMap(changes, s);
    }
    // El camino libre de las dos: la principal y la parte editada, con el de
    // fábrica si no trae trazado (una forma vacía no se puede ni elegir ✓).
    if (s.type == QLatin1String("path") && s.path.vertices.size() < 2) s.path = defaultFreePath();
    if (s.partIndex >= 0 && s.partIndex < int(s.parts.size())) {
        ShapeStyle* e = &s.parts[size_t(s.partIndex)];
        if (e->type == QLatin1String("path") && e->path.vertices.size() < 2) e->path = defaultFreePath();
    }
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
        ensureAllTrimDefaults(*m, s);
        const std::string pfx = (s.partIndex >= 0 && s.partIndex < int(s.parts.size()))
            ? ("trim_p" + std::to_string(s.partIndex) + "_") : std::string("trim_");
        const ShapeStyle& edited = (s.partIndex >= 0 && s.partIndex < int(s.parts.size()))
            ? s.parts[size_t(s.partIndex)] : s;
        auto syncTrim = [&](const char* changeKey, const std::string& propKey, float val) {
            if (!changes.contains(QLatin1String(changeKey))) return;
            auto& p = m->customProps[propKey];
            if (p.keys().empty()) p = Property<float>{val};
            else p.setKey(position_, val);
        };
        syncTrim("trimStart", pfx + "start", float(edited.trimStart));
        syncTrim("trimEnd", pfx + "end", float(edited.trimEnd));
        syncTrim("trimOffset", pfx + "offset", float(edited.trimOffset));
        applyAnimation(*m, s.anim, ctx_.get());
        return true;
    });
    if (inGesture_) { ++gestureSteps_; gestureWhat_ = QStringLiteral("Forma %1").arg(clipLabel(clipId)); }
    else logEdit(QStringLiteral("Forma %1: %2").arg(clipLabel(clipId), changes.keys().join(QStringLiteral(", "))));
    publish();
}

// El camino libre (de la forma o de la PARTE elegida del grupo ✓): se muta y
// se rehace la fuente en el mismo paso de deshacer. Dentro de un gesto
// (arrastre) la fuente se reutiliza en su sitio.
void PreviewWorker::editShapePath(quint32 clipId, const std::function<void(dcore::Path&)>& fn, const QString& what) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    ShapeStyle s;
    if (!c || !ShapeStyle::fromClip(*c, &s)) return;
    // El camino de la forma que se edita: la PARTE elegida ✓ (o la principal ✓).
    ShapeStyle* e = editedShape(s);
    if (e->type != QLatin1String("path")) return;
    if (e->path.vertices.size() < 2) e->path = defaultFreePath();   // el camino de fábrica
    fn(e->path);
    s.clipDur = double(c->duration) / 1e6;
    const SourceId reuse = inGesture_ && gestureTextSource_ && c->sourceId == gestureTextSource_ ? gestureTextSource_ : 0;
    const SourceId src = shapeSource(s, reuse);
    if (inGesture_) {
        gestureTextSource_ = src;
        ++gestureSteps_;
        gestureWhat_ = what;
    }
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->sourceId = src;
        m->text.bitmapPath = s.toClipString();
        ensureAllTrimDefaults(*m, s);
        applyAnimation(*m, s.anim, ctx_.get());
        return true;
    });
    if (!inGesture_) logEdit(what);
    publish();
}

// Mueve un punto del camino libre (coordenadas del camino).
void PreviewWorker::editShapePoint(quint32 clipId, int point, double x, double y) {
    editShapePath(clipId, [&](dcore::Path& p) {
        if (point < 0 || size_t(point) >= p.vertices.size()) return;
        p.vertices[size_t(point)].x = float(x);
        p.vertices[size_t(point)].y = float(y);
    }, QStringLiteral("Punto de la forma movido"));
}

// Mueve una tangente (la de entrada o la de salida) y, si es un nodo de
// curva, la otra va en sentido contrario (como en After Effects).
void PreviewWorker::editShapeTangent(quint32 clipId, int point, bool inTangent, double x, double y, bool symmetric) {
    editShapePath(clipId, [&](dcore::Path& p) {
        if (point < 0 || size_t(point) >= p.vertices.size()) return;
        dcore::PathVertex& v = p.vertices[size_t(point)];
        if (inTangent) { v.inX = float(x - v.x); v.inY = float(y - v.y); }
        else { v.outX = float(x - v.x); v.outY = float(y - v.y); }
        if (symmetric) {
            if (inTangent) { v.outX = -v.inX; v.outY = -v.inY; }
            else { v.inX = -v.outX; v.inY = -v.outY; }
        }
    }, QStringLiteral("Tangente de la forma movida"));
}

// Añade un punto al final del camino libre.
void PreviewWorker::addShapePoint(quint32 clipId, double x, double y) {
    editShapePath(clipId, [&](dcore::Path& p) {
        dcore::PathVertex v;
        v.x = float(x);
        v.y = float(y);
        p.vertices.push_back(v);
    }, QStringLiteral("Punto añadido a la forma"));
}

// Quita un punto (un camino necesita dos puntos para dibujarse).
void PreviewWorker::removeShapePoint(quint32 clipId, int point) {
    editShapePath(clipId, [&](dcore::Path& p) {
        if (point < 0 || size_t(point) >= p.vertices.size() || p.vertices.size() <= 2) return;
        p.vertices.erase(p.vertices.begin() + point);
    }, QStringLiteral("Punto quitado de la forma"));
}

// Tras recortar o al abrir: la salida del trazo se cuenta desde el final.
bool PreviewWorker::refreshShape(Clip& c, bool force) {
    QString shaderId;
    if (isShaderClipString(c.text.bitmapPath, &shaderId)) {
        if (force || !sources_.count(c.sourceId)) {
            if (const SourceId src = shaderSource(shaderId, 0)) c.sourceId = src;
        }
        return true;
    }
    Model3DStyle m3d;
    if (Model3DStyle::fromClip(c, &m3d)) {
        if (force || !sources_.count(c.sourceId)) {
            if (const SourceId src = model3DSource(m3d, 0)) c.sourceId = src;
        }
        return true;
    }
    if (c.text.bitmapPath.rfind("solid:", 0) == 0) {
        const QString hex = QString::fromStdString(c.text.bitmapPath.substr(6));
        if (force || !sources_.count(c.sourceId)) {
            if (const SourceId src = solidSource(hex, 0)) c.sourceId = src;
        }
        return true;
    }
    if (c.text.bitmapPath == "null:") {
        if (force || !sources_.count(c.sourceId)) {
            if (const SourceId src = nullSource(0)) c.sourceId = src;
        }
        return true;
    }
    if (c.text.bitmapPath == "adj:") {
        return true;
    }
    ShapeStyle s;
    if (!ShapeStyle::fromClip(c, &s)) return false;
    const double d = double(c.duration) / 1e6;
    if (force || std::fabs(s.clipDur - d) > 1e-3) {
        s.clipDur = d;
        if (const SourceId src = shapeSource(s, 0)) c.sourceId = src;
        c.text.bitmapPath = s.toClipString();
    }
    ensureAllTrimDefaults(c, s);
    applyAnimation(c, s.anim, ctx_.get());
    return true;
}

SourceId PreviewWorker::shaderSource(const QString& preset, SourceId reuse) {
    const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
    const QString key = preset;
    renderer_->setGenerator(id, [key](TimeUs local, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
        return renderShaderElement(key, double(local) / 1e6, W, H, out.data());
    }, true);
    sources_[id] = {shaderElementName(preset), "shader", 0, tr("Shader procedural"), QStringLiteral("shader:") + preset};
    return id;
}

void PreviewWorker::addShaderElement(const QString& preset, const QVariantMap& opts) {
    if (!session_ || preset.isEmpty()) return;
    const TimeUs at = opts.contains(QStringLiteral("startUs"))
        ? std::max<TimeUs>(0, opts.value(QStringLiteral("startUs")).toLongLong())
        : position_;
    const TimeUs dur = std::clamp<TimeUs>(opts.value(QStringLiteral("durationUs"), qlonglong(5'000'000)).toLongLong(),
                                          200'000, 600'000'000);
    const SourceId src = shaderSource(preset, 0);
    auto snap = session_->snapshot();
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
        c->sourceType = SourceType::Video;
        c->start = at;
        c->duration = dur;
        c->text.bitmapPath = std::string("shader:") + preset.toStdString();
        if (opts.contains(QStringLiteral("maskPath"))) {
            const dcore::Path mp = pathFromVariant(opts.value(QStringLiteral("maskPath")));
            if (mp.vertices.size() >= 3) {
                Mask mk;
                mk.path = mp;
                c->masks.push_back(std::move(mk));
            }
        }
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Elemento Shader (%1) en %2 s (pista V%3)")
                .arg(shaderElementName(preset)).arg(double(at) / 1e6, 0, 'f', 2).arg(track + 1));
    publish();
    emit clipCreated(id);
}

// Caché de mallas 3D cargadas para no re-parsear .obj/.glb al mover deslizadores.
static std::shared_ptr<const PreparedModel3D> cachedModel3D(const QString& source, QString* error = nullptr) {
    static QHash<QString, std::shared_ptr<const PreparedModel3D>> cache;
    if (auto it = cache.find(source); it != cache.end() && it.value()) return it.value();
    auto loaded = loadPreparedModel3D(source, error);
    if (loaded) cache.insert(source, loaded);
    return loaded;
}

SourceId PreviewWorker::model3DSource(const Model3DStyle& s, SourceId reuse) {
    QString err;
    auto prep = cachedModel3D(s.source, &err);
    if (!prep) {
        emit notice(err.isEmpty() ? tr("No se pudo cargar el modelo 3D.") : err, true);
        return 0;
    }
    const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
    const Model3DStyle copy = s;
    if (renderer_->hasMeshRenderer()) {
        renderer_->setScene3DGenerator(id, [this](ClipId clipId, TimeUs local, uint32_t W, uint32_t H,
                                                  dcore::Scene3DFrame& out) {
            if (!session_) return false;
            auto snap = session_->snapshot();
            TimeUs evalT = local;
            for (const auto& trk : snap->videoTracks()) {
                for (const auto& cp : trk->clips_) {
                    if (cp && cp->id == clipId) {
                        evalT = cp->start + local;
                        auto coreLoader = [](const std::string& src) -> std::shared_ptr<const dcore::PreparedMeshAsset> {
                            auto p = cachedModel3D(QString::fromStdString(src), nullptr);
                            return p ? p->asset : nullptr;
                        };
                        return dcore::buildScene3DFrame(*snap, clipId, evalT, W, H, coreLoader, &out);
                    }
                }
            }
            return false;
        });
    } else {
        renderer_->setGenerator(id, [this, id, prep, copy](TimeUs local, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
            if (session_) {
                auto snap = session_->snapshot();
                for (const auto& trk : snap->videoTracks()) {
                    for (const auto& cp : trk->clips_) {
                        if (cp->sourceId == id) {
                            const TimeUs t = cp->start + local;
                            return renderUnifiedModel3DFrame(
                                *snap, cp->id, t, W, H,
                                [](const QString& src) { return cachedModel3D(src, nullptr); },
                                out.data());
                        }
                    }
                }
            }
            return renderModel3DFrame(*prep, copy, double(local) / 1e6, W, H, out.data());
        }, true);
    }
    sources_[id] = {prep->displayName, "model3d", 0,
                    tr("Modelo 3D · %1 triángulos").arg(qulonglong(prep->mesh.triangleCount())),
                    s.source};
    return id;
}

void PreviewWorker::addModel3D(const QString& source, const QVariantMap& opts) {
    if (!session_ || source.isEmpty()) return;
    Model3DStyle s = Model3DStyle::fromMap(opts);
    s.source = source;
    const bool isPlane = (source == QLatin1String("primitive:plane") || source == QLatin1String("primitive:plano") || source == QLatin1String("primitive:suelo"));
    if (!opts.contains(QStringLiteral("spinSpeed")) && source.startsWith(QLatin1String("primitive:")) && !isPlane)
        s.spinSpeed = 24.0;   // giro suave por defecto en primitivas (excepto suelo 3D)
    if (isPlane) {
        if (!opts.contains(QStringLiteral("rotX"))) s.rotX = 0.0;
        if (!opts.contains(QStringLiteral("rotY"))) s.rotY = 0.0;
        if (!opts.contains(QStringLiteral("scale"))) s.scale = 1.4;
    }
    const SourceId src = model3DSource(s, 0);
    if (!src) return;

    const TimeUs at = opts.contains(QStringLiteral("startUs"))
        ? std::max<TimeUs>(0, opts.value(QStringLiteral("startUs")).toLongLong())
        : position_;
    const TimeUs dur = std::clamp<TimeUs>(opts.value(QStringLiteral("durationUs"), qlonglong(5'000'000)).toLongLong(),
                                          200'000, 600'000'000);
    auto snap = session_->snapshot();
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
        c->sourceType = SourceType::Video;
        c->start = at;
        c->duration = dur;
        c->layer3d.is3D = true;   // nace listo para animarse en el espacio 3D
        if (source == QLatin1String("primitive:plane")) {
            c->py.setKeys({{0, 0.42f, Interp::Linear}}); // suelo 3D debajo del centro
        }
        c->text.bitmapPath = s.toClipString();
        c->customProps["m3d_rot_x"] = Property<float>{float(s.rotX)};
        c->customProps["m3d_rot_y"] = Property<float>{float(s.rotY)};
        c->customProps["m3d_rot_z"] = Property<float>{float(s.rotZ)};
        c->customProps["m3d_spin"] = Property<float>{float(s.spinSpeed)};
        c->customProps["m3d_scale"] = Property<float>{float(s.scale)};
        c->customProps["m3d_light_az"] = Property<float>{float(s.lightAzimuth)};
        c->customProps["m3d_light_el"] = Property<float>{float(s.lightElevation)};
        c->customProps["m3d_light_int"] = Property<float>{float(s.lightIntensity)};
        c->customProps["m3d_metallic"] = Property<float>{float(s.metallic >= 0 ? s.metallic : 0.2)};
        c->customProps["m3d_roughness"] = Property<float>{float(s.roughness >= 0 ? s.roughness : 0.4)};
        c->customProps["m3d_rim"] = Property<float>{float(s.rimIntensity)};
        c->customProps["m3d_wireframe"] = Property<float>{s.wireframe ? 1.f : 0.f};
        c->customProps["m3d_tint_r"] = Property<float>{float(s.tint.redF())};
        c->customProps["m3d_tint_g"] = Property<float>{float(s.tint.greenF())};
        c->customProps["m3d_tint_b"] = Property<float>{float(s.tint.blueF())};
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Modelo 3D (%1) en %2 s (pista V%3)")
                .arg(sources_[src].name).arg(double(at) / 1e6, 0, 'f', 2).arg(track + 1));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::setModel3DStyle(quint32 clipId, const QVariantMap& changes) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    Model3DStyle s;
    if (!c || !Model3DStyle::fromClip(*c, &s)) return;
    s = Model3DStyle::fromMap(changes, s);
    const SourceId src = model3DSource(s, c->sourceId);
    if (!src) return;
    const std::string encoded = s.toClipString();
    session_->edit([&](Timeline& tl) {
        Clip* mc = EditSession::findClipMut(tl, clipId);
        if (!mc) return false;
        mc->sourceId = src;
        mc->text.bitmapPath = encoded;
        auto syncProp = [&](const char* changeKey, const char* propKey, float val) {
            if (!changes.contains(QLatin1String(changeKey))) return;
            auto& p = mc->customProps[propKey];
            if (p.keys().empty()) p = Property<float>{val};
            else p.setKey(position_, val);
        };
        syncProp("rotX", "m3d_rot_x", float(s.rotX));
        syncProp("rotY", "m3d_rot_y", float(s.rotY));
        syncProp("rotZ", "m3d_rot_z", float(s.rotZ));
        syncProp("spinSpeed", "m3d_spin", float(s.spinSpeed));
        syncProp("scale", "m3d_scale", float(s.scale));
        syncProp("lightAzimuth", "m3d_light_az", float(s.lightAzimuth));
        syncProp("lightElevation", "m3d_light_el", float(s.lightElevation));
        syncProp("lightIntensity", "m3d_light_int", float(s.lightIntensity));
        syncProp("metallic", "m3d_metallic", float(s.metallic >= 0 ? s.metallic : 0.2));
        syncProp("roughness", "m3d_roughness", float(s.roughness >= 0 ? s.roughness : 0.4));
        syncProp("rimIntensity", "m3d_rim", float(s.rimIntensity));
        syncProp("wireframe", "m3d_wireframe", s.wireframe ? 1.f : 0.f);
        if (changes.contains(QStringLiteral("tint"))) {
            syncProp("tint", "m3d_tint_r", float(s.tint.redF()));
            syncProp("tint", "m3d_tint_g", float(s.tint.greenF()));
            syncProp("tint", "m3d_tint_b", float(s.tint.blueF()));
        }
        return true;
    });
    publish();
    renderAt(position_);
}

void PreviewWorker::addText3D(const QString& text, const QVariantMap& opts) {
    QJsonObject o;
    o[QStringLiteral("text")] = text.isEmpty() ? QStringLiteral("DEATHCORE") : text;
    o[QStringLiteral("font")] = opts.value(QStringLiteral("font"), QStringLiteral("Manrope")).toString();
    o[QStringLiteral("bold")] = opts.value(QStringLiteral("bold"), true).toBool();
    o[QStringLiteral("depth")] = opts.value(QStringLiteral("depth"), 0.28).toDouble();
    o[QStringLiteral("frontColor")] = opts.value(QStringLiteral("frontColor"), QStringLiteral("#f5f7fb")).toString();
    o[QStringLiteral("sideColor")] = opts.value(QStringLiteral("sideColor"), QStringLiteral("#8b5cf6")).toString();
    const QString src = QStringLiteral("text3d:") + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    QVariantMap m = opts;
    if (!m.contains(QStringLiteral("rotY"))) m[QStringLiteral("rotY")] = -18.0;
    if (!m.contains(QStringLiteral("rotX"))) m[QStringLiteral("rotX")] = 8.0;
    if (!m.contains(QStringLiteral("spinSpeed"))) m[QStringLiteral("spinSpeed")] = 0.0;
    addModel3D(src, m);
}

void PreviewWorker::extrudeClipTo3D(quint32 clipId, double depth) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c) return;

    QVariantMap opts;
    opts[QStringLiteral("startUs")] = qlonglong(c->start);
    opts[QStringLiteral("durationUs")] = qlonglong(c->duration);
    opts[QStringLiteral("rotX")] = 10.0;
    opts[QStringLiteral("rotY")] = -20.0;
    opts[QStringLiteral("spinSpeed")] = 18.0;

    // 1. Texto 2D → Letras 3D extruidas
    TextStyle ts;
    if (TextStyle::fromClip(*c, &ts)) {
        opts[QStringLiteral("font")] = ts.family;
        opts[QStringLiteral("bold")] = ts.weight >= 600;
        opts[QStringLiteral("depth")] = depth;
        opts[QStringLiteral("frontColor")] = ts.color.name();
        opts[QStringLiteral("sideColor")] = QStringLiteral("#8b5cf6");
        addText3D(ts.text, opts);
        return;
    }

    // 2. Forma 2D (incluye trazados libres de Pluma Bézier) → Figura 3D extruida
    ShapeStyle ss;
    if (ShapeStyle::fromClip(*c, &ss)) {
        QJsonObject o;
        o[QStringLiteral("shape")] = QJsonObject::fromVariantMap(ss.toMap());
        o[QStringLiteral("depth")] = depth;
        o[QStringLiteral("frontColor")] = ss.fillColor.name();
        o[QStringLiteral("sideColor")] = ss.fillColor.darker(150).name();
        const QString src = QStringLiteral("shape3d:") + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        addModel3D(src, opts);
        return;
    }

    // 3. Imagen / Logo PNG → Objeto 3D extruido con textura frontal original
    auto sit = sources_.find(c->sourceId);
    if (sit != sources_.end() && sit->second.kind == QLatin1String("image") && !sit->second.path.isEmpty()) {
        QJsonObject o;
        o[QStringLiteral("path")] = sit->second.path;
        o[QStringLiteral("depth")] = depth;
        o[QStringLiteral("sideColor")] = QStringLiteral("#3b4256");
        const QString src = QStringLiteral("image3d:") + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        addModel3D(src, opts);
        return;
    }

    emit notice(tr("Selecciona un Texto, Forma o Imagen/Logo para extruirlo a 3D."), true);
}

// ── Bloque 1: Sólido, Objeto Nulo, Capa de Ajuste, Congelar, Invertir, Separar audio ──

SourceId PreviewWorker::solidSource(const QString& colorHex, SourceId reuse) {
    QColor col(colorHex);
    if (!col.isValid()) col = QColor(30, 27, 75, 255);
    const QString norm = col.name(QColor::HexRgb);
    const uint8_t r = uint8_t(col.red()), g = uint8_t(col.green()), b = uint8_t(col.blue()), a = uint8_t(col.alpha());
    const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
    renderer_->setGenerator(id, [r, g, b, a](TimeUs, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
        const size_t n = size_t(W) * size_t(H);
        out.resize(n * 4);
        uint8_t* p = out.data();
        for (size_t i = 0; i < n; ++i) {
            p[i * 4 + 0] = r;
            p[i * 4 + 1] = g;
            p[i * 4 + 2] = b;
            p[i * 4 + 3] = a;
        }
        return true;
    }, false);
    sources_[id] = {tr("Sólido %1").arg(norm.toUpper()), "solid", 0, tr("Sólido"), QStringLiteral("solid:") + norm};
    return id;
}

SourceId PreviewWorker::nullSource(SourceId reuse) {
    const SourceId id = reuse && renderer_->isGenerator(reuse) ? reuse : renderer_->allocateId();
    renderer_->setGenerator(id, [](TimeUs, uint32_t W, uint32_t H, std::vector<uint8_t>& out) {
        out.assign(size_t(W) * size_t(H) * 4, 0);
        return true;
    }, false);
    sources_[id] = {tr("Objeto Nulo"), "null", 0, tr("Nulo"), QStringLiteral("null:")};
    return id;
}

static TrackId firstFreeVideoTrack(const Timeline& tl, TimeUs at, TimeUs dur) {
    const auto& v = tl.videoTracks();
    if (v.empty()) return 0;
    for (size_t i = 1; i < v.size(); ++i) {
        if (v[i]->type() == TrackType::Effects || v[i]->type() == TrackType::ColorAdjust || v[i]->type() == TrackType::Camera)
            continue;
        bool busy = false;
        for (auto& c : v[i]->clips_)
            if (c->start < at + dur && c->end() > at) { busy = true; break; }
        if (!busy) return TrackId(i);
    }
    return TrackId(v.size());
}

void PreviewWorker::addSolid(const QString& colorHex, qint64 durationUs) {
    if (!session_) return;
    QColor col(colorHex);
    if (!col.isValid()) col = QColor(30, 27, 75);
    const QString norm = col.name(QColor::HexRgb);
    const TimeUs at = position_;
    const TimeUs dur = std::clamp<TimeUs>(durationUs, 200'000, 600'000'000);
    const SourceId src = solidSource(norm, 0);
    auto snap = session_->snapshot();
    const TrackId track = firstFreeVideoTrack(*snap, at, dur);
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = src;
        c->sourceType = SourceType::Image;
        c->start = at;
        c->duration = dur;
        c->text.bitmapPath = std::string("solid:") + norm.toStdString();
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Sólido %1 añadido en %2 s").arg(norm.toUpper()).arg(double(at) / 1e6, 0, 'f', 2));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::setSolidColor(quint32 clipId, const QString& colorHex) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    if (!c || c->text.bitmapPath.rfind("solid:", 0) != 0) return;
    QColor col(colorHex);
    if (!col.isValid()) return;
    const QString norm = col.name(QColor::HexRgb);
    const SourceId src = solidSource(norm, 0);
    session_->edit([&](Timeline& tl) {
        Clip* m = EditSession::findClipMut(tl, clipId);
        if (!m) return false;
        m->sourceId = src;
        m->text.bitmapPath = std::string("solid:") + norm.toStdString();
        return true;
    });
    logEdit(QStringLiteral("Color de sólido → %1").arg(norm.toUpper()));
    publish();
}

void PreviewWorker::addNullLayer(qint64 durationUs) {
    if (!session_) return;
    const TimeUs at = position_;
    const TimeUs dur = std::clamp<TimeUs>(durationUs, 200'000, 600'000'000);
    const SourceId src = nullSource(0);
    auto snap = session_->snapshot();
    const TrackId track = firstFreeVideoTrack(*snap, at, dur);
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = src;
        c->sourceType = SourceType::Image;
        c->start = at;
        c->duration = dur;
        c->layer3d.is3D = true;
        c->text.bitmapPath = "null:";
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Objeto Nulo añadido en %1 s").arg(double(at) / 1e6, 0, 'f', 2));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::addAdjustmentLayer(qint64 durationUs) {
    if (!session_) return;
    const TimeUs at = position_;
    const TimeUs dur = std::clamp<TimeUs>(durationUs, 200'000, 600'000'000);
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        // Reusar una pista TrackType::Effects libre o crear una nueva
        TrackId track = TrackId(tl.videoTracks().size());
        for (size_t i = 0; i < tl.videoTracks().size(); ++i) {
            if (tl.videoTracks()[i]->type() != TrackType::Effects) continue;
            bool busy = false;
            for (auto& c : tl.videoTracks()[i]->clips_)
                if (c->start < at + dur && c->end() > at) { busy = true; break; }
            if (!busy) { track = TrackId(i); break; }
        }
        if (track >= tl.videoTracks().size())
            track = tl.addEffectsTrack();
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->sourceId = 0;
        c->sourceType = SourceType::Image;
        c->start = at;
        c->duration = dur;
        c->text.bitmapPath = "adj:";
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Capa de Ajuste añadida en %1 s").arg(double(at) / 1e6, 0, 'f', 2));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::freezeFrame(quint32 clipId, qint64 durationUs) {
    if (!session_ || !renderer_) return;
    auto snap = session_->snapshot();
    const Clip* c = EditSession::findClip(*snap, clipId);
    const TimeUs t = c ? std::clamp(position_, c->start, std::max(c->start, c->end() - 1000)) : position_;
    gpuGate_.lockVisor();
    const uint64_t v = renderer_->render(*snap, t);
    const bool ok = v && renderer_->wait(v) && dcore::desktop::readbackRgba(*ctx_, renderer_->target(), pixels_);
    gpuGate_.unlockVisor();
    if (!ok) {
        emit notice(tr("No se pudo capturar el fotograma para congelar."), true);
        return;
    }
    QImage img(pixels_.data(), int(w_), int(h_), int(w_) * 4, QImage::Format_RGBA8888_Premultiplied);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/freezes");
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/freeze_%1.png").arg(QDateTime::currentMSecsSinceEpoch());
    if (!img.convertToFormat(QImage::Format_RGBA8888).save(path, "PNG")) {
        emit notice(tr("No se pudo guardar la imagen del fotograma congelado."), true);
        return;
    }
    QString why;
    const SourceId src = registerImageFile(path, &why);
    if (!src) {
        emit notice(tr("No se pudo registrar el fotograma congelado: %1").arg(why), true);
        return;
    }
    sources_[src].name = tr("Congelado %1s").arg(double(t) / 1e6, 0, 'f', 2);
    const TimeUs at = position_;
    const TimeUs dur = std::clamp<TimeUs>(durationUs, 200'000, 600'000'000);
    const TrackId track = firstFreeVideoTrack(*snap, at, dur);
    ClipId id = 0;
    session_->edit([&](Timeline& tl) {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto fc = std::make_unique<Clip>();
        fc->id = tl.nextClipId();
        fc->sourceId = src;
        fc->sourceType = SourceType::Image;
        fc->start = at;
        fc->duration = dur;
        if (Clip* added = tl.addClip(track, std::move(fc))) id = added->id;
        return id != 0;
    });
    if (!id) return;
    logEdit(QStringLiteral("Fotograma congelado (%1 s) insertado en %2 s").arg(double(dur) / 1e6, 0, 'f', 2).arg(double(at) / 1e6, 0, 'f', 2));
    publish();
    emit clipCreated(id);
}

void PreviewWorker::reverseClip(quint32 clipId) {
    if (!session_) return;
    bool nowReversed = false;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        const auto& segs = c->timeMap.segments();
        const bool wasRev = !segs.empty() && segs.front().speed < 0.0;
        const double absSpd = !segs.empty() ? std::clamp(std::fabs(segs.front().speed), 0.05, 100.0) : 1.0;
        if (wasRev) {
            c->timeMap.setSegments({{0, 0, absSpd}});
            nowReversed = false;
        } else {
            const TimeUs srcSpan = std::max<TimeUs>(0, TimeUs(std::llround(double(c->duration) * absSpd)));
            c->timeMap.setSegments({{0, srcSpan, -absSpd}});
            nowReversed = true;
        }
        return true;
    });
    if (!ok) return;
    logEdit(QStringLiteral("%1 %2").arg(clipLabel(clipId)).arg(nowReversed ? QStringLiteral("invertido (reversa)") : QStringLiteral("en sentido normal")));
    publish();
}

void PreviewWorker::detachAudio(quint32 clipId) {
    if (!session_) return;
    auto snap = session_->snapshot();
    const Clip* orig = EditSession::findClip(*snap, clipId);
    if (!orig || orig->sourceType != SourceType::Video || orig->sourceId == 0) {
        emit notice(tr("Selecciona un clip de video con audio para separar la pista de audio."), true);
        return;
    }
    ClipId audioId = 0;
    session_->edit([&](Timeline& tl) {
        Clip* vc = EditSession::findClipMut(tl, clipId);
        if (!vc) return false;
        vc->muted = true;
        TrackId aTrack = TrackId(tl.audioTracks().size());
        for (size_t i = 0; i < tl.audioTracks().size(); ++i) {
            bool busy = false;
            for (auto& c : tl.audioTracks()[i]->clips_)
                if (c->start < vc->end() && c->end() > vc->start) { busy = true; break; }
            if (!busy) { aTrack = TrackId(i); break; }
        }
        if (aTrack >= tl.audioTracks().size()) aTrack = tl.addAudioTrack();
        auto ac = std::make_unique<Clip>();
        ac->id = tl.nextClipId();
        ac->sourceId = vc->sourceId;
        ac->sourceType = SourceType::Video;
        ac->start = vc->start;
        ac->in = vc->in;
        ac->duration = vc->duration;
        ac->timeMap = vc->timeMap;
        ac->volume = vc->volume;
        ac->muted = false;
        if (Clip* added = tl.addClip(aTrack, std::move(ac), /*isAudioTrack=*/true)) audioId = added->id;
        return audioId != 0;
    });
    if (!audioId) return;
    logEdit(QStringLiteral("Audio separado de %1 → pista A").arg(clipLabel(clipId)));
    publish();
    emit clipCreated(audioId);
}

// ── Bloque 2: Rampa de velocidad (TimeMap::setKeyframes) ──
void PreviewWorker::setSpeedRamp(quint32 clipId, const QVariantList& keys) {
    if (!session_) return;
    const bool ok = session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        if (keys.isEmpty()) {
            c->timeMap.setSegments({{0, 0, 1.0}});
            return true;
        }
        std::vector<std::pair<TimeUs, double>> pts;
        pts.reserve(size_t(keys.size()));
        for (const QVariant& item : keys) {
            const QVariantMap m = item.toMap();
            TimeUs tUs = 0;
            if (m.contains(QStringLiteral("frac"))) {
                const double f = std::clamp(m.value(QStringLiteral("frac")).toDouble(), 0.0, 1.0);
                tUs = TimeUs(std::llround(f * double(c->duration)));
            } else {
                tUs = TimeUs(std::llround(std::max(0.0, m.value(QStringLiteral("t")).toDouble()) * 1e6));
            }
            const double spd = std::clamp(m.value(QStringLiteral("speed"), 1.0).toDouble(), 0.05, 16.0);
            pts.push_back({tUs, spd});
        }
        std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        c->timeMap.setKeyframes(pts);
        return true;
    });
    if (!ok) return;
    reapplyAnim(clipId);
    logEdit(QStringLiteral("Rampa de velocidad (%1 puntos) en %2").arg(keys.size()).arg(clipLabel(clipId)));
    publish();
}
