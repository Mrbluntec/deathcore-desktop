# Plan de ejecución · lo que falta (7 frentes)

> Generado desde el código en la sesión del 2026-11-01. Rutas verificadas
> contra el árbol de `f7996ae`+`847957a`. Para ejecutar en el Mac con el
> toolchain real (cmake, Qt 6, Vulkan/MoltenVK, FFmpeg). Orden = ESTADO.md.

## Cómo verificar (en el Mac)

1. `cmake -S . -B build && cmake --build build -j 8`
2. `DCORE_REQUIRE_GPU=1 ctest --test-dir build --output-on-failure` (27/27)
3. `bash tools/golden.sh` (88 casos; no regenerar sin justificación)
4. `python3 tools/check_layers.py` (núcleo sin GPU ni plataforma)
5. Un commit local por frente; sin push salvo orden explícita.

## 1 · Grupos de formas avanzados (2.1)

**Estado real:** el estilo de forma vive en la capa Qt, no en el núcleo.
- `app/studio/shape_render.h` · `ShapeStyle` (partes recursivas `parts`,
  `partIndex`, `trim*`, `movePart`). Usa `QColor` y `QVariantMap`.
- `app/studio/shape_render.cpp` · `collectDraws` (dibuja las partes sin
  trazo animado; el recorte solo en la principal).
- `core/graphics/shape.h` · `ShapeDraw` solo tiene colores sólidos.
- Degradados, recortes y fusiones por sub-grupo solo existen al importar Lottie:
  `core/interchange/lottie_shapes.h` (`Gradient`, `hasTrim`, `Kind::Merge`).

**Pasos:**
1. Núcleo: añadir a `core/graphics/shape.h` un `ShapeGradient` (tipo lineal /
   radial, paradas RGBA, puntos) y un modo de fusión a `ShapeDraw`.
2. App: añadir a `ShapeStyle` `gradient` (opcional), `mergeOp` y el recorte
   por parte; serializar en `toMap`/`fromMap` (`shape_render.cpp`).
3. `collectDraws`: aplicar recorte y degradado también a las partes.
4. Render: `shaders/` nuevo para el degradado en el camino de `path_renderer`
   (`render/vk/path_renderer.*`) y su SPIR-V en `assets/shaders/`.
5. UI: pestaña de forma en `app/studio/InspectorPanel.qml` con el editor de
   degradado y la selección de parte.
6. Lienzo: `app/studio/TransformOverlay.qml` para editar el camino de una parte.
7. Pruebas: `tests/shape_tests.cpp`, `tests/shape_gpu_tests.cpp`, nuevo caso
   golden `shape_gradient` en `tools/golden.sh`.

**Riesgo:** el golden cambia si el dibujo de formas cambia. Actualizar solo
con justificación explícita.

## 2 · Fusión 3D (modos con espacio de cámara)

**Estado real:** la profundidad ordena las capas, pero los modos de fusión
que usan el espacio de la cámara no se calculan en ese espacio.
- `render/frame_renderer.cpp` · orden de profundidad y composición por bloques.
- `render/vk/pipeline_util.h` · pipelines por modo de fusión.
- `core/timeline/clip.h` · `BlendMode`.

**Pasos:**
1. Listar los modos que dependen de la cámara (los que AE rompe en 3D).
2. Renderizar esas capas en un búfer intermedio del espacio de cámara antes
   de la proyección, y componerlo con el modo correspondiente.
3. Pruebas: `dcore_transform3d_tests` y un caso golden `scene_3d_blend`.

**Riesgo alto:** requiere GPU real. No validar sin Mac.

## 3 · Interfaz del tracker planar y estabilizador

**Estado real:** la matemática está y se prueba.
- `core/tracking/planar_tracker.{h,cpp}` · `PlanarTracker::estimate`,
  `CameraStabilizer` (retraso fijo `windowSize/2`).
- Pruebas: `dcore_planar_tracking_tests` (CMakeLists.txt, línea 380).
- Interfaz existente del punto: `app/studio/InspTrackTab.qml`,
  `app/studio/preview_worker_tracks.cpp`, órdenes en `commands_builtin.cpp`.

**Pasos:**
1. Worker: añadir modo planar a `preview_worker_tracks.cpp` (cuatro esquinas
   del recuadro → pares de puntos → `PlanarTracker::estimate`).
2. Pestaña: modo «Planar» en `InspTrackTab.qml` y botón «Estabilizar».
3. Órdenes IA: `track_planar` y reutilizar `stabilize_motion`.
4. Pruebas: caso nuevo en `dcore_planar_tracking_tests` y una orden MCP.

## 4 · Zero-copy del decodificador a la GPU

**Estado real:** el decodificador pasa por CPU y el preview copia cada
fotograma (33 MB a 4K).
- `platform/desktop/decode_pipeline.cpp`, `platform/desktop/gpu_transfer.cpp`,
  `platform/desktop/video_source.cpp`, `platform/desktop/desktop_renderer.cpp`.
- `platform/desktop/proxy_generator.cpp` (proxies ya en su sitio).

**Pasos:**
1. Medir primero: `dcore_render_still` con un clip 4K y tiempo por fotograma.
2. macOS: `CVPixelBuffer` de VideoToolbox → IOSurface → textura de MoltenVK,
   sin pasar por CPU (`gpu_transfer.cpp`).
3. Preview: sustituir la copia a CPU por la textura compartida.

**Riesgo alto:** solo validable en el Mac con VideoToolbox.

## 5 · Fotograma en vuelo (pipeline asíncrono)

**Estado real:** el render es síncrono. En `render/frame_renderer.cpp` no
encuentro sincronización por fences; confirmar antes de empezar con
`grep -rn "Fence\|vkWaitForFences" render/`.

**Pasos:**
1. Confirmar la espera síncrona y medirla.
2. Dos o tres fotogramas en vuelo con semáforos y fences por fotograma.
3. Validar con las capas de validación de Vulkan activas (ya en el Mac).

## 6 · App completa en Windows

**Estado real:** el núcleo compila en CI; el job de la app no está verificado.
- `.github/workflows/ci.yml` · job «App completa (Windows)» (línea 112–114)
  con `continue-on-error: true`.
- El job de formato (línea 71–74) también va con `continue-on-error` y se
  deja tal cual en este frente.

**Pasos:**
1. Ejecutar el job de Windows en CI y corregir errores de Qt + FFmpeg + Vulkan.
2. Quitar `continue-on-error` solo del job de Windows cuando esté en verde.

## 7 · Onboarding interactivo con recorrido guiado

**Estado real (corregir ESTADO):** ya existe `app/studio/TourDialog.qml`,
además de `WelcomeDialog.qml` y la escena de ejemplo. ESTADO dice que no hay
recorrido guiado; revisar primero si `TourDialog.qml` ya lo cubre.

**Pasos:**
1. Leer `TourDialog.qml` y decidir qué falta (¿«¿qué es esto?» por panel?).
2. Completar el recorrido sobre la escena de ejemplo.
3. Acción de prueba `insptab:<id>` / `seltrack:<índice>` para validarlo.

## Actualizar al cerrar cada frente

- `PROJECT_MAP.md`: checkpoint (menos de 150 líneas).
- `ESTADO.md`: marcar ✓ lo verificado en el código.

## Bitácora de la sesión (2026-11-01)

- Se revisó PROJECT_MAP.md: ruta de `project_io` corregida, errata «Maven» → «MCP»
  y sección de Design Tokens añadida (commit `847957a`).
- Entorno de ejecución: VM Linux aarch64, sin sudo. `cmake` 4.4.4 instalado en
  el espacio de usuario. Sin Qt 6, Vulkan ni FFmpeg, así que no se puede compilar
  la app ni correr el golden desde aquí.
- Frente 1 (grupos de formas): exploración hecha; el estilo de forma está en Qt
  (`shape_render.h`). No se escribió código; bloqueado hasta validar en el Mac.
- Decisión del Señor: plan por frente (opción recomendada), sin código sin verificar.
