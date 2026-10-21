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

Regresión (hash exacto de píxeles, 60 casos; sale con error si algo cambia):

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
   hace falta editar nada (se obtiene con GLOB).