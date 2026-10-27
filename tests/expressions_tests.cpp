// Deathcore Studio · El motor de expresiones (estilo After Effects).
//
// La IA puede escribir expresiones (set_expression), así que este motor recibe
// código no confiable. Lo que se comprueba:
//   · una expresión válida compila y evalúa con las unidades de la interfaz;
//   · un error de sintaxis se informa, no se traga;
//   · un bucle infinito se interrumpe a tiempo, en la comprobación y en el
//     dibujo, y el motor sigue sirviendo después (se recicla);
//   · el anidamiento excesivo se rechaza antes de compilar (la pila del
//     parser de Qt revienta hacia los 75 niveles);
//   · eval y Function no existen;
//   · wiggle() y random() son deterministas (vista previa = exportación);
//   · evaluar muchas veces no cuesta un hilo por evaluación.
#include "expressions.h"
#include "app_log.h"
#include "../core/timeline/behavior.h"
#include <QCoreApplication>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

using namespace dcore;
using namespace dcore::studio;

namespace {

int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    std::printf("  FALLO: %s\n", what);
}

double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

Behavior expr(const std::string& code, const std::string& target = "pos_x", uint32_t seed = 7) {
    Behavior b;
    b.type = "expression";
    b.target = target;
    b.expr = code;
    b.seed = seed;
    return b;
}

constexpr TimeUs kDur = 10'000'000;   // clip de 10 s

} // namespace

// El registro de la app escribe a un archivo y engancha FFmpeg: aquí solo se
// cuentan los avisos (un error de expresión NO debe pasar en silencio).
namespace dcore::studio {
int g_logged = 0;
void AppLog::post(Level, const QString&, const QString&) { ++g_logged; }
} // namespace dcore::studio

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    installExpressions();
    setExpressionCanvas(1920, 1080);

    // ── comprobación (la que hace el inspector al escribir) ──────────
    check(checkExpression(QStringLiteral("value + 10")).isEmpty(), "una expresión válida pasa");
    check(checkExpression(QStringLiteral("var a = 2;\na * time")).isEmpty(), "varias líneas: la última es el resultado");
    check(!checkExpression(QStringLiteral("value + ")).isEmpty(), "un error de sintaxis se informa");
    check(!checkExpression(QStringLiteral("\"texto\"")).isEmpty(), "un resultado que no es número se rechaza");
    check(!checkExpression(QStringLiteral("eval('1')")).isEmpty(), "eval no existe");
    check(!checkExpression(QStringLiteral("Function('return 1')()")).isEmpty(), "Function no existe");
    {
        QString deep = QStringLiteral("value");
        for (int i = 0; i < 40; ++i) deep = QStringLiteral("(") + deep + QStringLiteral(")");
        check(!checkExpression(deep).isEmpty(), "el anidamiento excesivo se rechaza");
    }
    {
        const int before = g_logged;
        const std::vector<Behavior> broken{expr("value +")};
        const float v = applyBehaviors(broken, "pos_x", 0.3f, 0, kDur);
        check(v == 0.3f, "una expresión rota al dibujar deja el valor sin tocar");
        check(g_logged > before, "y deja un aviso en el registro");
    }
    {
        const auto t0 = std::chrono::steady_clock::now();
        const QString err = checkExpression(QStringLiteral("var i = 0;\nwhile (true) { i++; }\nvalue"));
        const double ms = msSince(t0);
        check(!err.isEmpty(), "un bucle infinito en la comprobación se interrumpe");
        check(ms >= 1000 && ms < 4000, "y se interrumpe por plazo (1,5 s), no por otra cosa");
        std::printf("  bucle infinito (comprobación): %.0f ms\n", ms);
    }

    // ── evaluación en el dibujo (el gancho del núcleo) ───────────────
    {
        // pos_x en la interfaz es px desde el centro: +96 px = 0,1 en NDC (1920/2).
        const std::vector<Behavior> stack{expr("value + 96")};
        const float v = applyBehaviors(stack, "pos_x", 0.f, 1'000'000, kDur);
        check(std::fabs(v - 0.1f) < 1e-5f, "value + 96 px mueve 0,1 del lienzo");
    }
    {
        // opacidad en % en la interfaz; el núcleo la recorta a [0, 1].
        const std::vector<Behavior> stack{expr("50", "opacity")};
        const float v = applyBehaviors(stack, "opacity", 1.f, 0, kDur);
        check(std::fabs(v - 0.5f) < 1e-5f, "opacidad 50 % = 0,5");
    }
    {
        const std::vector<Behavior> stack{expr("wiggle(3, 40) + random(0, 10)")};
        const float a = applyBehaviors(stack, "pos_x", 0.f, 2'345'000, kDur);
        const float b = applyBehaviors(stack, "pos_x", 0.f, 2'345'000, kDur);
        const float c = applyBehaviors(stack, "pos_x", 0.f, 2'845'000, kDur);
        check(a == b, "wiggle y random son deterministas (mismo instante, mismo valor)");
        check(a != c, "y wiggle se mueve en el tiempo");
    }
    {
        const auto t0 = std::chrono::steady_clock::now();
        const std::vector<Behavior> loop{expr("var i = 0;\nwhile (true) { i++; }\nvalue")};
        const float v = applyBehaviors(loop, "pos_x", 0.25f, 0, kDur);
        const double ms = msSince(t0);
        check(v == 0.25f, "un bucle infinito al dibujar deja el valor sin tocar");
        check(ms >= 200 && ms < 2000, "y se interrumpe por plazo (250 ms), no por otra cosa");
        std::printf("  bucle infinito (dibujo): %.0f ms\n", ms);
        const std::vector<Behavior> ok{expr("value + 96")};
        check(std::fabs(applyBehaviors(ok, "pos_x", 0.f, 0, kDur) - 0.1f) < 1e-5f,
              "tras interrumpir, el motor se recicla y sigue evaluando");
    }

    // ── coste: muchas evaluaciones, sin un hilo por evaluación ───────
    {
        const std::vector<Behavior> stack{expr("value + Math.sin(time) * 20")};
        constexpr int kN = 5000;
        const auto t0 = std::chrono::steady_clock::now();
        float acc = 0;
        for (int i = 0; i < kN; ++i) acc += applyBehaviors(stack, "pos_x", 0.f, TimeUs(i) * 1000, kDur);
        const double ms = msSince(t0);
        std::printf("  %d evaluaciones: %.1f ms (%.1f µs cada una)\n", kN, ms, ms * 1000.0 / kN);
        check(std::isfinite(acc), "las evaluaciones dan números");
        // Con un hilo creado y unido por evaluación costaba ~17 µs en un M3
        // Pro (medido); con el vigilante persistente, ~1,7 µs. El límite deja
        // margen para un runner lento sin dejar pasar la regresión.
        check(ms * 1000.0 / kN < 10.0, "una evaluación cuesta menos de 10 µs (sin un hilo por evaluación)");
    }

    std::printf("\ndcore_expressions_tests: %d comprobaciones, %d fallos\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
