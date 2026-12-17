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
| `platform/desktop/exporter.*` · `tools/build_ffmpeg_lgpl.sh` | **exportar SOLO AUDIO en WAV y MP3**: `beginMp3Audio` (48 kHz estéreo, sin video, mismo `AudioMixer` y misma sonoridad EBU R128 que el WAV), codificador **elegido en tiempo de ejecución** (`libmp3lame` → `shine` → mensaje claro si no hay ninguno), bitrate 128/192/320 según la calidad; el FFmpeg local se compila con `--enable-libmp3lame` (LAME es LGPL-2.0, el build sigue sin `--enable-gpl`) | jarvis-code | ✓ (`f0d315b` · `87dcf1d` · golden 120/120 tras recompilar el FFmpeg) |
| `app/studio/commands_builtin.cpp` | **la orden `export_audio`**: el audio solo también sale por el MCP (`format` wav/mp3, `name`, `quality`, `work_area`, `loudness`/`loudness_target`); extensión correcta (`.wav`/`.mp3`, nunca `.mp4`), mismo `startExport` que el diálogo y **sin duplicar la lógica del exportador**; `export_video` NO cambia (su descripción remite a `export_audio`) | jarvis-code | ✓ (orden + pruebas en `dcore_mcp_tests` · fuego con ffprobe) |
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
| `core/timeline/motion_tools.h` + `app/studio/MotionToolsPanel.qml` | Motion Tools (fase 1): curvas, clonar/ajustar claves, secuencia, anclaje sin mover la capa, reparto en Z. Panel acoplable `motion` y órdenes `motion_{sequence,keys,anchor,depth}` (MCP vía `execute_command`) | jarvis-code | ✓ (`dcore_motion_tools_tests` · 40/40) |
| `.github/workflows/release-windows.yml` | Instalador Windows firmado con SignPath Foundation (OSS, coste 0) | jarvis-code | ✓ cableado, pendiente solicitud + secrets |
| `app/studio/timeline_canvas.*` + `TimelinePanel.qml` + `ShortcutRegistry.qml` | el área de trabajo (In/Out) en la vista de PISTAS: tiradores arrastrables en el lienzo nativo, banderas en la regla, tramo fuera del rango apagado y atajos `I`/`O`/`Shift+I`/`Shift+O`/`Ctrl+Shift+I`/`Ctrl+Shift+O` (scope «linea») | jarvis-code | ✓ (`c961b4d` · 41/41 · golden 120) |
| `app/studio/preview_worker.cpp` + `SourceMonitorPanel.qml` + `LibraryPanel.qml` + `WorkspaceLayout.qml` | el In/Out del Monitor de Origen se inserta en el CABEZAL (subclip, un paso de deshacer), se recuerda POR MEDIO y la Biblioteca lo respeta (insignia «IN/OUT») | jarvis-code | ✓ (`83298bc` · 41/41 · golden 120) |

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
- La línea de tiempo se ve SIEMPRE al arrancar: su altura se recorta a [160, 540] px al cargar (`WorkspaceLayout.timelineHeight`, `workspaceLayoutV3`), el `SplitView` no baja de 160 px, y hay una GUARDIA de arranque (`Main.qml` → `runTimelineGuard`/`ensureTimelineVisible`) que la devuelve si está oculta o por debajo del mínimo — y lo deja escrito en el registro (no se autorepara en silencio). Lo comprueba `dcore_studio_ui_tests`: arranque normal · altura guardada basura (0 y 999999) · línea de tiempo oculta a propósito (`--action hidetimeline` → `asserttimeline`) ✓.
- El FFmpeg del repo es **LGPL**: se compila con `--disable-gpl` y **no** se le añade `--enable-gpl` nunca. LAME (LGPL-2.0) entra con `--enable-libmp3lame` y mpg123 con él; el aviso va en `licenses/THIRD_PARTY_NOTICES.md` con el texto de la licencia. El exportador **pregunta al FFmpeg qué codificadores hay** (`avcodec_find_encoder_by_name`: `libmp3lame` → `shine`) y, si no hay ninguno, falla con un mensaje que dice qué recompilar — no da por supuesto un codificador que la máquina de Windows puede no tener ✓.
- En bash, una variable pegada a un carácter multibyte (`«$NAME»`) **no** es `$NAME`: en locale UTF-8 bash admite multibyte en los NOMBRES y busca «NAME» + ». Con `set -u` es un error fatal. **Toda variable pegada a un carácter no-ASCII va con llaves** (`${NAME}`) ✓.
- **Tras instalar, hay que REINICIAR la app**: el bundle se reemplaza en `/Applications` debajo de la app que ya está en marcha, y la que sigue corriendo es la build vieja (con su FFmpeg viejo). Symptoma típico: «la función nueva no funciona» cuando la build nueva sí funciona. Se comprueba con `ps -eo lstart,command | grep Deathcore` (la fecha de arranque dice qué build es) ✓.
- Los errores de **QML** van al registro de la app (`AppLog` instala un `qInstallMessageHandler`, `app_log.cpp:84`): una excepción de JavaScript en el diálogo NUNCA es invisible. Si en el registro no hay ni un error ni un intento, el problema no está en el código que se ejecutó (suele ser una instancia vieja o un clic que no llegó) ✓.

## Checkpoint ejecutivo (17 de diciembre de 2026 · área de trabajo de Premiere + exportar solo audio WAV/MP3)

- **La orden `export_audio`: el audio solo también sale por el MCP** (17-dic) ✓: el audio se exportaba desde el diálogo, pero un agente no tenía puerta — `export_video` era de video y su extensión era `.mp4`, así que un «mp3» por ahí habría salido con nombre de MP4 y dentro un MP3 (un archivo roto y en silencio). Ahora hay una orden nueva en el registro, `export_audio` (`app/studio/commands_builtin.cpp`): `format` (`wav`/`mp3`), `name`, `quality` (`normal`/`alta`/`maxima` → 128/192/320 kb/s), `work_area`, `loudness` y `loudness_target` (LUFS negativos; pedir el objetivo ya implica normalizar). **No duplica la lógica del exportador**: prepara las opciones y llama al mismo `startExport` que el diálogo; la extensión la manda el formato (`.wav`/`.mp3`, nunca `.mp4`) y el códec MP3 se comprueba **antes** de exportar (si el FFmpeg no trae `libmp3lame` ni `shine`, la orden falla con el mensaje que dice qué recompilar). `export_video` **no cambia de semántica**: su descripción remite a `export_audio` para el audio. Pruebas: `dcore_mcp_tests` (la orden está en `list_commands`, `describe_command` da los seis parámetros y los tres errores se explican) + `dcore_export_tests` (el contrato de bitrates 128/192/320 y el WAV PCM 24-bit). Fuego por MCP con la app compilada: MP3 `codec_name=mp3` · 48 kHz · 2 canales · 192 kb/s · 8,016 s · **sin stream de video**; WAV `pcm_s24le` · 24 bits · 8,000 s · cabecera `RIFF…WAVE` ✓. 42/42 suites · golden **120/120** · `capas: ok` · atajos 83/83.

- **Exportar SOLO AUDIO en WAV y MP3** (17-dic, `f0d315b` · `87dcf1d` · `dfe0abd` · `d0ba907`) ✓: el WAV ya existía (`beginWavAudio`); el MP3 es **nuevo** (`beginMp3Audio`: mismo `AudioMixer`, mismo ducking, misma sonoridad EBU R128, **sin video**, 48 kHz estéreo — el MPEG-1 Layer III lo admite, no hay remuestreo). El codificador se **elige en tiempo de ejecución** (`libmp3lame` → `shine` → mensaje claro si no hay ninguno), el bitrate sale de la calidad (128/192/320 kb/s) y el estimado del diálogo usa ese número. **El FFmpeg local se recompiló con `--enable-libmp3lame`** (1 min 36 s; `CONFIG_LIBMP3LAME 1`): LAME es **LGPL-2.0**, así que el build sigue **sin `--enable-gpl`**; las `dylib` de LAME y mpg123 van al paquete con `@rpath` y resignadas ad-hoc, así que **la app no depende de Homebrew**. `licenses/THIRD_PARTY_NOTICES.md` + `licenses/COPYING.LAME.LGPLv2.0` cumplen la LGPL. Medido: WAV 8 s = 2.304.102 B · MP3 8 s = 193.581 B (`codec_name=mp3`, 192 kb/s, 48 kHz, 2 canales, ID3v2.4). **Windows**: su FFmpeg es un binario precompilado (BtbN) y puede que no traiga MP3; ahí el WAV y el video siguen funcionando y el MP3 **falla con el mensaje claro** hasta recompilar el FFmpeg en esa máquina (sin tocar su tubería esta noche). Golden **120/120** después de recompilar el FFmpeg ✓ · 42/42 suites.

- **Retrabajo del área de trabajo tras la auditoría** (17-dic, `169b9c1` · `37ae14b` · `eb894ed` · `48341d5` · `4feb9d2` · `ba29d96`) ✓: la bandera del In/Out **ya sigue al tirador** (una sola fuente de verdad: `workRangeNow()` → `work_area.h`; la regla, las pistas y el hit-test leen el par que se está viendo) · el tirador **vive sólo en la regla** (8 px): en las pistas el área de trabajo es sólo el apagado, y la banda muerta de 12 px que se comía los clics de los clips ha desaparecido · el **mínimo del rango es un fotograma del proyecto** en las tres capas (el motor ya no amplía en silencio con 40 ms a mano) · los atajos de la línea de tiempo **se apartan mientras se escribe** (el guardián del repo miraba `contentItem.activeFocusItem`, que era SIEMPRE null: ahora mira `win.activeFocusItem` y la detección la hace el puente, `text_editing.h`) · los seis atajos del área de trabajo **sólo existen con la vista de pistas a la vista** · **una sola ruta de inserción** por modo (`insertSourceByMode`) y rótulos que dicen la verdad · la paridad del PIP al 18 % (Android) escrita en los dos motores. Pruebas nuevas: `dcore_timeline_work_tests` (36 comprobaciones, sin GPU) + el caso «escribiendo» en `dcore_studio_ui_tests` (con control). 42/42 suites · golden **120/120** · `capas: ok` · atajos 83/83.

- **Área de trabajo de Premiere, de punta a punta** (17-dic, `c961b4d` · `716f3c3` · `83298bc`) ✓: en la vista de PISTAS el In/Out ya se **arrastra** (`TimelineCanvas`: banderas estilo Premiere, tramo fuera del rango apagado, cursor `SizeHorCursor`, imán y fotograma, el In empuja al Out) y hay **atajos** en el scope «linea» (`I`/`O` marcar · `Shift+I`/`Shift+O` mover sin tocar el otro · `Ctrl+Shift+I`/`Ctrl+Shift+O` limpiar; `Ctrl+I` sigue siendo «importar medios»). El área de trabajo **no entra en el historial de deshacer** (vive en el `.dcproj`): un gesto, cero pasos. El diálogo de exportar sale con **«Solo el área de trabajo» MARCADO** y el timecode del tramo; verificado que el rango se respeta en **video y audio** (el WAV del tramo pesa lo que pesa el tramo) y que el MP4 no se desincroniza (video 2,000 s · audio 2,006 s en la prueba). El **Insertar** del Monitor de Origen mete el subclip **en el cabezal** (antes el video acababa al final de la pista) en **un solo paso de deshacer**, el In/Out **se recuerda por medio** y la Biblioteca lo respeta con su insignia «IN/OUT». 41/41 suites con GPU exigida · golden **120/120** · `capas: ok` · atajos 83/83.

- **Mac y Windows separados** (11-dic) ✓: CI en `ci-core/macos/windows.yml` con `paths-ignore` cruzado; estado por plataforma en `tools/paridad.<plat>.json` y bitácora en `docs/estado-<plat>.md` (cada máquina edita solo lo suyo; ver `docs/PARIDAD.md`).
- **Estado por plataforma** (cada máquina edita SOLO el suyo, sin tocar el otro): [Windows](docs/estado-windows.md) · [macOS](docs/estado-macos.md) · paridad: `py tools/paridad.py` y `docs/PARIDAD.md`.
- **Formas, Pluma, Recorte animable y Trazo AE avanzado** (`949e75e` → `39d49a8`) ✓: `subCubic` De Casteljau fiel, `trim_*` animable por keyframes, `StrokeOptions` en núcleo + Vulkan/CPU (`Cap`/`Join`/`Miter`, `Dashes`, `Taper`, `Wave`), barra del Visor (`Controles`, `Transp.`, resolución `Auto/1:1/1:2/1:3/1:4` + `viewer_controls` MCP) e Inspector filtrado por tipo de capa (`camera`/`light`/`null`/botón `Abrir` precomp).
- **Refactor modular C1 + B1–B3 & malla estanca** (`0e13c22`, `7136465`) ✓: `core/graphics/scene3d.*` · `app/studio/preview_worker_state.cpp` · `render/vk/mesh3d_renderer.*` + `shaders/mesh3d*.{vert,frag}` · `D32_SFLOAT` unificado · `simplifyMesh3D()` en 2 pasos (tope `450k` tris).
- **Licencia pública** (`9678402`) ✓: [`LICENSE`](LICENSE) **GNU AGPL-3.0**, `licenses/THIRD_PARTY_NOTICES.md` y `README.md` validados por GitHub (`agpl-3.0`).
- **Magic + MCP** (`06bb6a6`) ✓: `agy --print=<brief>` + parser `stream-json` de Antigravity, soporte Windows `PATH`/`findBinary`, `initialize` (`params.protocolVersion`/`clientInfo`) y protección `consumed` en socket HTTP; validado en vivo con `agy` CLI y `claude` CLI.
- **Firma de código Windows** (15-dic) ✓: `.github/workflows/release-windows.yml` cableado (build → Inno Setup → firma SignPath Foundation → artefacto firmado → GitHub Releases; `archive: false` + `skip-decompress` porque la artifact configuration es `pe-file`) y guía `docs/firma-windows-signpath.md`. Los instaladores siguen SIN firmar hasta que se apruebe la solicitud.

- **Auditoría de limpieza y memoria** (6-dic, `840e7dd`) ✓: historial de fotogramas se libera (120 dibujos sin uso y en `destroy()`) · caché de decodificación elástica (RAM/8 → hasta RAM/4, máx. 8 GB) · duplicados unificados (`logAt`, `firstFreeTrack`, `clipP`) · accesores y `export_final.frag` muertos fuera · categorías de órdenes reordenadas · 39/39, 118 golden, capas ok.

- **MCP completo + reinstalación** (6-dic, `840e7dd`) ✓: `play`/`pause` visibles al agente · `run_action` ejecuta las 72 acciones de la interfaz (zoom, herramientas, capas…) según modo y selección · app instalada en `/Applications` y `build-ssd` recompilado · `mcp_test` 31/31.

- **Release 0.2.0 publicada** (6-dic) ✓: `.dmg` + portátil Windows x64 en GitHub (CI `47698762213`, 4/4) · `/Applications` en 0.2.0.

- **Motion Tools, fase 1** (8-dic) ✓: 4 órdenes nuevas (registro: 178) · probado por MCP stdio y captura · 40/40, capas ok. Instalada en `/Applications` (compilación `eea1e06`; copias anteriores enviadas a la Papelera).

- **Versión 1.0.0** instalada en `/Applications` ✓: curvas con su influencia real · aviso en Log si Motion Tools no cambia nada · Lottie exporta/importa las curvas bien (antes tangentes invertidas y todo entraba lineal) · caché de decodificación hasta 12 GB (RAM/3). 40/40, 118 golden, capas ok. Sin release en GitHub.

- **Color Match** (10-dic) ✓: orden `color_match` (MCP) + bloque en el panel de color; núcleo puro `core/media/color_match.*` (inversa del shader `color_wheels`, percentiles p5/p50/p95 por canal) · `dcore_color_match_tests` 21/21 · 41/41 suites, 118 golden. Instalada en `/Applications`. Sin probar con clips reales.

- **Esquinas redondas + Lupa (Z)** (10-dic) ✓: efecto `round_corners` (radio/suavizado animables, golden 120) · lupa: `PreviewItem` con zoom/encuadre (`zoomAt`/`panBy`/`resetView`), `TimelineCanvas::zoomTool`, atajo `tool.zoom` (77). Sin probar con clics reales.

- **Texto/forma/logo a 3D visible + MCP al día** (10-dic) ✓: `loadPreparedModel3D` devolvía la malla extruida sin el recurso de GPU (regresión del refactor B1–B3) y Vulkan no la dibujaba; ahora todos pasan por la misma finalización (verificado con captura por MCP) · MCP: **181 órdenes** (incl. `color_match`) en la app instalada en `/Applications`; Claude Code (HTTP) y Claude Desktop (puente) ya apuntan a esa ruta. 41/41, 120 golden.


- **Pruebas MCP/i18n en C++ y `.gitattributes`** (10-dic) ✓: `tests/mcp_tests.cpp` y `tests/i18n_tests.cpp` (QProcess) corren en todas las plataformas; los scripts `tools/mcp_test.sh` e `tools/i18n_test.sh` se borraron. `.gitattributes` fuerza LF en `*.sh`/`*.py`. Pendiente verificarlos en macOS.
- **Auditoría Windows/macOS** (11-dic) ✓: HEAD `16ac1d8`, CI 4/4 verde — pero el job de macOS **NO construye la app** (`find_package(Qt6)` falla: aqt instala Qt en el repo, no en `$HOME/Qt`, y falta `-m qtmultimedia` → sin `dcore_studio`, sin pruebas de UI/MCP/i18n/formas, sin catálogo de traducciones). Las pruebas de GPU se OMITEN en ambas CI (sin ICD de Vulkan): el golden de 120 casos sólo corre en local (Windows ✓ RX 580; Mac ✓ hasta `e9c171e`). `.ts` desfasados: 613 cadenas nuevas sin traducir.


- **Versión de una sola fuente** (11-dic) ✓: el log destapó que la app decía `1.0.0` y el instalador `1.1.0-beta.1`. CMake iba por `1.0.0`, el `.iss` recibía la etiqueta por parámetro y `mcp_server.cpp` llevaba «1.0.0» escrito a mano. Ahora `project(DeathcoreDesktop VERSION 1.1.0)` es la única fuente: la app y el MCP usan `DCORE_VERSION`, y el instalador la lee del CMake si no se pasa `-Version`.
- **Instalador Windows + beta** (11-dic) ✓: `tools/installer_windows.iss` + `build_installer_windows.ps1` (Inno Setup 6, un solo `.exe`, es/en, instala en `C:\Program Files\Deathcore Studio`; runtime MSVC junto al exe; paquete 247 MB). Release `v1.1.0-beta.1` (prerelease, repo privado): instalador 74 MB + zip portátil con los archivos REEMPLAZADOS por la compilación del arreglo de Magic; el tag sigue en `8431292` (anterior) → publicar `v1.1.0-beta.2` desde HEAD cuando se suba.
- **Magic en Windows** (11-dic, `16ac1d8`) ✓: detecta Claude Desktop (`%APPDATA%\Claude`), Claude Code (el `claude.exe` empaquetado en `claude-code\<ver>`) y Antigravity (`Programs\antigravity`). Chat escrito solo si hay CLI: Claude ✓ (tras Conectar); Codex y Antigravity ✗ (faltan `codex` y `agy`).
- **ASan en Windows** (11-dic, `1706f91`) ✓: `tools/asan_windows.ps1 [-Build]` + rama MSVC en CMake (`/fsanitize=address`, RelWithDebInfo; necesita el componente «C++ AddressSanitizer» de VS). Sin errores en Magic ni en el MCP HTTP (17 peticiones malformadas, 160 concurrentes, 8 herramientas). Cierre `0xc0000374` del 11-dic 03:02 al conectar Antigravity: NO reproducido.
- **Windows verificado** (11-dic): ctest 40/40 con GPU · golden 120/120 (RX 580, `hashes-windows-amd.txt`) · `capas: ok` · portátil e instalado arrancan con PATH mínimo. GTX 1660 Ti probada sin referencia golden; Intel sin probar.

### Siguiente paso / abierto
- **Área de trabajo**: lo que falta es **Windows** (la misma functionality en la máquina de Windows: `docs/estado-windows.md` — no se ha tocado aquí) y el **arrastre del tirador con ratón real** (lo automatizado es la regla pura: `dcore_timeline_work_tests` prueba el hit-test y el rango que se pinta; el gesto con el ratón sigue sin automatizarse). El In/Out del Monitor de Origen se recuerda **en memoria** (`WorkspaceLayout.sourceRanges`): al cerrar el proyecto se pierde — **no se persiste a propósito**, queda pendiente.
- **Subida**: la nota del 11-dic (9 commits sin subir, token sin scope `workflow`) está **obsoleta**: `main` está sincronizada con `origin/main` y el token del keychain tiene `gist, read:org, repo, workflow` (verificado 15-dic), así que `.github/workflows/*` ya se puede subir. Queda por subir el trabajo de firma (abajo) y la release `v1.1.0-beta.2`.
- **Firma Windows**: solicitud en `signpath.org/apply` (la hace el usuario) y los cinco secrets (`SIGNPATH_API_TOKEN`, `SIGNPATH_ORGANIZATION_ID`, `SIGNPATH_PROJECT_SLUG`, `SIGNPATH_SIGNING_POLICY_SLUG`, `SIGNPATH_ARTIFACT_CONFIG_SLUG`); además, **cada release** necesita la aprobación manual de la firma en la web de SignPath (la CI espera 1 h). Ficheros listos: `.github/workflows/release-windows.yml`, `CODE_SIGNING_POLICY.md`, `docs/firma-windows-signpath.md`, sección en `README.md` y en `tools/installer_windows.iss`.
- **Antigravity/Codex en Magic y cierre 0xc0000374**: instalar los CLI `agy`/`codex` para el chat; si el cierre reaparece, correr `tools\asan_windows.ps1` y mirar `build-win-asan\asan.log`.
- **CI de macOS rota de silencio** (11-dic): arreglar `aqt install-qt mac desktop 6.11.2 clang_64 -O $HOME/Qt` + `-m qtmultimedia` en `.github/workflows/ci-macos.yml`, y ANTES regenerar y commitear los `.ts` (`cmake --build build --target update_translations`): al construirse la app, la puerta de traducciones deja de ser un aviso y pasa a ser un fallo.
- **CI decorativa**: el job «App completa (Windows)» es `continue-on-error: true`; el paso de shaders solo hace `echo "DIFIERE"` (no bloquea) y el de formato es `continue-on-error`. Un fallo real puede dejar la tubería en verde.
- **Motion Tools fase 2** ✓: ease bezier con influencia (`Interp::Bezier`, claves `oi`/`ii` en `.dcproj`, exacto en Lottie) y loop horneado (ciclo, ida y vuelta, acumular, continuar).
- Motion Tools fase 3+: copiar/pegar ease · parámetros de Elastic/Bounce · alinear, nulls y rig de cámara · comps y formas · física 3D.
- Aviso previo `Binding loop … "tabs"` en `InspectorPanel.qml` (ya salía en 0.2.0).
- Decidir `core/timeline/caption_edit.h`: nadie lo incluye (¿conectar al reestilizar subtítulos o borrar?) · `clampNoOverlap`/`captionsOverlapping` duplicados entre `engine.cpp` (Android, no compila aquí) y `edit_session.cpp`.
- Desglose de `app/studio/preview_worker.cpp` (~2.4k líneas) · `.dmg` en Mac limpio sin Homebrew ✗ · `244` de 258 ficheros sin formato normalizado (`clang-format` 23.1.5 disponible vía `pip`) · FX *animate* / *content-aware fill* ✗.
