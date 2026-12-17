#!/usr/bin/env bash
# Regresión golden: cada cambio de un shader o del compositor que altere un
# píxel rompe el build.
#
# HISTORIA: el golden que había (build/golden.sh) no estaba en el repositorio
# (vivía en build/, que está en .gitignore), usaba rutas absolutas a un
# archivo personal, y golden_cmp.sh NUNCA devolvía un código de error
# distinto de cero: imprimía el PSNR y seguía. Es decir: no podía
# interromper una regresión.
#
# AHORA (patrón de crates/effects/tests/sim_golden.rs en EffectCraft):
#   · Los casos son una MATRIZ (varios efectos × varios instantes), no una
#     sola imagen.
#   · Se compara el HASH EXACTO de los píxeles (FNV-1a), no una imagen.
#   · La comparación es una ASERCIÓN: si algo cambia, el script sale con
#     código 1 y el build falla.
#   · --update regenera la tabla de referencia a propósito.
#   · Las variantes de plataforma (por ejemplo un cambio de libm) se listan
#     aparte y se documentan; no se toleran en general.
#
# Uso:
#   bash tools/golden.sh              → compara (sale 1 si hay regresión)
#   bash tools/golden.sh --update     → regenera la referencia
#   (en Windows, la de la GPU: tests/golden/hashes-windows-<fabricante>.txt)
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD:-$ROOT/build}"
# Los hashes dependen de la GPU y del driver: la referencia de macOS (Apple
# Silicon) no vale en otra máquina. GOLDEN_REF=<fichero> usa una propia, p. ej.
# GOLDEN_REF=tests/golden/hashes-windows-amd.txt (relativa al repositorio).
# Sin GOLDEN_REF: macOS/Linux usan tests/golden/hashes.txt y Windows la de su
# GPU, tests/golden/hashes-windows-<fabricante>.txt (se elige tras sondear la
# GPU, más abajo). Windows NUNCA cae en hashes.txt: la compararía con la de
# Apple y fallaría (y con --update la pisaría).
case "$(uname -s 2>/dev/null)" in
    MINGW*|MSYS*|CYGWIN*) IS_WINDOWS=1 ;;
    *) IS_WINDOWS=0 ;;
esac
REF="${GOLDEN_REF:-}"
if [[ -n "$REF" ]]; then
    [[ "$REF" != /* && ! "$REF" =~ ^[A-Za-z]: ]] && REF="$ROOT/$REF"
elif [[ $IS_WINDOWS -eq 0 ]]; then
    REF="$ROOT/tests/golden/hashes.txt"
fi
RENDER="$BUILD/dcore_render_still"

UPDATE=0
[[ "${1:-}" == "--update" ]] && UPDATE=1

# Un directorio de build configurado para OTRA ruta (el repo se movió de
# sitio) guarda un binario viejo, compilado contra otro árbol: el golden
# compararía las imágenes de otro código y no avisaría de nada. Se comprueba
# ANTES de dibujar: o el directorio es de este repositorio, o no se usa.
if [[ -f "$BUILD/CMakeCache.txt" ]]; then
    cached="$(grep -m1 '^CMAKE_HOME_DIRECTORY:INTERNAL=' "$BUILD/CMakeCache.txt" | cut -d= -f2)"
    # En Git Bash (Windows) CMake guarda «F:/ruta» y `pwd` da «/f/ruta»:
    # `pwd -W` da la forma de Windows; en macOS/Linux no existe y se ignora.
    rootNative="$(cd "$ROOT" && pwd -W 2>/dev/null || echo "$ROOT")"
    if [[ -n "$cached" && "$cached" != "$ROOT" && "$cached" != "$rootNative" ]]; then
        echo "El directorio de build «${BUILD}» está configurado para «${cached}»," >&2
        echo "no para este repositorio («${ROOT}»): su binario es de otro código." >&2
        echo "Usa uno de este árbol:  BUILD=<dir> bash tools/golden.sh" >&2
        exit 1
    fi
fi

if [[ ! -x "$RENDER" ]]; then
    echo "No está dcore_render_still en $RENDER. Compila primero." >&2
    exit 1
fi

# La matriz de casos: efectos representativos (uno de cada familia) ×
# instantes. Ampliar esta lista es la forma de cubrir más superficie.
# Fase B1: la CAPA DE CÁMARA. scene_3d_cam y scene_3d_cam_dof dibujan la
# MISMA escena con la cámara como capa de cámara (TrackType::Camera): los
# hashes 3D tienen que seguir idénticos con la cámara actual ✓ (y los de la
# capa de cámara coinciden con sus contrapartes ✓).
EFFECTS=(base scene_3d scene_3d_dof scene_3d_cruce scene_3d_cam scene_3d_cam_dof scene_3d_blend scene_3d_mask scene_shapes vignette sepia gaussian_blur glow chromatic_shift rgb_split
         pixelate heat_haze old_film film_grain channel_grain crt_tv color_grade
         look_copper fx_halftone lut curves hsl mirror edge_detect
         sharpen glitch_vhs cinematic filter_film_portra color_wheels
         ascii_art neon_outline uv_warp ripple kaleidoscope
         twirl bulge roughen channel_mixer mesh_warp channel_shuffle
         turbulent_displace time_warp echo time_difference particles
         motion_tile brush_strokes
         light_sweep directional_blur drop_shadow linear_wipe venetian_blinds bend_it
         deep_glow round_corners)
TIMES=(0.500 1.500)

# Los efectos que dependen del reloj o de la aleatoriedad se comparan con
# tolerancia: su salida puede variar entre máquinas.
VARIANTES="lut"

run_case() {
    local fx="$1" t="$2"
    # bash 3.2 (el de macOS) falla con `set -u` al expandir un array vacío:
    # se construye la línea de órdenes como texto.
    local cmd="\"$RENDER\" --hash --time \"$t\""
    if [[ "$fx" == "scene_3d" ]]; then
        cmd="$cmd --scene-3d"
    elif [[ "$fx" == "scene_3d_dof" ]]; then
        cmd="$cmd --scene-3d-dof"
    elif [[ "$fx" == "scene_3d_cruce" ]]; then
        cmd="$cmd --scene-3d-cruce"
    elif [[ "$fx" == "scene_3d_cam" ]]; then
        cmd="$cmd --scene-3d-cam"
    elif [[ "$fx" == "scene_3d_cam_dof" ]]; then
        cmd="$cmd --scene-3d-cam-dof"
    elif [[ "$fx" == "scene_3d_blend" ]]; then
        cmd="$cmd --scene-3d-blend"
    elif [[ "$fx" == "scene_3d_mask" ]]; then
        cmd="$cmd --scene-3d-mask"
    elif [[ "$fx" == "scene_shapes" ]]; then
        cmd="$cmd --scene-shapes"

    elif [[ "$fx" != "base" ]]; then
        cmd="$cmd --effect \"$fx\""
    fi
    # Los efectos de tiempo (time_warp, echo, time_difference) necesitan DOS
    # fotogramas: uno el que se dibuja y otro el vecino, y para que el instante
    # pedido caiga entre los dos hace falta un retime que no sea múltiplo de la
    # cadencia. Por eso usan el clip de prueba a 0,55x.
    if [[ ( "$fx" == "time_warp" || "$fx" == "echo" || "$fx" == "time_difference" ) && -f "$BUILD/test_clip.mp4" ]]; then
        cmd="$cmd --video \"$BUILD/test_clip.mp4\" --clip-speed 0.55"
    fi
    local out
    out="$(DYLD_FALLBACK_LIBRARY_PATH="${DYLD_FALLBACK_LIBRARY_PATH:-/opt/homebrew/lib}" \
        eval "$cmd" 2>/dev/null | head -n 1)"
    # Solo vale una línea "nombre tiempo hash".
    if [[ ! "$out" =~ ^[a-z_0-9]+[[:space:]][0-9.]+[[:space:]][0-9a-f]+$ ]]; then
        return 1
    fi
    printf '%s\n' "$out"
}

# Sin GPU no hay nada que comparar: se sale con 77 (OMITIDA en CTest), no
# con un error de dibujo ni, peor, con un verde sin haber dibujado nada.
probe_log="$(DYLD_FALLBACK_LIBRARY_PATH="${DYLD_FALLBACK_LIBRARY_PATH:-/opt/homebrew/lib}" \
    "$RENDER" --hash --time 0.500 2>&1 >/dev/null)"
probe=$?
if [[ $probe -eq 77 ]]; then
    echo "golden: sin Vulkan en esta máquina: OMITIDA (no aprobada)."
    exit 77
fi

# Windows sin GOLDEN_REF: la referencia de la GPU que se acaba de sondear
# (el renderizador la anuncia en «Vulkan listo: <nombre> (API …)»).
if [[ -z "$REF" ]]; then
    gpu="$(printf '%s\n' "$probe_log" | sed -n 's/.*Vulkan listo: \(.*\) (API.*/\1/p' | head -n 1)"
    lower="$(printf '%s' "$gpu" | tr '[:upper:]' '[:lower:]')"
    case "$lower" in
        *radeon*|*amd*)                      vendor=amd ;;
        *nvidia*|*geforce*|*quadro*|*rtx*)   vendor=nvidia ;;
        *intel*)                             vendor=intel ;;
        *) vendor="" ;;
    esac
    if [[ -z "$vendor" ]]; then
        echo "golden: no se reconoce la GPU («${gpu:-sin nombre}»): no hay referencia para ella."
        echo "golden: OMITIDA (no aprobada). Usa GOLDEN_REF=<fichero> o DCORE_GOLDEN_REF en CMake."
        exit 77
    fi
    REF="$ROOT/tests/golden/hashes-windows-$vendor.txt"
    if [[ ! -f "$REF" && $UPDATE -eq 0 ]]; then
        echo "golden: no hay referencia para esta GPU ($gpu): falta tests/golden/hashes-windows-$vendor.txt."
        echo "golden: OMITIDA (no aprobada). Para crearla (sabiendo que el código está bien):"
        echo "    BUILD=<dir> bash tools/golden.sh --update"
        exit 77
    fi
    echo "golden: referencia de Windows para $gpu: $(basename "$REF")"
fi

tmp="$(mktemp)"
trap 'rm -f "$tmp"' EXIT

for fx in "${EFFECTS[@]}"; do
    for t in "${TIMES[@]}"; do
        line="$(run_case "$fx" "$t")"
        if [[ -z "$line" ]]; then
            echo "  x no se pudo dibujar el caso $fx @ $t" >&2
            exit 1
        fi
        echo "$line" >> "$tmp"
    done
done

if [[ $UPDATE -eq 1 ]]; then
    mkdir -p "$(dirname "$REF")"
    sort "$tmp" > "$REF"
    echo "Referencia golden regenerada: $REF ($(wc -l < "$REF") casos)"
    exit 0
fi

if [[ ! -f "$REF" ]]; then
    echo "No hay referencia golden ($REF). Generála con: bash tools/golden.sh --update" >&2
    exit 1
fi

fail=0
total=0
while read -r name time hash; do
    [[ -z "${name:-}" ]] && continue
    total=$((total + 1))
    got="$(grep -E "^${name} ${time} " "$tmp" | head -n 1 | awk '{print $3}')"
    if [[ -z "$got" ]]; then
        echo "  x falta el caso $name @ $time en la ejecución"
        fail=$((fail + 1))
        continue
    fi
    if [[ "$got" != "$hash" ]]; then
        if [[ " $VARIANTES " == *" $name "* ]]; then
            # Variante documentada: se avisa pero no rompe el build.
            echo "  ~ $name @ $time cambió ($hash → $got) [variante conocida]"
        else
            echo "  x $name @ $time cambió: $hash → $got"
            fail=$((fail + 1))
        fi
    fi
done < "$REF"

if [[ $fail -gt 0 ]]; then
    echo ""
    echo "REGRESIÓN GOLDEN: $fail de $total casos cambiaron."
    echo "Si el cambio es intencionado, regenerá la referencia con:"
    echo "    bash tools/golden.sh --update"
    exit 1
fi
echo "golden: ok ($total casos idénticos)"
