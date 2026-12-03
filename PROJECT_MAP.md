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
  del NDC a los píxeles no se invierte la Y ✓.
- **El mundo va al revés que la pantalla en la Y** ✓: al proyectar un camino
  de máscara al espacio de cámara, la Y sale con el signo CAMBIADO ✓
  (`Y_world = −ndc_y·halfH·Z/D` ✓).
- **El golden es de hash bit-exacto** ✓: cualquier retoque de `copy.frag`
  mueve los 94 casos antiguos ✓. Por eso la mezcla en cámara va en un
  shader APARTE ✓ (`copy_camera.frag` ✓) y `copy.frag` no se toca ✓.
- **`1/Z_cam` es afín en la pantalla para un plano** ✓: por eso el z-buffer
  lleva `1/Z_cam` ✓. La afín va ANALÍTICA ✓; ajustarla por puntos medidos
  sale mal condicionada en los bordes ✗.
- **Signo del seguimiento**: «seguir rasgo» clava el rasgo → claves **−Δ**
  (−0,0250/f con +8 px/f, escala 1 ✓); «estabilizar» → corrección contra el
  temblor (jitter ±20 px → ±0,06 NDC ✓; paneo constante → casi nulo ✓).
- **Tiempo de claves**: ABSOLUTO de la línea; el mapeo del clip es LOCAL:
  `timelineForSource(pts − clipIn) + start`.
- **Cota del ajuste fino** en `point_tracker.cpp`: pico de correlación ±
  2·radio de búsqueda; si Gauss-Newton se sale, gana el pico ✓.
- **Los estados que viajan por QVariant** entre el worker, el controller y
  MCP publican las claves como MAPAS (`{"t","v","c"}` ✓); una lista de
  listas SE APLANA (60 claves salían como 180 ceros ✗).
- **El signo del giro planar** ✓: la clave sale `rot = baseRot − θ_C`
  (θ_C = `atan2(C.h[3], C.h[0])` ✓), fijado EMPIRICAMENTE (err medio
  −0,045°; al revés daría ~1,8° sistemático ✓). Capa CCW-positivo ✓.
- **El estabilizador entrega C = S·A⁻¹** (suavizada ∘ real⁻¹): contra una
  RAMPA suave la corrección es casi IDENTIDAD (la ventana centrada de una
  recta da la recta ✓) — el vídeo de prueba necesita TEMBLOR blanco por
  fotograma ✓, no solo panéo/giro/zoom suaves ✓. Deshace la desviación
  ACUMULADA (raw vs suavizada), no el temblor por fotograma ✓.
- **El planar cae a traslación** con aviso: giro de la fuente (`rot.deg != 0` ✓)
  o recuadro que no da para la malla (≥2×2 nodos ✓); RANSAC sin confianza
  (<0,5) o <4 pares → fotograma con identidad ✓.
- **El re-anclaje del pivote** ✓: la corrección actúa desde la esquina y la
  capa gira en el centro: `T'' = (D−I)·centro + C.t` en px analizados (×factor
  → raw → `deltaDisplay` → NDC ✓). Con D=I queda C.t ✓.

## Checkpoint ejecutivo (10 de noviembre de 2026)

- **Verificado en el Mac**: `28/28` suites con `DCORE_REQUIRE_GPU=1` ✓,
  golden `98` casos idénticos ✓ (los 96 antiguos sin tocar ✓), `capas: ok` ✓,
  traducciones al día ✓, `.spv` commiteados = los compilados ✓.
- **`main` está 25 commits por delante de `origin/main`** (sin push, por orden
  del Señor ✓).

### Cerrado en esta tanda
- **El sable de luz (Saber de VideoCopilot)** ✓: la matemática pura en el
  núcleo (`core/effects/saber.*`: los puntos del trazo con esquinas redondeadas,
  la intersección de rectas, el núcleo de caja submuestreado, la dilatación y la
  curva de calor ✓) y el dibujo en la GPU (`render/effects/saber.*` +
  `shaders/saber.frag` ✓, tres pasadas como Deep Glow 2). La hoja se engorda por
  DILATACIÓN (el máximo separable), que es el equivalente raster de desplazar el
  trazo. `dcore_saber_tests` 86/86 ✓; `36/36` suites ✓; golden `118` casos
  idénticos ✓; `.spv` commiteado ✓.

- **Las partículas (1.ª rebanada)** ✓: simulación FUNCIÓN PURA en el
  núcleo (`core/effects/particles.*` ✓ — balística cerrada, turbulencia por
  octavas, hash entero splitmix64, rastrillado al tope ✓);
  `dcore_particle_tests` 30 ✓ con determinismo bit a bit ✓. GPU: sprites
  instanciados (`render/effects/particles.cpp` + `shaders/particles.*` con
  `.spv` commiteados ✓): quad de 6 vértices desde `gl_VertexIndex` ✓,
  SSBO host-visible por instancia (lazy ✓), mezcla premultiplicada ✓,
  programa al caché compartido, pool con STORAGE_BUFFER ✓. Golden
  `particles` 0,5/1,5 s ✓ (100 ✓). Lecciones: en Vulkan NDC Y crece hacia
  ABAJO (sin flip); un helper que devuelve `VkRenderingInfo` por valor
  cuelga `pColorAttachments` (lo destapó la validación ✓).
- **El estabilizador PLANAR en la interfaz** ✓ (homografía completa:
  posición+giro+escala ✓): malla de parches NCC que viaja con el plano
  (≤36 nodos, umbral 0,45 ✓) → RANSAC ✓ → `addAndCorrect` (ventana
  centrada ✓) → descomposición de la corrección (giro `atan2`, escala la
  norma del 2×2 ✓) → claves `rot/sx/sy` ARRIBA de las bases del arranque ✓.
  `TrackSample` gana `rot`/`scl` ✓; fichas «Posición» / «Planar completo» ✓;
  orden IA `stabilize_motion` con `planar` ✓. **Verificado** con vídeo
  sintético: giro err σ 0,41°, escala err σ 0,015, residuo RMS 9,6 → 5,1 px ✓.
- **La cola de render** ✓ (`f71dc79`): el exportador en hilo propio ✓ con su
  cola, progreso y cancelación ✓; el visor sigue vivo ✓ y la exportación lee
  el ORIGINAL mientras el visor usa el proxy ✓. Prueba: `dcore_export_tests` ✓.
- **Los degradados y las formas por sub-grupo** ✓ (`0b8c984`): degradados,
  recorte y fusión por sub-grupo ✓. Caso golden `scene_shapes` ✓.
- **La cámara como capa 3D** ✓ (`a095542`): pista `TrackType::Camera` ✓ +
  `Clip::cam` ✓; proyecto v2 ✓. Golden `scene_3d_cam` / `scene_3d_cam_dof` ✓
  (hashes idénticos a sus contrapartes ✓).
- **El recuadro y el punto del seguimiento** ✓ (`0527e28`): overlay
  arrastrable ✓; NDC ↔ porcentaje en `TrackerState` ✓.
- **La mezcla 3D en el espacio de la cámara** ✓ (`04830ea`): fusión ≠ Normal
  se mezcla como la ve la cámara ✓. Golden `scene_3d_blend` ✓.
- **Las MÁSCARAS 3D** ✓ (`ba915be` + `70d5d82`): plano propio
  `Mask::posZ/rotX/rotY` ✓; recorte DESPUÉS de la proyección ✓. Golden
  `scene_3d_mask` ✓; interfaz `InspMasksTab.qml` + `set_mask` (MCP ✓).
- **El recorrido guiado** ✓ (`c5582b7`) y **la CI con GPU** ✓ (`397458b`:
  `tools/ci_gpu.sh` + `ci_gpu.yml`, runner propio etiquetado `gpu` ✓).
### Lo que sigue abierto

1. **D3 · los efectos que faltan** ✗: *animate* ✗ y el relleno consciente
   del contenido ✗ (partículas: 1.ª rebanada ✓ — falta pulido: más formas
   de sprite, herencia del color de la capa, tiempo del clip).
2. **El bloque de rendimiento** ✗: copia cero del decodificador ✗, preview
   sin copia a la CPU ✗, fotograma en vuelo ✗. (Medido 10-nov: 3,1 ms/f a
   1080p con fuente 4K — beneficio marginal.)
3. **La app completa en Windows** ✗ y **la CI** ✗ (bloqueada por gasto de
   cuenta ✓; hace falta el runner propio ✓).
