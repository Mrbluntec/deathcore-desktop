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
    IO[resilience/project_io<br/>.dcproj] --> TI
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

## Reglas verificadas (no romper)

- **Signo del seguimiento**: «seguir rasgo» clava el rasgo → claves **−Δ**
  (−0,0250/f con +8 px/f, escala 1 ✓); «estabilizar» → corrección contra el
  temblor (jitter ±20 px → ±0,06 NDC ✓; paneo constante → casi nulo ✓).
- **Tiempo de claves**: ABSOLUTO de la línea; el mapeo del clip es LOCAL:
  `timelineForSource(pts − clipIn) + start`.
- **Cota del ajuste fino** en `point_tracker.cpp`: pico de correlación ±
  2·radio de búsqueda; si Gauss-Newton se sale, gana el pico (los saltos de
  345 px del ruido quedaban claves a ±0,49 NDC).

## Checkpoint ejecutivo

- **Fase 4 · Máscara que sigue un tracker — CERRADA y VERIFICADA** (bloque tras
  `399c222`): la pestaña «Aplicar a» (posición o máscara K ✓), la orden IA
  `track_point` con `mask:1..n` ✓, claves +Δ en px de lienzo (verificado via
  MCP: rasgo +8 px/f sobre lienzo 1920 → offset de máscara +24 px/f con
  σ 0,42 px, `py` ≤ 2,6 y transform SIN claves nuevas ✓), render por cabezal
  con firma que solo redibuja al moverse ✓, Plan B CPU ✓, serialización
  condicional ✓. 27/27 suites, golden 88 ✓, capas ✓.
- **Regla nueva que no romper**: los estados que viajan por QVariant entre el
  worker, el controller y Maven publican claves como MAPAS (`{"t","v","c"}` ✓);
  una lista de listas SE APLANA (60 claves salían como 180 ceros ✗).
- **Siguiente decisión**: rotoscopia o planar expuesto en la app.
