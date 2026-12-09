#pragma once
// Herramientas de movimiento (los paneles Motion Tools de After Effects):
// secuenciar capas, operar sobre las claves, punto de anclaje y profundidad.
// Núcleo puro: sin GPU ni plataforma.
#include "../time/frame_rate.h"
#include "anim_props.h"
#include "effect_node.h"
#include "timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace dcore::motion {

struct Placement { ClipId id; TimeUs start; };

enum class Order { Down, Up, Random };

namespace detail {

struct Item { Clip* clip; int track; };

// De arriba abajo: la pista de delante primero; en la misma pista, por inicio.
// El audio va al final.
inline std::vector<Item> ordered(const Timeline& tl, const std::vector<ClipId>& ids, Order order, uint32_t seed) {
    std::vector<Item> out;
    for (ClipId id : ids) {
        Item it{nullptr, -1};
        const auto& video = tl.videoTracks();
        for (size_t i = 0; i < video.size() && !it.clip; ++i)
            if (Clip* c = video[i]->find(id)) it = {c, int(i)};
        for (const auto& t : tl.audioTracks()) {
            if (it.clip) break;
            it.clip = t->find(id);
        }
        if (it.clip) out.push_back(it);
    }
    std::stable_sort(out.begin(), out.end(), [](const Item& a, const Item& b) {
        return a.track != b.track ? a.track > b.track : a.clip->start < b.clip->start;
    });
    if (order == Order::Up) std::reverse(out.begin(), out.end());
    if (order == Order::Random) {
        std::mt19937 rng(seed);
        std::shuffle(out.begin(), out.end(), rng);
    }
    return out;
}

} // namespace detail

// Cada grupo de `step` capas empieza `offset` después del anterior, contando
// desde el inicio más temprano de la selección.
inline std::vector<Placement> sequencePlan(const Timeline& tl, const std::vector<ClipId>& ids, Order order,
                                           TimeUs offset, int step, uint32_t seed = 1) {
    const auto items = detail::ordered(tl, ids, order, seed);
    std::vector<Placement> plan;
    if (items.empty()) return plan;
    TimeUs base = items.front().clip->start;
    for (const auto& it : items) base = std::min(base, it.clip->start);
    const size_t group = size_t(std::max(1, step));
    for (size_t i = 0; i < items.size(); ++i)
        plan.push_back({items[i].clip->id, std::max<TimeUs>(0, base + TimeUs(i / group) * offset)});
    return plan;
}

// Encadenar: cada capa empieza donde acaba la anterior.
inline std::vector<Placement> chainPlan(const Timeline& tl, const std::vector<ClipId>& ids) {
    const auto items = detail::ordered(tl, ids, Order::Down, 0);
    std::vector<Placement> plan;
    if (items.empty()) return plan;
    TimeUs at = items.front().clip->start;
    for (const auto& it : items) {
        plan.push_back({it.clip->id, at});
        at += it.clip->duration;
    }
    return plan;
}

// ── claves ──────────────────────────────────────────────────────────

// Las propiedades del clip y las de sus efectos.
inline std::vector<Property<float>*> animatedProps(Clip& c) {
    std::vector<Property<float>*> out;
    for (const auto& spec : kAnimProps) {
        if (spec.isAlias()) continue;
        Property<float>* p = spec.first(c);
        if (!p->keys().empty()) out.push_back(p);
    }
    for (auto& fx : c.fxChain)
        for (auto& [name, p] : fx->params())
            if (!p->keys().empty()) out.push_back(p);
    return out;
}

inline bool setInterp(Clip& c, Interp mode) {
    bool changed = false;
    for (Property<float>* p : animatedProps(c)) {
        auto keys = p->keys();
        for (auto& k : keys) {
            changed |= k.mode != mode;
            k.mode = mode;
        }
        p->setKeys(std::move(keys));
    }
    return changed;
}

// La curva de un tramo recorrido al revés.
template <typename Key>
inline Key reversedSegment(const Key& from) {
    Key k = from;
    if (k.mode == Interp::EaseIn) k.mode = Interp::EaseOut;
    else if (k.mode == Interp::EaseOut) k.mode = Interp::EaseIn;
    std::swap(k.outInf, k.inInf);
    return k;
}

// Ease con influencia (0..1) de salida y de entrada en todos los tramos.
inline bool setBezier(Clip& c, float outInf, float inInf) {
    outInf = std::clamp(outInf, 0.001f, 1.f);
    inInf = std::clamp(inInf, 0.001f, 1.f);
    bool changed = false;
    for (Property<float>* p : animatedProps(c)) {
        auto keys = p->keys();
        for (auto& k : keys) {
            changed |= k.mode != Interp::Bezier || k.outInf != outInf || k.inInf != inInf;
            k.mode = Interp::Bezier;
            k.outInf = outInf;
            k.inInf = inInf;
        }
        p->setKeys(std::move(keys));
    }
    return changed;
}

enum class Loop { Cycle, PingPong, Offset, Continue };

// Repite la animación de cada propiedad hasta el final del clip. Escribe
// claves reales (no es una expresión viva): se pueden editar y exportan igual.
inline bool loopKeys(Clip& c, Loop mode) {
    constexpr int kMaxRepeats = 1000;
    bool changed = false;
    for (Property<float>* p : animatedProps(c)) {
        const auto source = p->keys();
        if (source.size() < 2 || source.back().t >= c.end()) continue;
        const TimeUs span = source.back().t - source.front().t;
        auto keys = source;
        if (mode == Loop::Continue) {
            const auto& a = source[source.size() - 2];
            const auto& b = source.back();
            const float slope = (b.value - a.value) / float(b.t - a.t);
            keys.back().mode = Interp::Linear;
            keys.push_back({c.end(), b.value + slope * float(c.end() - b.t)});
        }
        for (int n = 1; mode != Loop::Continue && n <= kMaxRepeats && keys.back().t < c.end(); ++n) {
            const TimeUs base = source.front().t + TimeUs(n) * span;
            const bool backwards = mode == Loop::PingPong && n % 2 == 1;
            // La unión: la clave que ya está lleva la curva del tramo nuevo.
            if (mode != Loop::Cycle) {
                auto join = backwards ? reversedSegment(source[source.size() - 2]) : source.front();
                join.t = keys.back().t;
                join.value = keys.back().value;
                keys.back() = join;
            }
            for (size_t i = mode == Loop::Cycle ? 0 : 1; i < source.size(); ++i) {
                auto k = source[i];
                if (backwards) {
                    const size_t j = source.size() - 1 - i;
                    k = reversedSegment(source[j > 0 ? j - 1 : 0]);
                    k.value = source[j].value;
                    k.t = base + (source.back().t - source[j].t);
                } else {
                    k.t = base + (source[i].t - source.front().t);
                    if (mode == Loop::Offset) k.value += float(n) * (source.back().value - source.front().value);
                    // Ciclo: el salto al primer valor dura un microsegundo.
                    if (mode == Loop::Cycle && i == 0) k.t += 1;
                }
                keys.push_back(k);
            }
        }
        p->setKeys(std::move(keys));
        changed = true;
    }
    return changed;
}

// Lleva cada clave al fotograma más cercano.
inline bool snapKeys(Clip& c, FrameRate rate) {
    if (!rate.valid()) return false;
    bool changed = false;
    for (Property<float>* p : animatedProps(c)) {
        auto keys = p->keys();
        for (auto& k : keys) {
            const auto frame = std::llround(double(k.t) * rate.num / (double(rate.den) * double(kSecondUs)));
            const TimeUs t = frameTimeUs(frame, rate);
            changed |= t != k.t;
            k.t = t;
        }
        p->setKeys(std::move(keys));
    }
    return changed;
}

// Copia la animación entera del clip para que empiece en `at`. Invertida:
// recorre los mismos valores del último al primero.
inline bool cloneKeys(Clip& c, TimeUs at, bool reverse) {
    const auto props = animatedProps(c);
    if (props.empty()) return false;
    TimeUs first = props.front()->keys().front().t, last = first;
    for (const Property<float>* p : props) {
        first = std::min(first, p->keys().front().t);
        last = std::max(last, p->keys().back().t);
    }
    for (Property<float>* p : props) {
        const auto source = p->keys();   // copia: setKey modifica la original
        for (size_t i = 0; i < source.size(); ++i) {
            // Invertida: el tramo (i-1 → i) pasa a salir de la clave i.
            auto k = reverse ? reversedSegment(source[i > 0 ? i - 1 : 0]) : source[i];
            k.value = source[i].value;
            k.t = at + (reverse ? last - source[i].t : source[i].t - first);
            auto keys = p->keys();
            std::erase_if(keys, [&](const auto& old) { return old.t == k.t; });
            keys.push_back(k);
            p->setKeys(std::move(keys));
        }
    }
    return true;
}

// ── anclaje y profundidad ───────────────────────────────────────────

// Mueve el pivote SIN mover la capa: la posición compensa la diferencia.
// (x, y) en unidades del lienzo, -1..1. aspect = alto/ancho.
// Un anclaje animado no se toca.
inline bool setAnchorKeepingPlace(Clip& c, float x, float y, TimeUs at, float aspect) {
    if (!c.ax.keys().empty() || !c.ay.keys().empty()) return false;
    if (c.ax.defaultValue() == x && c.ay.defaultValue() == y) return false;
    const Mat3 before = c.buildTransform(at, aspect);
    c.ax = Property<float>{x};
    c.ay = Property<float>{y};
    const Mat3 after = c.buildTransform(at, aspect);
    auto shift = [](Property<float>& p, float delta) {
        if (delta == 0.f) return;
        auto keys = p.keys();
        Property<float> moved{p.defaultValue() + delta};
        for (auto& k : keys) k.value += delta;
        moved.setKeys(std::move(keys));
        p = std::move(moved);
    };
    shift(c.px, before.m[6] - after.m[6]);
    shift(c.py, before.m[7] - after.m[7]);
    return true;
}

// Reparte la selección en profundidad según el orden de capas: la de delante
// se queda y cada una por debajo se aleja `step`.
inline bool distributeZ(Timeline& tl, const std::vector<ClipId>& ids, float step) {
    const auto items = detail::ordered(tl, ids, Order::Down, 0);
    float z = 0.f;
    bool changed = false;
    for (const auto& it : items) {
        if (it.track < 0) continue;
        it.clip->layer3d.is3D = true;
        it.clip->layer3d.posZ = Property<float>{z};
        z += step;
        changed = true;
    }
    return changed;
}

inline void resetRotation(Clip& c) {
    c.rot = Property<float>{0.f};
    c.layer3d.rotX = Property<float>{0.f};
    c.layer3d.rotY = Property<float>{0.f};
    c.layer3d.rotZ = Property<float>{0.f};
}

} // namespace dcore::motion
