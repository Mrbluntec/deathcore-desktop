#!/bin/zsh
# Deathcore Studio · paquete autónomo para macOS (Apple Silicon).
#
#   tools/package_macos.sh [--dmg]      → dist/Deathcore Studio.app (y .dmg)
#
# Mete dentro del .app todo lo que hoy se toma de Homebrew o del árbol de
# fuentes: Qt y sus plugins QML (macdeployqt), el cargador de Vulkan, MoltenVK
# con su manifiesto ICD y los shaders SPIR-V. FFmpeg LGPL ya viaja en
# Contents/Frameworks desde la compilación. Firma ad-hoc al final; para
# distribuir fuera de este Mac hace falta firmar con Developer ID y notarizar
# (ver el final del script).
set -euo pipefail
# Este guion es de ZSH: usa los modificadores de ruta :A (ruta absoluta), :t
# (nombre) y :t:r (nombre sin extensión). Con bash, `${0:A:h:h}` se interpreta
# como un desplazamiento aritmético y falla con "A: unbound variable" — un
# error que no dice nada del caso real. Se avisa aquí, antes de tocar nada.
if [[ -z ${ZSH_VERSION:-} ]]; then
    echo "Este guion es de zsh. Ejecútalo así: zsh tools/package_macos.sh --dmg" >&2
    exit 2
fi
ROOT=${0:A:h:h}
# BUILD admite el entorno (BUILD=/ruta cmake --build $BUILD): el repositorio
# puede tener varios árboles de compilación y empaquetar el equivocado
# significa entregar un binario de otro código — el mismo motivo por el que
# tools/golden.sh se niega a comparar si el build no es el de este árbol.
BUILD=${BUILD:-$ROOT/build}
# DIST también admite el entorno, y en este repositorio conviene: el volumen
# del repo es exFAT, donde install_name_tool NO puede renombrar un fichero
# para sustituirlo ("cannot rename … to ….XXXXXX") y donde macdeployqt tarda
# una hora. Empaquetando en el disco interno (APFS) el paquete sale en minutos
# y sin fallos.
DIST=${DIST:-$ROOT/dist/macos}
# DIST SEPARADO POR PLATAFORMA: el volumen del repo es exFAT y lo comparten el
# Mac y el Windows. Windows escribe en dist/windows/ (tools/package_windows.ps1)
# y macOS en dist/macos/, para que el paquete de uno no se mezcle con el del
# otro. OJO: en exFAT install_name_tool no puede renombrar y macdeployqt tarda
# una hora; para empaquetar rápido, pasa DIST a un directorio en APFS:
#   DIST=$HOME/dcore-dist/macos bash tools/package_macos.sh --dmg
APP_NAME="Deathcore Studio.app"
SRC_APP=$BUILD/app/studio/$APP_NAME
APP=$DIST/$APP_NAME
MVK_PREFIX=$(brew --prefix molten-vk)

echo "[1/8] Compilando dcore_studio…"
cmake --build $BUILD --target dcore_studio -j $(sysctl -n hw.ncpu)

echo "[2/8] Copiando el paquete a dist/…"
rm -rf $APP && mkdir -p $DIST
ditto $SRC_APP $APP

echo "[3/8] Shaders → Contents/Resources/shaders"
mkdir -p $APP/Contents/Resources
# Se prefieren los shaders recién compilados por CMake (build/assets/shaders);
# si no están, los versionados en el árbol de fuentes.
SHADERS_SRC="$ROOT/assets/shaders"
if [[ -d "$BUILD/assets/shaders" ]] && [[ -n "$(ls -A "$BUILD/assets/shaders" 2>/dev/null)" ]]; then
    SHADERS_SRC="$BUILD/assets/shaders"
fi
rsync -a --exclude .DS_Store --exclude '._*' $SHADERS_SRC/ $APP/Contents/Resources/shaders/

# Licencias y avisos de terceros: obligatorios (LGPL de FFmpeg, LGPLv3 de Qt).
mkdir -p $APP/Contents/Resources/licenses
rsync -a --exclude .DS_Store --exclude '._*' $ROOT/licenses/ $APP/Contents/Resources/licenses/
echo "      licencias incluidas: $(ls $APP/Contents/Resources/licenses | tr '\n' ' ')"

echo "[4/8] MoltenVK + manifiesto ICD"
cp $MVK_PREFIX/lib/libMoltenVK.dylib $APP/Contents/Frameworks/
chmod u+w $APP/Contents/Frameworks/libMoltenVK.dylib
install_name_tool -id @rpath/libMoltenVK.dylib $APP/Contents/Frameworks/libMoltenVK.dylib 2>/dev/null
codesign --force --sign - $APP/Contents/Frameworks/libMoltenVK.dylib
mkdir -p $APP/Contents/Resources/vulkan/icd.d
API=$(sed -nE 's/.*"api_version" *: *"([^"]+)".*/\1/p' $MVK_PREFIX/etc/vulkan/icd.d/MoltenVK_icd.json)
cat > $APP/Contents/Resources/vulkan/icd.d/MoltenVK_icd.json <<EOF
{
    "file_format_version" : "1.0.0",
    "ICD": {
        "library_path": "../../../Frameworks/libMoltenVK.dylib",
        "api_version" : "$API",
        "is_portability_driver" : true
    }
}
EOF

echo "[5/8] macdeployqt (Qt, plugins QML, cargador de Vulkan)…"
macdeployqt $APP -qmldir=$ROOT/app/studio -always-overwrite 2>&1 | grep -vE "^Log: " || true
# Qt Multimedia trae un backend basado en el FFmpeg de Homebrew (GPL). La app
# solo usa QAudioSink, que cubre el backend nativo (AVFoundation/CoreAudio):
# se quita el de FFmpeg y cualquier biblioteca GPL que haya arrastrado.
rm -f $APP/Contents/PlugIns/multimedia/libffmpegmediaplugin.dylib
for lib in $APP/Contents/Frameworks/lib{avcodec,avformat,avutil,swscale,swresample,avfilter,avdevice,postproc}*.dylib(N); do
    if otool -D $lib | tail -1 | grep -q "/opt/homebrew"; then rm -f $lib; fi
done
# La app no usa el teclado virtual ni PDF: macdeployqt arrastra sus plugins QML
# sin los frameworks de los que dependen (quedarían rotos). Fuera.
rm -rf $APP/Contents/PlugIns/platforminputcontexts \
       $APP/Contents/Resources/qml/QtQuick/VirtualKeyboard \
       $APP/Contents/Resources/qml/QtQuick/Pdf
# Asegurar libqoffscreen para pruebas y capturas automatizadas sin ventana
QT_PREFIX=$(brew --prefix qt 2>/dev/null || echo "/opt/homebrew/opt/qt")
if [[ -f "$QT_PREFIX/share/qt/plugins/platforms/libqoffscreen.dylib" ]]; then
    cp "$QT_PREFIX/share/qt/plugins/platforms/libqoffscreen.dylib" "$APP/Contents/PlugIns/platforms/"
    install_name_tool -change @rpath/QtGui.framework/Versions/A/QtGui @executable_path/../Frameworks/QtGui.framework/Versions/A/QtGui "$APP/Contents/PlugIns/platforms/libqoffscreen.dylib" 2>/dev/null || true
    install_name_tool -change @rpath/QtCore.framework/Versions/A/QtCore @executable_path/../Frameworks/QtCore.framework/Versions/A/QtCore "$APP/Contents/PlugIns/platforms/libqoffscreen.dylib" 2>/dev/null || true
fi
# macdeployqt reescribe las referencias pero no el id de algunas bibliotecas
# secundarias (p. ej. brotli): queda apuntando a /opt/homebrew.
for lib in $APP/Contents/Frameworks/*.dylib(N); do
    id=$(otool -D $lib | tail -n +2)
    if [[ $id == /opt/homebrew/* || $id == /usr/local/* ]]; then
        install_name_tool -id @executable_path/../Frameworks/${lib:t} $lib 2>/dev/null
    fi
done

echo "[6/8] Comprobación y firma ad-hoc"
# El volumen del repositorio es exFAT: no guarda permisos POSIX, así que todo lo
# que sale de él llega con 700 y sólo su propietario lo puede leer. Instalado en
# /Applications, el paquete tiene que poder leerse por todos.
chmod -R u+rwX,go+rX "$APP"

# Los ids de los frameworks y los RPATH se normalizan ANTES de firmar
# (install_name_tool invalida la firma): ids y referencias a @rpath, y un
# RPATH que exista dentro del paquete. Sin esto el .app sólo arranca en una
# máquina con Homebrew, aunque no tenga ni una dependencia de Homebrew.
python3 $ROOT/tools/normalize_macos_bundle.py "$APP"

bad=0
while IFS= read -r f; do
    if otool -L "$f" 2>/dev/null | tail -n +2 | grep -q "/opt/homebrew\|/usr/local"; then
        echo "  ✗ depende de fuera del paquete: ${f#$APP/}"
        otool -L "$f" | grep "/opt/homebrew\|/usr/local" | sed 's/^/      /'
        bad=1
    fi
done < <(find $APP -type f \( -name "*.dylib" -o -perm -u+x \) -exec sh -c 'file "$1" | grep -q Mach-O && echo "$1"' _ {} \;)
[[ $bad == 0 ]] || { echo "El paquete no es autónomo."; exit 1; }

# El id de instalación de un framework NO sale en `otool -L`: es el nombre con
# el que el cargador lo busca. Si queda absoluto (la ruta de Homebrew), en un
# Mac sin Homebrew sencillamente no existe — y la comprobación de arriba no lo
# ve, porque sólo mira las dependencias.
for fw in $APP/Contents/Frameworks/*.framework(N); do
    b=${fw:t:r}
    m="$fw/Versions/A/$b"
    [[ -f $m ]] || continue
    id=$(otool -D "$m" | tail -n +2)
    if [[ "$id" == /opt/homebrew/* || "$id" == /usr/local/* ]]; then
        echo "  ✗ el framework $b conserva el id absoluto: $id"
        bad=1
    fi
done
[[ $bad == 0 ]] || { echo "Quedan frameworks atados a Homebrew."; exit 1; }

while IFS= read -r f; do
    if otool -l "$f" 2>/dev/null | grep -A2 "LC_RPATH" | grep -q "/opt/homebrew\|/usr/local"; then
        echo "  ✗ sigue con un RPATH absoluto de Homebrew: ${f#$APP/}"
        bad=1
    fi
done < <(find $APP -type f \( -name "*.dylib" -o -perm -u+x \) -exec sh -c 'file "$1" | grep -q Mach-O && echo "$1"' _ {} \;)
[[ $bad == 0 ]] || { echo "El paquete no es autónomo."; exit 1; }

echo "[7/8] Licencias y avisos de terceros"
for req in COPYING.LGPLv2.1 THIRD_PARTY_NOTICES.md SOURCE_OFFER.md; do
    if [[ ! -f "$APP/Contents/Resources/licenses/$req" ]]; then
        echo "  ✗ falta la licencia $req (obligatoria: LGPL de FFmpeg y LGPLv3 de Qt)"
        exit 1
    fi
done
echo "  ✓ licencias incluidas"
# El repositorio vive en exFAT y deja ficheros AppleDouble (._*): si se sellan
# en la firma, al copiar el .app a APFS Finder/ditto los absorbe como xattr y
# rompe codesign ("a sealed resource is missing or invalid"). Se barren antes.
find "$APP" -name '._*' -delete
xattr -cr "$APP" 2>/dev/null || true
codesign --force --deep --sign - $APP
codesign --verify --deep --strict $APP

# El paquete tiene que ANDAR: se arranca y se mira que dibuja. Un .app que no
# arranca (o que arranca sin Vulkan) es peor que no empaquetar nada.
echo "[8/8] Comprobación: el paquete arranca y dibuja"
CHECK=$(mktemp -d)
if QT_QPA_PLATFORM=offscreen "$APP/Contents/MacOS/Deathcore Studio" \
        --capture "$CHECK/f.png" --capture-after 2500 >"$CHECK/log.txt" 2>&1 && [[ -s $CHECK/f.png ]]; then
    if grep -q "Vulkan listo" "$CHECK/log.txt"; then
        echo "  ✓ el paquete arranca, encuentra MoltenVK y dibuja"
    else
        echo "  ✗ el paquete arranca pero NO encuentra Vulkan:"
        grep -iE "vulkan|moltenvk" "$CHECK/log.txt" | head -5
        exit 1
    fi
else
    echo "  ✗ el paquete no arranca o no dibuja:"
    tail -12 "$CHECK/log.txt"
    exit 1
fi
rm -rf "$CHECK"

echo "✓ $APP ($(du -sh $APP | cut -f1))"

if [[ ${1:-} == --dmg ]]; then
    DMG=$DIST/DeathcoreStudio-$(defaults read $APP/Contents/Info.plist CFBundleShortVersionString).dmg
    rm -f $DMG
    hdiutil create -volname "Deathcore Studio" -srcfolder $APP -ov -format UDZO $DMG >/dev/null
    echo "✓ $DMG"
fi

# Distribución pública (requiere cuenta Apple Developer):
#   codesign --force --deep --options runtime --timestamp --sign "Developer ID Application: …" "$APP"
#   xcrun notarytool submit "$DMG" --keychain-profile <perfil> --wait
#   xcrun stapler staple "$DMG"
