#include "preview_worker.h"
#include "mask_render.h"
#include "app_log.h"
#include <QImage>
#include "app_log.h"
#include <QImage>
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
        if (changes.contains("mode"))
            m.mode = (Mask::Mode)std::clamp(changes.value("mode").toInt(), 0, 3);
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

void PreviewWorker::refreshMasks(const Timeline& tl) {
    if (!renderer_) return;
    // Las máscaras que hay ahora mismo en el proyecto.
    std::map<ClipId, const Mask*> wanted;
    for (const auto& track : tl.videoTracks())
        for (const auto& clip : track->clips_)
            if (!clip->masks.empty()) wanted[clip->id] = &clip->masks.front();

    // Las que ya estaban: si su firma no ha cambiado, no se redibujan ✓.
    for (auto it = maskSigs_.begin(); it != maskSigs_.end();) {
        if (!wanted.count(it->first)) {
            renderer_->removeClipMask(it->first);
            it = maskSigs_.erase(it);
        } else {
            ++it;
        }
    }

    for (const auto& [clipId, mask] : wanted) {
        const uint64_t sig = maskSignature(*mask);
        auto it = maskSigs_.find(clipId);
        if (it != maskSigs_.end() && it->second == sig) continue;   // no ha cambiado ✓
        maskSigs_[clipId] = sig;

        // ── La máscara en la GPU ─────────────────────────────────────────
        // El CAMINO se lo pasa al dibujante y lo rasteriza él en la GPU (con
        // MSAA ✓ y con el stencil ✓), a la resolución de SU lienzo ✓. Al
        // exportar en alta resolución, la máscara sale nítida: antes se
        // rasterizaba en CPU a la resolución de la vista y salía borrosa ✗.
        //
        // El difuminado, el engorde, la inversión y la opacidad los hace
        // también el dibujante (el refinado de la máscara en la GPU ✓,
        // shaders/mask_refine.frag ✓), así que TODAS las máscaras van por
        // aquí ✓. El rasterizador de CPU queda solo de plan B (si el
        // dibujante no tiene el rasterizador de caminos ✓).
        if (renderer_->hasPathRenderer()) {
            renderer_->setClipMaskPath(clipId, mask->path, compW_, compH_);
            renderer_->setClipMaskStyle(clipId, mask->feather, mask->expansion,
                                        mask->opacity, mask->inverted, int(mask->mode));
            renderer_->setClipMask(clipId, 0);   // sin la imagen de la máscara
            continue;
        }
        renderer_->setClipMaskPath(clipId, dcore::Path(), 0, 0);   // sin la de camino

        // El camino está en el espacio del lienzo; el dibujo es a la
        // resolución de la vista ✓ (misma proporción ✓).
        const double sx = double(w_) / double(std::max(1, compW_));
        const double sy = double(h_) / double(std::max(1, compH_));
        Path scaled = mask->path;
        for (PathVertex& v : scaled.vertices) {
            v.x = float(v.x * sx);
            v.y = float(v.y * sy);
            v.inX = float(v.inX * sx); v.inY = float(v.inY * sy);
            v.outX = float(v.outX * sx); v.outY = float(v.outY * sy);
        }
        std::vector<uint8_t> px(size_t(w_) * size_t(h_) * 4, 0);
        const float feather = float(mask->feather * std::min(sx, sy));
        const float expansion = float(mask->expansion * std::min(sx, sy));
        if (!renderMask(scaled, w_, h_, feather, expansion, mask->opacity, mask->inverted, px.data()))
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
