#pragma once
// Pruebas que necesitan la GPU: qué hacer cuando no hay Vulkan.
//
// Antes, sin Vulkan, la prueba devolvía 0 sin comprobar nada: un runner sin
// GPU daba VERDE a la paridad de los shaders y al renderizador de caminos.
// Ahora sale con 77, que CTest muestra como OMITIDA (SKIP_RETURN_CODE), nunca
// como aprobada. Con DCORE_REQUIRE_GPU=1 la falta de GPU es un FALLO (para
// la máquina de desarrollo, donde la GPU tiene que estar).
#include <cstdio>
#include <cstdlib>

namespace dcore::test {

inline constexpr int kSkipNoGpu = 77;

inline bool gpuRequired() {
    const char* r = std::getenv("DCORE_REQUIRE_GPU");
    return r && *r && *r != '0';
}

inline int skipWithoutGpu(const char* test) {
    if (gpuRequired()) {
        std::fprintf(stderr, "%s: FALLO: no hay Vulkan y DCORE_REQUIRE_GPU exige la GPU.\n", test);
        return 1;
    }
    std::printf("%s: sin Vulkan en esta máquina: OMITIDA (no aprobada).\n", test);
    return kSkipNoGpu;
}

} // namespace dcore::test
