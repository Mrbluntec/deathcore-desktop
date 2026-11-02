# PROJECT_MAP · Deathcore Studio

> Índice ligero (< 150 líneas). El detalle completo vive en `ESTADO.md` y
> `CLAUDE.md` (doc del repo). Reglas: núcleo sin GPU ni plataforma; un gesto
> = un paso de deshacer; tests en verde antes de commit; commits locales,
> sin push salvo orden explícita; golden solo al añadir efectos.

## Grafo conceptual

```mermaid
graph TD
    TI[Linux de tiempo<br/>core/timeline] --> MOT[Motor / render<br/>engine + render]
    MOT --> GPU[FrameRenderer + PathRenderer<br/>máscaras vectoriales GPU]
    APP[App Qt/QML<br/>app/studio] --> W[PreviewWorker<br/>hilo de render + análisis]
    APP --> CTRL[StudioController<br/>Q_PROPERTY / Q_INVOKABLE]
    CTRL --> W
    TRK[core/tracking<br/>point · planar · estabilizador] --> W
    W --> MASKS[GpuMask<br/>por clip, firma por cambio]
    W --> TRKJOB[tracking en hilo aparte<br/>preview_worker_tracks.cpp]
    TRKJOB --> KEYS[claves px/py<br/>Property · removeKeysBetween]
    IO[core/resilience/project_io<br/>.dcproj] --> TI
```

## Módulos y estado

| Módulo | Función | Agente | Estado |
|---|---|---|---|
| `core/tracking/*` | tracker de punto, planar, estabilizador (cota anti-cerraduras falsas ✓) | jarvis-code | ✓ |
| `app/studio/preview_worker_tracks.cpp` | análisis en hilo aparte, Nv12→Gray, claves | jarvis-code | ✓ (commit 399c222) |
| `InspTrackTab.qml` + riel | pestaña «Seguimiento» | jarvis-code | ✓ (commit 399c222) |
| `commands_builtin.cpp` | set_tracker_region / track_point / stabilize_motion / clear_tracking | jarvis-code | ✓ |
| `core/timeline/clip.h` · Mask | offsets animables `px`/`py` de la máscara (px de lienzo) | jarvis-code | ✓ |
| `project_io.cpp` | serializa px/py de máscara solo con claves | jarvis-code | ✓ |
| `preview_worker_masks.cpp` | `refreshMasks(tl, head)`: offsets por cabezal + firma; Plan B CPU también | jarvis-code | ✓ |
| `render/frame_renderer` | `GpuMask.offX/offY`, firma con offsets, camino desplazado antes del cambio de espacio | jarvis-code | ✓ |
| `preview_worker_tracks.cpp` | `trackMotion(mask)`, rama máscara en `trackFinished` (+Δ px de lienzo), `clearTracking` con offsets | jarvis-code | ✓ |
| `InspTrackTab.qml` | selector «Aplicar a»: posición o máscara K (fichas) | jarvis-code | ✓ |
| `commands_builtin.cpp` / `commands.cpp` | `track_point(mask:1..n)` ✓; el estado de MCP publica las máscaras con `offset_x/offset_y` (claves como MAPAS `{"t","v","c"}` ✓) | jarvis-code | ✓ |

## Design Tokens activos (`app/studio/Theme.qml`)

- **Superficies:** ink `#0a0b0f` · surface0 `#0d0f14` · surface1 `#111319` · surface2 `#171a22` · surface3 `#1f2330` · line `rgba(1,1,1,.07)` · lineStrong `.12`
- **Texto:** text1 `#f3f4f8` · text2 `#b4b9c8` · text3 `#8b91a3` · text4 `#5d6275` (solo estados inactivos)
- **Papeles:** interactive `#34e5a0` (tint `#13241e`) · accent `#8b5cf6` · danger `#ff5a6e` (tint `#2a1218`) · snap `#ffb547` (warnTint `#261f12`)
- **Pistas (cabecera / relleno de clip):** text `#ffb547` / `#5a3d0e` · layer `#8b5cf6` / `#4a3591` · fx `#ff7ab6` / `#5c1f3e` · audio `#5ab4ff` / `#12304d` · default `#34e5a0` / `#123a2c`
- **Tipografía:** Manrope (sans), IBM Plex Mono (mono) · escala 30 / 16 / 13 / 12 / 11 px (display / title / base / small / meta)
- **Espacio:** 4 · 8 · 12 · 16 · 20 (s1–s5)
- **Radios:** clip 5 · control 6 · botón 8 · tarjeta 12
- **Movimiento:** 120 / 200 / 280 ms (quick / medium / slow). La edición directa nunca se anima.
- **Disposición:** barra 48 · biblioteca 300 · inspector 368 · línea de tiempo 360 · estado 24 · cabecera de pista 168

## Reglas verificadas (no romper)

- **Signo del seguimiento**: «seguir rasgo» clava el rasgo → claves **−Δ**
  (−0,0250/f con +8 px/f, escala 1 ✓); «estabilizar» → corrección contra el
  temblor (jitter ±20 px → ±0,06 NDC ✓; paneo constante → casi nulo ✓).
- **Tiempo de claves**: ABSOLUTO de la línea; el mapeo del clip es LOCAL:
  `timelineForSource(pts − clipIn) + start`.
- **Cota del ajuste fino** en `point_tracker.cpp`: pico de correlación ±
  2·radio de búsqueda; si Gauss-Newton se sale, gana el pico (los saltos de
  345 px del ruido quedaban claves a ±0,49 NDC).

## Checkpoint ejecutivo (2026-11-01, revisión de estado)

- **Verificado en el Mac**: `27/27` suites con `DCORE_REQUIRE_GPU=1` ✓,
  golden `88` casos idénticos ✓, `capas: ok` ✓, y el proyecto compila ✓.
- **`main` está 4 commits por delante de `origin/main`** (sin push, por
  orden del Señor ✓): el tracker planar y el estabilizador ✓, la interfaz del
  seguimiento ✓ y la máscara que sigue un rasgo ✓.
- **Trabajo terminado, ya INTEGRADO en `main`** (dos ramas con 1 commit cada
  una, fusionadas con los conflictos resueltos a mano ✓):
  - **A2 · la cola de render** ✓ (`f71dc79`): 20 ficheros; `platform/
    desktop/export_job.{h,cpp}` + `dcore_export_tests` con 27 comprobaciones
    ✓. El conflicto con `main` estaba en `preview_worker.cpp` (el relevo con
    la GPU de la rama + la firma `refreshMasks(tl, head)` del seguimiento) ✓.
  - **B3 · degradados, recorte y fusión por sub-grupo, y el camino de una
    parte** ✓ (`0b8c984`): 31 ficheros; el golden crece a **90 casos** (los
    88 antiguos idénticos ✓ + `scene_shapes` a 0,500 s y 1,500 s ✓).
- **B1 · la cámara como capa 3D**: **HECHA** ✓ (`a095542`): la cámara es una
  CAPA (pista `TrackType::Camera` ✓ + `Clip::cam` ✓), como en After Effects ✓.
  La fusión con `main` se resolvió a mano ✓ (cuatro conflictos: `clip.h`,
  `demo_scene.h`, `golden.sh`, `render_still.cpp` ✓, más el entrelazado de
  dos funciones en `core_tests.cpp` ✓). El formato del proyecto sube a la
  versión 2 ✓ y la prueba del esquema ahora busca la ETIQUETA, no el
  número ✓. Casos golden nuevos: `scene_3d_cam` y `scene_3d_cam_dof` ✓,
  cuyos hashes coinciden con sus contrapartes sin capa ✓ (la resolución de
  cámara no movió el dibujo ✓).
- **B4 · la interfaz del tracker**: está HECHA ✓, por dos vías:
  - el análisis en hilo, la pestaña «Seguimiento» y las órdenes de IA ✓
    (commit `399c222` ✓);
  - el **recuadro y el punto en el visor** ✓ (`0527e28` ✓): el overlay
    arrastrable (`TrackerOverlay.qml` ✓ + `TrackerState.qml` ✓), tomado de
    la rama `claude/agente-tracker-ui` ✓; la costura con el motor (NDC ↔
    porcentaje ✓) vive en `TrackerState.regionPercent()` y
    `commitRegion()` ✓. Su pestaña y su worker **no** se tomaron: `main` ya
    tenía versiones más nuevas y verificadas ✓.
- **D3 · los efectos que faltan** (animate, partículas, relleno consciente):
  NO empezada ✗ (el agente murió por el límite de uso de la API ✗).

## Checkpoint ejecutivo

- **Fase 4 · Máscara que sigue un tracker — CERRADA y VERIFICADA** (bloque tras
  `399c222`): la pestaña «Aplicar a» (posición o máscara K ✓), la orden IA
  `track_point` con `mask:1..n` ✓, claves +Δ en px de lienzo (verificado via
  MCP: rasgo +8 px/f sobre lienzo 1920 → offset de máscara +24 px/f con
  σ 0,42 px, `py` ≤ 2,6 y transform SIN claves nuevas ✓), render por cabezal
  con firma que solo redibuja al moverse ✓, Plan B CPU ✓, serialización
  condicional ✓. 27/27 suites, golden 88 ✓, capas ✓.
- **Regla nueva que no romper**: los estados que viajan por QVariant entre el
  worker, el controller y MCP publican claves como MAPAS (`{"t","v","c"}` ✓);
  una lista de listas SE APLANA (60 claves salían como 180 ceros ✗).
- **Verificación tras las TRES fusiones**: 28/28 suites ✓, golden **94**
  casos idénticos ✓, `capas: ok` ✓, traducciones al día ✓.
- **La fusión 3D en el espacio de la cámara** ✓ (`04830ea` ✓): una capa 3D
  con un modo de fusión distinto de Normal se mezcla como la ve la cámara ✓
  (After Effects ✓). El shader va APARTE (`shaders/copy_camera.frag` ✓) para
  que `copy.frag` —el camino de todas las capas ✓— no cambie ni un píxel ✓
  (el golden es de hash bit-exacto ✓). La profundidad por píxel sale de la
  afín de 1/Z_cam en la pantalla ✓ (`cameraSpaceDepthCoeffs` ✓, exacta ✓).
  Golden: 96 casos ✓ (los 94 antiguos idénticos ✓ + `scene_3d_blend` ✓).
- **Las MÁSCARAS 3D** ✓ (`31 de octubre` ✓): una máscara puede tener plano
  propio ✓ (`Mask::posZ/rotX/rotY` ✓, relativos a la capa ✓ y animables ✓);
  su camino se proyecta con ese plano ✓ y el recorte va DESPUÉS de la
  proyección de la capa ✓. Caso golden `scene_3d_mask` ✓.
  Interfaz: los tres deslizadores en `InspMasksTab.qml` ✓ (solo en capas 3D ✓)
  y los mismos parámetros en la orden `set_mask` ✓ (también por MCP ✓).
  Golden: 98 casos ✓ (los 96 anteriores idénticos ✓).
- **`main` está 13 commits por delante de `origin/main`** (sin push, por orden
  del Señor ✓).
- **Siguiente decisión**: rotoscopia o planar expuesto en la app.
