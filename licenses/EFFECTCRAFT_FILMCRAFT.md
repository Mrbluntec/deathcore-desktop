# EffectCraft y FilmCraft · Atribución

Deathcore Studio porta a C++ y a shaders algoritmos de dos proyectos de código
abierto del ArtCraft Team, escritos en Rust:

- **EffectCraft** — https://github.com/storytold/effectcraft
  Copyright (c) 2026 ArtCraft Team and the EffectCraft contributors.
- **FilmCraft** — https://github.com/storytold/filmcraft
  Copyright (c) 2026 ArtCraft Team and the FilmCraft contributors.

Los dos se distribuyen con licencia **MIT o Apache-2.0**, a elección. Deathcore
Studio usa la **MIT** (texto abajo). No se incluye ningún archivo de esos
repositorios tal cual, ni sus marcas (el nombre y los logotipos de ArtCraft,
EffectCraft y FilmCraft no son de código abierto).

## Commits de referencia

| Proyecto | Commit | Fecha |
|---|---|---|
| EffectCraft | `af415aa6e1ed8e922411fa9c7c6adeed3538e8a1` | 2026-10-27 |
| FilmCraft | `176e6a9c585fd29e4b18d691663fe88a936c5b37` | 2026-10-27 |

## Qué se ha portado o tomado como patrón

| En Deathcore Studio | De | Origen |
|---|---|---|
| `core/audio/channels.h` (plegado 5.1/7.1 a estéreo, BS.775, Mixdown) | FilmCraft | `crates/audio-dsp/src/channels.rs` |
| Profundidad de campo de la cámara 3D: CoC (`Camera3DData::circleOfConfusion`), plano de profundidad por capa (`layerDofPass` en `core/timeline/transform_world.h`) y bokeh con iris poligonal (`shaders/dof_bokeh.frag`, `render/effects/dof_bokeh.*`) | EffectCraft | `crates/render/src/three_d/camera.rs` (`Dof`), `adv/dof.rs`, `bokeh.rs` |
| Los 32 modos de fusión (`shaders/blend_composite.frag`) y su prueba contra el shader | EffectCraft | modos de fusión de `crates/render` (fórmulas W3C/PDF) |
| Límites del motor de expresiones (`app/studio/expressions.cpp`: anidamiento, plazo, reciclado del contexto) | EffectCraft | `crates/expr` |
| Servidor MCP sobre el registro de órdenes (`app/studio/mcp_server.*`) | EffectCraft | patrón de `crates/automation` |
| Regresión golden por hash de píxeles (`tools/golden.sh`) | EffectCraft | `crates/effects/tests/sim_golden.rs` |
| Matemática 3D del compositor, Timewarp e historial de fotogramas | EffectCraft | `crates/render/src/three_d`, efectos de tiempo |
| Formas de sprite de partículas (7), herencia de color desde la capa y efectos Stylize (`motion_tile`, `brush_strokes`) | EffectCraft | `crates/effects/src/sim/sprites.rs`, `crates/effects/src/stylize2.rs` |
| Pack de efectos de animador (`light_sweep`, `directional_blur`, `drop_shadow`, `linear_wipe`, `venetian_blinds`, `bend_it`) | EffectCraft | `crates/effects/src/generate2.rs`, `blur2.rs`, `perspective.rs`, `transition.rs`, `distort2.rs` |

Los portes nuevos se añaden a esta tabla en el mismo commit que los introduce.

## Licencia MIT

MIT License

Copyright (c) 2026 ArtCraft Team and the EffectCraft contributors
Copyright (c) 2026 ArtCraft Team and the FilmCraft contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
