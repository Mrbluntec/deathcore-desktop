# Deathcore Studio — Guía de desarrollo

Editor de animación todo en uno con núcleo C++ (Vulkan) e interfaz Qt 6.
Detalles de qué hay en cada carpeta y estado verificado: ver `README.md`.

## Compilar y probar

```
cmake -S . -B build
cmake --build build -j 8
ctest --test-dir build --output-on-failure
```

Regresión (fotogramas y audio de referencia, bit a bit):

```
./build/golden.sh before    # exportar referencia
./build/golden.sh after     # exportar el estado actual
./build/golden_cmp.sh       # comparar
```

Herramientas de verificación: `dcore_render_still` (dibuja a un archivo sin
ventana; `--sweep` recorre el catálogo de efectos), `dcore_preview` (ventana),
`--action` (pruebas de interfaz sin ratón; ver `app/studio/main.cpp`).

## Arquitectura

Jerarquía estricta de dependencias: `core` → `engine` → `render`/`platform` → `app`.

- `core/`: lógica pura y datos (línea de tiempo, proyecto, JSON, deshacer).
  Restricción: sin dependencias de GPU ni de plataforma — se prueba sin GPU.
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
2. Verificar: `ctest` (núcleo), `dcore_render_still` (GPU), `golden.sh`
   (regresión visual). Los cambios de comportamiento de edición pueden
   exigir actualizar la expectativa de `dcore_edit_tests`.
3. Plataformas: macOS (M-series, MoltenVK) con capas de validación activas;
   Windows aún sin compilar.