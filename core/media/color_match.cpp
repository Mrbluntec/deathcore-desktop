#include "color_match.h"

#include <algorithm>
#include <cmath>

namespace dcore::media {

namespace {

constexpr double kMinRange = 0.04;     // un canal más plano que esto no se corrige
constexpr double kGammaMin = 0.5;      // rango de exponente que cubren las ruedas (±2 en su rueda+anillo)
constexpr double kGammaMax = 2.0;
constexpr double kMinGain = 0.1;       // ganancia mínima: por debajo el plano se hunde en negro

double clampd(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }

// Los coeficientes de UN canal tal como los usa el shader.
struct ChannelCoeffs {
    double lift = 0.0;   // ya multiplicado (rueda·0.25)
    double gain = 1.0;
    double gamma = 1.0;  // el exponente del pow
};

// Resuelve (lift, gain, gamma) de un canal para que f(t.low)=r.low,
// f(t.mid)=r.mid y f(t.high)=r.high, con f(c) = (gain·(c + lift·(1−c)))^gamma.
// false si el canal no tiene recorrido suficiente.
bool solveChannel(const ChannelLevels& t, const ChannelLevels& r, ChannelCoeffs& out) {
    const double range = t.high - t.low;
    if (range < kMinRange || r.high - r.low < kMinRange) return false;
    const double tm = clampd(t.mid, t.low, t.high);
    const double rb = clampd(r.low, 0.0, 1.0), rm = clampd(r.mid, 0.0, 1.0), rw = clampd(r.high, 0.0, 1.0);

    // Para un gamma dado, los extremos fijan una recta (pendiente y ordenada)
    // y el medio dice cuánto falla: el gamma correcto es el que lo anula.
    auto line = [&](double gam, double& slope, double& icpt) {
        const double xb = std::pow(rb, 1.0 / gam), xw = std::pow(rw, 1.0 / gam);
        slope = (xw - xb) / range;
        icpt = xb - slope * t.low;
    };
    auto err = [&](double gam) {
        double s, i;
        line(gam, s, i);
        return std::pow(std::max(s * tm + i, 0.0), gam) - rm;
    };
    double lo = kGammaMin, hi = kGammaMax;
    double elo = err(lo), ehi = err(hi);
    double gam;
    if (elo * ehi > 0.0) {
        gam = std::fabs(elo) < std::fabs(ehi) ? lo : hi;   // sin cruce: el extremo que más se acerca
    } else {
        for (int k = 0; k < 40; ++k) {                      // bisección: el error es monótono en gamma
            const double mid = 0.5 * (lo + hi), em = err(mid);
            if (em * elo <= 0.0) { hi = mid; ehi = em; } else { lo = mid; elo = em; }
        }
        gam = 0.5 * (lo + hi);
    }
    double slope, icpt;
    line(gam, slope, icpt);
    double gain = slope + icpt;                            // slope = G(1−L), icpt = G·L
    gain = std::max(gain, kMinGain);
    out.gain = gain;
    out.lift = icpt / gain;
    out.gamma = gam;
    return true;
}

// Reparte tres valores por canal en (r, g, b) + anillo y: el anillo lleva la
// media (el brillo) y los canales lo que queda (la dominante).
// Si con la media algún canal se sale de ±1 (el tope de los controles), el
// anillo se centra entre el canal más alto y el más bajo: es el reparto que
// deja más holgura a los tres.
WheelValues toWheel(const double v[3]) {
    const double mean = (v[0] + v[1] + v[2]) / 3.0;
    const double vmax = std::max({v[0], v[1], v[2]}), vmin = std::min({v[0], v[1], v[2]});
    const bool fits = std::max(vmax - mean, mean - vmin) <= 1.0;
    const double y = clampd(fits ? mean : 0.5 * (vmax + vmin), -1.0, 1.0);
    return {clampd(v[0] - y, -1.0, 1.0), clampd(v[1] - y, -1.0, 1.0), clampd(v[2] - y, -1.0, 1.0), y};
}

double wheelChannel(const WheelValues& w, int ch) {
    return (ch == 0 ? w.r : ch == 1 ? w.g : w.b) + w.y;
}

} // namespace

ColorMatch matchColor(const ColorStats& target, const ColorStats& reference, double strength) {
    ColorMatch m;
    if (!target.valid || !reference.valid) return m;
    m.valid = true;
    const double k = clampd(strength, 0.0, 1.0);
    if (k <= 0.0) return m;

    double lift[3] = {0, 0, 0}, gain[3] = {0, 0, 0}, gam[3] = {0, 0, 0};
    for (int c = 0; c < 3; ++c) {
        // la meta es un punto del camino entre el plano y la referencia
        ChannelLevels goal;
        goal.low = target.ch[c].low + k * (reference.ch[c].low - target.ch[c].low);
        goal.mid = target.ch[c].mid + k * (reference.ch[c].mid - target.ch[c].mid);
        goal.high = target.ch[c].high + k * (reference.ch[c].high - target.ch[c].high);
        ChannelCoeffs cf;
        if (!solveChannel(target.ch[c], goal, cf)) { m.flatChannel = true; continue; }
        lift[c] = clampd(cf.lift * 4.0, -2.0, 2.0);                  // lift = v·0.25
        gain[c] = clampd((cf.gain - 1.0) * 2.0, -2.0, 2.0);          // gain = 1 + v·0.5
        gam[c] = clampd(-std::log2(cf.gamma) / 0.8, -2.0, 2.0);      // gam = 2^(−v·0.8)
    }
    m.lift = toWheel(lift);
    m.gain = toWheel(gain);
    m.gamma = toWheel(gam);
    return m;
}

double wheelsTransfer(const ColorMatch& m, int channel, double c) {
    const double lift = wheelChannel(m.lift, channel) * 0.25;
    const double gain = 1.0 + wheelChannel(m.gain, channel) * 0.5;
    const double gam = std::exp2(-wheelChannel(m.gamma, channel) * 0.8);
    const double x = gain * (c + lift * (1.0 - c));
    return std::pow(std::max(x, 0.0), gam);
}

double saturationAfterWheels(double original, double afterWheels, double reference, double strength) {
    if (afterWheels < 1e-4 || original < 1e-4) return 1.0;      // plano sin color: no hay qué escalar
    const double goal = original + clampd(strength, 0.0, 1.0) * (reference - original);
    return clampd(goal / afterWheels, 0.0, 2.0);
}

} // namespace dcore::media
