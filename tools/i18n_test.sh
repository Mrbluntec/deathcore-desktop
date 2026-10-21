#!/usr/bin/env bash
# Comprueba la cadena de traducción completa: catálogo → .qm → recurso del
# binario → traductor instalado. Si algo se rompe (un .ts que no compila, un
# recurso que no se incrusta, un idioma mal escrito), la app arranca en
# español sin avisar y nadie se entera hasta que alguien lo traduce.
#
# Uso: tools/i18n_test.sh /ruta/al/ejecutable
set -uo pipefail

APP="${1:-}"
if [[ -z "$APP" || ! -x "$APP" ]]; then
    echo "Uso: tools/i18n_test.sh /ruta/al/ejecutable" >&2
    exit 2
fi

fail=0

for lang in en es; do
    logdir="$HOME/Library/Logs/Deathcore Studio (Pruebas i18n)"
    out="$(mktemp -d)"
    DCORE_LANG="$lang" DCORE_PROFILE="Pruebas i18n" QT_QPA_PLATFORM=offscreen \
        "$APP" --capture "$out/capture.png" --capture-after 1500 >/dev/null 2>&1
    # El registro de la sesión va a la carpeta del perfil.
    found=0
    for d in "$HOME/Library/Logs/Deathcore Studio (Pruebas i18n)" "$HOME/Library/Logs/Deathcore Studio"; do
        [[ -f "$d/studio.log" ]] || continue
        if grep -q "Idioma: $lang" "$d/studio.log" 2>/dev/null; then found=1; break; fi
    done
    if [[ $found -eq 1 ]]; then
        printf "  \xe2\x9c\x93 el idioma \"%s\" se carga (traductor instalado)\n" "$lang"
    else
        printf "  x el idioma \"%s\" NO se cargo\n" "$lang"
        fail=$((fail + 1))
    fi
    rm -rf "$out"
done

if [[ $fail -gt 0 ]]; then
    echo ""
    echo "i18n_test: la traduccion no esta llegando al binario"
    echo "  - comprueba que cmake genera los .qm (target release_translations)"
    echo "  - y que app/studio/CMakeLists.txt los incruste como recursos"
    exit 1
fi
echo "i18n_test: 2 comprobaciones, 0 fallos"
