# Deathcore Studio — Guía de desarrollo

Editor de animación todo en uno con núcleo C++ (Vulkan) e interfaz Qt 6.
Detalles de qué hay en cada carpeta y estado verificado: ver `README.md`.

## Compilar y probar

```
cmake -S . -B build
cmake --build build -j 8
ctest --test-dir build --output-on-failure
```

Traducciones (tras tocar textos de la interfaz):

```
cmake --build build --target update_translations   # regenera los .ts
cmake --build build --target release_translations  # compila los .qm
```

Regresión (hash exacto de píxeles, 120 casos; sale con error si algo cambia):

```
bash tools/golden.sh            # comparar con tests/golden/hashes.txt
bash tools/golden.sh --update   # regenerar la referencia (solo si el cambio es intencionado)
```

En Windows el golden elige solo la referencia de la GPU sondeada:
`tests/golden/hashes-windows-<amd|nvidia|intel>.txt`. Se puede forzar con
`GOLDEN_REF=<fichero>` (o `DCORE_GOLDEN_REF` en CMake). Si no hay referencia
para esa GPU, el golden se **omite** (código 77), nunca se aprueba.

El golden usa el directorio `build/` por defecto. Si ese directorio está
configurado para otra ruta (el repo se movió de sitio y quedó un `build/`
viejo), el script **se niega** a comparar en lugar de dibujar con un binario
de otro código: pasa `BUILD=<dir>` con uno configurado para este árbol.

El repo vive en "/Volumes/Miguel SSD": **la ruta tiene un espacio**. El
proyecto ya compila desde ahí (las traducciones usan `lrelease` propio y el
GLOB de shaders filtra los `._*` que macOS escribe en exFAT), pero al
componer órdenes de shell hay que citar las rutas: el shell parte las que no.

Conectar un agente (Claude Code, Claude Desktop) al editor:

```
bash tools/connect_mcp.sh            # registrar en Claude Code
bash tools/connect_mcp.sh --desktop  # además, en Claude Desktop
powershell -File tools\connect_mcp.ps1 [-Desktop]   # equivalente en Windows
```

Otros controles (también en el CI, `.github/workflows/ci-*.yml`):

```
python3 tools/check_layers.py   # el núcleo no puede depender de la GPU ni de la plataforma
bash tools/check_format.sh      # formato del código (clang-format)
bash tools/build_shaders.sh     # compilar los shaders a SPIR-V a mano
```

Herramientas de verificación: `dcore_render_still` (dibuja a un archivo sin
ventana; `--sweep` recorre el catálogo de efectos; `--hash` imprime el hash de
los píxeles), `dcore_preview` (ventana), `--action` (pruebas de interfaz sin
ratón; ver `app/studio/main.cpp`).

La aplicación también habla **MCP** por la entrada/salida estándar
(`dcore_studio --mcp`): las herramientas son el registro de órdenes, así que un
agente hace exactamente lo mismo que la persona. Y exporta a **Lottie**
(`core/interchange/lottie.cpp`), formato que After Effects no puede exportar.

## Arquitectura

Jerarquía estricta de dependencias: `core` → `engine` → `render`/`platform` → `app`.

- `core/`: lógica pura y datos (línea de tiempo, proyecto, JSON, deshacer,
  Lottie). Restricción: sin dependencias de GPU ni de plataforma — se prueba
  sin GPU. La regla la hace cumplir el compilador (el núcleo no incluye
  vulkan.h) y tools/check_layers.py la vigila en cada build.
  · Los efectos tienen dos mitades: los DATOS en core/timeline/effect_node.h
    y el pipeline en render/vk/effect_node.h (GpuEffectNode). El núcleo los
    crea por la fábrica de core/timeline/effect_factory.h, que instala el
    lado del dibujo.
  · El decodificador de audio es igual: la interfaz está en el núcleo
    (core/audio/audio_decoder_iface.h) y la implementación en la plataforma.
- `engine/`: `EditSession` orquesta las ediciones sobre el núcleo (escritorio);
  `engine.cpp` es la variante de Android y no compila aquí.
- `render/`: Vulkan (compositor, catálogo de efectos, shaders en `shaders/`
  compilados a SPIR-V vía `cmake/shaders.cmake`; los .spv viven en `assets/shaders`).
- `platform/`: lectores de escritorio (FFmpeg/VideoToolbox, tubería de
  decodificación, exportación).
- `app/studio/`: interfaz Qt Quick 6. Habla con el motor por señales
  (`StudioController` → `PreviewWorker`); cada edición pasa por `EditSession`
  para que deshacer/guardar funcionen solos.

## Estándares

- C++20/23. SOLID, DRY, cero código de relleno, sin TODO en rutas de producción.
- Nombres: espacio `dcore`; clases `PascalCase`; métodos/variables `camelCase`;
  privados con `_` final.
- Rendimiento: complejidad óptima (O(1), O(n log n)); sin asignaciones en el
  bucle de dibujo; RAII; sin data races (UI ↔ motor por señales/átomos).
- Errores: sin fallos silenciosos; fallo rápido ante invariantes rotos.
- Convención de edición: UN gesto = UN paso de deshacer (`beginGesture`/
  `endGesture`, `editTrackedIf` no deja pasos vacíos).
- Paridad con Android: los nombres de propiedades animables y del formato de
  proyecto deben coincidir con `engine.cpp` (p. ej. `resolveAnimProp`).

## Flujo de trabajo

1. Datos en `core/` → lógica en `engine/` → cable a `render/` o `app/`.
2. Verificar: `ctest` (todo, incluido el golden), `dcore_render_still` (GPU),
   `tools/golden.sh` (regresión visual). Los cambios de comportamiento de
   edición pueden exigir actualizar la expectativa de `dcore_edit_tests`.
3. Plataformas: macOS (M-series, MoltenVK) con capas de validación activas;
   Windows aún sin compilar.
4. La app puede hablar MCP por la entrada/salida estándar (`--mcp`): las
   herramientas son el registro de órdenes, así que un agente hace lo mismo
   que la persona.
4. Los shaders se compilan en el build (`cmake/shaders.cmake`): si editas un
   `.frag`, el SPIR-V se regenera solo. Para tocar la lista de shaders no
   hace falta editar nada (se obtiene con GLOB). Al añadir o modificar shaders,
   copia los `.spv` generados de `build/assets/shaders/` a `assets/shaders/`.

## Estado verificado (2026-12-03) — Resumen para agentes

- **Suites CTest**: **38/38 en verde** con `DCORE_REQUIRE_GPU=1 ctest --test-dir build --output-on-failure` (sin esa variable, una máquina sin Vulkan marca las pruebas de GPU como OMITIDAS —código 77—, nunca como aprobadas; ver `tests/gpu_skip.h`).
- **Repositorio**: remoto privado `origin` = github.com/Mrbluntec/deathcore-desktop; el CI corre en cada push con cuatro jobs: la app en macOS, el núcleo en Linux (sin GPU), el núcleo en Windows y la app en Windows (esta última en `continue-on-error`). **No hay jobs de sanitizers**: la opción `-DDCORE_SANITIZE=address|thread` existe y se usa en local, pero ningún job la activa.
- **Sanitizers**: `-DDCORE_SANITIZE=address` (ASan+UBSan) o `=thread` (TSan), aplicados a todo el árbol. En Windows (MSVC) solo `address` (sin UBSan/TSan): `powershell -File tools\asan_windows.ps1 -Build` compila `build-win-asan` y sin `-Build` lanza la app con ASan (informe en `build-win-asan\asan.log`); necesita el componente «C++ AddressSanitizer» de Visual Studio.
- **Regresión Golden**: **120 casos** (`tests/golden/hashes.txt`, 59 bloques a `0.500 s` y `1.500 s`). Nunca regenerar ni alterar hashes existentes sin justificación explícita.
- **Capas**: `python3 tools/check_layers.py` (`capas: ok`). `core/` no incluye nada de Vulkan, Qt ni FFmpeg.
- **Hitos recién completados (no volver a implementar)**:
  1. **3D completo (Fase 3)**:
     - Transformación 3D por capa (`Layer3D` en `core/timeline/layer3d.h`: `is3D`, `acceptLights`, `posZ`, `rotX`, `rotY`, `rotZ`, `anchorZ`) y emparentado 3D en cadena (`worldModelMatrix3D`, `worldLayerDepth` en `core/timeline/transform_world.h`).
     - Proyección perspectiva exacta por homografía 3×3 (`projectModelMatrix3D`) hacia el `mat3` del compositor y división perspectiva en hardware (`gl_Position = vec4(t.xy, 0.0, max(t.z, 1e-4))` en `shaders/compositor.vert`); para capas 2D `t.z = 1.0`, idéntico bit a bit.
     - Ordenación por profundidad en bloques contiguos de capas 3D en `FrameRenderer::render` (`render/frame_renderer.cpp`), usando las capas 2D como separadores al estilo After Effects.
     - Cámara 3D de 1/2 nodos (`Camera3D` en `core/timeline/layer3d.h`) y Luz puntual 3D (`Light3DData`: sombreado Lambertiano + especular Blinn-Phong de doble cara evaluado en `layer3DLighting` y aplicado en `shaders/copy.frag` via `Push::lightMult` / `Push::lightAdd`), animables con keyframes en `InspectorPanel.qml` (`fxIndex: -2` cámara, `fxIndex: -3` luz) y órdenes `set_layer_3d`, `set_camera`, `set_light`.
     - Profundidad de campo de la cámara 3D (foco, apertura, iris y su giro; el radio sale por texel del plano de profundidad, `shaders/dof_bokeh.frag`, golden `scene_3d_dof`) y luz puntual 3D con sombreado Lambertiano + Blinn-Phong (`Light3DData`, `layer3DLighting`, aplicado en `shaders/copy.frag`).
     - Caso golden `scene_3d` y suite `dcore_transform3d_tests`.
     - **Las MÁSCARAS 3D** (31 de octubre ✓): una máscara puede tener PLANO
       PROPIO (`Mask::posZ/rotX/rotY` ✓, relativos a la capa ✓ y
       animables ✓). Su camino se proyecta con ese plano (vértice a vértice ✓)
       y el recorte va DESPUÉS de la proyección de la capa ✓ (si no, la
       máscara se recortaría en el espacio de la fuente ✗ y la capa 3D
       perdería la perspectiva ✗). Caso golden `scene_3d_mask` ✓. Los tres
       valores se editan en `InspMasksTab.qml` ✓ (solo en capas 3D ✓) y por
       la orden `set_mask` ✓ (también por MCP ✓).
     - **La mezcla en el espacio de la cámara** (31 de octubre ✓): una capa 3D
       con un modo de fusión distinto de Normal se mezcla como la ve la cámara
       (After Effects ✓) — el patrón sin la deformación de la perspectiva ✓ y
       la silueta en perspectiva ✓. Va en un shader APARTE
       (`shaders/copy_camera.frag` ✓) para que `copy.frag` no cambie ni un
       píxel (el golden es de hash bit-exacto ✓). La profundidad por píxel sale
       de la afín de 1/Z_cam en la pantalla (`cameraSpaceDepthCoeffs` ✓, en
       `core/timeline/layer3d.h` ✓; la afín es EXACTA ✓, no una aproximación
       por puntos ✓). Caso golden `scene_3d_blend` ✓.
  2. **Las máscaras vectoriales, todas en la GPU**: el camino se rasteriza en
     la GPU (`render/vk/path_renderer.*`, con MSAA 4× y stencil ✓) y el
     refinado (difuminado, engorde, inversión, opacidad) también
     (`shaders/mask_refine.frag` ✓, `render/effects/mask_refine.*` ✓). Las
     máscaras salen nítidas al exportar ✓ (antes se rasterizaban en CPU a la
     resolución de la vista ✗). Prueba: `dcore_path_render_tests` (25
     comprobaciones, con las capas de validación de Vulkan encendidas ✓).
  3. **Efectos de tiempo e imagen (Fase 6)**:
     - Cola circular de fotogramas en GPU por clip (`GpuFrameHistory` en `render/frame_history.h`) y matemática pura en `core/timeline/frame_history.h` (`dcore::time_warp`, `dcore::echo`, `dcore::time_diff`), probada en `dcore_frame_history_tests`.
     - Efectos `time_warp`, `echo` (7 operadores AE + decaimiento), `time_difference` (diferencia temporal con umbral/contraste) y `channel_grain` (grano fotoquímico independiente por canal R/G/B), registrados en `render/effects/catalog.cpp`, con shaders en `shaders/*.frag`, etiquetas en `app/studio/Theme.qml` y casos golden en `tools/golden.sh`.
     - **Partículas, primera rebanada**: la simulación es FUNCIÓN PURA del instante en `core/effects/particles.h` (balística cerrada + turbulencia por octavas + hash entero; sin GPU, `dcore_particle_tests` con determinismo bit a bit) y la GPU pinta sprites instanciados en `render/effects/particles.cpp` (quad desde `gl_VertexIndex`, SSBO por instancia escrito por CPU, mezcla premultiplicada, programa en el caché compartido de `GpuEffectNode`). El `DescriptorPool` reserva hueco para STORAGE_BUFFER. Golden `particles` (0,5 y 1,5 s).
  4. **El tracker de un punto (Fase 4)**: en `core/tracking/` ✓ (núcleo puro:
     sin GPU ni plataforma ✓, solo la biblioteca estándar ✓).
     - `core/tracking/image_pyramid.h`: la imagen de un solo canal (`GrayImage`) y su pirámide (`ImagePyramid`), con desenfoque binomial de cinco taps antes de reducir a la mitad.
     - `core/tracking/correlation.h`: la correlación normalizada (`CorrelationBlock`) con sus momentos en tablas acumuladas (`ImageMoments`) y la máscara que decide qué parte de la plantilla cuenta.
     - `core/tracking/point_tracker.h`: `PointTracker::follow(previousFrame, currentFrame)` devuelve el desplazamiento; la búsqueda es una cascada en pirámide y el subpíxel sale de un ajuste por mínimos cuadrados (Gauss-Newton) con modelo de luz afín (ganancia y nivel), que es lo que hace que el tracker aguante un cambio de luz.
     - La plantilla se corta del fotograma ANTERIOR con precisión de subpíxel: si se cortara en entero, el desplazamiento arrastraría medio píxel de redondeo.
     - Cota del ajuste fino (`point_tracker.cpp`): si el descenso de Gauss-Newton se aleja del pico de la correlación más que el doble del radio de búsqueda, gana el pico (en ruido puro el descenso se deslizaba a cientos de px con score alto; lo destapó la prueba real del estabilizador con un salto medido de 345 px).
     - Prueba: `dcore_tracking_tests` (41 comprobaciones); sigue un rasgo sintético que se mueve 3,4 px y −2,6 px con un error de 0,004 px (el plan pedía < 1 px), además de la cota contra cerraduras falsas en ruido puro.
     - `core/tracking/planar_tracker.{h,cpp}`: el tracker planar (homografía 3×3 con RANSAC propio) y `CameraStabilizer` (ventana centrada con retraso fijo de `windowSize/2`; la cola la entrega `flush`).
en segundos y las claves como MAPAS por clave (`{"t","v","c"}`, ya que una lista de listas se aplana ✓), con nombre `offset_px_[t_s,value,curve]` en píxeles del lienzo ✓).

     - Seguimiento → MÁSCARA (fase 4 ✓): `Mask` con offsets animables
       `px`/`py` en px de COMPOSICIÓN (`clip.h`, serialización condicional ✓);
       el selector «Aplicar a» en la pestaña (+ orden `track_point` con
       `mask: 1..n` ✓, solo «seguir rasgo» ✓) hace que la máscara persiga al
       rasgo **SIN mover el contenido**: claves = desplazamiento BRUTO del
       rasgo (−s.vx·compW/2, Interp::Linear, primera clave 0 ✓; verificado:
       rasgo +8 px/f sobre lienzo 1920 → offset +24 px/f, σ 0,42 ✓, transform
       sin claves ✓). Render: offsets evaluados POR CABEZAL en
       `refreshMasks(tl, head)` (incluidos en la firma: solo se redibuja si
       cambian ✓), `GpuMask.offX/offY` y desplazamiento del camino antes de
       la conversión de espacio (Plan B CPU incluido ✓). «Quitar el
       seguimiento» también borra los offsets de máscara del rango ✓. El
       publicado de claves usa MAPAS por clave (`{"t","v","c"}` ✓): una lista
       de listas se aplana en la cadena QVariant ✗.
     - La INTERFAZ de los trackers está: pestaña «Seguimiento» del inspector (`InspTrackTab.qml`, clip de vídeo), recuadro en porcentajes persistente (`TrackerRegion` en `clip.h`, `trackCx/Cy/W/H` en `project_io.cpp`), botones «Seguir rasgo»/«Estabilizar la cámara»/«Cancelar»/«Quitar el seguimiento», análisis en hilo aparte (`app/studio/preview_worker_tracks.cpp`, el ORIGINAL decodificado a Nv12 en software) y órdenes de la IA (`set_tracker_region`, `track_point`, `stabilize_motion`, `clear_tracking`). Regla del signo verificada con claves reales: «seguir» escribe −Δ (−0,0250/f con +8 px/f y escala 1); «estabilizar» escribe la corrección contra el temblor (±20 px senoidal → claves ±0,06 NDC ✓; el paneo constante queda casi nulo, σ 0,004 ✓). El mapeo del tiempo del clip es LOCAL: `timelineForSource(pts − clipIn) + start`.
     - Falta: la máscara que sigue un tracker, el planar con interfaz y la rotoscopia (lo único que hay es el «shake» como comportamiento).
  5. **Audio fino: Sidechain por clip y presets de sonoridad (Fase 7)**:
     - En `Clip` (`core/timeline/clip.h`): `duckRole` (`0`=según pista, `1`=voz/manda, `2`=música/cede), `sidechainSourceId` (`0`=cualquier voz, `>0`=ID de clip específico) y propiedades animables `duckAttackMs` (`"duck_attack"`) y `duckReleaseMs` (`"duck_release"`).
     - En `AudioMixer::renderInto` (`core/audio/audio_mixer.cpp`): mezcla en dos pasadas con RMS individual por clip activo (`clipRms_`) y envolvente attack/release independiente por instancia de clip (`clipDuckGain_`).
     - Presets de sonoridad por plataforma en `core/audio/loudness.h` (`loudnessPresetForPlatform`, `planLoudnessForPlatform`: `social` −14 LUFS, `music` −16 LUFS, `cinema` −20 LUFS / −2 dBFS, `podcast`/`ebu_r128` −23 LUFS) y selector en vivo en `app/studio/AudioPanel.qml` junto con la sección `SIDECHAIN DEL CLIP`.
     - Pruebas en `dcore_audio_sidechain_tests`, `dcore_audio_loudness_tests` y `dcore_edit_tests`.

## Hechos tras la auditoría del 2026-10-27 (no volver a implementar)

- **Varias máscaras por capa** en la GPU, combinadas (sumar/restar/intersecar/diferencia) con un acumulador de dos imágenes; el inspector elige qué máscara se edita en el visor. `PathRenderer` guarda **una malla por clave** con retiro diferido (`kRetireFrames`); `MaskRefineEffect::levelsFor` es la única fórmula de radio/borde (arregla el engorde sin difuminado).
- **Tabla de propiedades animables** compartida con Android: `core/timeline/anim_props.h` (añadir una fila = propiedad animable en los dos motores).
- **Semántica de ripple del núcleo** (verificada con `dcore_core_tests` 111/0 y `dcore_edit_tests` 82/0): *cerrar espacio* elimina la **capa que vivía entera dentro del tramo borrado** (se va con su metraje; el resto de su pista corre la fila completa) y *recortar el borde izquierdo* desplaza los clips **posteriores** para cerrar el hueco (antes los anteriores). Cambios de comportamiento: actualizar la expectativa en `tests/` y no reintroducir el barrido de huérfanos sobre la pista origen (un bug propio que las pruebas destaparon).
- **Cadencia racional**: `core/time/frame_rate.h` (`FrameRate`, NTSC exacta); el exportador la usa.
- **Tiempo real**: `LiveAudio` sin cerrojos (buzones atómicos + seqlock), `LoudnessMeter::History::Live` (histograma O(1)), `ThreadPool::parallelFor` sin reservas, `Compositor::composite` con `std::span`.
- **Órdenes**: `CmdTraits` con nombre (`Mutating | Ai | Palette | NeedsClip | FileAccess`).
- **Expresiones**: un vigilante persistente por motor (no un hilo por evaluación); `dcore_expressions_tests`.
- Los `.spv` de `assets/shaders/` están todos versionados y al día; el CI falla si alguno no coincide.

## Interfaz: el inspector en pestañas (2026-10-28)

- `app/studio/InspectorPanel.qml` es solo el armazón: cabecera de la selección,
  riel de pestañas a la derecha (`tabs`, contextual al tipo de clip) y un
  `Loader` por pestaña (lo que no se ve no existe). Pestañas:
  `InspTransformTab`, `InspTextTab` (texto o forma), `ColorPanel`,
  `InspEffectsTab`, `InspAnimationTab`, `InspMasksTab`, `Insp3DTab`,
  `AudioPanel`, `InspClipTab`, `SubtitlesPanel`, y `TrackInspector` al elegir
  la cabecera de una pista (`win.selectTrack`).
- Los grupos son `InspSection` (plegables; el estado se guarda en el singleton
  `InspectorState`, categoría de ajustes `inspector`).
- La propiedad del clip elegido se llama `clipData` (no `clip`: taparía
  `Item.clip` y las pestañas, tipadas como `InspectorPanel`, leerían un bool).
- La barra superior (Editar/Color/Audio/Subtítulos) solo abre pestañas.
- Acciones de prueba: `insptab:<id>` y `seltrack:<índice>[:a]`.

## Qué queda pendiente

**El inventario completo, fase por fase y comprobado en el código, está en
[`ESTADO.md`](ESTADO.md)** ✓. En corto:

1. **Fase 2.1**: Grupos de formas avanzados en el editor (degradados, recortes y fusiones por sub-grupo en el inspector, y edición del camino de una parte de un grupo en `TransformOverlay.qml`). (La **fase 2.2** —las formas en el path renderer de GPU— se cerró el 30 de octubre ✓: la geometría de las formas vive ya en el núcleo ✓ y el motor las rasteriza en la GPU ✓, con el mismo renderizador de caminos que las máscaras ✓.)
3. **Fase 3 (extras)**: la **fusión 3D** (el z-buffer ✓, la profundidad de campo ✓ y las luces ✓ ya están).
4. **Fase 4**: el tracker **de un punto** ya está ✓ (`core/tracking/` ✓, núcleo puro ✓, con `dcore_tracking_tests` ✓); el **tracker planar** (homografía + RANSAC ✓) y el **estabilizador de
   cámara** (ventana centrada con retraso fijo ✓) ya están en
   `core/tracking/planar_tracker.{h,cpp}` ✓, con
   `dcore_planar_tracking_tests` (24 comprobaciones ✓); falta su **interfaz**
   ✗ y la rotoscopia asistida ✓.
5. **Fase 8**: la **app completa en Windows** (el núcleo ya compila y se prueba en el CI ✓; el job de la app está en `continue-on-error`) y el **onboarding interactivo** con proyecto de ejemplo (la bienvenida ✓ y la escena de ejemplo ✓ ya existen; el recorrido guiado no). El panel de preferencias ✓, el manual integrado ✓, la captura de la ventana ✓ y el selector de GPU ✓ ya están.
6. **Transversales**: la copia cero del decodificador a la GPU, el preview que copia cada fotograma a la CPU y el pipeline de render síncrono. El **sistema de proxies** ya está ✓ (edición y vista previa con una copia ligera a 1/4 de línea; la exportación, siempre el original ✓).
7. **Las formas en la GPU** ya están ✓ (la forma es geometría del núcleo ✓ y la rasteriza el `PathRenderer` ✓) y el **tracker de un punto** ✓; falta la interfaz de ambos ✗.
