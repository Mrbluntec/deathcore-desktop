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
| `core/graphics/scene3d.*` + `render/vk/mesh3d_renderer.*` | contrato puro `Scene3DFrame` + renderizador Vulkan 3D modular (shaders `mesh3d*`, shadow PCF, caché GPU y profundidad `D32_SFLOAT` unificada con `Compositor`) | jarvis-code | ✓ (6-dic · Bloque C1+B1-B3) |
| `app/studio/model3d_render.*` + `preview_worker_{shapes,state}.cpp` | carga GLB/OBJ/primitivas, `PreparedMeshAsset`, introspección separada y respaldo CPU cuando no hay GPU | jarvis-code | ✓ (`c21bb46`..B3) |
| `core/timeline/layer3d.h` + `Clip::light` + `ViewerPanel.qml` | Multi-Luces 3D AE (Puntual/Foco/Direccional/Ambiente, color RGB, sombras) + Órbita 3D y Gizmo XYZ | jarvis-code | ✓ (`501b7ab`) |
| `shaders/{light_wrap,corner_pin,bevel_alpha,lens_flare,radial_blur,cc_*,cel_toon}.frag` | 10 shaders Vulkan VFX de After Effects 2027 (+ los visualizadores `audio_spectrum`/`audio_waveform`, que son elementos de QML en `app/studio/shader_elements.cpp`, NO shaders) | jarvis-code | ✓ (`c6fbae7`..`501b7ab`) |
| `app/studio/preview_worker_shapes.cpp` + `commands_media.cpp` | Sólido, Objeto Nulo, Capa de Ajuste, Congelar, Invertir, Separar Audio, Rampa de velocidad, Empaquetar proyecto, Camera Tracker 3D | jarvis-code | ✓ (`3dfda15`..`b367cbe`) |
| `tools/connect_mcp.sh` + `tools/connect_mcp.ps1` | registrar el editor como servidor MCP en Claude Code / Claude Desktop (bash en macOS, PowerShell en Windows) | jarvis-code | ✓ (3-dic · **registrado** el 5-dic en ambos) |
| `app/studio/magic_controller.*` + `mcp_server.*` | Asistente Magic (Claude, Codex, Antigravity `agy` `--print=`/`stream-json`, local) y servidor MCP HTTP (`:47930`) + `--bridge` | jarvis-code | ✓ (`06bb6a6` · `26/26` + vivo) |
| `tools/package_windows.ps1` + `.github/workflows/ci.yml` | Portátil Windows x64 (`App completa`: MSVC, Qt `6.10.3`, Vulkan SDK, FFmpeg LGPL, `89` `.spv`, `LICENSE` AGPL-3.0) | jarvis-code | ✓ (`47640885284`) |
| `tools/installer_windows.iss` + `tools/build_installer_windows.ps1` | Instalador único `.exe` (Inno Setup 6: asistente es/en, AGPL, Program Files o «solo para mí», desinstalador, actualiza por AppId fijo, runtime MSVC app-local, icono `app/studio/icons/DeathcoreStudio.ico` + `deathcore.rc` en el .exe) | jarvis-code | ✓ (instalador 74 MB; probado instalar/arrancar/desinstalar en silencio) |
| `core/timeline/motion_tools.h` + `app/studio/MotionToolsPanel.qml` | Motion Tools (fase 1): curvas, clonar/ajustar claves, secuencia, anclaje sin mover la capa, reparto en Z. Panel acoplable `motion` y órdenes `motion_{sequence,keys,anchor,depth}` (MCP vía `execute_command`) | jarvis-code | ✓ (`dcore_motion_tools_tests` · 40/40) |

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

## Checkpoint ejecutivo (6 de diciembre de 2026 · Formas/Trim animables + 3D GPU + AGPL-3.0 + Windows + Magic/MCP)

- **Verificado en Mac** (6-dic, `build-atajos`, `39d49a8`): **39/39** suites ✓ (incluidos `dcore_lottie_tests` `157`, `dcore_shape_tests`, `dcore_mesh3d_gpu_tests`, `dcore_studio_ui_tests`, `dcore_mcp_tests`) · `118` golden ✓ · `capas: ok` ✓ · `atajos: 76/76` ✓.
- **App instalada en `/Applications/Deathcore Studio.app`** (6-dic `13:24`, compilación `39d49a8`, `195M`, `285` binarios `@rpath`, firma estricta `codesign` y Vulkan comprobado) ✓.
- **Formas, Pluma, Recorte animable y Trazo AE avanzado** (`949e75e` → `39d49a8`) ✓: `subCubic` De Casteljau fiel, `trim_*` animable por keyframes, `StrokeOptions` en núcleo + Vulkan/CPU (`Cap`/`Join`/`Miter`, `Dashes`, `Taper`, `Wave`), barra del Visor (`Controles`, `Transp.`, resolución `Auto/1:1/1:2/1:3/1:4` + `viewer_controls` MCP) e Inspector filtrado por tipo de capa (`camera`/`light`/`null`/botón `Abrir` precomp).
- **Refactor modular C1 + B1–B3 & malla estanca** (`0e13c22`, `7136465`) ✓: `core/graphics/scene3d.*` · `app/studio/preview_worker_state.cpp` · `render/vk/mesh3d_renderer.*` + `shaders/mesh3d*.{vert,frag}` · `D32_SFLOAT` unificado · `simplifyMesh3D()` en 2 pasos (tope `450k` tris).
- **Licencia pública** (`9678402`) ✓: [`LICENSE`](LICENSE) **GNU AGPL-3.0**, `licenses/THIRD_PARTY_NOTICES.md` y `README.md` validados por GitHub (`agpl-3.0`).
- **Magic + MCP** (`06bb6a6`) ✓: `agy --print=<brief>` + parser `stream-json` de Antigravity, soporte Windows `PATH`/`findBinary`, `initialize` (`params.protocolVersion`/`clientInfo`) y protección `consumed` en socket HTTP; validado en vivo con `agy` CLI y `claude` CLI.
- **Windows x64 verificado en CI** (`06bb6a6` · run `47640885284`) ✓: MSVC x64 + Qt `6.10.3` + Vulkan SDK + FFmpeg LGPL · **4/4 jobs en verde** incluyendo `App completa (Windows)` y artefacto `DeathcoreStudio-Windows-x64` (`168,098,662` bytes).

- **Auditoría de limpieza y memoria** (6-dic, `840e7dd`) ✓: historial de fotogramas se libera (120 dibujos sin uso y en `destroy()`) · caché de decodificación elástica (RAM/8 → hasta RAM/4, máx. 8 GB) · duplicados unificados (`logAt`, `firstFreeTrack`, `clipP`) · accesores y `export_final.frag` muertos fuera · categorías de órdenes reordenadas · 39/39, 118 golden, capas ok.

- **MCP completo + reinstalación** (6-dic, `840e7dd`) ✓: `play`/`pause` visibles al agente · `run_action` ejecuta las 72 acciones de la interfaz (zoom, herramientas, capas…) según modo y selección · app instalada en `/Applications` y `build-ssd` recompilado · `mcp_test` 31/31.

- **Release 0.2.0 publicada** (6-dic) ✓: `.dmg` + portátil Windows x64 en GitHub (CI `47698762213`, 4/4) · `/Applications` en 0.2.0.

- **Motion Tools, fase 1** (8-dic) ✓: 4 órdenes nuevas (registro: 178) · probado por MCP stdio y captura · 40/40, capas ok. Instalada en `/Applications` (compilación `eea1e06`; copias anteriores enviadas a la Papelera).

- **Versión 1.0.0** instalada en `/Applications` ✓: curvas con su influencia real · aviso en Log si Motion Tools no cambia nada · Lottie exporta/importa las curvas bien (antes tangentes invertidas y todo entraba lineal) · caché de decodificación hasta 12 GB (RAM/3). 40/40, 118 golden, capas ok. Sin release en GitHub.

- **Color Match** (10-dic) ✓: orden `color_match` (MCP) + bloque en el panel de color; núcleo puro `core/media/color_match.*` (inversa del shader `color_wheels`, percentiles p5/p50/p95 por canal) · `dcore_color_match_tests` 21/21 · 41/41 suites, 118 golden. Instalada en `/Applications`. Sin probar con clips reales.

- **Esquinas redondas + Lupa (Z)** (10-dic) ✓: efecto `round_corners` (radio/suavizado animables, golden 120) · lupa: `PreviewItem` con zoom/encuadre (`zoomAt`/`panBy`/`resetView`), `TimelineCanvas::zoomTool`, atajo `tool.zoom` (77). Sin probar con clics reales.

- **Texto/forma/logo a 3D visible + MCP al día** (10-dic) ✓: `loadPreparedModel3D` devolvía la malla extruida sin el recurso de GPU (regresión del refactor B1–B3) y Vulkan no la dibujaba; ahora todos pasan por la misma finalización (verificado con captura por MCP) · MCP: **181 órdenes** (incl. `color_match`) en la app instalada en `/Applications`; Claude Code (HTTP) y Claude Desktop (puente) ya apuntan a esa ruta. 41/41, 120 golden.
- **Instalador (10-dic)** ✓: `powershell -File tools\build_installer_windows.ps1 -Version 1.1.0-beta.1` → `dist\DeathcoreStudio-Setup-<v>-x64.exe`; el paquete bajó de 458 a 247 MB (limpieza de restos de CMake) y ya lleva el runtime de C++.

- **Windows verificado en local** (10-dic, Windows 11 · MSVC 19.44 · Qt 6.10.3 · Vulkan SDK 1.4.363 · FFmpeg LGPL propio en `C:\ffmpeg-win` vía `-DDCORE_FFMPEG_DIR` · Radeon RX 580) ✓: `ctest` **40/40** (incluye `dcore_golden`, `dcore_mcp_tests` 58 comprobaciones, `dcore_i18n_tests` 6) con `DCORE_REQUIRE_GPU=1` · app y portátil (`tools/package_windows.ps1`, 458 MB, 89 `.spv`) arrancan con entorno limpio y capturan la ventana. Arreglos: ciclos de tipos QML en Qt 6.10 (`insp` → `Item`) · bucle de bindings de `tabs` en el inspector · `PathRenderer`: `resolveMode` del MSAA (AMD no resolvía) y layout depth+stencil · `blend_tests`: vaciar la caché de efectos antes de cerrar el device · pruebas de interfaz portables (`tests/studio_process.h`, `QProcess`) · exportador: sin codificador HW bajo 256×144, prueba previa con 4 s de límite y fallback (`h264_mf`/`libopenh264`), `rename` que reemplaza en Windows. Golden en Windows: usa `tests/golden/hashes-windows-<fabricante>.txt` (120 casos, RX 580) sin necesidad de `GOLDEN_REF`; si no hay referencia para la GPU, se omite (77). `hashes.txt` (Apple Silicon) no es comparable. Preparar el entorno: `tools/setup_windows_deps.ps1` (admin).

- **Golden de Windows/AMD** (10-dic) ✓: `BUILD=build-win bash tools/golden.sh` → 120 casos idénticos, determinista en 2 pasadas (RX 580; vale solo para esa GPU/driver; `hashes.txt` de Mac intacto).
- **Pruebas MCP/i18n en C++ y `.gitattributes`** (10-dic) ✓: `tests/mcp_tests.cpp` y `tests/i18n_tests.cpp` (QProcess) corren en todas las plataformas; los scripts `tools/mcp_test.sh` e `tools/i18n_test.sh` se borraron. `.gitattributes` fuerza LF en `*.sh`/`*.py`. Pendiente verificarlos en macOS.
- **Exportador con guardianes** (10-dic) ✓: la prueba HW y el vaciado final de NVENC/QSV/AMF corren vigilados (15 s sin paquetes → error explícito, hilo soltado y contado); ganchos `HardwareEncoderTestHooks` para probar tiempo agotado/pocos paquetes/fallo al abrir; `libopenh264` verificado. `ctest` 37/37.
- **Magic en Windows** (10-dic) ✓: detección corregida — Claude Desktop (`%APPDATA%\Claude`, antes apuntaba a `Roaming\Deathcore\Claude`), Claude Code (`claude.exe` empaquetado en `%APPDATA%\Claude\claude-code\<ver>\*\`) y Antigravity (`Antigravity.exe` en `%LOCALAPPDATA%\Programs`); acción de prueba `--action magicpopover`.
- **Auditoría Windows/macOS** (11-dic) ✓: HEAD `16ac1d8`, CI 4/4 verde — pero el job de macOS **NO construye la app** (`find_package(Qt6)` falla: aqt instala Qt en el repo, no en `$HOME/Qt`, y falta `-m qtmultimedia` → sin `dcore_studio`, sin pruebas de UI/MCP/i18n/formas, sin catálogo de traducciones). Las pruebas de GPU se OMITEN en ambas CI (sin ICD de Vulkan): el golden de 120 casos sólo corre en local (Windows ✓ RX 580; Mac ✓ hasta `e9c171e`). `.ts` desfasados: 613 cadenas nuevas sin traducir.

- **NVIDIA GTX 1660 Ti probado** (11-dic, log real) ✓: la app instalada y **exportó con `h264_nvenc`** (1920×1080, 366 fotogramas, 4,5 s = **82 fps, 2,7× tiempo real**, aac) con el build del 10-dic. Vulkan: `API 1.4.351`, `VK_EXT_blend_operation_advanced: presente` (en la RX 580 está ausente: el motor cubre las dos). Observado: con 10 lectores abiertos el decodificador cayó a **software** en 2 aperturas y volvió a hardware solo (límite de sesiones NVDEC; degrades correctamente). Falta sólo `tests/golden/hashes-windows-nvidia.txt`: en esa GPU el golden se **OMITE** y la regresión de píxeles sigue sin red.

- **Versión de una sola fuente** (11-dic) ✓: el log destapó que la app decía `1.0.0` y el instalador `1.1.0-beta.1`. CMake iba por `1.0.0`, el `.iss` recibía la etiqueta por parámetro y `mcp_server.cpp` llevaba «1.0.0» escrito a mano. Ahora `project(DeathcoreDesktop VERSION 1.1.0)` es la única fuente: la app y el MCP usan `DCORE_VERSION`, y el instalador la lee del CMake si no se pasa `-Version`.

### Siguiente paso / abierto
- **CI de macOS rota de silencio** (11-dic): arreglar `aqt install-qt mac desktop 6.11.2 clang_64 -O $HOME/Qt` + `-m qtmultimedia` en `.github/workflows/ci.yml`, y ANTES regenerar y commitear los `.ts` (`cmake --build build --target update_translations`): al construirse la app, la puerta de traducciones deja de ser un aviso y pasa a ser un fallo.
- **CI decorativa**: el job «App completa (Windows)» es `continue-on-error: true`; el paso de shaders solo hace `echo "DIFIERE"` (no bloquea) y el de formato es `continue-on-error`. Un fallo real puede dejar la tubería en verde.
- Probar el portátil y el exportador en **Intel** (NVIDIA GTX 1660 Ti ✓ 11-dic: app y export; su referencia golden sigue sin existir).
- Exportador: el bucle de vídeo con codificador HW de Windows corre ahora en un hilo vigilado (`GuardedEncoder`, 15 s sin progreso → error, sin `.parcial`; cancelación respetada); cubre también el vaciado. Limitación: un hilo realmente atascado en el driver nunca vuelve (se cuenta en `encoderGuardStats`).
- Formato: `clang-format` 23.1.5 (`py -m pip install --user clang-format`) y `check_layers.py --compile-commands build-win\compile_commands.json` (`py`, no `python`) funcionan en Windows; `capas: ok`. **244 de 258** ficheros se desvían de `.clang-format` (preexistente; el CI no lo exige): normalizar en un commit aparte.
- **Motion Tools fase 2** ✓: ease bezier con influencia (`Interp::Bezier`, claves `oi`/`ii` en `.dcproj`, exacto en Lottie) y loop horneado (ciclo, ida y vuelta, acumular, continuar).
- Motion Tools fase 3+: copiar/pegar ease · parámetros de Elastic/Bounce · alinear, nulls y rig de cámara · comps y formas · física 3D.
- Aviso previo `Binding loop … "tabs"` en `InspectorPanel.qml` (ya salía en 0.2.0).
- Decidir `core/timeline/caption_edit.h`: nadie lo incluye (¿conectar al reestilizar subtítulos o borrar?) · `clampNoOverlap`/`captionsOverlapping` duplicados entre `engine.cpp` (Android, no compila aquí) y `edit_session.cpp`.
- Portátil Windows validado en una máquina física (RX 580, 10-dic) ✓; falta probarlo en NVIDIA/Intel.
- Desglose de `app/studio/preview_worker.cpp` (~2.4k líneas) · `.dmg` en Mac limpio sin Homebrew ✗ · `233` ficheros sin formato normalizado · FX *animate* / *content-aware fill* ✗.
