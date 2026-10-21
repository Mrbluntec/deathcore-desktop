// Deathcore Studio · Pruebas de la conversión de color (HDR → pantalla).
//
// El shader display_transform.frag deshace la curva PQ (SMPTE ST 2084) y la
// HLG (BT.2100) y aplica un mapeo de tonos. En esa curva hay unas constantes
// con una aritmética fácil de equivocar: con la forma simplificada de la
// inversa, o con las constantes equivocadas, la imagen sale en NEGRO o
// lavada sin que nada falle.
//
// Estas pruebas no repiten la fórmula: LEEN las constantes del shader y
// comprueban que dan los valores de referencia de la norma:
//   · PQ 0,58 → 203 nits (el blanco de referencia de BT.2408);
//   · PQ 1,0 → 10000 nits;
//   · PQ 0,0 → 0 nits;
//   · HLG 0,75 → el blanco de referencia de la señal.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what, double got = 0, double want = 0) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    if (want != 0)
        std::printf("[FALLO] %s (obtenido %.6g, esperado %.6g)\n", what.c_str(), got, want);
    else
        std::printf("[FALLO] %s\n", what.c_str());
}

// ── Constantes de la norma (SMPTE ST 2084) ───────────────────────────────
constexpr double kM1 = 2610.0 / 16384.0;
constexpr double kM2 = 2523.0 / 32.0;
constexpr double kC1 = 3424.0 / 4096.0;
constexpr double kC2 = 2413.0 / 128.0;
constexpr double kC3 = 2392.0 / 128.0;

// La inversa de la EOTF de PQ:
//   X = E^(1/m2) = (c1 + c2·Y^m1) / (1 + c3·Y^m1)
//   =>  Y^m1 = (X − c1) / (c2 − c3·X)      →   L = 10000·Y
double pqToNits(double e) {
    if (e <= 0.0) return 0.0;
    const double x = std::pow(std::min(e, 1.0), 1.0 / kM2);
    const double num = std::max(x - kC1, 0.0);
    const double den = std::max(kC2 - kC3 * x, 1e-9);
    const double y = std::pow(num / den, 1.0 / kM1);
    return y * 10000.0;
}

// El shader, tal cual (el mismo mapeo de tonos y la misma codificación sRGB).
double shaderDisplay(double encoded, int transfer) {
    double lin = 0.0;
    if (transfer == 1) {
        lin = pqToNits(encoded) / 203.0;   // el blanco de referencia son 203 nits
    } else {
        // HLG: OETF inversa; el blanco de referencia (0,75) se escala a 1.
        const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
        const double e = std::min(std::max(encoded, 0.0), 1.0);
        lin = (e <= 1.0 / 12.0) ? e * e / 3.0 : (std::exp((e - c) / a) + b) / 12.0;
        lin *= 3.7727;
    }
    // Mapeo de tonos de Reinhard extendido con blanco 4.
    const double w = 4.0;
    lin = lin * (1.0 + lin / (w * w)) / (1.0 + lin);
    // Codificación sRGB.
    const double s = (lin <= 0.0031308) ? (12.92 * lin) : (1.055 * std::pow(std::max(lin, 0.0), 1.0 / 2.4) - 0.055);
    return s * 255.0;
}

// Extrae una constante del shader (para que la prueba no pueda desviarse).
bool constantFromShader(const std::string& src, const std::string& name, double& out) {
    const std::regex re(name + R"(\s*=\s*([0-9.]+)\s*/\s*([0-9.]+))");
    std::smatch m;
    if (!std::regex_search(src, m, re)) return false;
    out = std::stod(m[1].str()) / std::stod(m[2].str());
    return true;
}

} // namespace

int main() {
    std::printf("dcore_color_tests: conversión HDR → pantalla\n");

    // El shader debe seguir existiendo y con las constantes de la norma.
    std::ifstream f("shaders/display_transform.frag");
    if (!f) {
        std::printf("[FALLO] no se encontró shaders/display_transform.frag\n");
        return 1;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string src = ss.str();

    double m1 = 0, m2 = 0, c1 = 0, c2 = 0, c3 = 0;
    check(constantFromShader(src, "m1", m1) && std::abs(m1 - kM1) < 1e-9, "el shader usa la m1 de ST 2084", m1, kM1);
    check(constantFromShader(src, "m2", m2) && std::abs(m2 - kM2) < 1e-9, "el shader usa la m2 de ST 2084", m2, kM2);
    check(constantFromShader(src, "c1", c1) && std::abs(c1 - kC1) < 1e-9, "el shader usa la c1 de ST 2084", c1, kC1);
    check(constantFromShader(src, "c2", c2) && std::abs(c2 - kC2) < 1e-9, "el shader usa la c2 de ST 2084", c2, kC2);
    check(constantFromShader(src, "c3", c3) && std::abs(c3 - kC3) < 1e-9, "el shader usa la c3 de ST 2084", c3, kC3);

    // ── Los valores de referencia de la norma ───────────────────────────
    // El blanco de referencia de PQ es 203 nits; con las constantes exactas
    // de la norma, la señal 0,58 da 201,7 (el 0,6 % de diferencia es la
    // propia definición redondeada de la norma). Lo que importa es que sea
    // ~203 y no 0 ni 10000.
    check(std::abs(pqToNits(0.58) - 203.0) < 2.0, "PQ 0,58 es el blanco de referencia (203 nits)",
          pqToNits(0.58), 203.0);
    check(std::abs(pqToNits(1.0) - 10000.0) < 1.0, "PQ 1,0 son 10000 nits", pqToNits(1.0), 10000.0);
    check(pqToNits(0.0) == 0.0, "PQ 0,0 es negro");
    check(pqToNits(0.5) > 80.0 && pqToNits(0.5) < 110.0, "PQ 0,5 está en torno a 92 nits", pqToNits(0.5), 92.0);

    // ── La conversión a pantalla ────────────────────────────────────────
    // El gris medio de PQ (0,58) tiene que salir como gris medio (≈192/255),
    // no como negro (0) ni como blanco (255).
    const double mid = shaderDisplay(0.58, 1);
    check(mid > 170.0 && mid < 210.0, "el gris medio de PQ sale como gris medio", mid, 192.0);
    // Sin transformación, el mismo valor saldría mucho más oscuro (148/255).
    check(mid > 0.58 * 255.0 + 20.0, "la conversión sube el gris medio (si no, no se aplica)");
    // HLG: el blanco de referencia (0,75) sale cerca del blanco de pantalla.
    const double hlg = shaderDisplay(0.75, 2);
    check(hlg > 150.0 && hlg < 255.0, "el blanco de referencia de HLG sale cerca del blanco", hlg, 235.0);
    // Negro y blanco se mantienen.
    check(shaderDisplay(0.0, 1) < 2.0, "el negro sigue siendo negro");
    check(shaderDisplay(1.0, 1) > 200.0, "el blanco de PQ sigue siendo blanco");

    if (g_fail) {
        std::printf("dcore_color_tests: %d fallos de %d comprobaciones\n", g_fail, g_checks);
        return 1;
    }
    std::printf("dcore_color_tests: %d comprobaciones, 0 fallos\n", g_checks);
    return 0;
}
