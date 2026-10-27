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

Regresión (hash exacto de píxeles, 84 casos; sale con error si algo cambia):

```
bash tools/golden.sh            # comparar con tests/golden/hashes.txt
bash tools/golden.sh --update   # regenerar la referencia (solo si el cambio es intencionado)
```

Otros controles (también en el CI, `.github/workflows/ci.yml`):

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

## Estado verificado (2026-10-27) — Resumen para agentes

- **Suites CTest**: **22/22 en verde** (`ctest --test-dir build --output-on-failure`).
- **Regresión Golden**: **84 casos** (`tests/golden/hashes.txt`, 42 bloques a `0.500 s` y `1.500 s`). Nunca regenerar ni alterar hashes existentes sin justificación explícita.
- **Capas**: `python3 tools/check_layers.py` (`capas: ok`). `core/` no incluye nada de Vulkan, Qt ni FFmpeg.
- **Hitos recién completados (no volver a implementar)**:
  1. **3D completo (Fase 3)**:
     - Transformación 3D por capa (`Layer3D` en `core/timeline/layer3d.h`: `is3D`, `acceptLights`, `posZ`, `rotX`, `rotY`, `rotZ`, `anchorZ`) y emparentado 3D en cadena (`worldModelMatrix3D`, `worldLayerDepth` en `core/timeline/transform_world.h`).
     - Proyección perspectiva exacta por homografía 3×3 (`projectModelMatrix3D`) hacia el `mat3` del compositor y división perspectiva en hardware (`gl_Position = vec4(t.xy, 0.0, max(t.z, 1e-4))` en `shaders/compositor.vert`); para capas 2D `t.z = 1.0`, idéntico bit a bit.
     - Ordenación por profundidad en bloques contiguos de capas 3D en `FrameRenderer::render` (`render/frame_renderer.cpp`), usando las capas 2D como separadores al estilo After Effects.
     - Cámara 3D de 1/2 nodos (`Camera3D` en `core/timeline/layer3d.h`) y Luz puntual 3D (`Light3DData`: sombreado Lambertiano + especular Blinn-Phong de doble cara evaluado en `layer3DLighting` y aplicado en `shaders/copy.frag` via `Push::lightMult` / `Push::lightAdd`), animables con keyframes en `InspectorPanel.qml` (`fxIndex: -2` cámara, `fxIndex: -3` luz) y órdenes `set_layer_3d`, `set_camera`, `set_light`.
     - Caso golden `scene_3d` y suite `dcore_transform3d_tests`.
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
  4. **Audio fino: Sidechain por clip y presets de sonoridad (Fase 7)**:
     - En `Clip` (`core/timeline/clip.h`): `duckRole` (`0`=según pista, `1`=voz/manda, `2`=música/cede), `sidechainSourceId` (`0`=cualquier voz, `>0`=ID de clip específico) y propiedades animables `duckAttackMs` (`"duck_attack"`) y `duckReleaseMs` (`"duck_release"`).
     - En `AudioMixer::renderInto` (`core/audio/audio_mixer.cpp`): mezcla en dos pasadas con RMS individual por clip activo (`clipRms_`) y envolvente attack/release independiente por instancia de clip (`clipDuckGain_`).
     - Presets de sonoridad por plataforma en `core/audio/loudness.h` (`loudnessPresetForPlatform`, `planLoudnessForPlatform`: `social` −14 LUFS, `music` −16 LUFS, `cinema` −20 LUFS / −2 dBFS, `podcast`/`ebu_r128` −23 LUFS) y selector en vivo en `app/studio/AudioPanel.qml` junto con la sección `SIDECHAIN DEL CLIP`.
     - Pruebas en `dcore_audio_sidechain_tests`, `dcore_audio_loudness_tests` y `dcore_edit_tests`.

## Qué queda pendiente (ver `PLAN.md` para el detalle)

1. **Fase 1.2 / 2.2**: ~~Difuminado (`feather`) y expansión (`expansion`) de las máscaras vectoriales~~ ✓ (hecho: el refinado es de GPU, `shaders/mask_refine.frag` ✓, con sus dos pases de desenfoque de caja ✓; y de paso se arregló el fallo de que una máscara con difuminado tapaba la capa entera ✗). Falta: **rasterizar las formas directamente en el path renderer de GPU** (las formas viven en la capa de la app, no en el núcleo ✓) y las **múltiples máscaras por capa** (el acumulador del shader ya está ✓, pero la interfaz solo usa la primera ✓).
2. **Fase 2.1**: Grupos de formas avanzados en el editor (edición de `Trim Paths`, `Merge Paths` y degradados por sub-grupo en el inspector, y edición con el plumín de sub-partes de un grupo en `TransformOverlay.qml`).
3. **Fase 3 (extras)**: Profundidad de campo (post-proceso de cámara 3D) y z-buffer para intersección píxel a píxel entre planos 3D.
4. **Fase 4**: Tracker de un punto / planar y rotoscopia asistida.
5. **Fase 8**: Captura desde la UI con atajo de teclado, selector de adaptador GPU en Preferencias, Onboarding interactivo con proyecto de ejemplo, Manual integrado y verificación del build completo en una máquina Windows real.
