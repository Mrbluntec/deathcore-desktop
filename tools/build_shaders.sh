#!/usr/bin/env bash
# Compila los shaders de shaders/ a SPIR-V (assets/shaders o la carpeta que se
# pase por argumento). Es el equivalente manual de cmake/shaders.cmake, para
# cuando no hay glslc en el PATH o se quiere compilar sin CMake.
#
#   bash tools/build_shaders.sh                → assets/shaders
#   bash tools/build_shaders.sh /tmp/spv       → /tmp/spv
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$ROOT/assets/shaders}"

GLSLC="$(command -v glslc || true)"
if [[ -z "$GLSLC" ]]; then
    for cand in /opt/homebrew/bin/glslc /usr/local/bin/glslc \
                "${ANDROID_NDK_HOME:-}/shader-tools/darwin-arm64/bin/glslc"; do
        [[ -x "$cand" ]] && GLSLC="$cand" && break
    done
fi
if [[ -z "$GLSLC" ]]; then
    echo "No se encontró glslc. Instalá shaderc (brew install shaderc) o el NDK de Android." >&2
    exit 1
fi

mkdir -p "$OUT"
count=0
for src in "$ROOT"/shaders/*.vert "$ROOT"/shaders/*.frag; do
    [[ -e "$src" ]] || continue
    name="$(basename "$src")"
    # vulkan1.2 (SPIR-V 1.5): con vulkan1.3, glslang declara la capacidad
    # DemoteToHelperInvocation y el dispositivo puede no exponerla.
    "$GLSLC" --target-env=vulkan1.2 -O "$src" -o "$OUT/$name.spv"
    count=$((count + 1))
done
echo "$count shaders compilados en $OUT"
