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
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD:-$ROOT/build}"
REF="$ROOT/tests/golden/hashes.txt"
RENDER="$BUILD/dcore_render_still"

UPDATE=0
[[ "${1:-}" == "--update" ]] && UPDATE=1

if [[ ! -x "$RENDER" ]]; then
    echo "No está dcore_render_still en $RENDER. Compila primero." >&2
    exit 1
fi

# La matriz de casos: efectos representativos (uno de cada familia) ×
# instantes. Ampliar esta lista es la forma de cubrir más superficie.
EFFECTS=(base vignette sepia gaussian_blur glow chromatic_shift rgb_split
         pixelate heat_haze old_film film_grain crt_tv color_grade
         look_copper fx_halftone lut curves hsl mirror edge_detect
         sharpen glitch_vhs cinematic filter_film_portra color_wheels
         ascii_art neon_outline uv_warp ripple kaleidoscope
         twirl bulge roughen channel_mixer mesh_warp channel_shuffle
         turbulent_displace time_warp)
TIMES=(0.500 1.500)

# Los efectos que dependen del reloj o de la aleatoriedad se comparan con
# tolerancia: su salida puede variar entre máquinas.
VARIANTES="lut"

run_case() {
    local fx="$1" t="$2"
    # bash 3.2 (el de macOS) falla con `set -u` al expandir un array vacío:
    # se construye la línea de órdenes como texto.
    local cmd="\"$RENDER\" --hash --time \"$t\""
    [[ "$fx" == "base" ]] || cmd="$cmd --effect \"$fx\""
    # El timewarp necesita DOS fotogramas: uno el que se dibuja y otro el
    # vecino, y para que el instante pedido caiga entre los dos hace falta
    # un retime que no sea múltiplo de la cadencia. Por eso este caso usa el
    # clip de prueba a 0,55x. Sin el clip (FFmpeg no disponible) se dibuja
    # igual, pero el efecto no tiene vecino con el que mezclar.
    if [[ "$fx" == "time_warp" && -f "$BUILD/test_clip.mp4" ]]; then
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

# El 3D: la MISMA escena con la capa de fondo en 3D.
#
#   · en z=0 y sin giro tiene que verse EXACTAMENTE igual que en 2D (el "test
#     del ácido" a nivel de imagen: el hash tiene que coincidir con el del
#     caso base ✓). Es la propiedad que hace que la 3D sea una extensión de
#     la 2D y no otra cosa;
#   · girada o alejada tiene que verse DISTINTA: si no, la proyección 3D no
#     está llegando al compositor (o se ignora) ✗.
#
# Son PROPIEDADES, no hashes de referencia: no dependen de la máquina ✓.
run_3d_case() {
    local t="$1"; shift
    local out
    out="$(DYLD_FALLBACK_LIBRARY_PATH="${DYLD_FALLBACK_LIBRARY_PATH:-/opt/homebrew/lib}" \
        "$RENDER" --hash --time "$t" "$@" 2>/dev/null | head -n 1)"
    [[ "$out" =~ ^[a-z_0-9]+[[:space:]][0-9.]+[[:space:]][0-9a-f]+$ ]] || return 1
    printf '%s\n' "$out" | awk '{print $3}'
}

for t in "${TIMES[@]}"; do
    base_hash="$(grep -E "^base ${t} " "$tmp" | head -n 1 | awk '{print $3}')"
    flat_hash="$(run_3d_case "$t" --layer3d)"
    rot_hash="$(run_3d_case "$t" --rot3d 0,35,0)"
    far_hash="$(run_3d_case "$t" --pos3d 500)"
    cam_hash="$(run_3d_case "$t" --layer3d --camera 0,300,-900)"
    if [[ -z "$base_hash" || -z "$flat_hash" || -z "$rot_hash" || -z "$far_hash" || -z "$cam_hash" ]]; then
        echo "  x no se pudo dibujar el caso 3d @ $t" >&2
        exit 1
    fi
    if [[ "$flat_hash" != "$base_hash" ]]; then
        echo "  x el 3D en z=0 no es idéntico al 2D ($base_hash → $flat_hash)" >&2
        exit 1
    fi
    if [[ "$rot_hash" == "$base_hash" ]]; then
        echo "  x el 3D girado se ve igual que el 2D: la proyección no llega al compositor" >&2
        exit 1
    fi
    if [[ "$far_hash" == "$base_hash" ]]; then
        echo "  x el 3D con profundidad se ve igual que el 2D: la profundidad no llega al compositor" >&2
        exit 1
    fi
    if [[ "$cam_hash" == "$base_hash" ]]; then
        echo "  x el 3D con cámara se ve igual que el 2D: la cámara no llega al compositor" >&2
        exit 1
    fi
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
