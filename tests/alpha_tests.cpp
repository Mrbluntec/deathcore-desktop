// Tests del canal alfa: el compositor trabaja en premultiplicado y los
// formatos de entrega con transparencia (ProRes 4444, PNG) en recto.
#include "core/util/alpha.h"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>

using namespace dcore::core;

static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) { std::printf("FALLO: %s\n", what); ++g_fail; }
}

static void checkNear(int got, int want, int tol, const char* what) {
    const int d = got > want ? got - want : want - got;
    if (d > tol) {
        std::printf("FALLO: %s (obtenido %d, esperado %d +- %d)\n", what, got, want, tol);
        ++g_fail;
    }
}

int main() {
    // 1) Alfa opaco: no cambia nada.
    {
        std::vector<uint8_t> px = {10, 20, 30, 255, 200, 100, 50, 255};
        unpremultiplyRGBA(px.data(), 2);
        check(px[0] == 10 && px[1] == 20 && px[2] == 30, "alfa 255 no cambia el color");
        check(px[4] == 200 && px[5] == 100 && px[6] == 50, "alfa 255 no cambia el color (2)");
    }

    // 2) Alfa totalmente transparente: el color se conserva (no se divide
    //    por cero, no hay píxeles que rellenar).
    {
        std::vector<uint8_t> px = {10, 20, 30, 0};
        unpremultiplyRGBA(px.data(), 1);
        check(px[0] == 10 && px[1] == 20 && px[2] == 30, "alfa 0 conserva el color");
    }

    // 3) Un alfa a medias: se deshace la multiplicación.
    //    Premultiplicado (64,128,192) con alfa 128 = recto (128,255,255).
    {
        std::vector<uint8_t> px = {64, 128, 192, 128};
        unpremultiplyRGBA(px.data(), 1);
        checkNear(px[0], 128, 1, "componente rojo des-multiplicado");
        checkNear(px[1], 255, 1, "componente verde des-multiplicado");
        check(px[2] == 255, "componente azul saturado a 255");
        check(px[3] == 128, "el alfa no se toca");
    }

    // 4) Ida y vuelta: premultiplicar y des-multiplicar recupera el color
    //    original (dentro del redondeo).
    {
        std::vector<uint8_t> px = {200, 100, 50, 200};
        premultiplyRGBA(px.data(), 1);
        unpremultiplyRGBA(px.data(), 1);
        checkNear(px[0], 200, 2, "ida y vuelta: rojo");
        checkNear(px[1], 100, 2, "ida y vuelta: verde");
        checkNear(px[2], 50, 2, "ida y vuelta: azul");
        check(px[3] == 200, "ida y vuelta: el alfa se conserva");
    }

    // 5) Premultiplicar un píxel transparente lo deja en negro (invisible).
    {
        std::vector<uint8_t> px = {200, 100, 50, 0};
        premultiplyRGBA(px.data(), 1);
        check(px[0] == 0 && px[1] == 0 && px[2] == 0, "alfa 0 premultiplicado es negro");
    }

    // 6) Varios píxeles seguidos: el recorrido no se descuadra.
    {
        std::vector<uint8_t> px = {100, 100, 100, 128,  50, 50, 50, 64,  255, 255, 255, 255};
        unpremultiplyRGBA(px.data(), 3);
        checkNear(px[0], 199, 2, "píxel 0 des-multiplicado");
        checkNear(px[4], 199, 3, "píxel 1 des-multiplicado");
        check(px[8] == 255, "píxel 2 opaco intacto");
    }

    if (g_fail) { std::printf("dcore_alpha_tests: %d fallo(s)\n", g_fail); return 1; }
    std::printf("dcore_alpha_tests: ok\n");
    return 0;
}
