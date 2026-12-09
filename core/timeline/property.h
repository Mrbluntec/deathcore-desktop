#pragma once
#include "../time/time.h"
#include <vector>
#include <algorithm>
#include <cmath>

namespace dcore {

// ESCRITORIO: además de las tres de Android, las curvas de After Effects y de
// los "presets" de movimiento: entrar frenando (EaseOut), salir acelerando
// (EaseIn), pasarse y volver (Back), muelle (Elastic) y rebote (Bounce).
// Los valores 0-2 no cambian: los proyectos de Android se leen igual.
enum class Interp : uint8_t { Linear, Hold, EaseInOut, EaseIn, EaseOut, Back, Elastic, Bounce, Bezier };

// El ease de After Effects: velocidad cero en las dos claves y una INFLUENCIA
// (0..1) a la salida de la primera y a la entrada de la segunda.
inline constexpr float kDefaultInfluence = 1.f / 3.f;

inline float bezierEase(float f, float outInf, float inInf) {
    if (f <= 0.f) return 0.f;
    if (f >= 1.f) return 1.f;
    const float x1 = std::clamp(outInf, 0.f, 1.f), x2 = 1.f - std::clamp(inInf, 0.f, 1.f);
    float lo = 0.f, hi = 1.f;
    for (int i = 0; i < 24; ++i) {   // x(s) es monótona: bisección
        const float s = 0.5f * (lo + hi), u = 1.f - s;
        const float x = 3.f * u * u * s * x1 + 3.f * u * s * s * x2 + s * s * s;
        if (x < f) lo = s; else hi = s;
    }
    const float s = 0.5f * (lo + hi);
    return s * s * (3.f - 2.f * s);
}

// Curva de facilidad 0..1 → 0..1 (puede salirse un poco del rango: Back, Elastic).
inline float easeCurve(Interp m, float f) {
    switch (m) {
    case Interp::Bezier:    return bezierEase(f, kDefaultInfluence, kDefaultInfluence);
    case Interp::EaseInOut: return f * f * (3.f - 2.f * f);   // smoothstep (Android)
    case Interp::EaseIn:    return f * f * f;
    case Interp::EaseOut:   { const float g = 1.f - f; return 1.f - g * g * g; }
    case Interp::Back:      { const float c1 = 1.70158f, c3 = c1 + 1.f, g = f - 1.f; return 1.f + c3 * g * g * g + c1 * g * g; }
    case Interp::Elastic: {
        if (f <= 0.f) return 0.f;
        if (f >= 1.f) return 1.f;
        const float c4 = 2.0943951f;   // 2π/3
        return std::pow(2.f, -10.f * f) * std::sin((f * 10.f - 0.75f) * c4) + 1.f;
    }
    case Interp::Bounce: {
        const float n1 = 7.5625f, d1 = 2.75f;
        if (f < 1.f / d1) return n1 * f * f;
        if (f < 2.f / d1) { f -= 1.5f / d1; return n1 * f * f + 0.75f; }
        if (f < 2.5f / d1) { f -= 2.25f / d1; return n1 * f * f + 0.9375f; }
        f -= 2.625f / d1; return n1 * f * f + 0.984375f;
    }
    default: return f;
    }
}

// Cualquier parámetro animable. Invariante: keys_ ordenado por t.
template<typename T>
class Property {
public:
    // outInf/inInf solo cuentan con mode == Bezier y describen el tramo que
    // EMPIEZA en esta clave (salida de esta, entrada en la siguiente).
    struct Key {
        TimeUs t; T value; Interp mode = Interp::Linear;
        float outInf = kDefaultInfluence, inInf = kDefaultInfluence;
    };

    explicit Property(T def = T{}) : def_(def) {}

    T evaluate(TimeUs t) const {
        if (keys_.empty()) return def_;
        if (t <= keys_.front().t) return keys_.front().value;
        if (t >= keys_.back().t)  return keys_.back().value;

        // búsqueda binaria: primer key con t mayor
        auto it = std::upper_bound(keys_.begin(), keys_.end(), t,
            [](TimeUs v, const Key& k){ return v < k.t; });
        const Key& b = *it;
        const Key& a = *(--it);

        if (a.mode == Interp::Hold) return a.value;
        // Guard contra keys duplicadas en el mismo t (dato corrupto/hand-
        // edited: setKeys() ordena por t pero nunca deduplica -- ver
        // setKeys() mas abajo). Sin este guard, b.t == a.t produce division
        // por cero -> NaN, que se propaga silenciosamente a opacidad/
        // transform/EQ y dana el clip por el resto de la sesion sin ningun
        // error visible.
        if (b.t == a.t) return a.value;
        float f = float(t - a.t) / float(b.t - a.t);
        f = a.mode == Interp::Bezier ? bezierEase(f, a.outInf, a.inInf) : easeCurve(a.mode, f);
        return lerp(a.value, b.value, f);
    }

    void setKey(TimeUs t, T value, Interp mode = Interp::Linear) {
        Key k{t, value, mode};
        auto it = std::lower_bound(keys_.begin(), keys_.end(), k,
            [](const Key& a, const Key& b){ return a.t < b.t; });
        if (it != keys_.end() && it->t == t) {   // reemplazo por mismo t
            k.outInf = it->outInf;                // la influencia sobrevive
            k.inInf = it->inInf;
            *it = k;
        }
        else keys_.insert(it, k);
    }

    void removeKey(TimeUs t) {
        keys_.erase(std::remove_if(keys_.begin(), keys_.end(),
            [t](const Key& k){ return k.t == t; }), keys_.end());
    }

    // Quita todas las claves dentro de [a, b) ✓. Lo usa «Quitar seguimiento»
    // (After Effects): borra las claves de la posición que escribió
    // «Aplicar» en el rango del clip ✓. Devuelve cuántas quitó ✓.
    size_t removeKeysBetween(TimeUs a, TimeUs b) {
        const size_t before = keys_.size();
        keys_.erase(std::remove_if(keys_.begin(), keys_.end(),
            [a, b](const Key& k){ return k.t >= a && k.t < b; }), keys_.end());
        return before - keys_.size();
    }

    const std::vector<Key>& keys() const { return keys_; }
    // Memoria aproximada que ocupa esta propiedad (claves + el vector).
    // Se usa para acotar el historial de deshacer por bytes y no por pasos.
    size_t footprintBytes() const {
        return keys_.capacity() * sizeof(Key) + sizeof(*this);
    }
    // ESCRITORIO: valor de fábrica (sin claves). El inspector lo usa para
    // "restablecer" y para deducir el rango de un parámetro de efecto.
    T defaultValue() const { return def_; }
    void shiftTime(TimeUs delta) { for (auto& key : keys_) key.t += delta; }
    // FIX (auditoría 2026-09-06): el invariante "ordenado por t" era
    // documentado pero no impuesto. jsonToProp/preset_loader llegaban con
    // el orden del archivo y upper_bound en evaluate() devolvía
    // interpolaciones incorrectas (saltos/orden invertido en la animación).
    // setClipKeyframesBatch ya ordenaba a mano; ahora el invariante se
    // garantiza aquí. Idempotente para los callers que ya ordenan.
    void setKeys(std::vector<Key> k) {
        // std::stable_sort (no std::sort): con timestamps duplicados en el
        // archivo de origen, preserva cual "gana" de forma determinista para
        // el std::unique de abajo, en vez de un orden no especificado.
        std::stable_sort(k.begin(), k.end(), [](const Key& a, const Key& b){ return a.t < b.t; });
        // Deduplicar por t (dato corrupto/hand-edited de jsonToProp o
        // preset_loader -- ver evaluate(), que ya tiene un guard de
        // seguridad para esto, pero es mejor no dejar la key fantasma
        // viva en absoluto): conserva la PRIMERA con cada t.
        k.erase(std::unique(k.begin(), k.end(),
            [](const Key& a, const Key& b){ return a.t == b.t; }), k.end());
        keys_ = std::move(k);
    }

private:
    static T lerp(const T& a, const T& b, float f) {
        return static_cast<T>(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * f);
    }
    T def_;
    std::vector<Key> keys_;
};

} // namespace dcore
