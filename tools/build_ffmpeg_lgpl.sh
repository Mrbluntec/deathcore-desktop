#!/bin/zsh
# Deathcore Studio · FFmpeg LGPL 2.1 para distribuir con código cerrado.
#
# Sin --enable-gpl ni --enable-nonfree: no entran x264, x265 ni nada GPL.
# H.264/HEVC se codifican por hardware (VideoToolbox en Mac; NVENC, QSV, AMF y
# Media Foundation en Windows), y AAC con AudioToolbox o el codificador nativo.
# Bibliotecas compartidas (.dylib/.dll): la LGPL exige que el usuario pueda
# sustituirlas; se copian dentro del paquete de la app.
#
# MP3 (audio solo): entra LAME con --enable-libmp3lame. LAME es LGPL-2.0, NO
# GPL: el build sigue siendo LGPL y --enable-gpl no se toca. Sin LAME el
# exportador no puede codificar MP3 (el WAV no lo necesita), así que el guion
# avisa de qué instalar antes de compilar: `brew install lame`.
#
# LAME se enlaza DINÁMICO (como el resto), pero su .dylib se copia al
# directorio de salida con el id @rpath: así el paquete .app no depende de
# Homebrew (que es donde vive LAME) y el usuario puede sustituirlo, como
# exige la LGPL. Lo mismo con su dependencia (mpg123).
#
#   tools/build_ffmpeg_lgpl.sh [versión]      → third_party/ffmpeg-lgpl/
#
# Windows (MSYS2 + MSVC o MinGW): mismas opciones, cambiando
#   --enable-videotoolbox --enable-audiotoolbox
# por
#   --enable-mediafoundation --enable-d3d11va --enable-dxva2 --enable-ffnvcodec --enable-nvenc --enable-amf
# (nv-codec-headers y AMF son cabeceras MIT: compatibles con LGPL).
set -e
VER=${1:-8.1.2}
ROOT=${0:A:h:h}
SRC=$ROOT/third_party/src/ffmpeg-$VER
OUT=$ROOT/third_party/ffmpeg-lgpl
mkdir -p $ROOT/third_party/src
cd $ROOT/third_party/src
[[ -d ffmpeg-$VER ]] || { curl -sSfLO https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz && tar xf ffmpeg-$VER.tar.xz; }
cd $SRC

# ── LAME: el codificador MP3 ───────────────────────────────────────────────
# Sin él no hay MP3 (el WAV no lo necesita). Se busca en los sitios donde lo
# deja Homebrew y en los habituales del sistema; si no está, se dice qué
# instalar en lugar de dejar que configure muera con su error.
LAME=""
BREW_LAME=$(brew --prefix lame 2>/dev/null || true)
for cand in ${BREW_LAME:+"$BREW_LAME"} \
            /opt/homebrew/opt/lame /usr/local/opt/lame /opt/local/opt/lame \
            /usr/local /usr; do
  [[ -n $cand ]] || continue
  if [[ -f $cand/include/lame/lame.h ]] && ls $cand/lib/libmp3lame*.dylib(N) >/dev/null 2>&1; then
    LAME=$cand
    break
  fi
done
if [[ -z $LAME ]]; then
  echo "FALTA LAME: es el codificador MP3 (LGPL-2.0) y este build lo necesita." >&2
  echo "  instálalo con:  brew install lame" >&2
  echo "  (el WAV y el video no lo necesitan: solo el MP3)." >&2
  exit 1
fi
LAME_LIB=$(ls $LAME/lib/libmp3lame.*.dylib(N) 2>/dev/null | head -1)
if [[ -z $LAME_LIB ]]; then LAME_LIB=$LAME/lib/libmp3lame.dylib; fi
LAME_ID=$(otool -D $LAME_LIB | tail -1 | sed 's/^[[:space:]]*//')

./configure \
  --prefix=$OUT \
  --enable-shared --disable-static \
  --disable-programs --disable-doc --disable-debug \
  --disable-gpl --disable-nonfree \
  --enable-videotoolbox --enable-audiotoolbox \
  --enable-libmp3lame \
  --enable-pic \
  --install-name-dir=@rpath \
  --extra-cflags="-I$LAME/include -mmacosx-version-min=13.0" \
  --extra-ldflags="-L$LAME/lib -mmacosx-version-min=13.0"
make -j$(sysctl -n hw.ncpu)
make install

# ── LAME dentro del paquete: id @rpath y sin rutas de Homebrew ─────────────
# La LGPL pide que el usuario pueda SUSTITUIR la biblioteca: por eso viaja
# como .dylib aparte, con el id @rpath (como las de FFmpeg). Si se dejara
# apuntando a /opt/homebrew, el .app solo arrancaría en un Mac con Homebrew.
LAME_OUT=$OUT/lib
mkdir -p $LAME_OUT
cp -f $LAME_LIB $LAME_OUT/$(basename $LAME_LIB)
chmod u+w $LAME_OUT/$(basename $LAME_LIB)
install_name_tool -id @rpath/$(basename $LAME_LIB) $LAME_OUT/$(basename $LAME_LIB) 2>/dev/null || true
# Sus propias dependencias (mpg123, que Homebrew le pone) también viajan con
# id @rpath, y con @loader_path para encontrarse a sí mismas.
for dep in $(otool -L $LAME_OUT/$(basename $LAME_LIB) | tail -n +2 | awk '{print $1}'); do
  [[ $dep == /opt/homebrew/* || $dep == /usr/local/* ]] || continue
  [[ -f $dep ]] || continue
  base=$(basename $dep)
  cp -f $dep $LAME_OUT/$base
  chmod u+w $LAME_OUT/$base
  install_name_tool -id @rpath/$base $LAME_OUT/$base 2>/dev/null || true
  install_name_tool -change $dep @rpath/$base $LAME_OUT/$(basename $LAME_LIB) 2>/dev/null || true
done
install_name_tool -add_rpath @loader_path $LAME_OUT/$(basename $LAME_LIB) 2>/dev/null || true
# Y la referencia de libavcodec pasa de la ruta de Homebrew a @rpath.
for ff in $LAME_OUT/libavcodec*.dylib(N); do
  [[ -f $ff ]] || continue
  install_name_tool -change $LAME_ID @rpath/$(basename $LAME_LIB) $ff 2>/dev/null || true
done
# install_name_tool INVALIDA la firma: sin resignar, macOS mata el proceso al
# cargarlas ("Code Signature Invalid"). Firma ad-hoc, como el resto del paquete.
for lib in $LAME_OUT/libmp3lame*.dylib(N) $LAME_OUT/libmpg123*.dylib(N) $LAME_OUT/libavcodec*.dylib(N); do
  [[ -f $lib ]] || continue
  codesign --force --sign - $lib 2>/dev/null || true
done

echo "FFmpeg $VER LGPL en $OUT"
grep -E "^(FFMPEG_)?LICENSE|license" $OUT/lib/pkgconfig/libavcodec.pc 2>/dev/null || true
if grep -q "define CONFIG_LIBMP3LAME 1" $SRC/config.h; then
  echo "  codificador MP3: libmp3lame ✓ (LAME $LAME)"
else
  echo "  AVISO: el FFmpeg se compiló SIN libmp3lame: el MP3 no se podrá exportar." >&2
  exit 1
fi
