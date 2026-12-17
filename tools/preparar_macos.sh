#!/bin/zsh
# Deathcore Studio · poner el Mac AL DÍA con lo que ya se verificó en Windows.
#
#   zsh tools/preparar_macos.sh                   # compila, prueba, empaqueta e instala
#   zsh tools/preparar_macos.sh --sin-instalar    # sólo compilar + probar
#
# POR QUÉ EXISTE. El repositorio vive en un volumen exFAT que comparten el Mac
# y el Windows, pero son dos máquinas: el código está en una sola fuente, la
# verificación no. Este script ejecuta en el Mac la mitad que le toca:
#
#   1. compila en HEAD (el árbol más reciente que ya exista)
#   2. corre las 41 suites con GPU EXIGIDA (incluye el golden de 120 casos)
#   3. empaqueta en dist/macos/ (el cajón del Mac, separado de dist/windows/)
#   4. instala en /Applications (la copia anterior va a la Papelera)
#   5. registra el servidor MCP en Claude Code y Claude Desktop
#
# Si algo falla, se detiene y NO instala: mejor un Mac con la versión anterior
# que uno con una compilación a medias.
#
# Después de correrlo, actualiza tools/paridad.macos.json (commit verificado y
# fecha) para que `py tools/paridad.py` sepa que el Mac está al día.

set -euo pipefail
ROOT=${0:A:h:h}
cd "$ROOT"

if [[ "$(uname -s)" != Darwin ]]; then
    echo "Este script es para macOS (estás en $(uname -s))." >&2
    exit 2
fi

INSTALAR=1
for arg in "$@"; do
    case "$arg" in
        --sin-instalar) INSTALAR=0 ;;
        *) echo "Argumento desconocido: $arg" >&2; exit 2 ;;
    esac
done

# ── 1. Árbol de compilación ────────────────────────────────────────────────
# Sin BUILD se usa el árbol MÁS RECIENTE que ya tenga la app construida: el
# volumen compartido tiene varios (build, build-atajos, build-ssd) y compilar
# en uno vacío son 30 minutos por gusto. build-win no sirve: no tiene .app.
# Se busca con `find` y no con un glob: en zsh un glob sin coincidencias ABORTA
# el script (y aquí el caso «todavía no hay nada compilado» es normal).
if [[ -z ${BUILD:-} ]]; then
    newest=""; newest_t=0
    while IFS= read -r cand; do
        t=$(stat -f %m "$cand" 2>/dev/null || echo 0)
        if [[ "$t" -gt "$newest_t" ]]; then newest="$cand"; newest_t="$t"; fi
    done < <(find "$ROOT" -maxdepth 5 -type f \
                 -path '*/build*/app/studio/Deathcore Studio.app/Contents/MacOS/Deathcore Studio' \
                 2>/dev/null)
    if [[ -n "$newest" ]]; then
        BUILD=${newest%%/app/studio/*}
    else
        BUILD=$ROOT/build
        echo "No había ningún árbol compilado: se crea $BUILD (la primera vez tarda)."
    fi
fi
echo "== Árbol: $BUILD"

COMMIT=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo "?")
SUCIO=$(git -C "$ROOT" status --porcelain 2>/dev/null | wc -l | tr -d ' ')
echo "== HEAD: $COMMIT  (${SUCIO} ficheros con cambios sin commitear)"
[[ "$SUCIO" == 0 ]] || echo "   AVISO: se compila el árbol de trabajo, no el commit."

# ── 2. Compilar ───────────────────────────────────────────────────────────
if [[ ! -f "$BUILD/CMakeCache.txt" ]]; then
    cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
          -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
fi
cmake --build "$BUILD" -j "$(sysctl -n hw.ncpu)"

# ── 3. Pruebas con GPU EXIGIDA ────────────────────────────────────────────
# DCORE_REQUIRE_GPU=1 convierte en FALLO lo que sin ella sería una prueba
# OMITIDA: un Mac sin Vulkan no puede dar por bueno el motor gráfico.
echo "== Pruebas (GPU exigida)"
DCORE_REQUIRE_GPU=1 ctest --test-dir "$BUILD" --output-on-failure

# ── 4. Empaquetar en el cajón del Mac ─────────────────────────────────────
# DIST FUERA del volumen del repo: el repo vive en exFAT y ahí install_name_tool
# no puede renombrar ficheros y macdeployqt tarda casi una hora y acaba fallando
# (APFS: minutos). Se puede cambiar con DIST=<carpeta en APFS>.
DIST_MAC=${DIST:-$HOME/DeathcoreDist/macos}
mkdir -p "$DIST_MAC"
echo "== Empaquetando en $DIST_MAC"
# OJO: package_macos.sh es de ZSH (usa los modificadores :A, :t y :t:r).
# Invocado con bash, `${0:A:h:h}` se interpreta como un desplazamiento
# aritmético y revienta con "A: unbound variable" — el fallo se veía como
# si fuera de compilación, cuando el paquete no se había tocado.
DIST="$DIST_MAC" BUILD="$BUILD" zsh "$ROOT/tools/package_macos.sh" --dmg

APP="$DIST_MAC/Deathcore Studio.app"
[[ -d "$APP" ]] || { echo "No se generó $APP" >&2; exit 1; }

# ── 5. Instalar en /Applications ──────────────────────────────────────────
if [[ $INSTALAR -eq 1 ]]; then
    DEST="/Applications/Deathcore Studio.app"
    echo "== Instalando en $DEST"
    if [[ -d "$DEST" ]]; then
        # La copia anterior se manda a la Papelera (recuperable), no se borra.
        SELLO=$(date +%Y%m%d-%H%M%S)
        # (mv a la Papelera: recuperable; nunca rm -rf de una app que ya funciona)
        mv "$DEST" "$HOME/.Trash/Deathcore Studio $SELLO.app"
        echo "   copia anterior enviada a la Papelera ($SELLO)"
    fi
    ditto "$APP" "$DEST"

    # El paquete sale de un volumen exFAT: sin esto puede quedar sin permisos
    # de lectura para otros usuarios y con sellos AppleDouble que rompen la firma.
    find "$DEST" -name '._*' -delete 2>/dev/null || true
    xattr -cr "$DEST" 2>/dev/null || true
    chmod -R u+rwX,go+rX "$DEST"
    codesign --force --deep --sign - "$DEST"
    codesign --verify --deep --strict "$DEST"
    echo "   firmado y verificado (ad-hoc)"

    # Registrar el MCP: el agente maneja el editor con las mismas órdenes que
    # la interfaz. Se apunta al binario INSTALADO, no al de la compilación.
    echo "== Registrando el MCP"
    bash "$ROOT/tools/connect_mcp.sh" "$DEST/Contents/MacOS/Deathcore Studio" --desktop || \
        echo "   AVISO: no se pudo registrar el MCP (¿está instalado el CLI de Claude?)"
fi

echo
echo "== LISTO · Mac en $COMMIT"
echo "   app      : /Applications/Deathcore Studio.app"
echo "   paquete  : $DIST_MAC"
echo "   Recuerda : actualizar tools/paridad.macos.json (su propio fichero)"
