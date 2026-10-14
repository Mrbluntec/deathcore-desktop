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
ROOT=${0:A:h:h}
BUILD=$ROOT/build
DIST=$ROOT/dist
APP_NAME="Deathcore Studio.app"
SRC_APP=$BUILD/app/studio/$APP_NAME
APP=$DIST/$APP_NAME
MVK_PREFIX=$(brew --prefix molten-vk)

echo "[1/6] Compilando dcore_studio…"
cmake --build $BUILD --target dcore_studio -j $(sysctl -n hw.ncpu)

echo "[2/6] Copiando el paquete a dist/…"
rm -rf $APP && mkdir -p $DIST
ditto $SRC_APP $APP

echo "[3/6] Shaders → Contents/Resources/shaders"
mkdir -p $APP/Contents/Resources
rsync -a --exclude .DS_Store $ROOT/assets/shaders/ $APP/Contents/Resources/shaders/

echo "[4/6] MoltenVK + manifiesto ICD"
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

echo "[5/6] macdeployqt (Qt, plugins QML, cargador de Vulkan)…"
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

echo "[6/6] Comprobación y firma ad-hoc"
bad=0
while IFS= read -r f; do
    if otool -L "$f" 2>/dev/null | tail -n +2 | grep -q "/opt/homebrew\|/usr/local"; then
        echo "  ✗ depende de fuera del paquete: ${f#$APP/}"
        otool -L "$f" | grep "/opt/homebrew\|/usr/local" | sed 's/^/      /'
        bad=1
    fi
done < <(find $APP -type f \( -name "*.dylib" -o -perm -u+x \) -exec sh -c 'file "$1" | grep -q Mach-O && echo "$1"' _ {} \;)
[[ $bad == 0 ]] || { echo "El paquete no es autónomo."; exit 1; }
codesign --force --deep --sign - $APP
codesign --verify --deep --strict $APP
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
