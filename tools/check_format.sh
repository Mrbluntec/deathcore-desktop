#!/usr/bin/env bash
# Comprueba que el código sigue el formato de .clang-format.
#
# No se reformatea a ciegas: solo informa de los archivos que se desvían, y
# dice cómo arreglarlos. Con --fix los reescribe.
#
# Portable: macOS trae bash 3.2 (sin mapfile) y BSD sin realpath.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FIX=0
[[ "${1:-}" == "--fix" ]] && FIX=1

CLANG_FORMAT="$(command -v clang-format || true)"
if [[ -z "$CLANG_FORMAT" ]]; then
    for cand in /opt/homebrew/bin/clang-format /usr/local/bin/clang-format /usr/bin/clang-format; do
        [[ -x "$cand" ]] && CLANG_FORMAT="$cand" && break
    done
fi
if [[ -z "$CLANG_FORMAT" ]]; then
    echo "clang-format no encontrado (brew install clang-format)." >&2
    exit 1
fi

FILES="$(find core engine render platform app tools tests \
              \( -name '*.cpp' -o -name '*.h' -o -name '*.hpp' \) 2>/dev/null | sort)"

bad=0
for f in $FILES; do
    # macOS escribe en exFAT unos ficheros.resource-fork ("._nombre") que no
    # son código: se comprueban y fallan siempre.
    case "$(basename "$f")" in
        ._*) continue ;;
    esac
    p="$ROOT/$f"
    if ! "$CLANG_FORMAT" --dry-run --Werror "$p" >/dev/null 2>&1; then
        bad=$((bad + 1))
        echo "  $f"
        [[ $FIX -eq 1 ]] && "$CLANG_FORMAT" -i "$p"
    fi
done

if [[ $bad -gt 0 && $FIX -eq 0 ]]; then
    echo ""
    echo "$bad archivo(s) no siguen el formato. Arreglarlos con: bash tools/check_format.sh --fix"
    exit 1
fi
echo "formato: ok ($bad reformateados)"
