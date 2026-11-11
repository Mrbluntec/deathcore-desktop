# PROJECT_MAP · Deathcore Studio

> Índice ligero (< 150 líneas). El detalle completo vive en `ESTADO.md` y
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
| `core/timeline/layer3d.h` | `cameraSpaceDepthCoeffs`: la afín de 1/Z_cam en la pantalla (exacta) | jarvis-code | ✓ (`04830ea`) |
| `shaders/copy_camera.frag` | la capa 3D con fusión, muestreada en el espacio de la cámara | jarvis-code | ✓ (`04830ea`) |
| `render/vk/compositor.*` | los pipelines de la cámara (aparte de los de `copy.frag`) | jarvis-code | ✓ |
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

- **El NDC del compositor crece HACIA ABAJO** ✓ (como el lienzo ✓): al volver
  del NDC a los píxeles no se invierte la Y ✓ (darlo la vuelta dejó una
  máscara triangular diminuta en vez de un cuadrilátero ✓).
- **El mundo va al revés que la pantalla en la Y** ✓: al proyectar un camino de
  máscara al espacio de cámara, el término de la Y sale con el signo CAMBIADO
  ✓ (`Y_world = −ndc_y·halfH·Z/D` ✓).
- **El golden es de hash bit-exacto** ✓: cualquier retoque de `copy.frag`
  mueve los 94 casos antiguos ✓. Por eso la mezcla en cámara va en un shader
  APARTE ✓ (`copy_camera.frag` ✓) y `copy.frag` no se toca ✓.
- **`1/Z_cam` es afín en la pantalla para un plano** ✓ (aunque no lo sea en
  las coordenadas del plano ✓): por eso el z-buffer lleva `1/Z_cam` y no
  `Z_cam` ✓. La afín se calcula ANALÍTICAMENTE ✓; ajustarla por tres puntos
  medidos sale mal condicionada en los bordes ✗.
- **Signo del seguimiento**: «seguir rasgo» clava el rasgo → claves **−Δ**
  (−0,0250/f con +8 px/f, escala 1 ✓); «estabilizar» → corrección contra el
  temblor (jitter ±20 px → ±0,06 NDC ✓; paneo constante → casi nulo ✓).
- **Tiempo de claves**: ABSOLUTO de la línea; el mapeo del clip es LOCAL:
  `timelineForSource(pts − clipIn) + start`.
- **Cota del ajuste fino** en `point_tracker.cpp`: pico de correlación ±
  2·radio de búsqueda; si Gauss-Newton se sale, gana el pico (los saltos de
  345 px del ruido quedaban claves a ±0,49 NDC).
- **Los estados que viajan por QVariant** entre el worker, el controller y
  MCP publican las claves como MAPAS (`{"t","v","c"}` ✓); una lista de
  listas SE APLANA (60 claves salían como 180 ceros ✗).
- **El signo del giro planar** ✓: la clave sale `rot = baseRot − θ_C`
  (θ_C = `atan2(C.h[3], C.h[0])` de la corrección ✓); fijado EMPIRICAMENTE
  con el vídeo sintético (err medio −0,045°; con el signo contrario daría
  ~1,8° sistemático ✓). La capa es CCW-positivo ✓, la corrección CW ✓.
- **El estabilizador entrega C = S·A⁻¹** (suavizada ∘ real⁻¹): contra una
  RAMPA suave la corrección es casi IDENTIDAD (una ventana centrada de una
  recta da la recta ✓) — el vídeo de prueba necesita TEMBLOR (ruido blanco
  por fotograma ✓), no solo panéo/giro/zoom suaves ✓. La corrección deshace
  la desviación ACUMULADA (raw vs suavizada), no el temblor por fotograma ✓.
- **El planar cae a traslación** con aviso `Notice`: giro de la fuente
  (`rot.deg != 0` ✓) o recuadro que no da para la malla (≥2×2 nodos ✓);
  RANSAC sin confianza (<0,5) o <4 pares → fotograma con identidad ✓.
- **El re-anclaje del pivote** ✓: la corrección actúa desde la esquina del
  fotograma, la capa gira en el centro: `T'' = (D−I)·centro + C.t` en px
  analizados (×factor → raw → `deltaDisplay` → NDC ✓). Con D=I queda C.t ✓.

## Checkpoint ejecutivo (10 de noviembre de 2026)

- **Verificado en el Mac**: `28/28` suites con `DCORE_REQUIRE_GPU=1` ✓,
  golden `98` casos idénticos ✓ (los 96 antiguos sin tocar ✓), `capas: ok` ✓,
  traducciones al día ✓, `.spv` commiteados = los compilados ✓.
- **`main` está 24 commits por delante de `origin/main`** (sin push, por orden
  del Señor ✓).

### Cerrado en esta tanda

- **El estabilizador PLANAR en la interfaz** ✓ (homografía completa:
  posición+giro+escala ✓): malla de parches NCC que viaja con el plano
  (≤36 nodos, umbral 0,45 ✓) → `PlanarTracker::estimate` (RANSAC ✓) →
  `CameraStabilizer::addAndCorrect` (ventana centrada ✓) → descomposición
  de la corrección (giro `atan2`, escala la norma del 2×2 ✓) → claves
  `rot/sx/sy` ARRIBA de las bases del arranque ✓. `TrackSample` gana
  `rot`/`scl` ✓; `TrackJob.planar` solo con kind==1 ✓. Fichas «Posición» /
  «Planar completo» en la pestaña ✓; orden IA `stabilize_motion` con
  `planar` ✓; `clear_tracking` también borra giro/escala del rango ✓.
  **Verificado numéricamente** con vídeo sintético (ruido + cuadrícula,
  cámara con rampa + temblor blanco): giro err σ 0,41° (temblor σ 0,8° ✓),
  escala err σ 0,015 (temblor 0,012 ✓), residuo de traslación RMS 9,6 →
  5,1 px ✓, y la cuadrícula del render estática ✓.
- **La cola de render** ✓ (`f71dc79`): el exportador va a un hilo propio ✓
  con su cola, su progreso y su cancelación ✓; el visor sigue vivo durante
  la exportación ✓ y la exportación lee el ORIGINAL mientras el visor usa el
  proxy ✓ (cada uno con su tubería de decodificación ✓). Prueba:
  `dcore_export_tests` (27 comprobaciones ✓).
- **Los degradados y las formas por sub-grupo** ✓ (`0b8c984`): degradados,
  recorte y fusión por sub-grupo, y el camino de una parte ✓. Caso golden
  `scene_shapes` ✓.
- **La cámara como capa 3D** ✓ (`a095542`): la cámara es una CAPA ✓ (pista
  `TrackType::Camera` ✓ + `Clip::cam` ✓). El formato del proyecto sube a la
  versión 2 ✓. Casos golden `scene_3d_cam` y `scene_3d_cam_dof` ✓, con hashes
  idénticos a sus contrapartes sin capa ✓.
- **El recuadro y el punto del seguimiento** ✓ (`0527e28`): el overlay
  arrastrable en el visor ✓; la costura con el motor (NDC ↔ porcentaje ✓) en
  `TrackerState.regionPercent()` y `commitRegion()` ✓.
- **La mezcla 3D en el espacio de la cámara** ✓ (`04830ea`): una capa 3D con
  fusión distinta de Normal se mezcla como la ve la cámara ✓. Caso golden
  `scene_3d_blend` ✓.
- **Las MÁSCARAS 3D** ✓ (`ba915be` + `70d5d82`): una máscara con plano propio
  ✓ (`Mask::posZ/rotX/rotY` ✓, animables ✓); su camino se proyecta con ese
  plano ✓ y el recorte va DESPUÉS de la proyección de la capa ✓. Caso golden
  `scene_3d_mask` ✓. Interfaz en `InspMasksTab.qml` ✓ y en la orden
  `set_mask` ✓ (también por MCP ✓).
- **El recorrido guiado** ✓ (`c5582b7`) y **la CI con GPU** ✓
  (`397458b`: `tools/ci_gpu.sh` ✓ + `ci_gpu.yml` ✓, para un runner propio
  etiquetado `gpu` ✓).

### Lo que sigue abierto

1. **D3 · los efectos que faltan** ✗: *animate* ✗, las partículas ✗ y el
   relleno consciente del contenido ✗.
2. **El bloque de rendimiento** ✗: la copia cero del decodificador ✗, el
   preview sin copia a la CPU ✗ y el fotograma en vuelo ✗.
3. **La app completa en Windows** ✗ y **la CI** ✗ (bloqueada por el límite
   de gasto de la cuenta ✓; hace falta el runner propio ✓).
