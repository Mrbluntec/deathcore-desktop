# Oferta de código fuente · FFmpeg (LGPL §6)

Este documento es la oferta de código fuente exigida por el artículo 6 de la
GNU Lesser General Public License v2.1 para el componente de FFmpeg que
Deathcore Studio distribuye enlazado dinámicamente.

## Componente cubierto

FFmpeg 8.1.2, compilado por este proyecto a partir del código fuente oficial
de upstream, sin ningún componente de GPL (sin libx264, sin libx265, sin
libpostproc con partes GPL): tools/build_ffmpeg_lgpl.sh.

## Código fuente completo

El código fuente completo de FFmpeg 8.1.2, en la forma en que se usa aquí
(incluidos los archivos de configuración, los parches que aplican este
proyecto y las instrucciones de compilación), se puede obtener:

- **Desde el propio paquete**: la copia de los fuentes que usa la
  compilación está en `third_party/src/ffmpeg-<versión>/` dentro del árbol de
  fuentes del proyecto, y el script
  `tools/build_ffmpeg_lgpl.sh` la reconstruye entera.
- **Desde upstream**: <https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz>
  (firma y sumas de verificación en <https://ffmpeg.org/releases/>).

## Biblioteca con la que se enlaza

Los archivos `libav*.dylib` que se distribuyen son los mismos que FFmpeg
publica, recompilados por este proyecto. Al ser bibliotecas compartidas
(§4), cualquier usuario puede sustituirlas por las suyas.

## Licencia

- Licencia LGPL v2.1 o posterior (texto completo en `COPYING.LGPLv2.1`).
- La LGPL exige ofrecer el código fuente del componente y los cambios sobre
  él. Este proyecto no modifica el código de FFmpeg: compila el original sin
  cambios, salvo los indicadores de configuración que se ven en
  `tools/build_ffmpeg_lgpl.sh`.

Para cualquier duda sobre esta oferta: el archivo de contacto del proyecto.
