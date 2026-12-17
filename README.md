<p align="center">
  <img src="docs/icon.png" alt="Deathcore Studio" width="112" height="112" />
</p>

<h1 align="center">Deathcore Studio · Escritorio</h1>

<p align="center">
  Editor de video y motion graphics nativo en C++20, Vulkan y Qt Quick 6 para <strong>macOS (Apple Silicon)</strong> y <strong>Windows x64</strong> · Licencia <strong>GNU AGPL-3.0</strong>.
</p>

<p align="center">
  <img src="docs/screenshot.png" alt="Captura de Deathcore Studio" width="100%" />
</p>

Versión de escritorio de Deathcore Studio para **macOS (Apple Silicon, M1 a M5)** y
**Windows**. Parte de una copia del núcleo C++ de `DeathcoreAndroid/native`, tomada el
5 de octubre de 2026. La aplicación de Android no se toca desde aquí.

## Estado verificado (30 oct 2026)

El inventario completo, fase por fase y **comprobado en el código** (no en la
memoria de nadie), está en [`ESTADO.md`](ESTADO.md) ✓. En corto:

| Qué | Estado |
|---|---|
| Suites de prueba | **38/38 en verde** (`DCORE_REQUIRE_GPU=1 ctest --test-dir build --output-on-failure`) |
| Regresión visual | **120 casos** con hash exacto de píxeles (`bash tools/golden.sh`) |
| Catálogo | **96 efectos** (55 del catálogo + 24 *looks* + 16 del pack + las ruedas de color) |
| 3D | capas, cámara 3D, luz puntual, profundidad de campo y proyección perspectiva exacta ✓ |
| Máscaras | vectoriales, **en la GPU**, y varias por capa ✓ |
| Trackers | el de un punto ✓ (núcleo puro: pirámide, correlación y seguimiento) |
| Audio | mezcla, EQ, sidechain, sonoridad EBU R128 y multicanal BS.775 ✓ |
| Interfaz | Qt Quick 6 con el inspector **por pestañas** ✓; servidor MCP ✓; exportación a Lottie ✓ |
| CI | macOS, núcleo en Linux y Windows, app en Windows ✓ (en `continue-on-error`) |

Lo que falta, por dependencia: los grupos de formas en el editor (2.1), la
**fusión 3D**, el tracker planar y la rotoscopia, la **copia cero** del
decodificador a la GPU, el preview sin copia a la CPU, el **fotograma en
vuelo**, los efectos que faltan (*animate* ✗, las partículas ✗), el onboarding
interactivo y la app completa en Windows. El inventario completo, fase por
fase, está en **[ESTADO.md](ESTADO.md)** ✓.


## Instalar (macOS, Apple Silicon)

La app empaquetada se publica como **release** de GitHub: el `.dmg` lleva
dentro la app, Qt, MoltenVK con su manifiesto ICD y los shaders SPIR-V — no
necesita Homebrew ni Qt instalados en la máquina.

**1. Descargar** el `.dmg` desde la pestaña *Releases* del repositorio.

**2. Montar** la imagen (se abre sola al descargarla):

```bash
hdiutil attach ~/Downloads/DeathcoreStudio-0.2.0.dmg
```

**3. Instalar**: arrastrar **Deathcore Studio.app** sobre **Aplicaciones**.

**4. Abrir la primera vez.** El paquete va firmado *ad-hoc* (sin cuenta de
Apple Developer), así que Gatekeeper lo marca como aplicación no verificada.
La forma limpia es quitar la cuarentena:

```bash
xattr -dr com.apple.quarantine "/Applications/Deathcore Studio.app"
```

Y si aun así macOS se resiste, botón derecho sobre la app → **Abrir** →
**Abrir** (sólo esta vez). Quitar la cuarentena exige permiso de
administrador: `sudo xattr -dr com.apple.quarantine …`.

**5. Comprobar que arranca.** Al abrirla debe verse el visor con la escena de
ejemplo. Si la app no encuentra Vulkan, el registro (⌥⌘L en el editor, o el
botón del registro en la barra) lo dice; el paquete ya incluye MoltenVK, así
que no debería hacer falta instalar nada.

> El `.dmg` de la release está **sin notarizar**: para distribuirlo fuera de
> esta máquina hace falta una cuenta de Apple Developer y firmar con
> *Developer ID* (los pasos están al final de `tools/package_macos.sh`).

Para compilarlo desde el código, ver [Compilar y probar en el Mac](#compilar-y-probar-en-el-mac).


## Compilar y probar en el Mac

Una sola vez, instalar las herramientas (Xcode Command Line Tools ya instaladas):

```
brew install cmake ffmpeg vulkan-headers vulkan-loader vulkan-tools vulkan-validationlayers molten-vk glfw
```

Compilar y pasar las pruebas:

```
cmake -S . -B build
cmake --build build -j 8
ctest --test-dir build --output-on-failure
```

Resultado esperado: `100% tests passed, 0 tests failed out of 38` (núcleo 122, JSON 43,
pool de hilos 8, edición 198, transformación 3D, tracker de un punto (39 comprobaciones),
historial temporal de fotogramas,
rasterizado de caminos en GPU, lector de video 1777, un fotograma real dibujado en la
GPU con las capas de validación, la paridad de 32 modos de fusión con el shader real,
el DSP de audio, sonoridad EBU R128 (28 comprobaciones), sidechain por pista y por clip
(8 comprobaciones), el Lottie (exportar e importar), los subtítulos SRT/WebVTT, la
interfaz por `--action`, el protocolo MCP, las traducciones y 118 casos de regresión
golden; recuentos del 27 oct 2026).

Abrir la ventana de vista previa (Espacio pausa, ← → mueven medio segundo, Esc sale):

```
DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib ./build/dcore_preview --effect glow
```

Reproducir un video propio en la ventana (se adapta a su tamaño y giro):

```
DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib ./build/dcore_preview --video ~/Movies/clip.mp4 --effect glow
```

Medir si un video se reproduce en tiempo real, sin abrir ventana:

```
DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib ./build/dcore_render_still --video ~/Movies/clip.mp4 --bench 5
```

Dibujar un fotograma a un archivo, o uno por cada efecto del catálogo:

```
DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib ./build/dcore_render_still --out foto.png --effect sepia
DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib ./build/dcore_render_still --sweep carpeta/
./build/dcore_render_still --list-effects
```

`DYLD_FALLBACK_LIBRARY_PATH` solo hace falta para que carguen las capas de validación
de Homebrew; sin ella los programas funcionan igual y avisan de que la validación no
está activa. Para saltarla a propósito: `--no-validation`.

### Empaquetar el instalador (macOS)

```
BUILD="$PWD/build" zsh tools/package_macos.sh --dmg
```

Deja `dist/Deathcore Studio.app` y `dist/DeathcoreStudio-0.2.0.dmg`. El script
mete dentro Qt y sus plugins QML (`macdeployqt`), MoltenVK con su manifiesto
ICD y los shaders SPIR-V; quita el backend GPL de Qt Multimedia (la app sólo
usa AVFoundation), borra los RPATH absolutos de Homebrew, firma *ad-hoc* y
**arranca el paquete para comprobar que dibuja y encuentra Vulkan** antes de
darse por bueno. `BUILD` admite el entorno para empaquetar un árbol de
compilación concreto: si se deja sin poner, usa `build/` — que en este
repositorio puede ser un fantasma de otra ruta.

### Qué está comprobado y dónde

| Qué | Dónde | Resultado (7 oct 2026) |
|---|---|---|
| Núcleo, 122 comprobaciones | Mac M3 Pro, Apple clang 21, también con AddressSanitizer + UBSan | 0 fallos, 0 avisos de compilación |
| Núcleo | Linux, g++ 11 y 13, clang 18 (libstdc++ y libc++) | 0 fallos |
| Dibujo: los 77 efectos de clip del catálogo, uno por uno | Mac M3 Pro, MoltenVK 1.4.2 | 81 dibujan, 0 avisos de validación |
| Ventana de vista previa a 1920×1080 | Mac M3 Pro | 1500 de 1500 fotogramas presentados, ~119 por segundo, 0 avisos |
| Lector de video: mismo fotograma de corrido que saltando, hardware y software | Mac M3 Pro, FFmpeg 8.1 | 4 modos, todas las comprobaciones bien |
| Fotograma exacto frente a ffmpeg (H.264 1080p, HEVC 4K, video girado 90°) | Mac M3 Pro | Con color por CPU: idéntico bit a bit. Con color por GPU: mismos colores en zonas lisas, ~31 dB de diferencia en bordes de color por la forma de interpolar el color (ver abajo) |
| Velocidad sin ventana, H.264 1080p30 | Mac M3 Pro | 66 fotogramas por segundo: tiempo real sobrado |
| Velocidad sin ventana, HEVC 4K60, color por GPU | Mac M3 Pro | 108 por segundo (con color por CPU solo 27) |
| HEVC 4K60 + glow + capa, lienzo 4K completo | Mac M3 Pro | 54,5 por segundo: **no llega a 60** |

**No se ha compilado en Windows.** Tampoco en otros Mac (M1, M2, M4, M5); todos
comparten arquitectura con el M3 probado, pero no es lo mismo que haberlo ejecutado.

### La CI y la GPU

El flujo de GitHub (`.github/workflows/ci-*.yml`: un archivo por plataforma, ver `docs/PARIDAD.md`) tiene cinco trabajos: la **app en
macOS** ✓, el **núcleo solo en Windows** ✓, la **app completa en Windows** ✓ (aún
`continue-on-error` ✓) y el **núcleo sin GPU** en Linux ✓ (la garantía de que el
motor se puede probar en cualquier máquina ✓, sin Vulkan ✓).

**Lo que la CI no comprueba: ni un píxel.** Los runners de GitHub no tienen GPU
→ las pruebas de dibujo (el golden ✓, el *smoke* de render ✓, los caminos ✓ y la
fusión ✓) salen **OMITIDAS**, nunca aprobadas: `tests/gpu_skip.h` ✓ devuelve el
código 77 ✓ y CTest lo marca como omitido ✓. Sin `DCORE_REQUIRE_GPU=1` ✓, un
resultado verde no significa que se haya dibujado nada ✓. La regresión golden
(118 casos ✓) solo se ejecuta **en una máquina con Vulkan** ✓ — hoy, la de
desarrollo ✓.

Las dos formas de cerrarlo:

1. **Un runner propio de macOS** (el Mac del usuario ✓, con GPU ✓) que recoja el
   trabajo de golden ✓ y de dibujo ✓. Ya está preparado ✓: el trabajo
   `ci_gpu.yml` ✓ espera un runner etiquetado `gpu` ✓ (y se puede lanzar a
   mano ✓ o de madrugada ✓), y `tools/ci_gpu.sh` ✓ es lo que ejecuta ✓ — las
   mismas comprobaciones que la CI normal ✓ pero con `DCORE_REQUIRE_GPU=1` ✓,
   que es lo que convierte "no hay Vulkan" en un fallo ✓ en lugar de una
   omisión silenciosa ✓. El resto de los trabajos sigue en los runners de
   GitHub ✓.
   Para activarlo: *Settings → Actions → Runners → New self-hosted runner* ✓
   (macOS ✓, arm64 ✓), registrarlo con el comando que da la página ✓ y
   etiquetarlo `gpu` ✓.
2. **Arreglar la cuenta** ✓: si el pago de los minutos falla o el límite de gasto
   está excedido ✓, GitHub no arranca **ningún** trabajo ✓ (ni para confirmar que
   el código compila ✓) — el aviso aparece en la página de la acción ✓.

Mientras tanto, lo mismo se puede correr en local ✓:

```
bash tools/ci_gpu.sh
```

Compila ✓, comprueba las capas ✓, pasa las 26 suites con la GPU exigida ✓, la
regresión golden ✓ y que los shaders compilados estén al día ✓ — y sale con
código 1 si algo falla ✓.

Mientras tanto, la comprobación real es la de la máquina: `ctest` ✓ + `golden.sh` ✓
+ `check_layers.py` ✓ (ver arriba ✓).

Dos detalles de la CI que ya están resueltos y conviene no volver a tocar:

- La imagen `macos-14` **ya no se aprovisiona** ✗ → el trabajo corre en `macos-15` ✓.
- **Qt 6.12 rompe el build** ✗: su `qmlcachegen` se cuelga al generar la caché de
  QML ✗. Por eso la versión se fija con `aqtinstall` ✓ (`6.11.2` ✓, la misma que
  usan las máquinas de desarrollo ✓) en lugar de la de Homebrew ✓.

## Qué hay en cada carpeta

| Carpeta | Contenido | ¿Se compila ya? |
|---|---|---|
| `core/timeline`, `core/serialize`, `core/resilience`, `core/presets`, `core/time` | Línea de tiempo, JSON, proyecto, deshacer | Sí |
| `core/tracking` | El tracker de un punto: la imagen en gris, su pirámide, la correlación normalizada y el seguimiento | Sí: es núcleo puro (sin GPU ni plataforma) ✓ |
| `core/audio` | Mezclador de audio | Sí: el decodificador de escritorio (platform/desktop) |
| `engine/edit_session` | Motor de edición (deshacer, gestos) | Sí |
| `engine/engine.*` | Motor de Android, copiado | No: excluido del build (ver más abajo) |
| `render/vk`, `render/effects`, `render/frame_renderer.*` | Composición y efectos Vulkan | Sí |
| `shaders`, `assets/shaders` | Shaders en GLSL y ya compilados a SPIR-V | Se usan tal cual |
| `platform/shim` | Sustitutos de cabeceras de Android (registro de mensajes, lectura de recursos) | Sí |
| `platform/desktop` | Lector de video (FFmpeg), subir y leer imágenes de la GPU, PNG, mini-motor de dibujo y escena de demostración | Sí |
| `tools` | `dcore_render_still`: dibuja a un archivo sin abrir ventana | Sí |
| `app` | `dcore_preview`: ventana de vista previa (GLFW) | Sí |
| `platform/null` | "GPU nula" para las pruebas | Sí (solo en pruebas) |
| `tests` | Pruebas del núcleo | Sí |
| `third_party/vulkan-headers` | Cabeceras de Vulkan 1.3.290 (Apache-2.0 / MIT) | Solo cabeceras |

No se copiaron `media/android` (MediaCodec), `jni` (puente con Java), `render/export`
(codificador de Android) ni `crash`: se reescriben para escritorio.

## Diferencias con DeathcoreAndroid

Todo lo demás es idéntico al original. Para comparar: `diff -r ../DeathcoreAndroid/native .`

1. `render/vk/effect_node.cpp` se partió en dos. La mitad que no llama a Vulkan
   (clonar, parámetros) pasó a `render/vk/effect_node_data.cpp`, sin cambiar el código.
   Así la línea de tiempo se puede compilar y probar sin GPU.
2. `render/vk/vk_dynamic.h/.cpp`: la carga manual de funciones Vulkan 1.3 queda solo
   para Android (`#if defined(__ANDROID__)`); en escritorio no hace falta.
3. `core/serialize/json.h`: `Value` tiene un constructor declarado a mano. Sin él no
   compila fuera de libc++.
4. `render/vk/vulkan_context.*`: rama de escritorio para crear la instancia y el
   dispositivo (MoltenVK, capas de validación, extensiones de ventana). La rama de
   Android queda intacta detrás de `#if defined(__ANDROID__)`.
5. `render/vk/preview_surface.*`: en escritorio recibe la superficie de la ventana y
   elige el formato que ofrezca el sistema (en Mac, BGRA).
6. `render/frame_renderer.*`: las imágenes intermedias se crean también con uso
   `TRANSFER_DST` (ver «Fallos encontrados» abajo) y se declara `AHardwareBuffer`.
7. `render/effects/effect_registry.h`: función `names()` para listar el catálogo.
8. Archivos nuevos: `platform/`, `tools/`, `app/`, `tests/`, `CMakeLists.txt`, `third_party/`.

## Fallos encontrados al portar (afectan también a Android)

- **Copia de emergencia de efectos inválida.** Cuando un efecto no puede dibujar (LUT
  sin imagen cargada, programa que no compiló, descriptores agotados), el motor copia
  la imagen de entrada a la de salida. Las imágenes intermedias no se creaban con
  permiso de escritura por copia (`TRANSFER_DST`), así que esa copia era inválida para
  Vulkan. En Android nadie lo señalaba porque no hay capas de validación activas; el
  resultado dependía del controlador. Corregido aquí en `FrameRenderer::init`; la
  misma línea conviene llevarla a `DeathcoreAndroid`.

## Cómo lee video el escritorio

`platform/desktop/video_source.*` sustituye a MediaCodec. Decodifica con VideoToolbox en
Mac (D3D11 en Windows, sin probar) y cae a software si el hardware no acepta el archivo.
El video de 8 bits 4:2:0 de tamaño par (casi todo) llega a la GPU tal cual sale del
decodificador y la GPU convierte el color al muestrear, igual que en Android. Lo demás
(10 bits, 4:2:2, tamaños impares) se convierte en CPU: funciona, pero más lento.

- **Precisión del color.** En zonas de color liso, GPU y CPU dan los mismos valores.
  En bordes muy saturados la GPU interpola el color de forma algo distinta (≈31 dB
  frente a ffmpeg, la misma diferencia que hay entre dos modos de escalado del propio
  ffmpeg). Con `--cpu-color` se obtiene la conversión exacta de ffmpeg, más lenta.
- **Pendiente:** el video de 10 bits pasa por la vía lenta; aún no hay copia cero desde
  el decodificador (cada fotograma se copia una vez a memoria normal y otra a la GPU);
  el efecto a 4K completo no llega a 60 fotogramas.
  · El HDR (HLG/PQ) ya se ve bien: se lee la curva de transferencia de la pista,
    se deshace y se mapean los tonos (ver «PQ y HLG ya no se ven lavados»).
    Lo que sigue sin margen real es el espacio de trabajo de 8 bits.
  · La vista previa **ya baja de resolución** si no llega al ritmo (es adaptativa).
  · OJO con el pipeline: es SÍNCRONO (cada fotograma espera a que la GPU
    termine). Sustituir el `vkQueueWaitIdle` por un fence **sin rehacer el
    pipeline** es una regresión medida: 232 → 66 fps a 4K, porque la CPU
    devuelve antes y la GPU se queda esperando el semáforo del fotograma.
    Lo que hace falta es poner VARIOS fotogramas en vuelo, cada uno con su
    fence, no cambiar la espera.
- Los videos de prueba de las mediciones son sintéticos (`testsrc2` de ffmpeg). Con
  grabaciones reales de cámara el decodificado cuesta más; conviene medir con los suyos.

## Diferencias de plataforma a resolver

- **Siete modos de fusión por shader en Mac.** Superponer, Luz fuerte, Luz suave,
  Sobreexponer, Subexponer, Diferencia y Exclusión dependen de una extensión de Vulkan
  (`VK_EXT_blend_operation_advanced`) que MoltenVK no ofrece. En escritorio los dibuja
  `shaders/blend_composite.frag` (fórmulas W3C Compositing sobre premultiplicado),
  activado en `FrameRenderer::init` cuando falta la extensión. Normal, Sumar,
  Multiplicar, Pantalla, Oscurecer y Aclarar usan la mezcla fija de Vulkan.
  Falta una prueba automática que compare cada modo con su fórmula (fase 2).
- **Vulkan en Mac lo provee MoltenVK** (traduce a Metal). Al empaquetar la aplicación
  habrá que incluir su biblioteca dentro del `.app`.

## Qué cubren las pruebas

Insertar y cortar; cerrar espacio con todas las pistas sincronizadas; recortar el final
y cambiar velocidad arrastrando las demás pistas; keyframes que viajan con el clip;
intercambio de capas; deshacer y rehacer; copia profunda de efectos; guardar y abrir
proyecto (incluido el silencio por pista).

El dibujo se comprueba con `dcore_render_still`: cada efecto se dibuja sobre una carta
de ajuste con las capas de validación de Vulkan activas, y se mide que la imagen cambie.
Eso demuestra que el efecto compila y dibuja sin errores, no que el resultado sea
idéntico al de Android: la comparación visual es a ojo.

**Sí cubren** lo que vive en `engine/edit_session` (mover grupo de clips, reordenar
capas paso a paso, reanclaje de subtítulos al recortar): `dcore_edit_tests` lo
comprueba con 82 comprobaciones. Lo que NO se compila es `engine/engine.*`, el
motor de Android, que queda como referencia (ver «Diferencias con DeathcoreAndroid»).

## Comportamientos heredados a revisar en escritorio

- **Capas dentro de un tramo borrado** — RESUELTO y VERIFICADO (2026-10-13). Antes,
  al cerrar espacio, los subtítulos del tramo borrado se eliminaban pero una capa
  (video o imagen superpuesta) que vivía dentro de ese tramo se quedaba donde estaba y
  frenaba a las capas siguientes de su pista. Ahora `Timeline::removeClip` con ripple
  elimina de las OTRAS pistas de video cualquier clip que viva entero dentro del tramo
  borrado (mismo criterio que ya aplicaba a los subtítulos): se va con el metraje al
  que pertenecía y el corrimiento queda limpio. Primera versión del cambio tenía un
  bug descubierto por las propias pruebas (el barrido incluía la pista origen y era
  capaz de borrar al clip que acababa de correr al hueco); corregido excluyendo el
  origen. Pruebas: core_tests 111/0 y edit_tests 82/0 (compilados con g++ 11, sin GPU).
  La de «nunca monta clips» pasó a « la capa entera dentro del tramo se va con él».
- **Recortar el inicio de un clip** — RESUELTO y VERIFICADO (2026-10-13). Antes movía
  los clips ANTERIORES (comportamiento heredado de Android, documentado como raro).
  Ahora el recorte del borde izquierdo con ripple desplaza los clips POSTERIORES para
  cerrar el hueco y sincroniza el resto de pistas vía `rippleLinkedTracks`, como ya
  hacía el recorte derecho. Las expectativas de `dcore_edit_tests` y de los ripples
  de core_tests ya cubren el nuevo comportamiento (82/0 y 111/0).
- **Orden del mapa de fuentes en el archivo de proyecto.** Puede variar entre
  guardados sin que cambie el contenido.
- **FFmpeg.** Se desarrolla con el FFmpeg de Homebrew, que es variante GPL. El código
  usa solo la API estándar de FFmpeg, así que no hay que reescribir nada para cambiar
  de variante: la decisión es qué compilación de FFmpeg se empaqueta con la aplicación.
  Para venderla cerrada hace falta una compilación LGPL; para Windows, una propia.
  La compilación propia (`tools/build_ffmpeg_lgpl.sh`) lleva **LAME** (`--enable-libmp3lame`)
  para el MP3: LAME es LGPL-2.0, así que el build sigue siendo LGPL (no hace falta
  `--enable-gpl`). LAME es LGPL, no GPL: entra sin cambiar la variante de la licencia.

## Interfaz: Deathcore Studio (etapa 6, primera parte)

`app/studio/` — Qt Quick 6.5+ (probado con Qt 6.11.2 de Homebrew). Se construye solo si CMake encuentra Qt 6.
Ejecutable: `build/app/studio/Deathcore Studio.app` (macOS).

- Diseño según el lienzo aprobado: barra superior, biblioteca (medios y efectos), visor con transporte, inspector, línea de tiempo y barra de estado. Tokens en `Theme.qml`; tipografías Manrope e IBM Plex Mono (licencia OFL, en `fonts/`).
- El motor Vulkan vive en su propio hilo (`PreviewWorker`); la interfaz le habla por señales (`StudioController`, singleton `Studio` en QML). El fotograma se lee de la GPU y Qt lo vuelve a subir: provisional hasta la copia cero.
- Funciona: importar video (botón, ⌘I o arrastrar), aplicar y quitar efectos, mostrar u ocultar la capa, reproducir, pausar, saltar, fotograma a fotograma, arrastrar el cabezal, zoom de la línea de tiempo, seleccionar clips, atajos (Espacio, J/K/L, ← →, ⇧← ⇧→, Inicio/Fin, ⌘+ ⌘−, ⇧Z, ?).
- Edición (2026-10-10): `engine/edit_session.{h,cpp}` es la mitad de edición del Engine de Android, sin su mitad de medios: mismas operaciones y mismos clamps (cortar, recortar con ripple, mover sin solapar, cambiar de pista, mover grupo, duplicar, borrar con o sin cerrar hueco, efectos, velocidad, transiciones, visibilidad) sobre `core/timeline`. Diferencias con Android: los arrastres son un GESTO (un solo paso de deshacer que vuelve al estado de antes), una edición que no cambia nada no deja un paso de deshacer vacío (`SnapshotStore::editTrackedIf`), y los efectos se quitan por posición. Pruebas: `dcore_edit_tests` (82 comprobaciones).
- En la interfaz: importar varios videos (se añaden al final de la pista principal), doble clic en la biblioteca para añadir, arrastrar clips (con imán a bordes y cabezal), recortar por los bordes, llevar un clip a otra pista, herramienta de corte (C), **Ctrl+B** (corta donde está el cabezal como Premiere), **⌫** borra y cierra hueco (ripple), **⇧⌫** borra sin cerrar hueco, **Q/W** recortan borde izquierdo/derecho del clip hasta el cabezal, ⌘D duplicar, ⌘Z / ⇧⌘Z deshacer/rehacer, efectos sobre el clip seleccionado, velocidad y visibilidad en el inspector. Botones de «objetivo de pista» (número +1…) al lado de cada pista, como Premiere.
- (10 oct) Faltaban audio, exportar, guardar/abrir y miniaturas; todo se añadió después (ver abajo).
- Prueba sin ratón: `--action import:ruta --action seek:3 --action split:1 --action effect:4:sepia --action drag:x1:y1:x2:y2 --action undo …` (ver `main.cpp`).
- Opciones: `--video f.mp4 --effect nombre --seek s --play --capture ui.png --capture-after ms` (las capturas sin ventana: `QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software`).
- Medido en M3 Pro (vista previa 1280×720): HEVC 4K60 en reproducción 10,3 ms por fotograma; H.264 1080p + glow 10,4 ms.

- Inspector (2026-10-10): sección **Ajustes** del clip (posición X/Y en px del lienzo, escala %, rotación °, opacidad %) y parámetros de cada efecto, con keyframes: ◆ pone/quita una clave en el cabezal, ‹ › saltan entre claves, con la propiedad animada mover el valor crea clave (auto-clave), doble clic en el nombre = valor de fábrica, un arrastre = un paso de deshacer. Motor: `EditSession::setProperty/toggleKeyframe/resetProperty` (pruebas: 82 comprobaciones). Rangos de los parámetros de efecto deducidos del nombre y del valor de fábrica (el catálogo no declara límites).
- Miniaturas de efectos: el motor dibuja cada efecto sobre el clip seleccionado (o el del cabezal) en el instante del cabezal, de 3 en 3 entre fotogramas y nunca durante la reproducción; QML las lee de `image://fx/<efecto>`.
- Transiciones: un cuadrito en cada unión de dos clips pegados de la misma pista ("+" si está vacía, esmeralda si tiene transición). Clic → ventana con las 41 transiciones del motor (fundido y ramas 102–141 de `copy.frag`), cada miniatura es el cruce real entre esos dos clips a mitad de camino (`image://fx/tr_<tipo>`). Clic aplica (un paso de deshacer); duración 0,1–3 s, nunca más que el clip más corto; "Quitar" la elimina. La transición ocupa el final del primer clip y se ve como banda sobre él. Prueba: `--action trans:a:b:tipo:segundos`.
- Log: menú nativo de macOS Ventana › Log (⌥⌘L; en Windows Ctrl+Alt+L) o el indicador "Log" de la barra de estado, que cuenta avisos y errores no vistos. Una ventana aparte muestra en vivo lo que llega del motor (`__android_log_print`, con un gancho opcional en `platform/shim/android/log.h`), de Qt y QML, de FFmpeg (avisos y errores) y de la propia app (cada edición, medio, reproducción y aviso; un arrastre se anota una sola vez al soltar). Filtro por nivel y texto, seguir el final, copiar, limpiar. Cada sesión queda en `~/Library/Logs/Deathcore Studio/studio.log` (la anterior en `studio.anterior.log`); en Windows, en la carpeta de datos de la app. Código: `app/studio/app_log.*`, `LogWindow.qml`. Prueba: `--action log --capture-log png`.
- Tubería de decodificación (exclusiva de escritorio, `platform/desktop/decode_pipeline.*`): caché de fotogramas en RAM (1/8 de la memoria, entre 512 MB y 6 GB; 4,5 GB en un Mac de 36 GB) con expulsión del menos usado; hasta 4 lectores por archivo (dos clips del mismo video en puntos distintos ya no se pelean por un decodificador); 2-4 hilos de precarga que decodifican lo que viene (3 s por delante al reproducir, el principio del clip siguiente antes del corte, ±1 s en pausa y, con prioridad mínima, los clips enteros si caben en el 60 % de la caché). Todo fotograma decodificado se guarda, también los intermedios desde el fotograma clave: decisivo con videos de IA, que traen UN solo fotograma clave. Cada clip tiene su textura en la GPU. `VideoSource::frameAt` acepta un `FrameSink` para ofrecer los intermedios. Pruebas: `dcore_video_tests` compara bit a bit los fotogramas de la tubería (con precarga simultánea y con caché diminuta de 4 MB) con los del lector solo.
- Medido con los clips LTX de Miguel (1280×704, un fotograma clave en 169): antes, 270-450 ms por salto o al entrar en un clip cortado; ahora 0 fotogramas lentos en saltos aleatorios y al reproducir cruzando el corte (3 ms por fotograma). HEVC 4K60: reproducción sin fotogramas lentos.
- Exportar (etapa 5, `platform/desktop/exporter.*`): botón Exportar o Archivo › Exportar… (⌘E). MP4 H.264 o HEVC (etiqueta hvc1, la que exige QuickTime), 720p/1080p/4K, 24/25/30/60 fps, calidad normal/alta/máxima (bits por píxel 0,07/0,12/0,20; HEVC ×0,65), audio AAC 48 kHz estéreo (aac_at de AudioToolbox en Mac). **El H.264 y el HEVC se codifican en la GPU** (VideoToolbox ✓) y ahora también el **ProRes 422** (10 bits, por hardware ✓); el ProRes 4444 con alfa sigue por software ✗ (el codificador de Apple lo pide a través de un `CVPixelBuffer` ✗). El dibujo siempre es en la GPU (Vulkan ✓) y se usa **la mejor GPU de la máquina** ✓. Tubería en paralelo: el hilo del motor dibuja con un segundo `DesktopRenderer` al tamaño de exportación (`initShared`: comparte imágenes, tubería de decodificación y caché con el visor) y lee la GPU con `FrameReadback` (búfer persistente); un hilo convierte RGBA→NV12 BT.709 (swscale multihilo) y alimenta a VideoToolbox; otro mezcla el audio con el `AudioMixer` del núcleo (ahora compila en escritorio con `platform/desktop/audio_decoder.*`, FFmpeg) y lo codifica; los hilos de precarga leen video por delante. Cola de 6 fotogramas con contrapresión; el audio no se adelanta más de 2 s al video; `+faststart`. Cancelar borra el archivo a medias.
- Medido (M3 Pro, clips LTX con corte, transición y efecto): 1080p30 H.264 a 203 fps (6,7× tiempo real); 4K30 HEVC máxima a 52 fps (1,7×). Comprobado: PSNR 46,8 dB contra la fuente; audio alineado a la muestra con la fuente (desfase 0, SNR 36,7 dB tras recodificar AAC). En 4K el cuello de botella es la lectura GPU→CPU y la conversión de color en CPU: lo resuelve la copia cero (siguiente paso).
- `AudioMixer::setSynchronousOpen` (añadido): exportando, cada decodificador de audio se abre antes de su primer bloque (en vivo se abre aparte para no cortar).
- **Exportar SOLO AUDIO (WAV y MP3).** En la ventana de exportación, el grupo «Solo audio» ofrece dos formatos: **Audio WAV** (PCM 24-bit estéreo, 48 kHz, sin pérdida) y **Audio MP3** (MPEG-1 Layer III, 48 kHz estéreo, 128/192/320 kb/s según la calidad). Los dos usan el MISMO camino: el `AudioMixer` del núcleo (con el ducking del proyecto) y la misma normalización de sonoridad (EBU R128) que el WAV y el MP4; no hay video, ni resolución, ni fps. El MP3 lo codifica **LAME** (`libmp3lame`), que es lo que lleva la compilación LGPL de FFmpeg (`tools/build_ffmpeg_lgpl.sh`, `--enable-libmp3lame`: LAME es LGPL-2.0, así que el build sigue siendo LGPL). El codificador se elige **en tiempo de ejecución** (`libmp3lame` → `shine`): el FFmpeg de Windows es un binario precompilado y puede no traer ninguno, y entonces la exportación falla con un mensaje que dice qué recompilar, no con un error de FFmpeg; el WAV y el video siguen funcionando igual. La frecuencia es 48 kHz (la del mezclador): el MPEG-1 Layer III la admite, así que no hay remuestreo.
- **La orden `export_audio` (para la IA y los agentes).** El audio solo también sale por el **MCP**: `export_audio` (`app/studio/commands_builtin.cpp`) es la orden del registro que lo exporta —`format` (`"wav"` o `"mp3"`, por defecto `"wav"`), `name` (sin extensión), `quality` (`"normal"`/`"alta"`/`"maxima"` → 128/192/320 kb/s en MP3), `work_area` (solo el tramo del área de trabajo), `loudness` y `loudness_target` (LUFS negativos; pedir el objetivo ya implica la normalización)—. Escribe en la carpeta de exportación con la extensión correcta (`.wav`/`.mp3`, nunca `.mp4`) y **no duplica nada del exportador**: prepara las opciones y llama al mismo `startExport` que el diálogo. `export_video` **no** cambia de semántica (sigue siendo video y secuencias): su descripción remite a `export_audio` para el audio. Si el FFmpeg de la máquina no lleva códec MP3, la orden **falla antes de exportar** con el mismo mensaje claro que da el exportador (qué recompilar), en vez de dejar un archivo roto.
- Proyecto en disco (.dcproj): Archivo › Nuevo (⌘N), Abrir (⌘O), Guardar (⌘S), Guardar como (⇧⌘S). Es el JSON del núcleo (`project_io`: pistas, clips, claves, efectos, transiciones, fuente→ruta) más un bloque `app` de escritorio (lienzo, fps, nombres de fuentes y rutas RELATIVAS al proyecto, para carpetas movidas). Al abrir, las fuentes se reabren y se renumeran; las que faltan se conservan en la biblioteca como "No se encuentra" (sin perder clips). Escritura atómica (QSaveFile). Confirmación "¿Guardar los cambios?" antes de nuevo/abrir/salir. Autoguardado cada 30 s en una copia aparte (`~/Library/Application Support/Deathcore/Deathcore Studio/autosave`), nunca sobre el archivo del usuario; un candado de sesión detecta cierres inesperados y al arrancar se ofrece "Recuperar el proyecto anterior". La barra superior muestra "Guardado 17:18" / "Cambios sin guardar".
- Formato del lienzo: 16:9, 9:16 (Reels/TikTok/Shorts), 1:1 y 4:5 desde el selector de la barra superior. `DesktopRenderer::resize` rehace solo las imágenes de dibujo (fuentes, caché y texturas se conservan). Se guarda en el proyecto; la exportación ofrece 720p/1080p/4K con esa misma proporción (p. ej. 1080×1920).
- Audio en vivo en el visor (`app/studio/live_audio.*`): QAudioSink (Qt Multimedia) en su propio hilo de alta prioridad, 48 kHz float, búfer de 50 ms; cada bloque de 10 ms lo mezcla el mismo `AudioMixer` que exporta, sobre la última instantánea del proyecto. La imagen arranca retrasada la latencia del sonido para ir sincronizados; saltos y bucle reposicionan el audio. El log anota lo que sonó (duración, nivel medio, pico).
- Miniaturas y onda en los clips (`app/studio/media_strips.*`): cada video se analiza una vez en segundo plano con lectores propios (no tocan la caché del visor): ~60-120 miniaturas por fuente y picos de audio cada 10 ms. `ClipStrip` (QQuickPaintedItem) pinta el tramo de fuente que usa el clip, así que recortar o dividir no recalcula nada. Altura de pista 72 px.

## Títulos, animación estilo After Effects y precomposiciones (2026-10-10)

  · Títulos: `app/studio/text_render.*`. Estilo (texto, familia, tamaño a lado corto 1080, peso, color, alineación, interlineado, tracking, contorno, sombra, caja) en JSON dentro del clip (`Clip::text.bitmapPath = "style:{json}"`), así deshacer/duplicar/guardar lo llevan solos. Cada estilo = una fuente de imagen oculta (kind "text") dibujada por QPainter a lado largo 2560 con la proporción del lienzo; dentro de un gesto se reutiliza. Ajuste automático: si una línea no cabe en el 90 % del ancho se reduce todo el título. Se regeneran al abrir y al cambiar el lienzo. UI: TextPanel.qml (TextArea con 120 ms, fuentes del sistema, tamaño, Regular/Semi/Bold/Extra, alineación, 8 colores, contorno/sombra/caja). **Texto sobre un camino** (como la herramienta de After Effects): el arco de fábrica se activa con un interruptor, se edita punto a punto en el visor (⌥ añade, ⌥ clic quita) y el título se ajusta al 95 % de la curva y gira con la tangente letra a letra, también con la animación por letra; «Inicio en el camino» (0-100 %) desplaza el texto. Órdenes: `edit_text_path_point`, `edit_text_path_tangent`, `add_text_path_point`, `remove_text_path_point` y `onPath`/`pathStart` en `set_text_style`. T = título nuevo en el cabezal (pista libre, 3 s); doble clic en el clip = editar el texto.
  · Animación estilo AE (cualquier clip; en textos va en el estilo, en otros en "anim:{json}"): Entrada fade, slide ↑↓←→, pop (Back), elastic, zoom, drop (Bounce), spin, typewriter (máscara lineal con claves Hold, letra a letra); Salida equivalentes; Movimiento continuo wiggle (8 Hz con semilla), pulse, kenburns, float, spin + intensidad 0-3. Genera claves REALES (editables). AnimationPanel.qml. Se reaplica al recortar.
  · Curvas de keyframe: `Interp` ampliado a Linear, Hold, EaseInOut, EaseIn, EaseOut, Back, Elastic, Bounce (`easeCurve` en core/timeline/property.h, editado en el Mac; project_io acepta 0..7; Project.qml `ease()` idéntica). Inspector: "Curva del keyframe" (8 chips + "A todas"); F9 = suavizar todas las claves del clip. Rombos arrastrables en la línea de tiempo (`moveKeyframes`, la clave arrastrada gana; un paso de deshacer).
  · Precomposiciones: Comp {nombre, EditSession propia, renderers por tamaño}; la fuente es un id de `allocateId()`; el clip de comp es SourceType::Video y se dibuja en una pasada previa (`DesktopRenderer::setNested`, `renderComp`, anidamiento ≤ 4). Audio de dentro: `flattenForAudio`. ⇧clic = multiselección; ⇧⌘C o botón = precomponer; doble clic = entrar; ruta Proyecto › Comp en la barra; Esc = salir. Se guardan en `app.comps` del .dcproj. "Sin guardar" usa `projectRevision()` (principal + comps).
  · Audio importado: importMedia acepta video, audio (mp3/wav/m4a/aac/flac/ogg/aif) e imágenes; el audio va a la pista A1 "Música y voz" (onda a todo lo alto, clip azul); filas de audio solo se mueven entre pistas de audio.
  · Rellenar para vertical: Encuadre Ajustar/Rellenar en el inspector y menú Clip (setFitMode).
  · Deriva A/V CORREGIDA: LiveAudio publica su reloj (lo último mezclado − latencia + tiempo transcurrido) y el visor se engancha: desfase > 4 ms se corrige 1/8 por tick, > 250 ms salta. Además el cursor de audio ya no acumula redondeo (perdía ~0,2 s/hora). Medido: desfase máximo 30 ms solo al arrancar, 0 saltos.
  · Línea de tiempo con desplazamiento vertical (regla y cabezal fijos), colores por tipo (texto ámbar, comp violeta, audio azul). Menú nativo "Clip" (Añadir título, Precomponer, Salir de la comp, Encuadre, Suavizar F9). Acciones de prueba: text, textstyle:clip:k=v…, anim:clip:in:out[:loop], fit:clip:modo, interp:clip:modo, movekey:clip:de:a, precomp:ids[:nombre], opencomp:fuente, closecomp, select:clip, import (cualquier medio).
  · Verificado (Mac, 2026-10-10): typewriter a mitad de entrada, precomp anidada en vista y dentro, título 9:16 sin cortarse, voz.m4a en A1, ida y vuelta .dcproj con comps + títulos + audio, arrastre de rombo, exportación 9:16 con todo (201 fps, voz audible en la mezcla), ctest 4/4.

### Interfaz de animación (2026-10-11)
- `AnimationPanel.qml`: estilos de un clic (Comercial, Elegante, Impacto, Precio, Historia, Máquina), cronograma del clip con asas arrastrables para las duraciones, pestañas Entrada/Continuo/Salida con tarjetas que reproducen cada preset en miniatura (mismas curvas que el motor) y estela "piel de cebolla" en reposo, "▶ Ver animación" y "Quitar".
- Presets nuevos en `text_render.cpp`: Elevar, Sello, Voltear; bucles Péndulo y Respirar.
- `CurveChip.qml`: curvas de keyframe con su gráfica real; el inspector tiene una barra de saltos Ajustes · Animación · Efectos.

## Núcleo modular, ⌘P y asistente de IA (2026-10-11; el asistente se retiró el 3 de diciembre de 2026)
- **Comportamientos** (`core/timeline/behavior.{h,cpp}`): movimiento sin keyframes (Oscilar, Temblor, Latido, Rampa, Deriva, Muelle, Parpadeo) en un registro propio. `Clip::behaviors` vacío = el dibujo no cambia. Se guardan en el proyecto solo si existen.
- **Regla de no romper**: `build/golden.sh before|after` y `build/golden_cmp.sh` exportan proyectos de referencia y comparan 34 fotogramas y el audio. Tras este cambio: idénticos.
- **Registro único de órdenes** (`app/studio/commands*.cpp`): ~35 órdenes con esquema JSON. Lo usan la paleta ⌘P, el servidor MCP y `--action cmd:nombre:{json}`.
- **Asistente de IA** (`app/studio/ai/`, RETIRADO el 3 de diciembre de 2026): Claude, ChatGPT, Gemini, Ollama u otro compatible con OpenAI. La llave va al Llavero. El modelo llama a las mismas órdenes que la interfaz y ve el proyecto actualizado tras cada tanda. "Deshacer lo de la IA" revierte el encargo. **Ya no existe**: el servidor MCP hace lo mismo desde fuera (ver más abajo) y la app no habla con ningún modelo ni con la llavero.

## Texto por letra, formas y máscara de capa (2026-10-11)
- **Fuentes generadas** (`DesktopRenderer::setGenerator`): la app pinta el fotograma de cada instante y el motor lo trata como un video (vista previa, exportar, precomposiciones).
- **Texto por letra** (`app/studio/text_letters.cpp`, `LettersPanel.qml`): Cascada, Subir, Rebote, Caer, Voltear, Girar, Expandir, Descifrar y Máquina, por letra, palabra o línea, con retardo, salida, rango «Desde/Hasta» (solo anima esos grupos, con el retardo contado dentro del rango), varios pases apilados (hasta 8, cada uno con su preset, grupo y rango) y ola, saltos o temblor.
- **Formas animadas** (`shape_render.*`, `ShapePanel.qml`): rectángulo, elipse, línea, estrella, polígono y flecha, con relleno, contorno y "Dibujar trazo" (Trim Paths). Y **camino libre Bézier** (`type: "path"`): cualquier forma se convierte en un trazado editable (los puntos y sus tangentes se arrastran en el lienzo, con ⌥ se añade un punto) y se exporta a Lottie como vector.
- **Máscara de capa** (`Clip::matteMode`, `shaders/matte_composite.frag`): mate de seguimiento en el lienzo (alfa, luminancia y sus inversas). El modo 0 conserva el comportamiento de Android.

## Espacios de trabajo: Color, Audio y Subtítulos (2026-10-13)

Las pestañas Editar · Color · Audio · Subtítulos de la barra superior ya existían pero
no hacían nada (`TopBar.workspace` nadie lo leía). Ahora cada una cambia el muelle
derecho; el inspector vive siempre (los flujos de «editar texto» vuelven a Editar
solas) y los demás paneles se crean al entrar en su página y se sueltan al salir.

- **Color** (`ColorPanel.qml`): convención de Resolve — la página nunca pide "añada
  primero el efecto". Al entrar con un clip seleccionado, `Studio.ensureColorGrade`
  (`PreviewWorker::ensureColorGrade`) crea las herramientas de etalonaje que falten
  — ruedas de color, curvas, LUT — en UN solo paso de deshacer, sin duplicar las que
  ya hubiera; los scopes del visor se abren solos. Ruedas (lift/gamma/gain + brillo
  por rango), curvas R/G/B/general con sus puntos arrastrables y LUT .cube, todo por
  las rutas de siempre: ◆ = clave, un arrastre = un paso de deshacer, clave animable.
- **Audio** (`AudioPanel.qml`): el mezclador del clip. El DSP ya existía en el núcleo
  (AudioMixer evalúa volumen, EQ de 3 bandas, pitch, reverb, puerta y fundidos, y
  project_io los guarda); lo que faltaba era llegar a ellos desde la interfaz.
  `EditSession::resolveProps` ahora resuelve `volume`, `eq_low`, `eq_mid`, `eq_high`,
  `pitch`, `reverb_room`, `reverb_wet`, `gate_amount`, `fade_in`, `fade_out` — mismos
  nombres que `Engine::resolveAnimProp` de Android, así los proyectos significan
  lo mismo en ambas plataformas — y el modelo QML las publica en
  `clip.props`. Resultado: cada control del panel es un PropertyRow normal (fader
  0–200 %, EQ ±15 dB, tono ±12 st, sala/mezcla de reverb, puerta, fundidos 0–5 s),
  con ◆ para animarlo. Silenciar y los interruptores de reverb/puerta van por
  `Studio.setClipMuted` y `Studio.setClipAudioFlags` (cortes duros que preservan los
  valores ya ajustados).
- **Ducking del proyecto**: la música baja sola cuando hay voz. El DSP ya estaba en
  el núcleo (`AudioMixer::setDucking`) pero el escritorio no lo tocaba; ahora es un
  ajuste global (sección «Mezcla del proyecto» del espacio Audio, `Studio.setDucking`,
  orden `set_ducking`) y no de un clip. Vive en `app.ducking` / `app.duckingAmount`
  del `.dcproj` y lo aplican **el visor y la exportación** por igual, para que el
  archivo suene como lo que se oye. La prueba de interfaz guarda un proyecto con
  ducking y comprueba que llega al archivo.
- **La capa 3D y la cámara** (2026-10-26): el comienzo del 3D de After
  Effects. Una capa puede pasar a **3D** (el interruptor del inspector): tiene
  **profundidad** (la posición Z), **pivote Z** (`anchor_z`), **orientación**
  en los tres ejes, **emparentado 3D** (`worldModelMatrix3D`) y **proyección
  perspectiva real en el compositor** (`projectModelMatrix3D` + `compositor.vert`
  con división homogénea $w$ e interpolación UV en perspectiva), además de
  ORDENARSE con las demás capas 3D por su distancia a la cámara (las más lejos,
  detrás ✓; las 2D se quedan encima, como en AE ✓). En $Z = 0$ sin giro 3D, la
  proyección coincide bit a bit con el camino 2D (activar el interruptor 3D no
  da ningún salto ✓). La **cámara** de la composición (posición, orientación,
  punto de interés y campo de visión) vive en la línea de tiempo, se guarda en
  el proyecto ✓ y se controla desde el inspector y con la orden `set_camera` ✓.
  Pruebas: `dcore_transform3d_tests` (78 comprobaciones) y `dcore_edit_tests`
  (198 comprobaciones). La IA lo pone con `set_layer_3d`, `set_camera` y
  `set_transform` (`pos_z`, `rot_x`, `rot_y`, `rot_z`, `anchor_z`).
  **Lo que falta**: la **fusión 3D** (el z-buffer ✓ ya está ✓: dos planos que
  se cruzan se recortan píxel a píxel ✓). El estado completo, fase por
  fase, está en **[ESTADO.md](ESTADO.md)** ✓.
- **La transcripción de los subtítulos con Vosk** (2026-10-27): los subtítulos
  ya no hay que escribirlos a mano. El **motor de voz (Vosk ✓, Apache-2.0 ✓)
  funciona SIN conexión**: la app baja la biblioteca y el **modelo del idioma
  que elija el usuario** ✓ (los pequeños, de 40-50 MB ✓, en 28 idiomas ✓) y
  transcribe el audio del clip en subtítulos con su tiempo ✓. El modelo se
  descomprime con el lector de archivos comprimidos de Qt ✓ y la biblioteca se
  carga en caliente (`dlopen` ✓, para que no sea una dependencia del
  binario ✓). La transcripción va en un **proceso aparte** ✓: el motor de voz
  es una biblioteca de terceros y, si peta, no puede tumbar la app ✓. El
  resultado son clips de texto como los importados ✓ (con el estilo
  compartido ✓). Órdenes: `transcribe_subtitles` y `download_voice_model` ✓.
- **El estilo de los subtítulos y sus doce animaciones** (2026-10-27): los
  subtítulos eran títulos con un estilo fijo puesto a mano al importar. Ahora
  hay un **estilo compartido** (el tamaño, la alineación, el ancho de línea,
  el máximo de líneas, la velocidad de lectura y la animación ✓) que vive en
  el proyecto y se aplica a todos con un botón ✓; el texto **se reparte solo**
  por palabras al ancho pedido ✓; y hay **doce animaciones** de entrada y
  salida (fundido, subir, bajar, crecer, encoger, rebote, pop, escribir,
  palabra a palabra, barrido, lateral y vibración ✓).
- **El renderizador de caminos en la GPU** (2026-10-26): lo que faltaba
  para que las máscaras vectoriales se dibujen en la GPU. Antes se
  rasterizaban en CPU a la resolución de la vista previa y se escalaban: al
  exportar en alta resolución salían **borrosas**. Ahora el camino se
  rasteriza en la GPU (`render/vk/path_renderer.*`) **a la resolución de cada
  lienzo** (la del visor o la de la exportación ✓), con **MSAA 4×** (el borde
  sale suave ✓) y con **stencil** (el trazo de un camino se cruza en las
  uniones y los remates: con el stencil el solape **no suma alfa** ✓).
  Y el **refinado de la máscara también es de GPU** (`shaders/mask_refine.frag`
  ✓): el difuminado, el engorde, la inversión y la opacidad, con dos pases
  (el desenfoque de caja en X y en Y ✓). Así **todas** las máscaras van por la
  GPU ✓ y salen nítidas al exportar ✓. De paso se arregló un fallo viejo: con
  difuminado, la máscara rasterizada en CPU tapaba la capa entera ✗ (ahora se
  ve, con el borde suave ✓). Prueba: `dcore_path_render_tests` (25
  comprobaciones, con las capas de validación de Vulkan encendidas ✓).
- **El panel de formas: los grupos y su orden z** (2026-10-26): una forma
  puede ser un **grupo** (la principal + una lista de partes que se dibujan
  encima). El panel de la forma ahora tiene la sección «Grupo de formas»:
  la lista de partes con su color y su tipo, para **elegir** cuál se edita
  (los controles de arriba editan esa), **añadir** una parte, **quitarla** y
  **cambiar su orden z** (las flechas ↑↓: la última de la lista es la de
  delante). La IA también lo mueve: `set_shape_style` con `move_part`
  (`{"from": 1, "to": 0}`). La lógica del orden está en el modelo
  (`ShapeStyle::movePart`), con **13 comprobaciones** nuevas (`dcore_shape_tests`,
  109 en total).
- **El historial de fotogramas y el Timewarp** (2026-10-26): la pieza que
  faltaba para los efectos de tiempo. El compositor solo tenía el fotograma
  actual; ahora cada capa que lo necesita tiene un **anillo de fotogramas**
  (en la GPU), y el efecto `time_warp` (el Timewarp de After Effects) puede
  pedir el fotograma **vecino** del que se está dibujando y mezclar los dos.
  Los tres métodos de AE: **fotogramas enteros**, **mezcla** y **movimiento de
  píxeles** (busca el desplazamiento de cada bloque, como el emparejamiento
  por bloques de AE y de EffectCraft). La matemática (la rejilla de
  fotogramas, la fracción, el emparejamiento) vive en el NÚCLEO
  (`core/timeline/frame_history.h`) y se prueba sin GPU: **79
  comprobaciones**. Los casos golden de la familia de tiempo: 6 (los tres
  efectos × dos instantes).
- **La capa se ve como un todo en el visor** (2026-10-26): en la vista de
  capas, la caja con las manijas abarca **la capa entera** (la unión de las
  cajas de todos sus clips), no solo el tramo bajo el cabezal. Así se ve de un
  vistazo qué se está animando como una unidad.
- **Time Stretch** (2026-10-26): ralentizar el clip **con la imagen
  congelada**, que es el «Time Stretch» de After Effects (sin congelar, a media
  velocidad el vídeo salta frames y se ve a tirones). El inspector tiene los
  presets ½× y ¼×: el primero baja la velocidad y pone el posterize a 12 fps.
- **Quitar y borrar medios de la biblioteca** (2026-10-26): los medios
  importados (vídeos, audios, imágenes) se pueden **quitar de la biblioteca**
  con el menú de clic derecho, con **Supr/Retroceso** sobre el medio elegido en
  el panel de medios, o con la orden `remove_media` de la IA. Y **borrar el
  archivo del disco** (menú › «Borrar el archivo del disco…», con
  confirmación, u orden `delete_media_file`): eso no se puede deshacer, así que
  pide confirmación. En los dos casos, si el medio **está en uso** en la línea
  de tiempo no se toca: hay que quitar antes sus clips (el motor lo avisa).
- **Posterize Time** (2026-10-26): el efecto de After Effects que cuantiza el
  tiempo (la imagen solo cambia N veces por segundo, el aspecto de una película
  rodada a 12). No hace falta historial de fotogramas: lo que se cuantiza es el
  **instante que se le pide a la fuente**, así que el decodificador salta al
  frame del múltiplo. Vive en el clip (`posterizeFps`), se guarda en el
  `.dcproj`, se edita en el inspector (Normal · 6 · 12 · 15 · 24 fps) y la IA
  lo pone con `set_posterize_time`. Pruebas: `dcore_edit_tests` (141
  comprobaciones).
- **La matemática 3D del compositor** (2026-10-26): `core/timeline/transform3d.h`
  — matrices 4×4 en columnas, cuaterniones, giros por eje y la cámara en
  perspectiva con la profundidad 0..1 de Vulkan. Verificada con tests
  (`dcore_transform3d_tests`, 41 comprobaciones) y **contrastada con
  EffectCraft** (MIT/Apache-2.0): sus rotaciones por eje son idénticas a las
  nuestras y su orden de orientación (X, luego Y, luego Z) es el de After
  Effects. Ese proyecto es además la **especificación** de las fases que
  faltan: trae el 3D de AE completo (cámaras de uno y dos nodos con
  profundidad de campo, luces con sombras suaves) y 306 efectos, con los
  nombres y los rangos de cada parámetro.
- **Grupos de formas** (2026-10-26): una forma puede ser un **grupo**: tiene
  una lista de partes que se dibujan encima, cada una con su propio estilo (y
  con sus propias partes: el árbol es recursivo, como el de After Effects y el
  del importador de Lottie). Vive en el estilo del clip (`parts`), sobrevive al
  guardado y al JSON, y se edita con `add_part` / `remove_part` / `part` en la
  orden `set_shape_style` (la IA ya lo usa). Pruebas: `dcore_shape_tests` (96
  comprobaciones, incluido el grupo anidado).
- **La CAPA, con anclaje y como un todo en el visor** (2026-10-26): el
  **anclaje** (el pivote del giro y la escala) es de la capa, como el de los
  clips, y se compone igual. Y en el visor, la vista de capas maneja **el clip
  que está bajo el cabezal** (no el seleccionado): la capa se ve y se mueve
  como una sola cosa.
- **El inspector de la CAPA** (2026-10-26): en la vista de capas, el panel de
  ajustes muestra los valores **de la capa** (no los del clip de referencia) y
  su ◆ pone claves en la capa, no en el clip. La opacidad de la capa se
  multiplica con la de cada clip.
- **La CAPA se puede animar** (2026-10-26): el transform de la capa son
  propiedades animables (como las del clip): se le pone una clave en el
  cabezal y la capa se mueve sola por la línea de tiempo, composing con el
  transform de cada clip. Al hacerlo se encontró un **bug real**: el
  constructor de copia de `Track` no copiaba las propiedades nuevas, así que
  cada copia del historial (COW) perdía el transform de la capa y la segunda
  edición partía de una pista vacía. Ahora se copian ✓.
- **El transform de la CAPA, compuesto** (2026-10-25): el transform de la
  capa no se copia a los clips: **vive en la pista** (`Track::tpx/tpy/tsx/tsy/trot`)
  y el motor lo **compone** con el transform de cada clip (la pista es su
  padre). Así un clip con su propia animación no se pisa con la de la capa, y
  mover la capa mueve lo que tenga su propia animación sin perderla. Se guarda
  en el `.dcproj` y por defecto es la identidad (el golden no cambia). Pruebas:
  `dcore_edit_tests` (121 comprobaciones).
- **Dos efectos más de la Fase 6** (2026-10-25): `mesh_warp` ✓ (la imagen se
  deforma como una malla elástica: el centro quieto y los bordes abombados, con
  ruido suave animado) y `channel_shuffle` ✓ (intercambia los canales: R←G,
  G←B, B←R, o el inverso). Los seis efectos nuevos (twirl, bulge, roughen,
  channel_mixer, mesh_warp, channel_shuffle) y `turbulent_displace` ✓ (el ruido
  del roughen con el desplazamiento grande y lento) entran en la **regresión
  golden**: 14 casos nuevos (74 en total) sin tocar ninguno de los 60 anteriores.
- **El transform de la CAPA** (2026-10-25): con la vista de capas, el
  transform (posición, escala, giro, opacidad y anclaje) es **de la capa**, no
  del clip: al arrastrar las manillas en el visor o al mover un deslizador del
  inspector, se aplica a **todos los clips de la pista** de una vez, en un solo
  paso de deshacer (`EditSession::setLayerProperty`). Así una pista se anima
  como una unidad, que es de lo que trata la vista de capas. La orden
  `set_transform` acepta `layer: true` para lo mismo desde la IA.
- **En la vista de capas, una PISTA es una CAPA** (2026-10-25): antes, al
  cambiar a la vista de capas la app **repartía** cada clip de una pista en su
  propia pista (el modelo de After Effects: capas sueltas que se pisan) y con
  ello se perdía el grupo: una pista con tres clips se convertía en tres capas
  y no se podían mover ni animar juntas. Ahora la vista de capas muestra **una
  fila por pista**, con sus clips como **segmentos** de la misma fila: al
  arrastrar uno se mueven todos (conservando su duración y su posición
  relativa), y las propiedades (posición, escala, giro, opacidad) y las claves
  son de la capa. El modelo de After Effects sigue disponible, pero como orden
  explícita (`split_tracks_to_layers`, «separar las pistas en capas»).
- **Windows: el camino para entregarlo** (2026-10-25): el núcleo ya compilaba y
  se probaba en Windows (CI ✓); faltaba la app. Ahora hay un job de CI que
  compila y prueba la **app completa** en Windows (Qt + FFmpeg + Vulkan, con
  `aqtinstall` para el Qt oficial y Chocolatey para FFmpeg) — va con
  `continue-on-error` hasta que esté verde, para que informe de lo que falta en
  vez de que nadie lo pruebe a mano. Además: las **DLL de FFmpeg se copian junto
  al ejecutable** al compilar (en Windows el enlazado es por nombre y sin ellas
  la app no arranca), la carpeta de **assets** (shaders) se busca en
  `assets/shaders` y no solo en `Contents/Resources` (que era de macOS), y está
  `tools/package_windows.ps1`: el equivalente de `package_macos.sh` (windeployqt,
  shaders, licencias, cargador de Vulkan y comprobación de que nada venga de
  fuera del paquete).
- **Bienvenida** (2026-10-25): la primera vez que se abre la app sale una
  pantalla de bienvenida: qué es la app, por dónde empezar (traer material,
  cortar y montar) y dos botones que llevan a la acción
  de verdad (abrir un proyecto, ver los atajos). También está en
  Ayuda › «¿Qué es esto?». Se recuerda en los ajustes (`ui/seenWelcome`), así
  que sale una sola vez; en las pruebas automáticas (`--action`/`--capture`) no
  sale, para no estorbar a las capturas.
- **Sidechain: qué pista cede** (2026-10-25): con el ducking activado, cada pista
  puede marcarse como **«cede»** (el botón ⇣ de la cabecera de la pista, la orden
  `duck_track`): las marcadas son la música y bajan cuando hay voz; el resto (el
  audio embebido de los videos, la voz de otra pista) es lo que manda. Antes la
  división era fija (video = voz, pistas de audio = música) y no se podía cambiar.
  Sin marcar ninguna pista, el comportamiento es el de siempre. Vive en
  `Track::ducked` (núcleo) y se guarda en el `.dcproj`. Pruebas:
  `dcore_audio_sidechain_tests` (el mezclador, con decodificadores falsos) y
  `dcore_core_tests` (que sobrevive al guardado).
- **Audio y órdenes**: las órdenes nuevas del registro (⌘P y servidor MCP):
  `grade_stack` (prepara ruedas+curvas+LUT en un paso de deshacer), `set_audio`
  (fija o anima cualquiera de las diez propiedades, con unidades documentadas)
  y `set_audio_flags` (mute/reverb/puerta). La resolución de nombres de
  propiedades animables se unificó en `EditSession::resolveAnimProps` /
  `allAnimProps` (antes había tres switches copiados — setKeyAt, la gráfica y
  Easy Ease — y el audio habría quedado mudo en esas rutas): ahora las claves
  de audio se ponen (◆), se ven (rombos en la línea de tiempo), se arrastran
  (`moveKeyframes`), se suavizan (F9 «todas») y se editan en la gráfica (chip
  «Vol.» con unidades %, solo en clips con audio).
- **Subtítulos** (`SubtitlesPanel.qml`): todos los textos del proyecto en orden
  cronológico. Clic sitúa el cabezal y selecciona; el editor de abajo escribe sobre
  el texto seleccionado — vive fuera de la lista a propósito: al escribir, cada
  publicación del motor reconstruye el modelo y un editor dentro de un delegado
  moriría con cada tecla (escribir = un paso de deshacer, redibujo a los 120 ms de
  la última tecla, igual que el editor de títulos; clic en otro renglón confirma
  primero el texto en curso). «Añadir en el cabezal» crea el texto y lo deja
  seleccionado; el renglón activo ofrece quitarlo sin cerrar hueco. Estilos y
  animación por letra siguen en el inspector del clip (pestaña Editar).
- **Subtítulos SRT/WebVTT**: «Importar SRT…» convierte cada bloque del archivo en
  un clip de texto (abajo y centrado, con fundido corto) y la importación entera es
  **un paso de deshacer**; «Exportar SRT…» escribe todos los textos del proyecto en
  orden cronológico. El analizador y el escritor viven en el núcleo
  (`core/interchange/subtitles.*`, sin Qt): aceptan BOM, CRLF, milisegundos con coma
  o punto, `[hh:]mm:ss`, WebVTT con cabecera, `NOTE`/`STYLE` y etiquetas o entidades
  HTML; la salida es SRT con CRLF. Órdenes `import_subtitles` y `export_subtitles`
  (⌘K y servidor MCP), con la exportación por defecto en la carpeta de entrega.
- **Recuperación de `shaders/color_grade.frag`**: el fuente del efecto «Corrección
  de color» del catálogo se perdió por sobrescritura accidental; se reconstruyó a
  partir del contrato binario (el .spv de assets/shaders seguía vigente) y de la
  definición C++ (`ColorGradeEffect`, 7 push constants std430). El invariante
  identidad-con-valores-de-fábrica se conserva; los proyectos que usen ese efecto
  con valores no neutros deben verificarse con `golden.sh` tras recompilar.
- **Nuevos efectos estiliza/distorsión** (2026-10-24): `twirl` ✓ (espiral centrada,
  ángulo configurable desde −360° a +360°), `bulge` ✓ (domo/lente convexa ± amount),
  `roughen` ✓ (desplazamiento por ruido FBM de hasta 6 octavas, controlables en escala
  y amplitud), `channel_mixer` ✓ (matriz 3×3 libre para redistribuir R, G, B entre sí;
  permite escala de gris, inversión por canal, mezcla artística o matriz identidad). Se
  agregan como clases propias en `catalog.cpp` siguiendo el patrón existente: shader GLSL
  con push constants, estructura `Params`, propiedades animables, registro en
  `registerCatalog()`. Todos usan `fullscreen.vert.spv` y dibujan sin errores.
- **Atajos estilo Adobe Premiere en pista** (2026-10-25): `Ctrl+B` corta el clip donde está
  el cabezal (como Premiere; antes era ⌘K), `⌫` borra y cierra hueco (ripple por defecto),
  `⇧⌫` borra SIN cerrar hueco (antes invertido), **Q/W** recortan borde izquierdo/derecho del
  clip seleccionado hasta el cabezal (Premiere), botones de «objetivo de pista» (+1…) al lado
  de cada pista para elegir la pista destino de operaciones (como Premiere). En modo CAPAS las
  Q/W están desactivadas porque ya se usan con ⌥[ / ⌥].

## El asistente embebido, retirado (3 de diciembre de 2026)

La app ya **no** habla con ningún modelo ni guarda ninguna llave: el asistente
embebido (`app/studio/ai/` — `assistant.*`, `llm_client.*`, `secret_store.*` — y
el panel `AssistantPanel.qml`) se retiró entero. En su lugar está el **servidor
MCP** (`dcore_studio --mcp`), que ya hacía lo mismo desde fuera y mejor:

- **El mismo registro de órdenes**: `list_commands`, `describe_command` y
  `execute_command` son las órdenes de la paleta ⌘K, con el mismo historial de
  deshacer y las mismas validaciones. `get_project`, `get_catalog`, `undo`,
  `redo` y `screenshot` completan el juego.
- **La percepción es de todos**: mirar un tramo (`watch_clip`) devuelve la hoja
  de contactos, el brillo y lo que se dice; al vivir en
  `app/studio/perception.{h,cpp}`, lo alcanza cualquier puerta y no sólo un
  asistente.
- **Sin llavero y sin modelo remoto**: la app no lee la llavero de macOS ni
  manda nada a ningún sitio; el agente externo es quien decide con qué
  proveedor habla.

## Pendiente (plan por fases, 20 oct 2026)

Cada fase se cierra con `ctest` en verde, `bash tools/golden.sh` idéntico (salvo
cambio deliberado) y un commit en git.

| Fase | Qué |
|---|---|
| 0 | Repositorio git y README al día — **Hecho** |
| 1 | `.app` autónomo: Qt, `libvulkan` + MoltenVK + su ICD y shaders dentro del paquete; firma ad-hoc (`tools/package_macos.sh`, genera `.app` y `.dmg`) — **Hecho** |
| 2 | Pruebas: 7 modos de fusión por shader contra fórmula W3C (`dcore_blend_tests`); `color_grade` no neutro; interfaz por `--action` en CTest (`dcore_studio_ui_tests`) — **Hecho** |
| 3 | Rendimiento: vista previa a resolución interna adaptativa — **Hecho**; copia cero CVPixelBuffer → IOSurface → Vulkan (`VK_EXT_metal_objects`) — **Pendiente** |
| 4 | Formatos: 10 bits y 4:2:2 a la GPU sin pasar por CPU; HDR (HLG/PQ) con mapeo de tonos a BT.709 — **Pendiente** (la exportación a 10 bits/HDR ya sale, pero el visor sigue subiendo RGBA a la GPU desde la CPU) |
| 5 | Windows: compilar, FFmpeg LGPL con MSVC, decodificación D3D11 (necesita una máquina Windows) |

## Auditoría de madurez y qué se corrigió (20 oct 2026)

Una revisión completa del proyecto (núcleo, motor, dibujo, plataforma,
interfaz, pruebas y build) encontró que el **código** estaba bastante por
delante del **proceso** que lo rodea. Lo que se corrigió en esta ronda:

### Errores reales

| Qué | Dónde |
|---|---|
| Comportamiento indefinido al volcar un `double` grande (1e300 salía como −2⁶³) | `core/serialize/json.cpp` |
| `parse()` aceptaba basura tras el documento y dos documentos concatenados | `core/serialize/json.cpp` |
| Las claves JSON duplicadas se perdían en silencio | `core/serialize/json.cpp` |
| `ThreadPool::submit()` tras `stop()` y `start(0)` colgaban para siempre | `core/util/thread_pool.h` |
| `ThreadPool::stop()` esperaba sin límite: una tarea atascada bloqueaba el cierre | `core/util/thread_pool.h` |
| Una expresión `while(true){}` congelaba la interfaz y la alcanzaba la IA | `app/studio/expressions.cpp` |
| El export tomaba el RGBA premultiplicado como si fuera recto (color más oscuro que la vista previa) | `platform/desktop/exporter.cpp` |
| `vkCreateGraphicsPipelines` descartaba el código de error: un shader roto era un efecto inerte sin diagnóstico | `render/vk/pipeline_util.cpp` |
| Use-after-free al sustituir una fuente mientras se decodificaba | `platform/desktop/decode_pipeline.cpp` |
| Un video corrupto con tamaño absurdo provocaba `bad_alloc` → `terminate` | `platform/desktop/video_source.cpp` |
| `clone()` de un efecto desconocido devolvía `nullptr`, que se guardaba en la cadena | `core/timeline/clip.h` |
| La IA podía leer cualquier archivo del disco y mandarlo a un modelo remoto | `app/studio/perception.{h,cpp}` (la puerta vive aquí; el asistente embebido se retiró) |

### Proceso

| Qué | Dónde |
|---|---|
| Los shaders **nunca** se recompilaban: la regla de CMake no la incluía ningún build, le faltaban 2 shaders y apuntaba a un script inexistente | `cmake/shaders.cmake`, `tools/build_shaders.sh` |
| `dcore_blend_tests` comparaba una copia en CPU de la fórmula **consigo misma**: nunca tocaba la GPU | `tests/blend_tests.cpp` |
| La regresión golden vivía en `build/` (ignorado por git), usaba rutas absolutas y **nunca devolvía un código de error**: no podía interrumpir una regresión | `tools/golden.sh`, `tests/golden/hashes.txt` |
| Sin CI, sin linters, sin formato de código | `.github/workflows/ci-*.yml`, `.clang-format`, `tools/check_format.sh` |
| El paquete se distribuía **sin ninguna licencia** (obligación LGPL de FFmpeg y LGPLv3 de Qt) | `licenses/`, `tools/package_macos.sh` |
| El binario llevaba el RPATH `/opt/homebrew/lib` y tres dylibs los RPATH del Cellar | `tools/package_macos.sh` |
| El formato de proyecto no tenía versión: no se podía detectar un archivo del futuro ni migrar | `core/resilience/project_io.cpp` |
| Un proyecto con un efecto desconocido **fallaba entero** al abrir | `core/resilience/project_io.cpp` (`UnknownEffect`) |

### Lo que se añadió (inspirado en EffectCraft, que es MIT/Apache-2.0)

| Qué | Dónde | Nota |
|---|---|---|
| **Los 32 modos de fusión de After Effects** (antes 8) | `shaders/blend_composite.frag`, `core/timeline/clip.h` | Con las fórmulas de W3C/PDF y las variantes «Classic» de AE. **Verificados contra el shader real en la GPU**, no contra una copia de la fórmula. |
| **Servidor MCP** (JSON-RPC 2.0 sobre stdio) | `app/studio/mcp_server.cpp` | La app se convierte en servidor de herramientas para un agente: `dcore_studio --mcp`. Las herramientas son el mismo registro de órdenes que usa la paleta ⌘K, así que un agente puede hacer **exactamente** lo mismo que la persona. |
| **Catálogos de traducción** | `app/studio/translations/` | 1170 cadenas extraídas; la app ya no está atada al español. Idioma por ajustes, variable `DCORE_LANG` u orden `set_language`. |
| **Lottie: exportar E importar** | `core/interchange/lottie*.{h,cpp}` | After Effects **no** puede exportar a Lottie: es un diferencial real. Exporta capas de texto, imagen y sólida, con sus transformaciones animadas, sus curvas y sus modos de fusión. Importa un `.json` de Lottie (de After Effects con plugins, LottieFiles, Figma…) como capas del proyecto, con la imagen embebida escrita a disco y registrada como medio. Lo que no se puede expresar se avisa en vez de droppearse en silencio. |
| **El DSP de audio, probado** (y con un bug real corregido) | `core/audio/audio_fx.h`, `tests/audio_fx_tests.cpp` | El corrimiento de tono **no cambiaba el tono** (1,5× en vez de 2× por una octava): el reinicio del grano deshacía el avance de la cabeza de lectura. Reescrito con el desplazador de línea de retardo de Dattorro y verificado con 14 comprobaciones. |
| **Lottie: sólidas y precomposiciones** | `core/interchange/lottie_import.cpp` | Las precomposiciones se **aplanan** al importar (el modelo de comp vive en la app, no en el núcleo) y las sólidas se generan como imagen. La importación **conserva la animación** de la transformación (posición, escala, giro, opacidad con sus keyframes), no solo el primer valor. |
| **Lottie: la transformada de la precomposición se perdía** | `core/interchange/lottie_import.cpp`, `tests/lottie_tests.cpp` | Al aplanar una precomposición, sus capas hijas entraban **sin** la transformada del padre: una precomp movida dejaba su contenido en el origen. Ahora se componen posición, giro, escala y opacidad (en las formas solo la opacidad, porque su posición ya va fundida en los vértices) y el ancla se convierte como desplazamiento (antes un ancla 0 valía -1 y las capas escaladas se iban media pantalla). Queda una limitación conocida: si la **propia precomp** está animada, se usa su primer valor, no su animación, y las **formas** dentro de una precomp girada o escalada solo se trasladan (no heredan giro ni escala, porque su dibujo ya va rasterizado). Al verificarlo salió un segundo bug: los valores estáticos de Lottie (`{"k":[x,y]}`) se confundían con una lista de keyframes, así que no se generaba ninguna clave y la capa quedaba en el centro, con la Y a 0. Hay pruebas de regresión con giro, escala y opacidad. |
| **PQ y HLG ya no se ven lavados** | `shaders/display_transform.frag`, `platform/desktop/video_source.cpp` | El decodificador **nunca leía la curva de transferencia**: un video PQ (ST 2084) se mostraba como si fuera sRGB. Ahora se lee la curva de la pista, se deshace (PQ/HLG), se aplica un mapeo de tonos y se vuelve a codificar a sRGB, en la vista previa **y** en la exportación. Ojo: el espacio de trabajo sigue siendo de 8 bits, así que esto arregla el COLOR, no el rango dinámico (el HDR con margen real es la fase 4). |
| **La vista previa se adapta sola** | `app/studio/preview_worker.cpp` | Si el fotograma tarda más que el presupuesto, la vista previa se dibuja a la mitad o a un cuarto (y vuelve a subir cuando sobra margen). Es solo la vista previa: la composición y la exportación no se tocan. |
| **La app ya no se cuelga al arrancar** | `app/studio/ai/assistant.cpp` (retirado el 3-dic) | El asistente leía la **llavera de macOS** en el hilo principal al construirse (lo dispara el QML al abrir el panel). Esa llamada espera al servicio `securityd` y puede pedir permiso: si se quedaba esperando, la aplicación entera se congelaba al lanzar. Con el asistente retirado, la app ya no habla con la llavero. |
| **El historial de deshacer está acotado por memoria** | `core/resilience/snapshot_store.h`, `core/timeline/clip.h` | Antes guardaba 100 copias profundas del proyecto sin mirar su tamaño (cientos de MB). Ahora se acota por bytes (256 MB) y se echan los pasos más viejos. Además, la LUT de los efectos de curva y .cube **se comparte entre clones** (antes cada paso del historial horneaba la suya). |
| **La caché de fotogramas se expulsa en O(1)** | `platform/desktop/decode_pipeline.cpp` | Antes se ordenaba el mapa entero de la caché en **cada fotograma decodificado** (O(n log n) por fotograma). Ahora hay una lista de uso: se expulsan los menos usados sin ordenar. |
| **Exportación atómica** | `platform/desktop/exporter.cpp` | Se escribe a `<archivo>.parcial` y se renombra al terminar: una caída a mitad ya no deja un .mp4 truncado **con el nombre del producto terminado**. |
| **Exporta en ProRes 4444 con alfa y en secuencia de PNG** | `platform/desktop/exporter.cpp`, `core/util/alpha.h` | Antes solo había H.264 y HEVC (sin canal alfa): el resultado no se podía entregar a composición ni a un NLE sin perder la transparencia. Ahora hay cuatro formatos: H.264, HEVC, **ProRes 4444 (`.mov`, con transparencia)** y **secuencia de PNG** (una imagen por fotograma, sin audio). El alfa se entrega **recto**, que es lo que esperan ProRes y PNG: el lienzo compone en premultiplicado, así que se deshace antes de convertir (`core/util/alpha.h`, con test propio). Ojo: `swscale` escala mal el plano alfa de los formatos YUVA de más de 8 bits (128/255 salía como 2/1023), así que el color se convierte con swscale y **el plano alfa se escribe a mano**. |
| **El núcleo ya no depende de la GPU ni de la plataforma** | `core/timeline/effect_node.h`, `core/timeline/effect_factory.h`, `core/audio/audio_decoder_iface.h` | Los efectos se separaron en dos mitades: los DATOS (parámetros animables, ventana de tiempo, archivo) viven en el núcleo; el pipeline y los descriptor sets, en el render. El núcleo los crea por una fábrica abstracta que instala el lado del dibujo. Antes, `core/timeline/clip.h` arrastraba `vulkan.h` entero (1.245 cabeceras) y el COW de los snapshots creaba pipelines de Vulkan desde dentro de la capa "pura". Ahora el núcleo compila con **0 cabeceras de Vulkan** y la regla la hace cumplir el compilador, no un comentario. |
| **Las miniaturas de animación las calcula el motor** | `app/studio/preview_worker.cpp`, `app/studio/AnimationPanel.qml` | Las fórmulas de cada estilo de animación estaban **copiadas en QML**: si el motor cambiaba un estilo, la miniatura seguía enseñando el viejo, en silencio. Ahora el motor aplica la animación a una copia del clip y devuelve la pose evaluada. |
| **Curvas compartidas entre motor e interfaz** | `core/timeline/curves.h` | Las curvas de easing y el Catmull-Rom de las curvas de color estaban **copiados en QML**: si el motor cambiaba una fórmula, la vista previa seguía mostrando la antigua, en silencio. Ahora la pide al motor. |
| **El recorte de trazados de Lottie** (`tm`) | `core/interchange/path_trim.cpp`, `core/interchange/lottie_shapes.cpp` | El «escribir en» de After Effects: el rango va en porcentajes de la **longitud real** del trazado, así que hay que medir la curva (no la polilínea de control) y cortarla en el punto exacto. Ahora se hace, con De Casteljau, y el rango que da la vuelta se dibuja en dos trozos. |
| **Las formas cerradas de Lottie se dibujaban abiertas** | `core/serialize/json.h`, `core/interchange/lottie_shapes.cpp` | El campo «c» (cerrado) de un trazado es un **booleano** en JSON, y `asNum()` devolvía 0 para un booleano: toda forma cerrada perdía su último tramo (el rectángulo se dibujaba con tres lados, sin cerrar). Ahora un booleano se lee como número. |
| **Los degradados de Lottie** (`gf`/`gs`) | `core/interchange/lottie_shapes.cpp`, `app/studio/preview_worker.cpp` | Un relleno con degradado no se admitía: la forma salía **sin relleno** (solo se avisaba). Ahora se importan el relleno y el trazo con degradado, lineales y radiales, con sus paradas de color. |
| **Recorte de trazados en las formas** (como en After Effects) | `app/studio/shape_render.*`, `app/studio/ShapePanel.qml` | El «Dibujar trazo» era un automatismo (entrar, entrar y salir) y no se podía elegir **qué parte** del contorno se ve. Ahora hay un recorte de verdad: inicio, fin y desplazamiento en grados, medido sobre la longitud del trazado, que solo afecta al contorno (no al relleno), igual que en After Effects. |
| **La fusión de caminos de Lottie** (`mm`) | `core/interchange/lottie_shapes.cpp`, `app/studio/preview_worker.cpp` | El «combinar trazados» de After Effects: unión, resta, intersección y exclusión. El núcleo lleva los operandos y la operación (no sabe de geometría) y quien dibuja hace la operación booleana. Al implementarlo salió un bug: al hornear la posición de la capa en el dibujo, solo se movía el trazado, no los operandos de la fusión, así que la forma salía en la esquina. |
| **Las flechas mueven el clip** (como en After Effects) | `engine/edit_session.cpp`, `app/studio/Main.qml` | Mover un clip con el teclado era cosa de arrastrar el tirador. Ahora las flechas lo mueven un píxel de la composición (con ⇧, diez) y, si hay claves elegidas en la vista de capas, las mueven en el tiempo. El movimiento es una operación del motor (un gesto de deshacer ✓) y hay una orden (`nudge_clip`) para que la IA y los agentes lo hagan sin ratón. |
| **Las formas se exportan a Lottie como vectores** | `core/interchange/lottie.cpp`, `app/studio/preview_worker.cpp` | Antes una forma salía en el Lottie como una imagen rasterizada (un PNG embebido). Ahora sale como **vectores** (capa de formas, tipo 4): el trazado, el relleno y el trazo, más el recorte de trazados (`tm`). El archivo pesa menos y se puede editar en cualquier programa. Al hacerlo han salido dos bugs de la exportación: la **posición animada se exportaba mal** (solo la X, y como lista de una dimensión: Lottie la quiere multidimensional, con los dos componentes en la misma clave) y la posición no tenía en cuenta el centro del lienzo. |
| **El espacio de trabajo flotante** (RGBA16F) | `render/frame_renderer.*`, `render/vk/effect_node.cpp` | El lienzo de trabajo era de 8 bits: las altas luces se recortaban antes de poder mapear los tonos. Ahora los intermedios del compositor son **RGBA16F** y el pasado de display los baja a la pantalla. Va con interruptor (por defecto apagado ✓) y **en SDR da los mismos píxeles** que antes (comprobado por hash ✓). El formato va en la clave del caché de programas: el mismo efecto en 8 y en 16 bits son dos pipelines distintos. |
| **El ProRes 4444 con alfa sale en HDR (PQ/HLG)** | `platform/desktop/exporter.cpp` | Con el espacio de trabajo flotante y una fuente PQ, el ProRes 4444 lleva la señal **tal cual** (sin el pasado de display a SDR) y se marca **BT.2020 / PQ** (`smpte2084` + `bt2020nc`): el MOV abre en cualquier reproductor HDR sin recorte. La conversión a YUV usa la **matriz BT.2020** (no la de BT.709) y el plano va a 12 bits si el codificador los admite; los codificadores disponibles hoy (`prores_ks`) se quedan en 10 bits, así que el PQ sale a 10 bits — con margen, pero sin los 12 del ProRes 4444 XQ. Comprobado con un HEVC PQ de origen: `yuva444p12le` / `smpte2084` / `bt2020`, y en SDR el mismo archivo sale `bt709` sin cambios. |
| **La exportación usa la GPU de verdad** | `platform/desktop/exporter.cpp`, `render/vk/vulkan_context.cpp` | Se comprobó y se corrigió: el **H.264 y el HEVC** ya iban por el codificador **por hardware** de Apple (VideoToolbox ✓), y ahora también el **ProRes 422** (10 bits, sin alfa ✓). El ProRes 4444 **con alfa** sigue por software ✗ (el codificador de Apple lo pide a través de un `CVPixelBuffer` ✗, que es un camino específico de macOS). Antes, el ProRes iba siempre por software ✗ y, además, el programa le pasaba el perfil «high» (del H.264) ✗ → no abría ✗. La **GPU que se usa** es ahora la mejor de la máquina ✓ (antes se cogía la primera ✗: en un equipo con gráfica integrada y otra dedicada, podía irse por la lenta ✗). Lo que **no** va por GPU: la conversión de color (RGBA→YUV ✗, en CPU con swscale ✗) y la lectura del lienzo a la CPU ✗ (el readback ✗, documentado ✗). |
| **Las máscaras vectoriales de las capas** (como en After Effects) | `core/graphics/path.h`, `core/timeline/clip.h`, `app/studio/mask_render.cpp`, `app/studio/TransformOverlay.qml` | Una capa puede llevar sus propias máscaras: un camino Bézier que recorta su alfa ✓, con difuminado ✓, engorde ✓, opacidad ✓, inversión ✓ y los cuatro modos de combinar (sumar, restar, intersecar, diferencia ✓). El camino está en el núcleo ✓ (el mismo modelo que el importador de Lottie ✓, para no tener dos verdades ✓) y se serializa en el `.dcproj` ✓. El rasterizado lo hace la app (QPainter ✓) y el recorte el compositor (reutilizando el efecto `mask_composite` ✓). El camino se edita **en el lienzo** ✓: los puntos se arrastran ✓, con ⌥ se añade uno (el plumín ✓) y con ⌥clic sobre un punto se quita ✓; y son **curvas de verdad**: cada punto tiene sus tangentes, con sus tiradores ✓ (la entrada y la salida ✓). El plumín es de curvas ✓: al añadir un punto y arrastrar, el arrastre pone las dos tangentes (simétricas ✓, como en After Effects ✓). |
| **Las máscaras salían en el visor pero no en el export** | `platform/desktop/desktop_renderer.cpp`, `render/frame_renderer.h` | El dibujante de exportación es **otro** (mismo lienzo, otro conjunto de imágenes ✓) y no se enteraba de las máscaras ✗: el video salía **sin ellas** ✗, con el visor y el archivo sin parecerse ✗. Ahora el de exportación hereda las máscaras ✓. |
| **El nodo de curva y el teselador de caminos** | `core/graphics/path.cpp`, `app/studio/TransformOverlay.qml` | Al mover una tangente, la otra se mueve en sentido contrario ✓ (el nodo de curva de After Effects ✓). Y en el núcleo hay ya un **teselador** ✓: descompone un camino Bézier en una polilínea con un error máximo dado ✓ — es el paso previo del renderizador de caminos en la GPU ✓ (la GPU no sabe de Bézier ✓). |
| **El panel de animación petaba al abrirlo** | `app/studio/AnimationPanel.qml` | El commit `7a52231` (las miniaturas las calcula el motor ✓) quitó la propiedad `clock` ✓ y dejó una función que la usaba ✗: al abrir el panel salía un `ReferenceError` ✗. El reloj del vivo vuelve ✓. |
| **Regresión golden que falla** | `tools/golden.sh` | 120 casos por hash exacto de píxeles (incluyendo `scene_3d`, `time_warp`, `echo`, `time_difference` y `channel_grain`), en CTest. |
| **Capas 3D, cámara 3D y luz 3D** | `core/timeline/layer3d.h`, `core/timeline/transform_world.h`, `shaders/compositor.vert`, `shaders/copy.frag`, `app/studio/InspectorPanel.qml` | Proyección perspectiva real por homografía 3×3 (`projectModelMatrix3D`) con división en hardware (`gl_Position.w`) sin tocar el camino 2D; emparentado 3D en cadena (`worldModelMatrix3D`) y ordenación por profundidad en espacio de cámara (`worldLayerDepth`); pivote 3D (`anchor_z`); cámara 3D de 1/2 nodos (posición, punto de interés, orientación y FOV) con **profundidad de campo** (foco, apertura, iris y su giro; el radio sale por texel del plano de profundidad, `shaders/dof_bokeh.frag`) y luz puntual 3D (`Light3DData`: sombreado Lambertiano + especular Blinn-Phong de doble cara en `copy.frag`), todo animable con keyframes en el inspector y órdenes `set_layer_3d`, `set_camera` y `set_light`. |
| **Efectos de tiempo con historial en GPU y grano por canal** | `core/timeline/frame_history.h`, `render/frame_history.h`, `render/effects/catalog.cpp`, `shaders/echo.frag`, `shaders/time_difference.frag`, `shaders/channel_grain.frag` | Cola circular de fotogramas en GPU por clip (`GpuFrameHistory`) y efectos `time_warp`, `echo` (7 operadores de After Effects + decaimiento), `time_difference` (diferencia absoluta o con signo frente al fotograma desplazado) y `channel_grain` (grano fotoquímico independiente en R/G/B con respuesta en sombras/luces), con pruebas unitarias en `dcore_frame_history_tests` y casos golden. |
| **Sidechain por clip y presets de sonoridad por plataforma** | `core/audio/audio_mixer.*`, `core/audio/loudness.*`, `app/studio/AudioPanel.qml` | Cada clip puede elegir su rol en el ducking (`duckRole`: según pista, voz/manda, música/cede), el clip de voz específico ante el que cede (`sidechainSourceId`) y sus tiempos animables de ataque (`duckAttackMs`) y relajación (`duckReleaseMs`). Presets de sonoridad EBU R128 por plataforma (`social` −14 LUFS, `music` −16 LUFS, `cinema` −20 LUFS / −2 dBFS, `podcast` −23 LUFS) en el núcleo, en el medidor en vivo y en la exportación. |
| **CI + capas + formato** | `.github/workflows/ci-*.yml`, `tools/check_layers.py` | El núcleo no puede depender de la GPU sin que se note. |
| **Licencias y oferta de fuente** | `licenses/` | El paquete se distribuye con LGPL, avisos de terceros y oferta de fuente. |

### Deuda que queda documentada, no escondida

Lo que **sí** está resuelto y conviene tener presente (está en el historial
de commits, con su porqué):

- El núcleo ya no depende de la GPU ni de la plataforma (los efectos se
  separaron en datos y GPU, con una fábrica abstracta en medio).
- La matemática del motor no está duplicada en QML: las curvas, las poses de
  animación y las de los formularios de color las calcula el motor.
- El historial de deshacer está acotado por memoria y las LUT se comparten
  entre clones.
- La caché de fotogramas se expulsa en O(1).
- La exportación es atómica (escribe aparte y renombra).
- El HDR (PQ/HLG) se ve bien: la curva de la pista se lee, se deshace y se
  mapean los tonos.
- Lottie exporta e importa texto, imagen, sólidas, formas vectoriales,
  precomposiciones (aplanadas) y la animación de la transformación. Al
  importar, se entiende también el **recorte de trazados** (`tm`), los
  **degradados** (`gf`/`gs`), la **fusión de caminos** (`mm`: unión, resta,
  intersección y exclusión), el repetidor (`rp`) y las esquinas redondeadas
  (`rd`).

Lo que **queda** (y por qué no está), comprobado en el código y con su
evidencia, está en **[ESTADO.md](ESTADO.md)** ✓; el plan paso a paso de todo
esto, en **[PLAN.md](PLAN.md)** ✓.

- **El espacio de trabajo sigue siendo de 8 bits por defecto**, pero el
  **flotante ya está implementado** (`FrameRenderer::setFloatWorkspace` ✓):
  es un ajuste del proyecto ✓ (menú del lienzo ✓, orden `set_float_workspace` ✓),
  los intermedios del compositor son RGBA16F ✓ y la fuente se decodifica en
  **16 bits por canal** ✓ (una fuente de 10 bits no se recorta a 8 por el
  camino ✓). En SDR da **exactamente los mismos píxeles** que el camino de 8
  bits (hash ✓).
  La **exportación** en ese modo ya sale ✓: se lee un **destino de display
  de 16 bits** (`R16G16B16A16_UNORM`, no el lienzo flotante: esa copia se
  cuelga en MoltenVK ✓) y la conversión a YUV se hace a mano ✓ (`swscale` se
  rompe con un origen de 16 bits ✓). El ProRes sale a 10 bits
  (`yuva444p12le`) ✓. Con un proyecto PQ/HLG el archivo conserva la señal y
  se marca **BT.2020 / PQ (o HLG)** ✓, sin pasar por SDR ✓. Detalle en
  **[PLAN.md](PLAN.md)** ✓.
- **El preview copia cada fotograma a la CPU** (33 MB por fotograma a 4K). La
  vista previa adaptativa lo mitiga; el arreglo de fondo es un swapchain
  sobre el handle nativo de la ventana. Choca con que Qt Quick tenga su
  propio dispositivo Vulkan: compartirlo (o leer en uniones) es lo que falta.
- **El pipeline de render es síncrono** (cada fotograma espera a la GPU).
  Poner varios fotogramas en vuelo es lo que lo mejoraría; cambiar la espera
  sola es una regresión (medido: 232 → 66 fps a 4K).
- **Windows**: el **núcleo ya se compila y se prueba en el CI de Windows**
  (job «Solo el núcleo (Windows)») ✓; al arreglarlo ha salido que el núcleo
  usaba `M_PI`, que MSVC no define salvo que se pida `_USE_MATH_DEFINES`
  (`core/util/pi.h` ✓). Lo que **no** está es la app completa (Qt, FFmpeg y
  el Vulkan de Windows): falta el build y las pruebas.
- **Rotoscopia y trackers**: el **tracker de un punto** ya está en el núcleo ✓
  (`core/tracking/` ✓: la imagen en gris y su pirámide ✓, la correlación
  normalizada ✓, la cascada de la búsqueda ✓, el ajuste por mínimos cuadrados
  que da el subpíxel ✓ y la máscara que decide qué parte cuenta ✓; la prueba
  `dcore_tracking_tests` ✓ lo sigue con un error de 0,004 px ✓). Faltan el
  **tracker planar**, la estabilización de cámara y la **rotoscopia** (las
  **capas 3D**, la **cámara 3D**, la **luz 3D** y el **z-buffer** (con
  proyección perspectiva real, ordenación por profundidad, sombreado Lambertiano
  + Blinn-Phong y profundidad de campo ✓) ya están ✓).
  (Las **máscaras vectoriales** sí están ✓ — con el recorte del alfa ✓, los
  modos de After Effects ✓, el panel ✓ y el **editor de caminos** en el
  lienzo ✓ — y las **formas de camino libre** también ✓: se convierten en
  trazados Bézier editables y se exportan a Lottie como vectores ✓; y el
  **texto sobre un camino** ✓, con su editor en el lienzo ✓.)
- `TimelinePanel.qml` y `LayerTimeline.qml` siguen siendo dos vistas de la
  línea de tiempo (pistas y capas). Lo que estaba **copiado** (la regla: el
  paso entre marcas, los palos y el formato del tiempo) ya es un componente
  compartido (`TimelineRuler.qml` ✓); lo que queda NO es una copia: son dos
  layouts distintos con atajos distintos, y unificarlos del todo es
  reescribirlos (más riesgo que beneficio ahora mismo).
- **Línea de tiempo al estilo Premiere** (2026-10-25): **⌫ borra y cierra el
  hueco** (ripple delete, como en Premiere; antes era al revés), **Ctrl+B**
  corta donde está el cabezal, **Q/W** recortan el borde izquierdo/derecho del
  clip hasta el cabezal, y cada pista tiene su **botón de objetivo** (+1…) para
  elegir dónde va lo que se inserta. Además, dos operaciones que antes no
  existían: **roll** (arrastrar la unión entre dos clips pegados: los dos
  cambian de longitud y la unión se mueve, sin que nada más se mueva) y
  **slide** (arrastrar un clip en su interior: se desliza y sus dos vecinos
  se estiran para tapar el hueco, sin que la pista cambie de largo). Son
  operaciones del núcleo (`Timeline::rollClips` y `Timeline::slideClip`): el
  recorte normal *propaga* (si alargas un clip, los de detrás se mueven), así
  que no podía expresarlas. Pruebas: `dcore_edit_tests` (109 comprobaciones).
- Los **tiradores de canvas** (los puntos de la posición, la escala y el giro
  que se arrastran sobre la vista) siguen siendo solo de ratón: arrastrar es
  arrastrar. Lo que sí funciona ya con el teclado: las flechas mueven el clip
  elegido (un píxel de la composición; con ⇧, diez) o, si hay claves elegidas
  en la vista de capas, las mueven en el tiempo; y hay órdenes (`nudge_clip`,
  `select_clip`, `press_key`) para que un agente pueda hacerlo sin ratón.

## Code signing policy

**Free code signing provided by SignPath.io, certificate by SignPath Foundation**

The Windows installer is signed with a certificate issued by SignPath
Foundation (free code signing for open source projects). The signing policy —
who may sign, who reviews, who approves each release, and the privacy policy
— is published in [`CODE_SIGNING_POLICY.md`](CODE_SIGNING_POLICY.md), and it
is also linked from every release page.

Because the certificate belongs to the Foundation, Windows shows the publisher
as **SignPath Foundation**, not as Deathcore Studio. The full procedure
(including how to verify a signature) is in
[`docs/firma-windows-signpath.md`](docs/firma-windows-signpath.md).

## Licencia

Este proyecto se publica bajo **GNU Affero General Public License v3.0 (AGPL-3.0)** — consulta [`LICENSE`](LICENSE). Los avisos de terceros (FFmpeg LGPL v2.1+, LAME LGPL v2.0+ y mpg123 LGPL v2.1 —el codificador MP3—, Qt 6 LGPL v3, MoltenVK/Vosk Apache-2.0, EffectCraft/FilmCraft MIT y tipografías OFL) se detallan en [`licenses/THIRD_PARTY_NOTICES.md`](licenses/THIRD_PARTY_NOTICES.md).
