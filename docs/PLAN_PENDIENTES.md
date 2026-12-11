# Plan de ejecución · lo que falta (7 frentes)

> Generado desde el código en la sesión del 2026-11-01. Rutas verificadas
> contra el árbol de `f7996ae`+`847957a`. Para ejecutar en el Mac con el
> toolchain real (cmake, Qt 6, Vulkan/MoltenVK, FFmpeg). Orden = ESTADO.md.

## Cómo verificar (en el Mac)

1. `cmake -S . -B build && cmake --build build -j 8`
2. `DCORE_REQUIRE_GPU=1 ctest --test-dir build --output-on-failure` (27/27)
3. `bash tools/golden.sh` (120 casos; no regenerar sin justificación)
4. `python3 tools/check_layers.py` (núcleo sin GPU ni plataforma)
5. Un commit local por frente; sin push salvo orden explícita.

## 1 · Grupos de formas avanzados (2.1) — **HECHO** ✓

**Estado:** cerrado el 31 de octubre en el commit `0b8c984` (rama
`claude/agente-grupos-formas` ✓, integrada en `main` ✓). 31 ficheros ✓:
degradados ✓, recorte y fusión por sub-grupo ✓, y el camino de una parte ✓.
El golden crece a **90 casos** (los 88 antiguos idénticos ✓ + `scene_shapes` ✓)
y las pruebas de formas suben ✓. No hay nada que hacer aquí ✓.

## 2 · Fusión 3D (modos con espacio de cámara) — **HECHO** ✓

**Estado:** cerrado el 31 de octubre (commit `04830ea` ✓). Una capa 3D con un
modo de fusión distinto de Normal se mezcla en el **espacio de la cámara**
(After Effects ✓): el patrón es el que ve la cámara, sin la deformación de la
perspectiva ✓, y la silueta sigue en perspectiva ✓.

- `core/timeline/layer3d.h` · `cameraSpaceDepthCoeffs` ✓: la afín de
  1/Z_cam en la pantalla ✓ (EXACTA ✓, del plano de la capa en el espacio de
  cámara ✓).
- `shaders/copy_camera.frag` ✓: el muestreo en el espacio de la cámara ✓ (en
  un shader APARTE ✓, para que `copy.frag` no cambie ni un píxel ✓).
- `render/vk/compositor.{h,cpp}` · los pipelines de la cámara ✓.
- `render/frame_renderer.cpp` · se activa para las capas 3D con fusión ✓.
- Pruebas: `dcore_transform3d_tests` ✓ (la afín contra la profundidad exacta ✓)
  y el caso golden `scene_3d_blend` ✓ (los 94 casos antiguos intactos ✓).

**Las MÁSCARAS 3D también están hechas** ✓ (31 de octubre ✓): una máscara
puede tener **plano propio** ✓ (`Mask::posZ/rotX/rotY` ✓, relativos a la capa
✓ y animables ✓). Su camino se proyecta con ese plano ✓ y el recorte va
**después** de la proyección de la capa ✓ (si no, la máscara se recortaría en
el espacio de la fuente ✗ y la capa 3D perdería la perspectiva ✗). Caso
golden `scene_3d_mask` ✓.

**Lo que queda de este frente:** nada ✓ — las máscaras 3D y la fusión 3D están
hechas ✓.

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
- `.github/workflows/ci-windows.yml` · job «App completa (Windows)» (job `app_windows`)
  con `continue-on-error: true`.
- El job de formato (línea 71–74) también va con `continue-on-error` y se
  deja tal cual en este frente.

**Pasos:**
1. Ejecutar el job de Windows en CI y corregir errores de Qt + FFmpeg + Vulkan.
2. Quitar `continue-on-error` solo del job de Windows cuando esté en verde.

## 7 · Onboarding interactivo con recorrido guiado — **HECHO** ✓

**Estado:** cerrado el 30 de octubre (commit `c5582b7` en `main` ✓). El
recorrido guiado existe: `app/studio/TourDialog.qml` ✓ con seis pantallas y
una acción por paso ✓, el botón «Recorrido rápido (2 min)» en la bienvenida ✓
y el acceso en Ayuda › «Recorrido guiado» ✓. No hay nada que hacer aquí ✓.

## 8 · La cola de render (A2) — **HECHO** ✓

**Estado:** cerrado el 31 de octubre (commit `f71dc79` en `main` ✓). El
exportador se mueve a un hilo propio (`platform/desktop/export_job.{h,cpp}` ✓)
con su cola ✓, su progreso ✓ y su cancelación ✓; el visor sigue vivo
mientras exporta ✓ (el `GpuGate` cede el paso entre fotogramas ✓) y la
exportación lee el ORIGINAL mientras el visor usa el proxy ✓. Prueba:
`dcore_export_tests` (27 comprobaciones ✓).

## Lo que sigue abierto de verdad

1. ~~**B1 · la cámara como capa 3D**~~ ✓ **HECHO** (commit `a095542` ✓): la
   cámara es una CAPA ✓ (pista `TrackType::Camera` ✓, `Clip::cam` ✓). El
   formato del proyecto sube a la versión 2 ✓. Casos golden `scene_3d_cam` y
   `scene_3d_cam_dof` ✓, idénticos a sus contrapartes ✓.
2. **Fusión 3D** ✗ (frente 2 de este documento).
3. **La interfaz del tracker planar y el estabilizador** ✗ (frente 3: la
   matemática está ✓ y la interfaz del seguimiento de UN PUNTO también ✓
   —incluido el recuadro y el punto en el visor ✓—, pero falta el modo
   PLANAR en la interfaz ✓).
4. **Los efectos que faltan** ✗ (animate, partículas, relleno consciente).
5. **Zero-copy del decodificador** ✗, **preview sin copia a la CPU** ✗ y
   **fotograma en vuelo** ✗ (frentes 4 y 5).
6. **La app completa en Windows** ✗ (frente 6).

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
