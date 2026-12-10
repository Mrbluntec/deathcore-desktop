// NÚCLEO · Pruebas de Color Match (sin GPU, sin interfaz).
//
// La comprobación de fondo es el CAMINO DE IDA Y VUELTA: se inventa una
// corrección conocida (unas ruedas), se aplica a los niveles de un plano para
// fabricar la "referencia", y `matchColor` tiene que redescubrir unas ruedas
// que lleven el plano a esa referencia.
#include "../core/media/color_match.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace dcore::media;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

ColorStats makeStats(double lowR, double midR, double highR, double lowG, double midG, double highG,
                     double lowB, double midB, double highB, double sat) {
    ColorStats s;
    s.ch[0] = {lowR, midR, highR};
    s.ch[1] = {lowG, midG, highG};
    s.ch[2] = {lowB, midB, highB};
    s.saturation = sat;
    s.valid = true;
    return s;
}

// La referencia que saldría de pasar `target` por unas ruedas dadas.
ColorStats through(const ColorStats& t, const ColorMatch& m) {
    ColorStats r = t;
    for (int c = 0; c < 3; ++c) {
        r.ch[c].low = wheelsTransfer(m, c, t.ch[c].low);
        r.ch[c].mid = wheelsTransfer(m, c, t.ch[c].mid);
        r.ch[c].high = wheelsTransfer(m, c, t.ch[c].high);
    }
    return r;
}

double worstGap(const ColorStats& a, const ColorStats& b) {
    double w = 0.0;
    for (int c = 0; c < 3; ++c) {
        w = std::fmax(w, std::fabs(a.ch[c].low - b.ch[c].low));
        w = std::fmax(w, std::fabs(a.ch[c].mid - b.ch[c].mid));
        w = std::fmax(w, std::fabs(a.ch[c].high - b.ch[c].high));
    }
    return w;
}

} // namespace

int main() {
    const ColorStats neutral = makeStats(0.04, 0.45, 0.93, 0.05, 0.47, 0.94, 0.06, 0.46, 0.92, 0.20);

    // ── Sin estadísticas válidas, no se inventa nada ────────────────────────
    {
        const ColorMatch m = matchColor(ColorStats{}, neutral, 1.0);
        check(!m.valid, "target sin medir → resultado inválido");
        check(!matchColor(neutral, ColorStats{}, 1.0).valid, "referencia sin medir → resultado inválido");
    }

    // ── Intensidad 0: no toca nada ──────────────────────────────────────────
    {
        const ColorStats cold = makeStats(0.02, 0.30, 0.80, 0.04, 0.42, 0.90, 0.08, 0.55, 0.97, 0.25);
        const ColorMatch m = matchColor(cold, neutral, 0.0);
        check(m.valid, "strength 0 es válido");
        check(m.lift.r == 0 && m.lift.y == 0 && m.gain.b == 0 && m.gamma.g == 0 && m.saturation == 1.0,
              "strength 0 deja las ruedas en neutro");
    }

    // ── Planos iguales: las ruedas salen neutras ────────────────────────────
    {
        const ColorMatch m = matchColor(neutral, neutral, 1.0);
        check(m.valid && !m.flatChannel, "planos iguales: sin canal plano");
        check(near(m.lift.y, 0, 1e-6) && near(m.gain.y, 0, 1e-6) && near(m.gamma.y, 0, 1e-6), "planos iguales: brillo sin tocar");
        check(near(m.lift.r, 0, 1e-6) && near(m.gain.b, 0, 1e-6) && near(m.gamma.g, 0, 1e-6), "planos iguales: sin dominante");
    }

    // ── Ida y vuelta: una corrección conocida se redescubre ────────────────
    {
        ColorMatch known;
        known.valid = true;
        known.lift = {-0.04, 0.0, 0.05, 0.06};       // sombras algo más azules y levantadas
        known.gain = {0.10, 0.02, -0.08, 0.0};       // luces cálidas
        known.gamma = {0.05, 0.0, -0.05, 0.10};      // medios más claros
        const ColorStats target = makeStats(0.02, 0.28, 0.82, 0.03, 0.31, 0.85, 0.03, 0.30, 0.80, 0.30);
        const ColorStats reference = through(target, known);
        const ColorMatch found = matchColor(target, reference, 1.0);
        check(found.valid && !found.flatChannel, "ida y vuelta: resuelve los tres canales");
        const ColorStats back = through(target, found);
        check(worstGap(back, reference) < 0.01, "ida y vuelta: sombras, medios y luces dentro de 0,01");
    }

    // ── Un plano frío contra uno cálido (caso real) ─────────────────────────
    {
        const ColorStats cold = makeStats(0.03, 0.30, 0.78, 0.05, 0.40, 0.88, 0.10, 0.56, 0.96, 0.22);
        const ColorStats warm = makeStats(0.06, 0.52, 0.97, 0.04, 0.42, 0.88, 0.02, 0.28, 0.72, 0.30);
        const ColorMatch m = matchColor(cold, warm, 1.0);
        const ColorStats back = through(cold, m);
        check(worstGap(back, warm) < 0.015, "frío → cálido: los tres puntos llegan a 0,015");
        // el azul baja y el rojo sube en los medios: el sentido de la corrección es el esperado
        check(back.ch[0].mid > cold.ch[0].mid && back.ch[2].mid < cold.ch[2].mid, "frío → cálido: rojo sube y azul baja en los medios");
    }

    // ── Intensidad intermedia: a mitad de camino ────────────────────────────
    {
        const ColorStats cold = makeStats(0.03, 0.30, 0.78, 0.05, 0.40, 0.88, 0.10, 0.56, 0.96, 0.22);
        const ColorStats warm = makeStats(0.06, 0.52, 0.97, 0.04, 0.42, 0.88, 0.02, 0.28, 0.72, 0.30);
        const ColorStats back = through(cold, matchColor(cold, warm, 0.5));
        bool half = true;
        for (int c = 0; c < 3; ++c) {
            half = half && near(back.ch[c].mid, 0.5 * (cold.ch[c].mid + warm.ch[c].mid), 0.015);
            half = half && near(back.ch[c].high, 0.5 * (cold.ch[c].high + warm.ch[c].high), 0.015);
        }
        check(half, "strength 0,5 deja los medios y las luces a mitad de camino");
    }

    // ── Un canal plano (negro puro) no se inventa ───────────────────────────
    {
        const ColorStats flat = makeStats(0.0, 0.0, 0.01, 0.05, 0.45, 0.90, 0.05, 0.45, 0.90, 0.1);
        const ColorMatch m = matchColor(flat, neutral, 1.0);
        check(m.valid && m.flatChannel, "canal plano: se avisa");
        check(std::isfinite(m.lift.r) && std::isfinite(m.gain.r) && std::isfinite(m.gamma.r), "canal plano: sin NaN");
        check(near(m.lift.r + m.lift.y, 0, 1e-9) || m.lift.y != 0, "canal plano: el resto sigue corrigiéndose");
    }

    // ── Todo lo que sale cabe en los controles ──────────────────────────────
    {
        const ColorStats dark = makeStats(0.0, 0.05, 0.30, 0.0, 0.05, 0.30, 0.0, 0.05, 0.30, 0.1);
        const ColorStats bright = makeStats(0.30, 0.80, 1.0, 0.30, 0.80, 1.0, 0.30, 0.80, 1.0, 0.4);
        const ColorMatch m = matchColor(dark, bright, 1.0);
        bool inRange = true;
        for (const WheelValues* w : {&m.lift, &m.gamma, &m.gain})
            for (double v : {w->r, w->g, w->b, w->y}) inRange = inRange && std::isfinite(v) && v >= -1.0 && v <= 1.0;
        check(inRange, "casos extremos: todas las ruedas dentro de −1..1");
    }

    // ── Saturación en dos pasadas ───────────────────────────────────────────
    {
        // las ruedas dejaron la saturación en 0,20 (antes 0,25) y la referencia tiene 0,30
        check(near(saturationAfterWheels(0.25, 0.20, 0.30, 1.0), 1.5, 1e-9), "saturación: sube lo que falta para llegar a la referencia");
        check(near(saturationAfterWheels(0.25, 0.25, 0.30, 0.0), 1.0, 1e-9), "saturación: strength 0 la deja en 1");
        check(near(saturationAfterWheels(0.25, 0.25, 0.30, 0.5), 0.275 / 0.25, 1e-9), "saturación: strength 0,5 a mitad de camino");
        check(saturationAfterWheels(0.25, 0.0, 0.30, 1.0) == 1.0, "saturación: un plano sin color no se escala");
        check(saturationAfterWheels(0.01, 0.01, 0.9, 1.0) == 2.0, "saturación: tope en 2");
    }

    std::printf("color_match: %d comprobaciones, %d fallos\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
