#include "behavior.h"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace dcore {
namespace {

constexpr double kPi = 3.14159265358979323846;

// Ruido de valor 1D con semilla: suave (interpolación coseno) y determinista.
double hash01(uint32_t seed, int64_t i) {
    uint64_t x = uint64_t(i) * 0x9E3779B97F4A7C15ull ^ (uint64_t(seed) * 0xBF58476D1CE4E5B9ull);
    x ^= x >> 31; x *= 0x94D049BB133111EBull; x ^= x >> 29;
    return double(x >> 11) / double(1ull << 53);
}
double smoothNoise(uint32_t seed, double x) {            // −1..1
    const double f = std::floor(x), u = x - f;
    const double w = (1 - std::cos(u * kPi)) * 0.5;
    const double a = hash01(seed, int64_t(f)) * 2 - 1, b = hash01(seed, int64_t(f) + 1) * 2 - 1;
    return a + (b - a) * w;
}

// ── tipos de fábrica ────────────────────────────────────────────────
float dOscillate(const Behavior& b, double tl, double, float u) {        // va y viene (seno)
    return float(b.amount * u * std::sin(2 * kPi * b.speed * tl));
}
float dWiggle(const Behavior& b, double tl, double, float u) {           // wiggle(freq, amp) de AE
    const double n = 0.65 * smoothNoise(b.seed, tl * b.speed) + 0.35 * smoothNoise(b.seed * 7919u + 13u, tl * b.speed * 2.3);
    return float(b.amount * u * n);
}
float dPulse(const Behavior& b, double tl, double, float u) {            // late: crece y vuelve
    const double s = std::sin(kPi * b.speed * tl);
    return float(b.amount * u * s * s);
}
float dRamp(const Behavior& b, double tl, double span, float u) {        // llega poco a poco (suave)
    const double f = span > 0 ? std::clamp(tl / span, 0.0, 1.0) : 1.0;
    return float(b.amount * u * f * f * (3 - 2 * f));
}
float dDrift(const Behavior& b, double tl, double, float u) {            // avanza sin parar (lanzar, girar)
    return float(b.amount * u * b.speed * tl);
}
float dSpring(const Behavior& b, double tl, double, float u) {           // muelle que se asienta al entrar
    return float(b.amount * u * std::exp(-3.5 * tl) * std::cos(2 * kPi * b.speed * tl));
}
float dFlicker(const Behavior& b, double tl, double, float u) {          // parpadeo a saltos
    const double v = hash01(b.seed, int64_t(std::floor(tl * b.speed * 12)));
    return float(-b.amount * u * (v > 0.55 ? v : 0.0));
}

struct Registry {
    std::mutex m;
    std::vector<BehaviorType> types{
        {"oscillate", "Oscilar", "Va y viene de forma regular (seno). Velocidad = ciclos por segundo.", "pos_x", 1.f, dOscillate},
        {"wiggle", "Temblor", "Movimiento orgánico aleatorio, como wiggle() de After Effects. Velocidad = cambios por segundo.", "pos_x", 3.f, dWiggle},
        {"pulse", "Latido", "Crece y vuelve, como un corazón. Ideal en escala para precios y llamadas a la acción.", "scale", 2.f, dPulse},
        {"ramp", "Rampa", "Cambia poco a poco durante todo el clip (Ken Burns si va en escala).", "scale", 1.f, dRamp},
        {"drift", "Deriva", "Avanza sin parar a velocidad constante (girar en rotación, deslizar en posición).", "rotation", 1.f, dDrift},
        {"spring", "Muelle", "Rebota al empezar y se asienta, como un resorte.", "scale", 2.5f, dSpring},
        {"flicker", "Parpadeo", "Bajones bruscos y aleatorios, como una luz que falla o un glitch.", "opacity", 1.f, dFlicker},
    };
} g;

// Cuánto vale "intensidad 1" en cada propiedad.
std::atomic<ExpressionHook> g_exprHook{nullptr};

float unitFor(std::string_view target) {
    if (target == "pos_x" || target == "pos_y") return 0.05f;    // 2,5 % del ancho/alto del lienzo (NDC va de −1 a 1)
    if (target == "scale") return 0.08f;                          // 8 %
    if (target == "rotation") return 0.17453293f;                 // 10 grados
    if (target == "opacity") return 0.5f;                         // media opacidad
    return 0.f;                                                   // desconocida: no mueve nada
}

} // namespace

const std::vector<BehaviorType>& behaviorTypes() { return g.types; }

const BehaviorType* findBehaviorType(std::string_view id) {
    for (const auto& t : g.types) if (id == t.id) return &t;
    return nullptr;
}

void registerBehaviorType(const BehaviorType& t) {
    std::lock_guard lk(g.m);
    for (auto& x : g.types) if (std::string_view(x.id) == t.id) { x = t; return; }
    g.types.push_back(t);
}

const std::vector<std::string_view>& behaviorTargets() {
    static const std::vector<std::string_view> t{"pos_x", "pos_y", "scale", "rotation", "opacity"};
    return t;
}

bool hasBehaviorOn(const std::vector<Behavior>& stack, std::string_view target) {
    for (const auto& b : stack) if (b.enabled && b.target == target) return true;
    return false;
}

float applyBehaviors(const std::vector<Behavior>& stack, std::string_view target,
                     float base, TimeUs tLocal, TimeUs clipDuration) {
    const float unit = unitFor(target);
    if (unit == 0.f) return base;
    double sum = 0;
    for (const auto& b : stack) {
        if (!b.enabled || b.target != target) continue;
        const BehaviorType* type = findBehaviorType(b.type);
        if (!type) continue;                                      // tipo de una versión más nueva: se conserva, no mueve
        const TimeUs to = b.to > b.from ? b.to : clipDuration;
        if (tLocal < b.from || tLocal > to) continue;
        const double tl = double(tLocal - b.from) / 1e6, span = double(to - b.from) / 1e6;
        const float d = type->delta(b, tl, span, unit);
        if (std::isfinite(d)) sum += d;
    }
    float v = target == "scale" ? float(std::max(0.0, 1.0 + sum))              // factor
            : target == "opacity" ? float(std::clamp(double(base) + sum, 0.0, 1.0))
            : float(double(base) + sum);
    // expresiones, en orden, sobre el valor ya calculado
    if (ExpressionHook h = g_exprHook.load())
        for (const auto& b : stack) {
            if (!b.enabled || b.type != "expression" || b.target != target || b.expr.empty()) continue;
            const TimeUs to = b.to > b.from ? b.to : clipDuration;
            if (tLocal < b.from || tLocal > to) continue;
            float out = v;
            if (h(b, target, double(tLocal - b.from) / 1e6, double(to - b.from) / 1e6, v, &out) && std::isfinite(out)) v = out;
        }
    if (target == "scale") return std::max(0.f, v);
    if (target == "opacity") return std::clamp(v, 0.f, 1.f);
    return v;
}

void setExpressionHook(ExpressionHook hook) { g_exprHook.store(hook); }

} // namespace dcore
