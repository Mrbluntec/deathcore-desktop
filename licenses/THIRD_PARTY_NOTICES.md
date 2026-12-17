# Avisos de terceros · Deathcore Studio

Este documento es el inventario de todo el material de terceros que se
distribuye dentro de la aplicación. Va incluido en el paquete
(`Contents/Resources/licenses/`) porque la licencia de FFmpeg (LGPL) y la de
Qt (LGPLv3) obligan a acompañar el binario con sus textos.

Fecha: 20 de octubre de 2026.

| Componente | Versión | Licencia | Dónde está |
|---|---|---|---|
| FFmpeg | 8.1.2 (compilación propia, sin x264/x265: solo LGPL) | LGPL v2.1 o posterior | `Contents/Frameworks/libav*.dylib` |
| LAME | 4.0 (codificador MP3) | LGPL v2.0 o posterior | `Contents/Frameworks/libmp3lame.0.dylib` |
| mpg123 | (dependencia de LAME) | LGPL v2.1 | `Contents/Frameworks/libmpg123.0.dylib` |
| Qt 6 | 6.11.2 | LGPL v3 | `Contents/Frameworks/Qt*.framework` |
| MoltenVK | (con Vulkan) | Apache-2.0 | `Contents/Frameworks/libMoltenVK.dylib` |
| Cabeceras Vulkan | 1.3.290 | Apache-2.0 / MIT | solo en el código fuente |
| Manrope | variable | SIL OFL 1.1 | `Contents/Resources/fonts/` |
| IBM Plex Mono | — | SIL OFL 1.1 | `Contents/Resources/fonts/` |
| EffectCraft (algoritmos portados) | ver `EFFECTCRAFT_FILMCRAFT.md` | MIT o Apache-2.0 | compilado dentro del binario |
| FilmCraft (algoritmos portados) | ver `EFFECTCRAFT_FILMCRAFT.md` | MIT o Apache-2.0 | compilado dentro del binario |
| Vosk (motor de voz de la transcripción) | 0.3.42/0.3.45 | Apache-2.0 | NO se distribuye: la app la baja al usarla (ver `VOSK.md`) |

## FFmpeg

Se distribuye una compilación propia de FFmpeg sin ninguna parte de GPL
(tools/build_ffmpeg_lgpl.sh: `--disable-gpl --disable-nonfree`, sin
libx264/libx265). Solo se enlaza con bibliotecas del sistema.

- Licencia: GNU Lesser General Public License v2.1 o posterior. El texto
  completo está en `COPYING.LGPLv2.1`.
- §4: las bibliotecas de FFmpeg se distribuyen como compartidas, de modo que
  el usuario puede sustituirlas por su propia versión. Los archivos van en
  `Contents/Frameworks/` y se pueden reemplazar.
- §6: la oferta de código fuente está en `SOURCE_OFFER.md`.

## LAME (el codificador MP3) y mpg123

FFmpeg se compila aquí con `--enable-libmp3lame`: el exportador de audio
produce MP3 (además de WAV) y para eso necesita un codificador MPEG-1
Layer III. LAME es LGPL-2.0 (NO es GPL), así que entra en la compilación LGPL
sin tocar `--enable-gpl`.

- Licencia: GNU Lesser General Public License v2.0 o posterior (LAME) y v2.1
  (mpg123, que es la biblioteca de la que LAME depende para leer MP3). El texto
  de la LGPL v2.0 que acompaña a LAME va en `COPYING.LAME.LGPLv2.0`; el de la
  v2.1 (FFmpeg y mpg123) en `COPYING.LGPLv2.1`.
- §4: ambas se distribuyen ENLAZADAS DINÁMICAMENTE y como archivos aparte
  (`Contents/Frameworks/libmp3lame.0.dylib` y `libmpg123.0.dylib`), de modo
  que el usuario puede sustituirlas por su propia versión; nada de este
  proyecto las modifica.
- Código fuente: LAME 4.0 en <https://lame.sourceforge.io/> (el tarball está
  en <https://downloads.sourceforge.net/project/lame/lame/3.100/> y en
  <https://sourceforge.net/projects/lame/files/lame/3.100/lame-3.100.tar.gz/>)
  y mpg123 en <https://www.mpg123.de/>. Para recompilar la biblioteca con la
  LGPL, el mismo camino que el resto: `tools/build_ffmpeg_lgpl.sh` (necesita
  LAME instalado: `brew install lame`).
- En Windows, el FFmpeg que se usa es un binario precompilado (BtbN, LGPL): si
  no trae `libmp3lame` ni `shine`, el MP3 no se puede exportar (el WAV y el
  video, sí) y el propio exportador lo dice.

## Qt 6

- Licencia: GNU Lesser General Public License v3. Se distribuye enlazado
  dinámicamente; la aplicación no modifica Qt.
- Los textos de licencia de Qt y de sus módulos vienen dentro de cada
  framework, en `Contents/Frameworks/Qt*.framework/Versions/A/Resources/`.

## Microsoft Visual C++ Runtime (solo Windows)

- El paquete de Windows incluye junto al ejecutable las DLL del runtime de C++
  de Microsoft (`vcruntime140*.dll`, `msvcp140*.dll`, `concrt140.dll`,
  `vccorlib140.dll`), redistribuibles según los términos de «Distributable
  Code» de Visual Studio (`redist.txt`). No se modifican.

## MoltenVK

- Licencia: Apache License 2.0. El texto está en el propio repositorio de
  MoltenVK (`LICENSE.txt` dentro de la distribución de Vulkan SDK).

## Tipografías

- Manrope e IBM Plex Mono: SIL Open Font License 1.1. Los textos de la OFL
  están en `app/studio/fonts/`.

## EffectCraft y FilmCraft

Partes del código son portes a C++ (y a shaders) de algoritmos de EffectCraft
y FilmCraft, © 2026 ArtCraft Team y sus colaboradores, con licencia MIT o
Apache-2.0 a elección. Se usa la MIT: su texto, la lista de lo portado y el
commit de origen están en `EFFECTCRAFT_FILMCRAFT.md`.

## Código fuente

- Deathcore Studio se distribuye bajo **GNU Affero General Public License v3.0 (AGPL-3.0)** (véase [`LICENSE`](../LICENSE) en la raíz del repositorio).
  El código de terceros listado arriba conserva sus respectivas licencias compatibles.
