#!/bin/bash
# La parte de la CI que necesita una GPU.
#
# POR QUÉ ESTÁ SEPARADA: los runners de GitHub no tienen GPU (ni Vulkan), así
# que las pruebas de dibujo —el golden, el *smoke* de render, los caminos y la
# fusión— salen OMITIDAS allí (código 77, ver tests/gpu_skip.h). Nunca como
# aprobadas. Este guion es lo que un runner propio (el Mac del usuario)
# ejecuta: las mismas comprobaciones, con `DCORE_REQUIRE_GPU=1` para que la
# falta de Vulkan sea un fallo y no una omisión silenciosa.
#
# Es lo mismo que hace la persona en su máquina, pero en un orden y con un
# código de salida que un runner pueda leer.
#
# Uso:
#   bash tools/ci_gpu.sh              → compila y comprueba
#   bash tools/ci_gpu.sh --no-build   → no compila (usa el build que hay)
#
# Código de salida: 0 correcto · 1 fallo.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT" || exit 1

BUILD="${BUILD:-$ROOT/build}"
NO_BUILD=0
[[ "${1:-}" == "--no-build" ]] && NO_BUILD=1

GREEN='\033[0;32m'; RED='\033[0;31m'; BLUE='\033[0;34m'; NC='\033[0m'
FALLOS=0

paso() {
    echo ""
    echo -e "${BLUE}==> $1${NC}"
}

fallo() {
    echo -e "${RED}FALLO: $1${NC}"
    FALLOS=$((FALLOS + 1))
}

# El Vulkan de Homebrew (MoltenVK) se carga por nombre: sin esta variable las
# capas de validación no se encuentran. Es lo que hace el trabajo de macOS de
# la CI.
export DYLD_FALLBACK_LIBRARY_PATH="${DYLD_FALLBACK_LIBRARY_PATH:-/opt/homebrew/lib}"

if [[ $NO_BUILD -eq 0 ]]; then
    paso "Configurar y compilar"
    cmake -S . -B "$BUILD" || { fallo "la configuración de CMake falló"; exit 1; }
    cmake --build "$BUILD" -j "$(sysctl -n hw.ncpu 2>/dev/null || echo 8)" \
        || { fallo "la compilación falló"; exit 1; }
fi

paso "Comprobar las capas (el núcleo no puede depender de la GPU)"
python3 tools/check_layers.py || fallo "check_layers.py"

paso "Las pruebas, con la GPU exigida"
# DCORE_REQUIRE_GPU=1 es lo que cambia el omitido (77) por un fallo (1):
# sin esto, una máquina sin Vulkan daría "todo verde" sin dibujar nada.
if DCORE_REQUIRE_GPU=1 ctest --test-dir "$BUILD" --output-on-failure; then
    echo -e "${GREEN}Las pruebas pasan con GPU${NC}"
else
    fallo "las pruebas de ctest"
fi

paso "La regresión golden (hash exacto de píxeles)"
if bash tools/golden.sh; then
    :
else
    rc=$?
    if [[ $rc -eq 77 ]]; then
        fallo "no hay Vulkan en esta máquina: la regresión golden no se pudo ejecutar"
    else
        fallo "la regresión golden"
    fi
fi

paso "Los shaders compilados deben estar al día"
# Si alguien edita un .frag y no commitea el .spv, el build lo compila igual
# (cmake/shaders.cmake) pero el .spv versionado se usaría como respaldo.
if command -v glslc >/dev/null 2>&1; then
    TMP=$(mktemp -d)
    if bash tools/build_shaders.sh "$TMP" >/dev/null 2>&1; then
        for f in shaders/*.frag shaders/*.vert; do
            n=$(basename "$f").spv
            cmp -s "$TMP/$n" "assets/shaders/$n" || fallo "el shader compilado no coincide: $n"
        done
    else
        fallo "no se pudieron compilar los shaders"
    fi
    rm -rf "$TMP"
else
    echo "glslc no está en el PATH: no se comprueban los .spv"
fi

echo ""
if [[ $FALLOS -eq 0 ]]; then
    echo -e "${GREEN}CI con GPU: todo en verde${NC}"
    exit 0
fi
echo -e "${RED}CI con GPU: $FALLOS comprobación(es) fallida(s)${NC}"
exit 1
