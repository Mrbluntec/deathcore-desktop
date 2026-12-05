#include "preview_worker.h"
#include "mask_render.h"
#include "path_painter.h"
#include "app_log.h"
#include <QImage>
#include <algorithm>
#include <cmath>
#include <vector>

namespace dcore::studio {

// Las máscaras vectoriales de las capas (After Effects ✓).
//
// El núcleo guarda el camino (datos ✓); aquí se rasteriza a una imagen
// (blanco dentro de la máscara ✓) y se le pasa al renderizador, que recorta
// el alfa de la capa con ella ✓.
//
// Solo se rehace cuando la máscara ha cambiado ✓ (una firma de su contenido:
// el motor dibuja a 30-60 fps y no puede estar rasterizando máscaras cada
// fotograma ✗).

namespace {

// La firma de una máscara: si cambia, hay que redibujarla.
uint64_t maskSignature(const Mask& m) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(uint64_t(m.mode));
    mix(uint64_t(std::lround(m.feather * 100)));
    mix(uint64_t(std::lround(m.expansion * 100)));
    mix(uint64_t(std::lround(m.opacity * 1000)));
    mix(m.inverted ? 1 : 0);
    mix(m.path.vertices.size());
    for (const PathVertex& v : m.path.vertices) {
        mix(uint64_t(std::lround(v.x * 10)));
        mix(uint64_t(std::lround(v.y * 10)));
        mix(uint64_t(std::lround(v.inX * 10)));
        mix(uint64_t(std::lround(v.inY * 10)));
        mix(uint64_t(std::lround(v.outX * 10)));
        mix(uint64_t(std::lround(v.outY * 10)));
        mix(v.closed ? 1 : 0);
    }
    return h;
}

} // namespace

// Mueve un punto del camino de una máscara (en el espacio de la capa ✓).
void PreviewWorker::editMaskPoint(quint32 clipId, int maskIndex, int point, double x, double y) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || maskIndex < 0 || size_t(maskIndex) >= c->masks.size()) return false;
        Mask& m = c->masks[size_t(maskIndex)];
        if (point < 0 || size_t(point) >= m.path.vertices.size()) return false;
        m.path.vertices[size_t(point)].x = float(x);
        m.path.vertices[size_t(point)].y = float(y);
        ok = true;
        return true;
    });
    if (ok) publish();
}

// Mueve una tangente de un punto del camino (la de entrada o la de salida ✓).
void PreviewWorker::editMaskTangent(quint32 clipId, int maskIndex, int point, bool inTangent, double x, double y, bool symmetric) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || maskIndex < 0 || size_t(maskIndex) >= c->masks.size()) return false;
        Mask& m = c->masks[size_t(maskIndex)];
        if (point < 0 || size_t(point) >= m.path.vertices.size()) return false;
        PathVertex& v = m.path.vertices[size_t(point)];
        // Las tangentes son RELATIVAS al punto ✓ (como en el modelo ✓).
        if (inTangent) { v.inX = float(x - v.x); v.inY = float(y - v.y); }
        else { v.outX = float(x - v.x); v.outY = float(y - v.y); }
        // El nodo de curva: al mover una tangente, la otra se mueve en el
        // sentido contrario ✓ (simétricas, como en After Effects ✓).
        if (symmetric) {
            if (inTangent) { v.outX = -v.inX; v.outY = -v.inY; }
            else { v.inX = -v.outX; v.inY = -v.outY; }
        }
        ok = true;
        return true;
    });
    if (ok) {
        logEdit(QStringLiteral("Tangente de la máscara %1 (punto %2)").arg(maskIndex).arg(point));
        publish();
    }
}

// Añade un punto al camino de una máscara (al final ✓).
void PreviewWorker::addMaskPoint(quint32 clipId, int maskIndex, double x, double y) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || maskIndex < 0 || size_t(maskIndex) >= c->masks.size()) return false;
        PathVertex v;
        v.x = float(x);
        v.y = float(y);
        c->masks[size_t(maskIndex)].path.vertices.push_back(v);
        ok = true;
        return true;
    });
    if (ok) publish();
}

// Quita un punto del camino de una máscara (si quedan menos de tres, no:
// un camino necesita tres para tener área ✓).
void PreviewWorker::removeMaskPoint(quint32 clipId, int maskIndex, int point) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || maskIndex < 0 || size_t(maskIndex) >= c->masks.size()) return false;
        Mask& m = c->masks[size_t(maskIndex)];
        if (point < 0 || size_t(point) >= m.path.vertices.size() || m.path.vertices.size() <= 3) return false;
        m.path.vertices.erase(m.path.vertices.begin() + point);
        ok = true;
        return true;
    });
    if (ok) publish();
}

// Añade una máscara a la capa (la de por defecto: la mitad del lienzo ✓).
void PreviewWorker::addMask(quint32 clipId) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        Mask m;
        m.path = defaultMaskPath(compW_, compH_);
        c->masks.push_back(std::move(m));
        ok = true;
        return true;
    });
    if (ok) {
        logEdit(QStringLiteral("Máscara añadida a %1").arg(clipLabel(clipId)));
        publish();
    }
}

void PreviewWorker::addMaskPath(quint32 clipId, const QVariantList& path) {
    if (!session_ || path.size() < 2) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c) return false;
        Mask m;
        m.path = pathFromVariant(path);
        c->masks.push_back(std::move(m));
        ok = true;
        return true;
    });
    if (ok) {
        logEdit(QStringLiteral("Máscara Bézier dibujada con Pluma en %1").arg(clipLabel(clipId)));
        publish();
    }
}

// Cambia una máscara (por su índice ✓).
void PreviewWorker::setMask(quint32 clipId, int index, const QVariantMap& changes) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || index < 0 || size_t(index) >= c->masks.size()) return false;
        Mask& m = c->masks[size_t(index)];
        if (changes.contains("feather")) m.feather = float(changes.value("feather").toDouble());
        if (changes.contains("expansion")) m.expansion = float(changes.value("expansion").toDouble());
        if (changes.contains("opacity")) m.opacity = float(std::clamp(changes.value("opacity").toDouble(), 0.0, 1.0));
        if (changes.contains("inverted")) m.inverted = changes.value("inverted").toBool();
        // El PLANO PROPIO de la máscara (3D ✓): su profundidad y sus giros,
        // relativos a la capa ✓ (con claves, para que se puedan animar ✓).
        if (changes.contains("posZ"))
            m.posZ.setKey(c->start, float(changes.value("posZ").toDouble()));
        if (changes.contains("rotX"))
            m.rotX.setKey(c->start, float(changes.value("rotX").toDouble()));
        if (changes.contains("rotY"))
            m.rotY.setKey(c->start, float(changes.value("rotY").toDouble()));
        if (changes.contains("mode"))
            m.mode = (Mask::Mode)std::clamp(changes.value("mode").toInt(), 0, 3);
        // La ROTOSCOPIA ✓: la máscara pasa a perseguir al rasgo (o deja de
        // perseguirlo ✓). El ayudante del núcleo limpia las claves clavadas
        // del seguimiento anterior ✓ (si no, la máscara se quedaría
        // desplazada ✗ y el desplazamiento se sumaría dos veces ✗).
        if (changes.contains("followsTrack"))
            setMaskFollow(m, changes.value("followsTrack").toBool());
        ok = true;
        return true;
    });
    if (ok) {
        logEdit(QStringLiteral("Máscara %1 de %2: %3").arg(index).arg(clipLabel(clipId)).arg(changes.keys().join(QStringLiteral(", "))));
        publish();
    }
}

// Quita una máscara (por su índice ✓).
void PreviewWorker::removeMask(quint32 clipId, int index) {
    if (!session_) return;
    bool ok = false;
    session_->edit([&](Timeline& tl) {
        Clip* c = EditSession::findClipMut(tl, clipId);
        if (!c || index < 0 || size_t(index) >= c->masks.size()) return false;
        c->masks.erase(c->masks.begin() + index);
        ok = true;
        return true;
    });
    if (ok) {
        logEdit(QStringLiteral("Máscara quitada de %1").arg(clipLabel(clipId)));
        publish();
    }
}

void PreviewWorker::refreshMasks(const Timeline& tl, TimeUs head) {
    if (!renderer_) return;
    // Las capas con máscaras ahora mismo en el proyecto (TODAS sus máscaras,
    // en orden: cada una se combina con las anteriores según su modo).
    std::map<ClipId, const Clip*> wanted;
    for (const auto& track : tl.videoTracks())
        for (const auto& clip : track->clips_)
            if (!clip->masks.empty()) wanted[clip->id] = clip.get();

    // Las que ya estaban: si su firma no ha cambiado, no se rehacen ✓.
    for (auto it = maskSigs_.begin(); it != maskSigs_.end();) {
        if (!wanted.count(it->first)) {
            renderer_->removeClipMask(it->first);
            it = maskSigs_.erase(it);
        } else {
            ++it;
        }
    }

    auto maskFloat = [head](const Clip& c, size_t idx, const char* suffix, float fallback) -> float {
        const std::string key = "mask_" + std::to_string(idx) + "_" + suffix;
        auto it = c.customProps.find(key);
        return it != c.customProps.end() ? it->second.evaluate(head) : fallback;
    };

    for (const auto& [clipId, clipPtr] : wanted) {
        const std::vector<Mask>* masks = &clipPtr->masks;
        // La firma incluye el DESPLAZAMIENTO y las propiedades animables
        // evaluadas en el cabezal ✓.
        uint64_t sig = 1469598103934665603ull;
        for (size_t mi = 0; mi < masks->size(); ++mi) {
            const Mask& m = (*masks)[mi];
            sig = (sig ^ maskSignature(m)) * 1099511628211ull;
            sig = (sig ^ uint64_t(std::bit_cast<uint32_t>(m.px.evaluate(head)))) * 1099511628211ull;
            sig = (sig ^ uint64_t(std::bit_cast<uint32_t>(m.py.evaluate(head)))) * 1099511628211ull;
            const float mf = maskFloat(*clipPtr, mi, "feather", m.feather);
            const float me = maskFloat(*clipPtr, mi, "expansion", m.expansion);
            const float mo = maskFloat(*clipPtr, mi, "opacity", m.opacity);
            sig = (sig ^ uint64_t(std::bit_cast<uint32_t>(mf))) * 1099511628211ull;
            sig = (sig ^ uint64_t(std::bit_cast<uint32_t>(me))) * 1099511628211ull;
            sig = (sig ^ uint64_t(std::bit_cast<uint32_t>(mo))) * 1099511628211ull;
        }
        sig ^= uint64_t(compW_) << 32 | uint64_t(compH_);
        auto it = maskSigs_.find(clipId);
        if (it != maskSigs_.end() && it->second == sig) continue;   // no ha cambiado ✓
        maskSigs_[clipId] = sig;

        // ── Las máscaras en la GPU ───────────────────────────────────────
        if (renderer_->hasPathRenderer()) {
            std::vector<GpuMask> gpu;
            gpu.reserve(masks->size());
            for (size_t mi = 0; mi < masks->size(); ++mi) {
                const Mask& m = (*masks)[mi];
                const float posZ = m.posZ.evaluate(head);
                const float rotX = m.rotX.evaluate(head);
                const float rotY = m.rotY.evaluate(head);
                const bool ownPlane = posZ != 0.f || rotX != 0.f || rotY != 0.f;
                const float mf = std::clamp(maskFloat(*clipPtr, mi, "feather", m.feather), 0.f, 200.f);
                const float me = std::clamp(maskFloat(*clipPtr, mi, "expansion", m.expansion), -200.f, 200.f);
                const float mo = std::clamp(maskFloat(*clipPtr, mi, "opacity", m.opacity), 0.f, 1.f);
                gpu.push_back({m.path, compW_, compH_, mf, me, mo, m.inverted,
                               int(m.mode), m.px.evaluate(head), m.py.evaluate(head),
                               posZ, rotX, rotY, ownPlane});
            }
            renderer_->setClipMaskPaths(clipId, std::move(gpu));
            renderer_->setClipMask(clipId, 0);   // sin la imagen de la máscara
            continue;
        }
        // Plan B (sin rasterizador de caminos en esta GPU): la máscara se
        // rasteriza en CPU a la resolución de la vista.
        renderer_->setClipMaskPaths(clipId, {});
        if (masks->size() > 1)
            AppLog::post(AppLog::Warning, QStringLiteral("Máscaras"),
                         tr("Esta GPU no tiene rasterizador de caminos: de las %1 máscaras de la capa solo se aplica la primera.").arg(masks->size()));
        const Mask* mask = &masks->front();
        const double sx = double(w_) / double(std::max(1, compW_));
        const double sy = double(h_) / double(std::max(1, compH_));
        Path scaled = mask->path;
        float fx = 0.f, fy = 0.f;
        maskOffsetAt(*mask, head, fx, fy);
        const double ox = fx, oy = fy;
        for (PathVertex& v : scaled.vertices) {
            v.x = float(v.x * sx + ox);
            v.y = float(v.y * sy + oy);
            v.inX = float(v.inX * sx); v.inY = float(v.inY * sy);
            v.outX = float(v.outX * sx); v.outY = float(v.outY * sy);
        }
        std::vector<uint8_t> px(size_t(w_) * size_t(h_) * 4, 0);
        const float feather = float(std::clamp(maskFloat(*clipPtr, 0, "feather", mask->feather), 0.f, 200.f) * std::min(sx, sy));
        const float expansion = float(std::clamp(maskFloat(*clipPtr, 0, "expansion", mask->expansion), -200.f, 200.f) * std::min(sx, sy));
        const float opacity = std::clamp(maskFloat(*clipPtr, 0, "opacity", mask->opacity), 0.f, 1.f);
        if (!renderMask(scaled, w_, h_, feather, expansion, opacity, mask->inverted, px.data()))
            continue;
        const SourceId src = renderer_->addImage(px.data(), uint32_t(w_), uint32_t(h_));
        renderer_->setClipMask(clipId, src);
        if (src) {
            sources_[src] = {tr("Máscara"), "image", 0,
                             tr("%1×%2").arg(w_).arg(h_),
                             QStringLiteral("mask:%1").arg(clipId)};
        }
    }
}

} // namespace dcore::studio
