# PROJECT_MAP · Deathcore Studio

> Índice ligero (≤ 150 líneas). El detalle vive en `ESTADO.md` y
> `CLAUDE.md` (doc del repo). Reglas: núcleo sin GPU ni plataforma; un gesto
> = un paso de deshacer; tests en verde antes de commit; commits locales,
> sin push salvo orden explícita; golden solo al añadir efectos.

## Grafo conceptual

```mermaid
graph TD
    TI[core/timeline<br/>línea de tiempo] --> MOT[Motor / render<br/>engine + render]
    MOT --> GPU[FrameRenderer + PathRenderer<br/>máscaras vectoriales GPU]
    GPU --> CAM[Mezcla en el espacio<br/>de la cámara · copy_camera.frag]
    APP[App Qt/QML<br/>app/studio] --> W[PreviewWorker<br/>render + análisis + máscaras]
    APP --> CTRL[StudioController<br/>Q_PROPERTY / Q_INVOKABLE]
    CTRL --> W
    TRK[core/tracking<br/>punto · planar · estabilizador] --> W
    W --> TRKJOB[tracking en hilo aparte<br/>preview_worker_tracks.cpp]
    W --> MASKS[GpuMask<br/>plano propio 3D opcional]
    W --> EXP[cola de exportación<br/>export_job · hilo propio]
    IO[core/resilience/project_io<br/>.dcproj] --> TI
```

## Módulos y estado

| Módulo | Función | Agente | Estado |
|---|---|---|---|
| `core/tracking/planar_tracker.*` | homografía 3×3 + RANSAC + `CameraStabilizer` | jarvis-code | ✓ (`ef7b4b2`) |
| `core/timeline/layer3d.h` + `shaders/copy_camera.frag` | la afín de 1/Z_cam y la capa 3D con fusión, en el espacio de la cámara | jarvis-code | ✓ (`04830ea`) |
| `render/vk/compositor.*` | los pipelines de la cámara (aparte de los de `copy.frag`) | jarvis-code | ✓ |
| `core/effects/particles.*` | la SIMULACIÓN de partículas (función pura de t, sin GPU) | jarvis-code | ✓ (`c17d6fd`) |
| `render/effects/particles.cpp` + `shaders/particles.*` | los sprites instanciados (SSBO + mezcla premultiplicada) | jarvis-code | ✓ (`c17d6fd`) |
| `core/timeline/clip.h` · Mask | el PLANO PROPIO de la máscara: `posZ`/`rotX`/`rotY` | jarvis-code | ✓ (`ba915be`) |
| `render/frame_renderer.cpp` | proyecta el camino de la máscara con su plano; recorta DESPUÉS de la proyección | jarvis-code | ✓ |
| `app/studio/InspMasksTab.qml` | los tres deslizadores del plano (solo en capas 3D) | jarvis-code | ✓ (`70d5d82`) |
| `platform/desktop/export_job.*` | la cola de render: exportar sin que el motor deje de dibujar | jarvis-code | ✓ (`f71dc79`) |
| `app/studio/TrackerOverlay.qml` + `TrackerState.qml` | el recuadro y el punto del seguimiento, en el visor | jarvis-code | ✓ (`0527e28`) |
| `core/graphics/shape.h` + `shape_render.*` | degradados, recorte y fusión por sub-grupo; el camino de una parte | jarvis-code | ✓ (`0b8c984`) |
| `app/studio/TourDialog.qml` | el recorrido guiado de primer uso (seis pantallas) | jarvis-code | ✓ (`c5582b7`) |
| `tools/ci_gpu.sh` + `ci_gpu.yml` | la parte de la CI que necesita GPU (runner propio) | jarvis-code | ✓ (`397458b`) |
| `core/timeline/track.h` + `Clip::cam` | la cámara como CAPA (pista `TrackType::Camera`) | jarvis-code | ✓ (`a095542`) |
| `app/studio/preview_worker_tracks.cpp` | el análisis en hilo aparte, Nv12→Gray, las claves | jarvis-code | ✓ (`399c222`) |
| `core/effects/saber.*` + `render/effects/saber.*` + `shaders/saber.frag` | Sable de luz (Saber de VideoCopilot): el trazo de la capa engordado hasta la hoja, con núcleo blanco, filo de calor y resplandor | jarvis-code | ✓ (`dcore_saber_tests` 86/86 · 36/36 suites · golden) |
| `core/effects/deepglow2.*` + `render/effects/deepglow2.*` | Glow físico multi-nivel Kawase + umbral suave + anamórfico + `deepglow2.frag` | jarvis-code | ✓ (`dcore_deepglow2_tests` 20/20 · golden) |
| `cmake/` + `app/studio/CMakeLists.txt` | compila desde una ruta CON ESPACIOS (filtro `._*`, `lrelease` propio) | jarvis-code | ✓ (3-dic) |
| `app/studio/commands_*.cpp` | el registro de órdenes partido por dominios (**174 órdenes** en el registro, las 7 funciones de registro se llaman todas; `list_commands` del MCP devuelve las 174) | jarvis-code | ✓ (5-dic) |
| `core/media/media_analysis.*` + `auto_edit.*` | lo que se MIDE del material y la auto-edición determinista (núcleo puro) | jarvis-code | ✓ (auto-edición: `90/90` en `dcore_auto_edit_tests`) |
| `core/interchange/fcpxml.*` + `app/studio/perception.*` | FCPXML 1.10 (orden `export_fcpxml`) y la percepción como orden del registro (capa compartida) | jarvis-code | ✓ (`dcore_fcpxml_tests` ✓ · 31/38 de la suite) |
| `app/studio/timeline_{layout,canvas}.*` + `Timeline{TrackHeaders,RangeBars}.qml` | lienzo nativo único C++ (`QPainter`), sub-filas de keyframes, cabeceras sincronizadas, `ZoomScrollBar`/`RowScaleBar` y `MarkerPanel` | jarvis-code | ✓ (3-dic) |
| `app/studio/model3d_render.*` + `extrude3d.*` + `core/graphics/mesh3d.*` | 3D unificado real (`.obj`/`.glb`/primitivas/letras-formas-logos extruidos, Z-buffer compartido, shadow map PCF 3×3) | jarvis-code | ✓ (`f27e74e`..`501b7ab`) |
| `core/timeline/layer3d.h` + `Clip::light` + `ViewerPanel.qml` | Multi-Luces 3D AE (Puntual/Foco/Direccional/Ambiente, color RGB, sombras) + Órbita 3D y Gizmo XYZ | jarvis-code | ✓ (`501b7ab`) |
| `shaders/{light_wrap,corner_pin,bevel_alpha,lens_flare,radial_blur,cc_*,cel_toon}.frag` | 10 shaders Vulkan VFX de After Effects 2027 (+ los visualizadores `audio_spectrum`/`audio_waveform`, que son elementos de QML en `app/studio/shader_elements.cpp`, NO shaders) | jarvis-code | ✓ (`c6fbae7`..`501b7ab`) |
| `app/studio/preview_worker_shapes.cpp` + `commands_media.cpp` | Sólido, Objeto Nulo, Capa de Ajuste, Congelar, Invertir, Separar Audio, Rampa de velocidad, Empaquetar proyecto, Camera Tracker 3D | jarvis-code | ✓ (`3dfda15`..`b367cbe`) |
| `tools/connect_mcp.sh` | registrar el editor como servidor MCP en Claude Code / Claude Desktop | jarvis-code | ✓ (3-dic · **registrado** el 5-dic en ambos) |

## Design Tokens activos (`app/studio/Theme.qml`)

- **Superficies:** ink `#06090f` · surface0 `#0b0e17` · surface1 `#101520` · surface2 `#161d2b` · surface3 `#1e2738` · line `rgba(148,180,235,.08)` · lineStrong `.16`
- **Texto:** text1 `#f3f4f8` · text2 `#b4b9c8` · text3 `#8b91a3` · text4 `#5d6275` (solo estados inactivos)
- **Papeles:** interactive `#06d6a0` (tint `#0b2922`) · accent `#8b5cf6` (tint `#241b40`) · danger `#ff5a6e` (tint `#2a1218`) · snap `#ffb547` (warnTint `#261f12`)
- **Pistas (cabecera / relleno de clip):** text `#a855f7` / `#43247a` · layer `#8b5cf6` / `#3a216b` · fx `#c084fc` / `#4a1d6a` · audio `#06d6a0` / `#0b2c25` · default `#38bdf8` / `#0e2236`
- **Tipografía:** Manrope (sans), IBM Plex Mono (mono) · escala 30 / 17 / 13 / 12 / 11 px (display / title / base / small / meta)
- **Espacio:** 4 · 10 · 14 · 18 · 24 (s1–s5)
- **Radios:** clip 5 · control 6 · botón 8 · tarjeta 12
- **Movimiento:** 120 / 200 / 280 ms (quick / medium / slow). La edición directa nunca se anima.
- **Disposición:** barra 54 · biblioteca 328 · inspector 400 · línea de tiempo 356 · estado 28 · cabecera de pista 184

## Efectos de Adobe After Effects (reverse engineering)

- **Saber** (VideoCopilot): `Main` 0x1e588, `light_saber::Apply`→`FUN_00013cac`, `CreatePoints` 0x7f94, `DrawRoundCorner` 0x97b4, `LineIntersection` 0xa240, `SaberIntersectCanvas` 0xa48c, `ApplySubsampledBoxBlurKernel` 0xaa70, `BlurReadBox` 0xabd4, `ReadCorner` 0xacd8. Structs: `LightSaberParams`, `HeatParams`. Aplicar en `core/effects/saber.*`.
- **DeepGlow2** (Deep Glow 2): `_EffectMain` 0x231c8, `SmartRender` 0x171b4, `PreRender` 0x1482c, `GenVertexMatrices` 0x13690, `CalculateGaussianBounds` 0x14338, `RenderPOD` 0xc7f8, `RenderQuad` 0xc8a0, `RenderGeneric` 0xa4e0, `DrawString` 0x155b0, `RenderIrisView` 0x15bdc, `RenderLensDirtView` 0x16214, FBO helpers 0xf434/0xf48c/0xf5f4, `PX_FBO2::UploadToTexture` 0xcbd8, `ClearFBO2` 0x8e98. Struct: `GlowParams` (glow_mode, iris_layer, lens_dirt_layer, glow_view_flag, glow_scale, glow_offset_x). Aplicar en `core/effects/deepglow2.*`.
- **Los tres modos de vista de DeepGlow2** (cerrado ✓): `DrawString` 0x155b0 (overlay Cairo de advertencias: fuente `x*35*glow_scale`, blanco/amarillo alpha 0.875, posición `glow_scale*50+glow_offset_x` / `glow_scale*30+offset`, avisos en (0,1),(3,1),(4.5,1),(5,5,1)); `RenderIrisView` 0x15bdc (`glow_mode==1`, preview de la capa iris; sin capa → 3 avisos); `RenderLensDirtView` 0x16214 (`glow_mode==6`, preview de lens dirt; MirrorRepeat8 8-bit / MirrorRepeat32 float; sin capa → aviso).

## Reglas verificadas (no romper)

- NDC del compositor crece HACIA ABAJO (como el lienzo): al volver del NDC a píxeles no se invierte la Y ✓.
- Mundo al revés que pantalla en la Y: al proyectar camino de máscara al espacio de cámara, Y cambia de signo (`Y_world = −ndc_y·halfH·Z/D`) ✓.
- Golden es hash bit-exacto: retoque de `copy.frag` mueve los 118 casos. Mezcla en cámara en shader APARTE (`copy_camera.frag`); `copy.frag` no se toca ✓.
- `1/Z_cam` es afín en pantalla para un plano: z-buffer lleva `1/Z_cam`; afín ANALÍTICA, no por puntos medidos ✓.
- Signo del seguimiento: «seguir rasgo» → claves −Δ (−0,0250/f con +8 px/f, escala 1 ✓); «estabilizar» → corrección contra temblor (±20 px → ±0,06 NDC; paneo → casi nulo) ✓.
- Tiempo de claves: ABSOLUTO de línea; mapeo del clip LOCAL: `timelineForSource(pts − clipIn) + start` ✓.
- Cota del ajuste fino (`point_tracker.cpp`): pico de correlación ± 2·radio búsqueda; si Gauss-Newton se sale, gana el pico ✓.
- Estados por QVariant: claves como MAPAS (`{"t","v","c"}`); lista de listas SE APLANA ✗.
- Signo del giro planar: `rot = baseRot − θ_C` (θ_C = `atan2(C.h[3], C.h[0])`, err medio −0,045°). Capa CCW-positivo ✓.
- Estabilizador entrega C = S·A⁻¹: contra rampa suave, corrección ≈ identidad; video de prueba necesita temblor blanco por fotograma, no panéo suave ✓.
- Planar cae a traslación con aviso: `rot.deg != 0` o recuadro <2×2 nodos; RANSAC <0,5 o <4 pares → identidad ✓.
- Re-anclaje del pivote: `T'' = (D−I)·centro + C.t` en px analizados → raw → `deltaDisplay` → NDC. Con D=I queda C.t ✓.
- Recorte por la CABERA: el hueco queda DELANTE (el material que se quitó) y los clips posteriores NO se mueven (Premiere sin ripple) ✓. Antes se desplazaban y se metían dentro del clip recortado ✗.
- La sincronía entre pistas (`Timeline::rippleLinkedTracks`) tiene UNA sola implementación: la llama el motor Y la llama el planificador de la auto-edición. Copiarla es dejar dos reglas que derivan en silencio ✓.
- El plan de auto-edición se calcula ACCIÓN A ACCIÓN sobre el estado real: si se calculara de golpe, los objetivos de las acciones siguientes quedarían anticuados ✗.

## Checkpoint ejecutivo (5 de diciembre de 2026 · código `36f9c90`, mapa en este commit)

- **Verificado en Mac sobre `HEAD`** (5-dic, compilado en `build-ssd`): `38/38` suites ✓ ·
  `118` golden idénticos ✓ · `capas: ok` ✓ · `atajos: 76/76` ✓ · compilación sin errores ✓ ·
  **174 órdenes** en el registro, contadas **en vivo** por el MCP (`list_commands`) ✓ ·
  `233` ficheros todavía sin el formato normalizado.
- **Toda función del programa es alcanzable por el MCP** ✓ (5-dic): los `182` `Q_INVOKABLE`
  del controlador están cubiertos por una orden propia o por una equivalente. Las que sólo
  vivían en la interfaz —modelo 3D, texto 3D extruido, extruir un clip, mover la cámara con
  el ratón, el estilo de un modelo 3D, el camino completo de una máscara, los elementos de
  shader procedural y las consultas (fuentes, voces, curvas, easing, bitrate)— tienen ya
  orden (`add_model_3d`, `set_model_3d_style`, `add_text_3d`, `extrude_clip_3d`, `pan_camera`,
  `dolly_camera`, `set_layer_property`, `set_light_layer_property`, `set_mask_path`,
  `add_shader_element`, `list_fonts`, `list_voice_models`, `eval_curve`, `ease_curve`,
  `export_bitrate`, `animation_pose`, `select_track`…). Las 12 que siguen sin orden propia
  son fontanería de la interfaz (miniaturas, errores, recientes, primer arranque) o están
  cubiertas por un alias (`add_title`, `toggle_layer_keyframe`, `import_media`, `play`/`pause`).
  `describe_command` devuelve además el **esquema de los parámetros** (5-dic: no lo daba, y
  sin él no se puede llamar bien a una orden que no se conoce).
- **El editor es servidor MCP y ya está registrado** ✓ (5-dic) en Claude Code y en Claude
  Desktop (`build-ssd/…/Deathcore Studio`): en vivo, `list_commands` → **174** órdenes,
  `describe_command` → con esquema, `list_fonts` → 2278 fuentes ✓.
- **CI verde** ✓ con los **cuatro** jobs en `e306c08` (macOS, el núcleo en Linux, el núcleo en
  Windows y la app en Windows): todos los pasos en success, comprobado paso a paso ✓.
- **La `.app` es portable** ✓ (5-dic): antes sólo se comprobaban las **dependencias**
  (`LC_LOAD_DYLIB`), y eso no bastaba: **40 frameworks conservaban su id de instalación
  absoluto** en `/opt/homebrew/opt/qt…` (el id es el nombre con el que el cargador busca
  la librería, y **no** sale al mirar dependencias) y los plugins QML arrastraban un
  `RPATH` heredado de Homebrew que dentro del paquete no existe — la app sólo arrancaba
  **porque en esta máquina hay Homebrew**. `tools/normalize_macos_bundle.py` lo arregla:
  ids **y** referencias de los frameworks del paquete en `@rpath` (si se cambia el id y no
  las referencias, se CREA la doble carga) y un `RPATH` por binario que exista dentro del
  paquete; los frameworks del sistema y Swift quedan intactos. Va **antes de firmar**
  (`install_name_tool` invalida la firma: firmarlo después da `rc=137`).
  Auditoría del `.dmg`: `ids absolutos: 0 · RPATH a Homebrew: 0` ✓, firma válida ✓, arranca y dibuja ✓, `Vulkan listo` ✓.
- **Entregado y sincronizado en `origin/main`**:
  - **UI Obsidian Liquid Glass** (`6a9abe7`..`679d1e4`): sin marcos ni emojis (100% SVG), Source Monitor (`QtMultimediaQuick.framework`), pestañas acoplables (`WorkspaceLayout`/`DockArea`), tarjetas horizontales y `AlignBar`.
  - **Bloque 1 AE + MOGA** (`3dfda15`): Sólido con paleta HEX, Objeto Nulo 3D, Capa de Ajuste con opacidad/mute, Fotograma congelado, Invertir clip, Separar audio a pista A.
  - **Bloque 2 Tiempo & Portabilidad** (`0c4e850`): Rampa de velocidad (`TimeMap::setKeyframes`) con presets + Empaquetar proyecto (*Collect Files*).
  - **Bloque 3 & 5 Shaders AE 2027 Vulkan** (`c6fbae7`, `501b7ab`): `light_wrap`, `corner_pin`, `bevel_alpha`, `lens_flare`, `radial_blur`, `cc_glass`, `cc_light_burst`, `cc_toner`, `cc_page_turn`, `cel_toon` + `audio_spectrum`/`audio_waveform`.
  - **Bloque 4 & 3D Unificado Real** (`b367cbe`, `501b7ab`): `renderUnifiedModel3DFrame` con Z-buffer compartido, Shadow Map PCF 3×3 y Plano/Suelo 3D receptor; Multi-Luces AE independientes (`Clip::light`, Puntual/Foco/Direccional/Ambiente, POI, RGB, sombras animables con cronómetro); Camera Tracker 3D RANSAC; Órbita 3D + Gizmo XYZ en Visor; acceso directo a `Deep Glow 2`.
- **Instalador de macOS**: `tools/package_macos.sh --dmg` — **`DIST` fuera del volumen del repo**
  (`DIST=~/DeathcoreDist`): en exFAT `install_name_tool` no puede renombrar un fichero para
  sustituirlo y `macdeployqt` tarda una hora y falla. `BUILD` tiene que ser un árbol de este
  mismo código (`build/` es un fantasma: apunta a la carpeta de antes). El script normaliza
  los ids y los `RPATH` antes de firmar y **falla si queda alguno absoluto** ✓.
  **Release `v0.1.0` publicada** ✓ (5-dic) con el `.dmg` ya portable y auditado (`84c5cbcb…`, 92.269.741 bytes) y los pasos para ejecutarlo en las notas.

### Siguiente paso / abierto
- Probar interactivamente en `/Applications/Deathcore Studio.app` escenas combinadas con Toroide/Letras 3D + Suelo 3D + Múltiples Luces Spot + `Deep Glow 2` + Órbita 3D.
- **El instalador de macOS en un Mac limpio** ✗ *sin comprobar*: el `.dmg` auditado no
  menciona Homebrew y arranca aquí, pero **no se ha probado en una máquina sin Homebrew** —
  no hay con qué medirlo: la portabilidad está garantizada por construcción, no medida.
- **D3 · los efectos que faltan** ✗: *animate* ✗ y relleno consciente del contenido ✗ (no están en el catálogo).
- **El bloque de rendimiento** ✗: copia cero del decodificador ✗, preview sin copia a la CPU ✗, fotograma en vuelo ✗ (10-nov: 3,1 ms/f a 1080p).
- **La app completa en Windows** ✗: el job va en `continue-on-error` (aunque hoy compila y pasa sus pruebas ✓) — un fallo futuro no rompería la CI, sólo se avisaría.
- **El formato del código** ✗ (a medias): `.clang-format` ya refleja el estilo real y `tools/check_format.sh` ya ignora los `._*` de macOS ✓, pero el código heredado **no** está normalizado (`233` ficheros) y la CI sólo lo informa. Normalizarlo: por lotes, en su propio commit ✓.
- **Los jobs con GPU** ✗: no pueden correr (hace falta el runner propio; bloqueada por gasto).
- **RE de efectos de After Effects**: Saber ✓ (núcleo + Vulkan + shader + `.spv` versionado ✓) · DeepGlow2 ✓ — sin pendientes.
