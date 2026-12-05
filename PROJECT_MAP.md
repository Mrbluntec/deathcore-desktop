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
| `app/studio/commands_*.cpp` | el registro de órdenes partido por dominios (140 órdenes MCP, incluye `commands_workspace.cpp`) | jarvis-code | ✓ (5-dic) |
| `core/media/media_analysis.*` + `auto_edit.*` | lo que se MIDE del material y la auto-edición determinista (núcleo puro) | jarvis-code | ✓ (auto-edición: `90/90` en `dcore_auto_edit_tests`) |
| `core/interchange/fcpxml.*` + `app/studio/perception.*` | FCPXML 1.10 y la percepción como orden del registro (capa compartida) | jarvis-code | en curso |
| `app/studio/timeline_{layout,canvas}.*` + `Timeline{TrackHeaders,RangeBars}.qml` | lienzo nativo único C++ (`QPainter`), sub-filas de keyframes, cabeceras sincronizadas, `ZoomScrollBar`/`RowScaleBar` y `MarkerPanel` | jarvis-code | ✓ (3-dic) |
| `tools/connect_mcp.sh` | registrar el editor como servidor MCP en Claude Code / Claude Desktop | jarvis-code | ✓ (3-dic) |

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

## Checkpoint ejecutivo (5 de diciembre de 2026)

- **Verificado en Mac**: `38/38` suites ✓ · `118` golden idénticos ✓ · `capas: ok` ✓.
  Dos pruebas (expresiones y la de interfaz) son sensibles a la carga.
- **La CI está VERDE** ✓ (los cuatro jobs): llevaba en rojo desde el 31 de
  octubre sin que nadie lo viera ✓. Los jobs con **GPU** siguen sin poder correr.
- **`main` está SUBIDO y sincronizado con `origin/main`** ✓. Una sola rama: se
  limpiaron las `21` ramas de sesiones viejas, con su trabajo ya en `main` ✓.
- **Release `v0.1.0` publicada** ✓ (3-dic, 22:01): `DeathcoreStudio-0.1.0.dmg`
  (90,2 MB) en *Releases*, con los pasos de instalación en las notas ✓.
- **Instalador de macOS** ✓ (3-dic): `tools/package_macos.sh --dmg` deja
  `dist/DeathcoreStudio-0.1.0.dmg` (app + Qt + MoltenVK + shaders, firmado
  *ad-hoc*, sin notarizar ✓). **`BUILD` y `DIST` salen del entorno** ✓: el
  `build/` de este repo es un fantasma (su `CMakeCache.txt` apunta a
  `/Users/godfilms/…` ✗) y **exFAT no sirve para empaquetar** ✗ —
  `install_name_tool` no puede renombrar ficheros ahí (`cannot rename … to
  ….XXXXXX` ✗) y `macdeployqt` tarda una hora ✗. Se empaqueta en el disco
  interno (APFS) ✓: `BUILD=build-atajos DIST=~/DeathcoreDist zsh
  tools/package_macos.sh --dmg` ✓.

### Añadido después del checkpoint del 3 de diciembre (16 commits)

- **Línea de tiempo nativa** ✓ (`3174372`, `601350e`): lienzo C++ (`TimelineLayout`
  + `TimelineCanvas`), cabeceras y barras de rango estilo Moga Video Edit,
  sub-filas desplegables de keyframes interactivos y `MarkerPanel` flotante ✓.
- **MCP con cobertura completa** ✓ (`bd952a9`, `50d2f95`): +26 órdenes
  (proyectos, keyframes, NLE, capas, control) → **140 órdenes** ✓; `import_media`
  por control HTTP en vivo con validación de tipo ✓.
- **Modelos 3D** ✓ (`f27e74e`): importador `.obj`/`.glb` con renderizador PBR,
  y **Pen Tool unificado** (formas, máscaras, shaders, curvas de animación) ✓.
- **Pestañas acoplables estilo AE** ✓ (`f7b453a`): Source Monitor tipo Premiere,
  cronómetro en todos los parámetros e inspector reorganizado ✓.
- **Proxy sin pixelado** ✓ (`4437497`): fuera los proxies 1/4 en 720p/1080p y
  nitidez al 100% en pausa ✓.
- **Botón Magic en vivo** ✓ (`d2895a0`): formatos pro de exportación ✓ y
  registro en `~/.gemini/settings.json` ✓ (`6de5ff0`).
- **Instalador** ✓: `DIST` por entorno (`de6a836`) y AppleDouble excluido +
  `xattr` antes de firmar (`19c3fda`) ✓.

### Cerrado el 3 de diciembre (seis frentes; correcciones de auditoría en curso)

- **MCP en vez del asistente embebido** ✓: la percepción vive ya en `app/studio/perception.{h,cpp}` ✓.
  El asistente embebido se **retiró entero** (3-dic): `app/studio/ai/` y
  `AssistantPanel.qml` ya no existen, la app no lee la llavero ni habla con
  ningún modelo ✓, y su lugar lo ocupa el servidor MCP (`--mcp`: 8 herramientas
  y 140 órdenes verificadas en vivo, cobertura completa de proyectos, keyframes, NLE y control ✓).
- **Auto-edición determinista** ✓ (`core/media/{media_analysis,auto_edit}.*`):
  la orden `auto_edit` tiene dos modos —`plan` (no toca nada) y `apply` (UN
  gesto, un paso de deshacer)—; cada acción lleva su `reason` ✓. El plan se
  calcula acción a acción sobre el estado real ✓. `dcore_auto_edit_tests`
  `90/90` ✓. Detalle en `ESTADO.md` ✓.
- **FCPXML 1.10** ✓ (`core/interchange/fcpxml.*`) · **Rotoscopia** ✓ (`clip.h` +
  producción cableada ✓) · **Deshacer con nombre** ✓ (`snapshot_store.h` + el
  puente instalado ✓) · **Sable de luz** ✓ (`core/effects/saber.*`) ·
  **Atajos editables** ✓ (`app/studio/ShortcutRegistry.qml`): un registro único
  del que salen los `76` `Shortcut {}` y el diálogo, que ahora se busca, se
  reasigna, se restablece y avisa de los conflictos; persiste en `QSettings` ✓
  y `tools/check_shortcuts.py` falla si alguien escribe una secuencia a mano ✓.
- **Auditoría independiente** (solo lectura): cinco APTO CON OBSERVACIONES y dos NO
  APTO (rotoscopia y deshacer: núcleo bien, producción sin cablear). Los dictámenes
  volvieron a su sesión dueña ✓ y se corrigieron ✓, incluido el GRAVE: la puerta
  `FileAccess` no cerraba en el MCP (exfiltración) ✓.

### Cerrado en la tanda de noviembre

- **Deep Glow 2** (`deep_glow`, 6 niveles Kawase/Jimenez ✓) · **21:9** y `Escala X/Y` ✓ · pantalla de inicio e icono ✓ · `ProjectHub.qml` con proyectos recientes ✓.
- **Pack EffectCraft** (6 efectos GPU: `light_sweep`, `directional_blur`, `drop_shadow`, `linear_wipe`, `venetian_blinds`, `bend_it` ✓) + Z-order flotante ✓ + `Curva de easing`/`ScopesPanel`/EQ de audio ✓.
- **UI de 5 espacios contextuales** (`Editar`·`Animar`·`Color`·`Audio`·`Subtítulos`) ✓, con cero avisos QML en vivo y `29/29` suites ✓.
- **Partículas** (balística pura ✓ + GPU, 7 formas de sprite ✓) y **Stylize** (`motion_tile`, `brush_strokes` ✓).
- **Estabilizador planar en la interfaz** ✓ (error medido: giro σ 0,41°, escala σ 0,015 ✓).
- **La cola de render** ✓ (`f71dc79`) · **degradados y formas por sub-grupo** ✓ (`0b8c984`) · **recorrido guiado** ✓ (`c5582b7`) · **CI con GPU** ✓ (`397458b`).
- **3D**: la cámara como capa ✓ (`a095542`) · la mezcla en el espacio de la cámara ✓ (`04830ea`) · las máscaras 3D con plano propio ✓ (`ba915be` + `70d5d82`).
- **El recuadro y el punto del seguimiento** ✓ (`0527e28`).

Detalle de cada punto: `ESTADO.md` ✓.

### Lo que sigue abierto

1. **D3 · los efectos que faltan** ✗: *animate* ✗ y relleno consciente del contenido ✗.
2. **Efectos de Adobe After Effects (RE pendiente)** ✗: Saber cerrado ✓ (núcleo + Vulkan + shader + `.spv` versionado ✓); DeepGlow2 ✓.
3. **El bloque de rendimiento** ✗: copia cero del decodificador ✗, preview sin copia a la CPU ✗, fotograma en vuelo ✗ (10-nov: 3,1 ms/f a 1080p).
4. **La app completa en Windows** ✗ (su job va en `continue-on-error` ✗) y **la
   CI** ✓ (3-dic: en rojo desde el 31 de octubre sin que nadie lo viera; eran
   dos fallos y los dos están corregidos ✓). Los jobs con **GPU** siguen sin
   poder correr (hace falta el runner propio ✓; bloqueada por gasto ✓).
5. **La superficie MCP sustituye al asistente embebido** ✓ (3-dic): la
   percepción ya está en la capa compartida ✓; la puerta `FileAccess` cierra en
   las DOS puertas ✓ (vive en `app/studio/perception.*`). El asistente embebido
   se retiró entero (3-dic) ✓: ya no queda IA dentro de la app.
6. **La rotoscopia** ✓ (3-dic: las muestras medidas van en `Mask::track` ✓ y el interruptor `followsTrack` llega al modelo, al proyecto y a la UI ✓) y **el deshacer con nombre** ✓ (el puente con el historial está instalado ✓: la interfaz muestra «Deshacer «%1»» ✓).
7. **El formato del código** ✗ (a medias): `.clang-format` ya refleja el
   estilo real del repo y `tools/check_format.sh` ya ignora los `._*` de macOS
   ✓, pero el código heredado NO está normalizado (`231` ficheros) y la CI sólo
   lo informa. Normalizarlo: por lotes, en su propio commit ✓.
