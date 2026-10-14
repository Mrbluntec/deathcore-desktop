#!/bin/zsh
# Deathcore Studio · FFmpeg LGPL 2.1 para distribuir con código cerrado.
#
# Sin --enable-gpl ni --enable-nonfree: no entran x264, x265 ni nada GPL.
# H.264/HEVC se codifican por hardware (VideoToolbox en Mac; NVENC, QSV, AMF y
# Media Foundation en Windows), y AAC con AudioToolbox o el codificador nativo.
# Bibliotecas compartidas (.dylib/.dll): la LGPL exige que el usuario pueda
# sustituirlas; se copian dentro del paquete de la app.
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
./configure \
  --prefix=$OUT \
  --enable-shared --disable-static \
  --disable-programs --disable-doc --disable-debug \
  --disable-gpl --disable-nonfree \
  --enable-videotoolbox --enable-audiotoolbox \
  --enable-pic \
  --install-name-dir=@rpath \
  --extra-cflags="-mmacosx-version-min=13.0" --extra-ldflags="-mmacosx-version-min=13.0"
make -j$(sysctl -n hw.ncpu)
make install
echo "FFmpeg $VER LGPL en $OUT"
grep -E "^(FFMPEG_)?LICENSE|license" $OUT/lib/pkgconfig/libavcodec.pc 2>/dev/null || true
