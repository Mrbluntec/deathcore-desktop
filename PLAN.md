# Deathcore Studio · Plan de implementación (lo que falta)

Estado real a 2026-10-30: 25 suites en verde, 86 casos golden idénticos, el
núcleo sin GPU ni plataforma, Lottie exporting/importing (vectores, recorte
de trazados, degradados, fusión de caminos), export a H.264/HEVC/ProRes 4444
(con alfa, también en PQ)/PNG, servidor MCP y asistente de IA, espacio de
trabajo flotante (RGBA16F) con interruptor, subtítulos SRT/WebVTT (importar y
exportar), transcripción de los subtítulos con el motor de voz Vosk (sin
conexión, con el modelo del idioma que elija el usuario) y un estilo de
subtítulos compartido con doce animaciones, sonoridad EBU R128 (medidor en
vivo, presets por plataforma y normalización al exportar), panel de
preferencias, ducking de audio de proyecto
con sidechain por pista y por clip (rol, clip de voz fuente y ataque/relajación
propios), capas 3D con proyección perspectiva real, emparentado 3D, ordenación
Z por bloques, cámara 3D con profundidad de campo y luz puntual 3D (Lambert + Blinn-Phong),
efectos de
tiempo con historial circular en GPU (`time_warp`, `echo`, `time_difference`,
`posterizeFps`) y grano por canal (`channel_grain`), línea de tiempo al estilo
Premiere (⌫ con ripple, Ctrl+B, Q/W, objetivos de pista, roll y slide) y, en la
vista de capas, una pista = una capa.

Este documento es el **plan**: qué falta por funciones, en qué orden, con
cuánto cuesta y cómo se comprueba. La lista corta de "lo que queda" está en
el README; aquí está el camino.

## Plan de lo que queda (2026-10-30)

El inventario de lo que hay está en [ESTADO.md](ESTADO.md) ✓. Esto es el
**orden** en que conviene hacer lo que falta y por qué, con lo que hay que
tocar y cómo se comprueba ✓. Las fases van por dependencia: cada una deja
usable la anterior ✓.

### Fase A · La entrega (lo que impide que el trabajo salga de aquí)

**A1 · El intercambio de proyecto con un NLE** (3-4 días) — lo más importante
que falta ✓. Hoy solo se exporta **Lottie** ✓; un montador no puede abrir el
proyecto ✗.

- **FCPXML** (`core/interchange/fcpxml.cpp`, nuevo ✓): la línea de tiempo
  (los clips, sus tiempos, el *in/out*, la pista, la velocidad, el encuadre
  ✓), con los medios por su ruta relativa ✓ y las precomposiciones aplanadas
  ✓ (como el Lottie ✓). Es XML ✓, está documentado ✓ y lo leen Final Cut,
  Premiere y Resolve ✓.
- La geometría (transformación, efectos) **no** viaja en FCPXML ✗: lo que
  viaja es el montaje ✓. Para la composición está el Lottie ✓ (y en el
  Lottie de After Effects se puede abrir ✓).
- **Se comprueba**: un test del núcleo que escribe un FCPXML de una línea de
  tiempo conocida y lo vuelve a leer ✓ (ida y vuelta, como el Lottie ✓), más
  abrirlo a mano en un NLE ✓.
- Después: el **XML de Premiere** ✗ (el mismo modelo ✓, otro esquema ✓) y
  **EDL** ✗ (solo si hace falta para montaje ✓).

**A2 · La cola de render y la exportación en segundo plano** (3-4 días) —
hoy, al exportar, el motor **deja de dibujar** ✓
(`if (exporter_) { exportStep(); return; }` ✓): la app se queda exportando y
no se puede seguir editando ✗.

- El exportador ya **tiene su propio dibujante** ✓ (`exportRenderer_` ✓) y su
  propio `EditSession` de exportación ✓ → lo que falta es moverlo a un
  **hilo propio** ✓ y dejar que el worker siga con el visor ✓
  (`platform/desktop/export_job.*`, nuevo ✓, con su cola ✓, el progreso ✓ y
  la cancelación ✓).
- El cambio de fuente de los proxies ya está en los **límites de la
  exportación** ✓ (al empezar y al terminar ✓) → con dos hilos, el visor
  sigue leyendo el proxy ✓ y el export el original ✓ **a la vez** ✓ (hoy no
  puede pasar ✓ porque es el mismo hilo ✓).
- **Se comprueba**: `dcore_export_tests` ✗ (nuevo ✓) con una cola de dos
  trabajos ✓ que se cancelan ✓; y a mano: exportar mientras se mueve el
  cabezal ✓.

**A3 · La CI con GPU** (1 día, depende del usuario) — el golden, el *smoke*
de render y las pruebas de caminos y de fusión salen **OMITIDAS** en el CI
✓ (el runner no tiene GPU ✗): **no se comprueba ni un píxel** ✗.

- El límite de gasto de la cuenta ✗ (lo tiene que resolver el usuario ✓).
- Después: un **runner propio de macOS** ✓ (el Mac del usuario ✓, con GPU ✓)
  para el job que necesita Vulkan ✓; el resto sigue en los runners de GitHub
  ✓. Los otros trabajos (núcleo, formato, traducciones, MCP) ya corren ✓.

### Fase B · La paridad con After Effects que más se nota

**B1 · La cámara como capa 3D** (4-5 días) — hoy la cámara es una propiedad
de la línea de tiempo (`Timeline::camera` ✓); en AE es **una capa** ✓: se
anima, se emparenta y se mete en otra precomp ✗.

- Un `Clip` con papel de cámara ✓ (o una pista de tipo cámara ✓) cuyo estilo
  sea el `Camera3DData` ✓; el compositor ya sabe leer una cámara ✓
  (`effectiveCamera` ✗ → cambiar a «la capa de cámara de la precomp» ✓).
- **Se comprueba**: el golden `scene_3d` sigue idéntico ✓ con la cámara
  actual ✓; uno nuevo con la cámara animada ✓.

**B2 · Las máscaras 3D y la fusión 3D** (3-4 días) — las máscaras son planas
✗ (no flotan en el espacio ✗) y los modos de fusión que en AE se rompen con
la cámara no se calculan en el espacio de la cámara ✗.

- Las máscaras 3D: darles un plano propio ✓ (el modelo de `Mask` ✓ + su
  posición Z ✓ y orientación ✗) y pasarlas por el mismo camino que las capas
  3D ✓ (`PathRenderer` ✓).
- La fusión 3D: los modos no separables ✓ ya se calculan aparte ✓ → llevarlos
  al espacio de la cámara ✓ (un pase con el `1/Z_cam` ✓ que ya existe ✓).

**B3 · Los grupos de formas en el editor (2.1)** ✓ (hecho ✓, 2026-10-30) — el
modelo ya estaba ✓ y el panel también ✓; faltaba lo que el modelo de Lottie
tiene y el editor no ✗: **degradados, recortes y fusiones por sub-grupo** ✗ y
**editar el camino de una parte** del grupo ✗ (hoy solo el de la principal ✗).

- Los degradados de las formas paramétricas ✓ (el `Gradient` del núcleo ✓,
  con sus paradas ✓; en el panel ✓, en el dibujante de la GPU ✓ —el fragment
  los calcula en el punto ✓— y en el de CPU ✓; y en la ida y vuelta ✓, por
  Lottie ✓ y por el proyecto ✓).
- El recorte de trazados ✓ y «Dibujar trazo» ✓ son de **cada parte** ✓, y el
  **booleano del grupo** ✓ (la resta ✓ y la intersección ✓) también ✓.
- El **camino de una parte** ✓ se edita en el lienzo ✓ (con sus puntos y sus
  tangentes ✓; la parte elegida se sabe ✓ porque la elección vive en el estilo
  ✓).

**B4 · El tracker, de punta a punta** (5-6 días) — el núcleo está ✓ (0,004 px
✓); falta todo lo demás ✗.

- La **interfaz**: el recuadro y el punto en el visor ✓, el panel de ajustes ✓
  y la **curva de movimiento** ✓ (las claves que salen del seguimiento ✓).
- Quién extrae la **imagen en gris** del fotograma ✓ (la GPU entrega RGBA ✓;
  el tracker es de CPU ✓) y quién corta la plantilla ✓.
- Después: el **tracker planar** ✗ (la homografía ✓ + RANSAC ✓) y la
  **estabilización de cámara** ✗ (con él ✓).

### Fase C · El rendimiento

**C1 · El fotograma en vuelo** (3-4 días) — el pipeline es síncrono ✓ (cada
fotograma espera a la GPU ✓; medido: 232 → 66 fps si solo se quita la espera
✗). Hay que poner **varios fotogramas en vuelo** ✓ (los *fences* ✓ y los
búferes por fotograma ✓), no quitar la espera ✗.

**C2 · El preview sin copia a la CPU** (1-2 semanas ✗) — cada fotograma se
lee a la CPU ✓ (33 MB a 4K ✓) para pintarlo en Qt ✓. El arreglo es un
**swapchain sobre el handle nativo de la ventana** ✗; choca con que Qt Quick
tenga su propio dispositivo Vulkan ✗ → compartir el dispositivo ✓ o leer en
uniones ✓.

**C3 · La copia cero del decodificador** (1 semana) — el decoder pasa por la
CPU ✓; lo ideal es **CVPixelBuffer → IOSurface → Vulkan** ✓
(`VK_EXT_metal_objects` ✓, solo macOS ✗) y D3D11VA en Windows ✗.

**C4 · El color y el alfa en la GPU al exportar** (3-4 días) — la conversión
RGBA→YUV va en CPU ✓ (swscale ✓) y el ProRes 4444 con alfa va por software ✓.

### Fase D · La plataforma y el producto

**D1 · Windows** (1-2 semanas, necesita una máquina ✗) — el núcleo compila y
se prueba ✓; la app completa no ✗ (Qt + FFmpeg + Vulkan ✓) y el camino
D3D11VA está escrito pero sin probar ✗.

**D2 · El onboarding** (2-3 días) — ✓ hecho el 30 de octubre ✓: la
bienvenida ✓, la escena de ejemplo ✓ y el **recorrido guiado** ✓ (
✓: seis pantallas con una acción por paso ✓, desde la bienvenida ✓ y desde
Ayuda › «Recorrido guiado» ✓).

**D3 · Los efectos que faltan** — *animate* ✗, las partículas ✗ (necesitan un
motor de física propio ✓) y el relleno consciente del contenido ✗ (necesita
IA ✗).

### El orden, y por qué

1. **A** (la entrega): sin el intercambio y sin exportar en segundo plano, el
   trabajo no se puede entregar ni usar en un proyecto de verdad ✓.
2. **B** (la paridad): es lo que más separa de After Effects ✓ y lo que más se
   nota al editar ✓.
3. **C** (el rendimiento): duele ✓ pero se puede vivir con ello ✓ (los proxies
   ✓ y la vista previa adaptativa ✓ lo mitigan ✓).
4. **D** (la plataforma): al final ✓, porque no cambia lo que el programa
   hace ✓.

### Los riesgos

- **El intercambio** ✗: FCPXML no lleva la composición ✗ (solo el montaje ✓);
  quien lo espere completo se llevará una sorpresa ✗ → decirlo en la
  interfaz ✓ y ofrecer el Lottie al lado ✓.
- **La cola de render** ✓: la línea de tiempo **ya es una copia** ✓
  (`exportTl_ = snapshot()` ✓) y el codificador y el audio ya van en sus
  hilos ✓; el riesgo está en el **contexto de Vulkan compartido** ✗
  (`initShared` ✓): el dibujante de exportación usa los mismos pipelines y
  *pools* ✗ → o se le da su propio contexto ✓ (más memoria ✓) o se serializa
  el grabado ✓. Decidirlo antes de mover nada ✓.
- **La cámara como capa** ✗: cambia el proyecto (`.dcproj` ✓) → hay que
  escribir la compatibilidad con los proyectos viejos ✓ (la cámara de la
  línea de tiempo ✓ sigue valiendo ✓).
- **La CI con GPU** ✗: un runner propio hay que mantenerlo ✓ (encendido ✓,
  actualizado ✓).
- **La copia cero y el preview sin copia** ✗: son los dos cambios más
  profundos del render ✓ y los que más se pueden atascar ✗ (Qt y Vulkan
  compartiendo dispositivo ✓).

## Resumen

| Fase | Bloque | Tamaño | Por qué en este orden |
|---|---|---|---|
| 0 | Cimientos: 10 bits de verdad + el espacio flotante en el proyecto | 1 semana | Es lo que hace que el HDR tenga margen; el cimiento (RGBA16F) ya está |
| 1 | Máscara vectorial (Bézier por capa) | 3-5 días | Lo que más se nota al día; reutiliza el `mask_composite` que ya existe |
| 2 | Sistema de formas completo (Bézier, grupos, plumín) | 2-3 semanas | Convierte las formas paramétricas en un sistema; desbloquea Lottie "de serie" |
| 3 | 3D (capas, cámaras, luces, fusión 3D) | 4-6 semanas | Lo que más separa de After Effects; necesita el compositor perspectivo |
| 4 | Rotoscopia y trackers | 4-8 semanas | Lo más caro; va al final |
| 5 | Texto fino (sobre un camino, animadores) | 1-2 semanas | Barato si el sistema de caminos de la fase 2 ya existe |
| 6 | Familias de efectos que faltan | continuo | Se hace por uso |
| 7 | Audio fino (ducking, loudness, sidechain) | 1-2 semanas | El audio básico ya está |
| 8 | Programa: preferencias, onboarding, Windows | 1-2 semanas | Lo que hace falta para entregarlo a otra gente |

**Total: ~6-9 meses** de una persona a tiempo completo. El orden no es por
tamaño, es por dependencia: cada fase deja la anterior usable.

---

## Fase 0 · Cimientos: 10 bits de verdad (1 semana) — **hecha a medias**

**Lo que se hizo** ✓
1. `floatWorkspace` como **ajuste del proyecto** (`.dcproj` ✓), en el menú del
   lienzo de la barra superior ✓ y con la orden `set_float_workspace` ✓
   (para la IA y los agentes). Cambiarlo rehace el dibujante (el FORMATO de
   las imágenes del compositor cambia, no solo su tamaño ✓).
2. La fuente se decodifica en **16 bits por canal** (RGBA64LE ✓) cuando el
   espacio tiene margen: una fuente de 10 bits (p010le ✓) no se recorta a 8
   por el camino. `swscale` no sabe convertir a float ✓, pero sí a 16 bits ✓
   (y la textura de la GPU va en `R16G16B16A16_UNORM` ✓).

**Lo que falta** ✗ y por qué (esto es lo importante)
3. **La exportación a 10 bits ya sale** ✓: el exportador lee un **destino de
   display de 16 bits** (`R16G16B16A16_UNORM`) en vez del lienzo flotante ✓
   (la copia del RGBA16F a la CPU se cuelga en MoltenVK ✗, por eso se
   descartó ✓). La conversión a YUV se hace a mano ✓ (`swscale` se rompe con
   un origen de 16 bits ✓). La variante `display_transform_wide` comparte el
   shader y escribe en UNORM16 ✓; el exportador reserva los búferes de 8
   bytes por píxel ✓ y `FrameReadback::read16` los copia ✓. Comprobado con
   un proyecto flotante: ProRes 4444 de 640×360, 240 fotogramas,
   `yuva444p12le` ✓ y contenido correcto ✓.

4. El **ProRes con el HDR codificado** ya sale ✓: con espacio flotante y un
   proyecto PQ/HLG, el export escribe la señal **tal cual** (sin el pasado de
   display a SDR ✓) y marca el archivo como **BT.2020 / PQ** (o HLG ✓). La
   conversión manual a YUV usa la matriz BT.2020 y el rango limitado ✓, y
   respeta los **12 bits** de ProRes 4444 ✓ (antes escribía códigos de 10 bits
   en un plano de 12 ✓). Comprobado con un HEVC PQ de 2 s: el MOV sale
   `bt2020nc / smpte2084 / tv` ✓.

**Cómo se comprueba (lo que hay)**
- En SDR, el camino flotante da **exactamente los mismos píxeles** que el de
  8 bits (hash ✓) → no se estropea lo que ya funcionaba ✓.
- Los golden siguen idénticos con el interruptor apagado ✓.
- Una fuente PQ de 10 bits se decodifica en 16 bits ✓ (en el registro: "el
  formato de la fuente: p010le (a 16 bits por canal)" ✓).

**Riesgo**: la caché de fotogramas en 16 bits consume el doble (4,5 GB → 9 GB
✗); mitigación: solo para los proyectos HDR ✓ (y bajar el tope ✓).

---

## Fase 1 · Máscara vectorial por capa (3-5 días) — **hecha a medias**

**Qué falta**: hoy hay máscara *como clip aparte* (`Clip::maskClipId` ✓ +
`mask_composite` ✓). Falta la máscara de After Effects: un camino Bézier
editable **sobre la capa**.

**Trabajo**
1. **Modelo** (`core/graphics/path.h`, nuevo): promover `ShapePath`/
   `ShapeVertex` de `core/interchange/lottie_shapes.h` ✓ a un tipo del núcleo
   reutilizable, con operaciones: unir, recortar por longitud de arco ✓ (ya
   está en `core/interchange/path_trim.cpp` ✓), punto más cercano, bbox.
2. **Máscara en el clip**: `core/timeline/clip.h` → `std::vector<Mask>` con
   `{ path, mode (add/subtract/intersect/difference), feather, expansion,
   opacity }`. Serialización en `project_io` ✓.
3. **Rasterizado**: la app dibuja la máscara con QPainter ✓ (el mismo camino
   que las formas ✓) a una textura y se la pasa a `mask_composite` ✓ (que ya
   existe ✓ y ya sabe componer ✓). El `feather` es un desenfoque de la
   máscara ✓ (`gaussian_blur` ✓ ya existe ✓) y la `expansion`, un
   desplazamiento del campo de distancia ✗ (o una aproximación con un
   desenfoque sesgado ✓).
4. **Interfaz**: un panel de máscaras (añadir/quitar ✓, elegir modo ✓,
   feather ✓, expansión ✓, opacidad ✓) y **el editor de caminos** (fase 2,
   pero se puede empezar con un rectángulo y puntos arrastrables ✓).

**Cómo se comprueba**
- Test del núcleo: la máscara recorta el alfa de la capa ✓ (comprobando los
  píxeles del render ✓, como `dcore_blend_tests` ✓).
- Golden: 3 casos nuevos (máscara de recorte ✓, de holes ✓, feather ✓).

**Riesgo**: bajo ✓. La pieza difícil (el editor de caminos) es de la fase 2 ✓.

---

**Lo que se hizo** ✓
1. `core/graphics/path.h` ✓: el camino del núcleo (el mismo que el
   importador de Lottie ✓, para no tener dos verdades ✓) con su longitud y su
   recorte por longitud de arco ✓.
2. `Clip::masks` ✓ (camino, modo, difuminado, engorde, opacidad, inversión ✓)
   con su serialización en el `.dcproj` ✓.
3. `app/studio/mask_render.cpp` ✓: el rasterizado del camino (QPainter ✓,
   con el difuminado por desenfoque ✓ y el engorde por nivel ✓).
4. El compositor recorta el alfa de la capa con la máscara ✓ (el efecto
   `mask_composite` ✓, que ya existía para el mate ✓, ahora con el modo y la
   opacidad en push constants ✓ y leyendo el ALFA de la máscara ✓).
5. El panel del inspector ✓ y las órdenes `add_mask` / `set_mask` /
   `remove_mask` ✓ (para la IA y los agentes ✓).

6. El **editor de caminos** ✓: los puntos de la máscara se arrastran en el
   lienzo ✓, con ⌥ se añade uno (el plumín ✓) y con ⌥clic sobre un punto se
   quita ✓. Las órdenes (`edit_mask_point`, `add_mask_point`,
   `remove_mask_point` ✓) permiten hacerlo también desde la IA y los agentes ✓.
7. Las **tangentes Bézier** ✓: cada punto tiene su tangente de entrada y
   de salida ✓, con tiradores en el lienzo ✓ (se mueven arrastrando ✓) y
   órdenes para hacerlo desde la IA o los agentes ✓ (`edit_mask_tangent` ✓).
8. El **plumín que crea curvas** ✓: al añadir un punto con ⌥ y arrastrar, el
   arrastre pone las dos tangentes (simétricas ✓, como en After Effects ✓).
9. El **nodo de curva** ✓: al mover una tangente, la otra va en sentido
   contrario ✓ (simétricas ✓, como en After Effects ✓).
10. El **teselador** ✓ (`core/graphics/path.cpp` ✓): descompone un camino
   Bézier en una polilínea con un error máximo dado ✓ — el paso previo del
   renderizador en la GPU ✓ (tests ✓: un cuadrado sale en sus cuatro puntos ✓
   y una curva sigue al círculo ✓).
   **Relleno listo para la GPU** ✓: `fillTriangles` (`core/graphics/path.cpp` ✓)
   triangula el camino por oído (cóncavo incluido ✓) y devuelve los triángulos
   en el espacio de la capa ✓ (pruebas de área en `dcore_shape_tests` ✓).
   **Trazo listo para la GPU** ✓: `strokeTriangles` genera tramos, uniones y
   tapas redondas ✓ (los solapes son intencionados: con el `stencil` de
   Vulkan no suman alfa ✓; pruebas de cobertura en `dcore_shape_tests` ✓).
   **Malla plana lista** ✓: `buildPathMesh` entrega los vértices del relleno
   y del trazo en listas separadas ✓ (tres por triángulo, sin índices ✓),
   que es justo lo que sube un `VkBuffer` ✓. **Lo que sigue faltando**: el
   `stencil` y la tubería Vulkan; los shaders (`shaders/path.vert` y
   `path.frag` ✓) y la malla ya están ✓, falta el `VkPipeline` con el anexo de
   stencil y subir los vértices. Hoy las formas y las máscaras se rasterizan
   en CPU ✗.

10. El **camino libre de las formas** ✓ (hecho): el modelo es el mismo
    `core/graphics/path.h` ✓ y ahora manda el camino ✓ — `type: "path"` ✓,
    con sus puntos y tangentes editables en el lienzo ✓ (`TransformOverlay.qml`
    ✓), «Convertir en camino» desde cualquier forma paramétrica ✓ (conserva
    las curvas de la elipse ✓) y las órdenes `convert_shape_to_path`,
    `edit_shape_point` / `edit_shape_tangent` / `add_shape_point` /
    `remove_shape_point` ✓ para la IA y los agentes ✓. El `contentRect` ✓
    sale de la caja del camino ✓ y el exportador a Lottie lo escribe como
    vector ✓. Pruebas: `dcore_shape_tests` ✓ (dibujo, caja, serialización,
    ida y vuelta de la conversión ✓).

## Fase 2 · Sistema de formas completo (2-3 semanas)

**Qué falta**: las formas son paramétricas (rectángulo, elipse, línea,
estrella, polígono, flecha ✓) y ya hay **camino libre Bézier ✓** con su
plumín en el lienzo ✓; lo que falta son los **grupos**, el orden de las
formas y el degradado/recorte/fusión en el propio editor (solo existen al
importar Lottie ✓).

**Trabajo**
1. **Modelo en el núcleo** (`core/graphics/shape_layer.h`): un árbol de
   grupos con trazados, rellenos, trazos, degradados, recortes y fusiones —
   es decir, **exactamente el modelo que ya usa el importador de Lottie**
   (`core/interchange/lottie_shapes.h` ✓). Al compartirlo, el export/import
   de Lottie se vuelven triviales ✓✓ y no habrá dos verdades ✓.
2. **Render en la GPU**: hoy las formas se rasterizan en CPU (QPainter ✓) a
   una imagen ✓ — lento y sin animación real ✗. Hace falta un *path renderer*
   en Vulkan: expansión del trazo (el `stencil` de Vulkan ✓), el relleno con
   la regla de relleno ✓, el degradado ✓, el recorte (la parametrización por
   longitud de arco ✓ ya está en el núcleo ✓) y la fusión booleana (las
   operaciones de camino ✗: o se bringa una biblioteca ✗ o se hace con el
   *stencil* ✓ + el muestreo de lacoverage ✓).
3. **Editor**: plumín ✓, puntos de control ✓ (mover, añadir, borrar ✓),
   el panel de la jerarquía de formas ✓ (el orden ✓, el "solo" ✓), y la
   animación **por propiedad** ✓ (cada propiedad de la forma con sus claves ✓).
4. **Interoperabilidad**: el Lottie sale y entra con el mismo modelo ✓.

**Cómo se comprueba**
- Ida y vuelta: export a Lottie → import → **idéntico** ✓ (comparando el
  render por hash ✓, no el JSON ✓).
- Test de GPU: el trazo de un Bézier arbitrario coincide con la referencia
  de QPainter (tolerancia 1/255 ✓).

**Riesgo**: la fase 3 (3D) necesita la GPU ✓ pero no el editor de caminos ✓ →
se puede empezar el 3D en paralelo ✓.

---

## Fase 3 · 3D (4-6 semanas)

**Qué falta**: casi todo el 3D. Ya está la BASE: la matemática 3D del
compositor está en `core/timeline/transform3d.h` ✓ (matrices 4×4 en columnas,
cuaterniones, giros por eje, la cámara en perspectiva y su proyección con la
profundidad 0..1 de Vulkan) y está verificada con tests ✓
(`dcore_transform3d_tests`, 78 comprobaciones), **contrastada con la
implementación de EffectCraft** (MIT/Apache-2.0): sus rotaciones por eje son
idénticas a las nuestras y su orden de orientación (X, luego Y, luego Z) es el
de After Effects ✓.

**Referencia: EffectCraft** (https://github.com/storytold/effectcraft) es un
compositor completo en Rust puro con 7,9k estrellas, MIT/Apache-2.0, y trae
**el 3D de After Effects hecho**: capas 3D con orientación y materiales,
**cámaras de uno y dos nodos con profundidad de campo**, luces (paralela, foco,
punto, ambiente) con sombras suaves trazadas, capas que se intersectan bien y
vistas Frontal/Superior/Izquierda/Personalizada. No se puede usar su código
(Rust contra nuestro C++/Vulkan, y su render es otro), pero **sí es la
especificación**: sus fórmulas, sus parámetros y sus pruebas son el plan
detallado de esta fase. Lo mismo con su catálogo de **306 efectos**: da la
lista exacta (con nombres y rangos) de lo que nos falta en la fase 6.

**Trabajo**
1. **Transformaciones 3D** en el núcleo ✓: la capa 3D tiene posición en Z,
   orientación X/Y/Z, **pivote 3D** (`anchor_z` ✓) y **emparentado 3D** ✓
   (`core/timeline/layer3d.h` ✓, `core/timeline/transform_world.h` ✓,
   `core/timeline/clip.h` ✓, la interfaz ✓ y el guardado en el proyecto ✓),
   y las capas 3D **se ordenan por su profundidad** en el compositor ✓
   (las más lejos, detrás ✓; las 2D encima ✓, como en AE ✓).
2. **Proyección perspectiva** en el compositor (`shaders/compositor.vert` ✓):
   una capa 3D es un plano ($z_{local} = 0$), así que su proyección perspectiva
   completa (modelo 4×4 · vista · proyección de la cámara) desde el cuadro
   encajado a las coordenadas homogéneas de recorte $(x_{clip}, y_{clip}, w_{clip})$
   es una **homografía 3×3 exacta** (`projectModelMatrix3D` ✓) que cabe en el
   mismo `mat3 transform` de 96 bytes del compositor ✓; `compositor.vert`
   escribe `gl_Position = vec4(t.xy, 0.0, max(t.z, 1e-4))` ✓ (para capas 2D
   `t.z = 1.0`, idéntico bit a bit ✓; para capas 3D la GPU divide por $w$ e
   interpola las UV con corrección de perspectiva en hardware ✓).
3. **Cámaras**: cámara de 1/2 nodos en la composición ✓ (posición X/Y/Z,
   orientación X/Y/Z, punto de interés X/Y/Z y FOV ✓, todo animable con
   keyframes `PropertyRow` en el inspector ✓ y orden `set_camera` para la IA y
   los agentes ✓). **Profundidad de campo** ✓ (2026-10-27, porte de
   EffectCraft): foco, apertura, nivel, iris de 0/3..10 lados y giro, todo
   animable y en `set_camera`; el radio sale exacto por texel del plano de
   profundidad de la capa (una capa inclinada se desenfoca de forma
   progresiva) y la capa entra con margen para que el bokeh se salga de sus
   bordes (`shaders/dof_bokeh.frag`, golden `scene_3d_dof`). Las capas 2D no
   se desenfocan (como en AE). El **z-buffer** ✓ (2026-10-30) ya está ✓: dos
   planos que se cruzan se recortan píxel a píxel ✓ (el compositor lleva su
   propia imagen de profundidad ✓, con `1/Z_cam` ✓ porque para un plano es
   afín en pantalla ✓).
4. **Luces 3D**: luz puntual 3D de la composición (`Light3DData` en `Timeline` ✓:
   posición X/Y/Z, intensidad difusa, luz ambiental, brillo especular y dureza,
   animables con keyframes en el inspector ✓ y orden `set_light` ✓). Sombreado
   Lambertiano + reflejo especular Blinn-Phong de doble cara evaluado en
   `layer3DLighting` (`core/timeline/layer3d.h` ✓) y aplicado en el compositor
   (`shaders/copy.frag` ✓) cuando la capa 3D tiene `acceptLights = true` ✓.
5. **Fusión 3D**: los modos que en AE se rompen con la cámara (los que usan
   el espacio de la cámara ✗) se calculan en ese espacio ✗.

**Cómo se comprueba**
- Una escena 3D de referencia (`scene_3d` con dos capas 3D inclinadas, cámara
  3D animada, ordenación Z y luz 3D ✓) con su render esperado por hash ✓ en
  `tests/golden/hashes.txt` (`tools/golden.sh` ✓).
- Medir: los casos golden anteriores siguen idénticos bit a bit ✓ (el 3D,
  la luz y la profundidad de campo no tocan el camino 2D ✓).

**Riesgo**: el orden de las capas y la mezcla con 2D es lo que más bugs
trae. Mitigación: empezar por las transformaciones 3D **sin** cámara (la
capa gira en el sitio) y luego la cámara.

---

## Fase 4 · Rotoscopia y trackers (4-8 semanas)

**Qué falta**: el tracker planar, la estabilización y la rotoscopia (el
tracker de un punto ya está ✓, con su bloque de correlación con la pirámide ✓,
la estimación del movimiento ✓ y el seguimiento con la máscara ✓).

**Trabajo**
1. ✓ **Tracker de un punto** (hecho el 30 de octubre ✓): el bloque de
   correlación con la pirámide ✓ (propio ✓, sin OpenCV ✓), la estimación del
   movimiento ✓ (mínimos cuadrados sobre la imagen ✓, con modelo de luz afín
   ✓) y el seguimiento con la máscara ✓. Está en `core/tracking/` ✓ (núcleo
   puro ✓) y lo prueba `dcore_tracking_tests` ✓.
2. **Tracker planar**: la homografía ✓ (RANSAC ✗/propio ✓), la stabilisation ✓,
   el recorte de la deriva ✓.
3. **Máscara desde el tracker**: el contorno se sigue ✓ y se corrige a mano ✓
   (el "bezier" de la máscara ✓ de la fase 1 ✓).
4. **El movimiento de la cámara** (el "shake" ✓ ya está como comportamiento ✓):
   con el tracker planar, la cámara se puede estabilizar ✓ (el
   "estabilizar" de AE ✓).

**Cómo se comprueba**
- ✓ Un clip de prueba con un patrón conocido: el tracker lo sigue con un error
  < 1 px ✓ (un test con la imagen sintética ✓ y la posición conocida ✓). Hecho:
  la imagen sintética se mueve 3,4 px y −2,6 px (números no enteros ✓) y el
  tracker la encuentra con un error de 0,004 px ✓ (`dcore_tracking_tests` ✓).

**Riesgo**: alto ✓ y es la fase que más se puede recortar si el tiempo
falta ✓ (el tracker de un punto solo ✓ ya aporta mucho ✓).

---

## Fase 5 · Texto fino (1-2 semanas)

**Qué falta**: nada de esta fase. La tipografía, el estilo, el contorno, la
sombra, la caja, el ajuste automático, el typewriter, el **texto sobre un
camino**, el rango, el por palabra/línea y la **serie de pases apilados** ya
están ✓.

**Trabajo**
1. Texto sobre un camino ✓ (hecho): el `dcore::Path` vive en el estilo
   (`onPath`, `path`, `pathStart` ✓), se maqueta con la longitud de arco ✓
   (las letras giran con la tangente ✓ y se ajustan al 95 % de la curva ✓),
   vale también para la animación por letra ✓ y se edita con el mismo plumín
   del visor ✓ (⌥ añade, ⌥ clic quita ✓). Órdenes para la IA y los agentes:
   `edit_text_path_point`, `edit_text_path_tangent`, `add_text_path_point`,
   `remove_text_path_point` ✓. Pruebas: `dcore_shape_tests` ✓ (giro, ajuste,
   inicio, ida y vuelta y fotograma animado ✓).
2. Animadores ✓: el por palabra y por línea; el rango de grupos
   («Desde/Hasta» 0-1, como el selector de rango de AE, con el retardo
   contado dentro del rango) y la serie de pases apilados ✓ (hasta 8, cada
   pase con su preset, grupo y rango; las poses se suman o multiplican ✓).

**Cómo se comprueba**: los renders de referencia de cada animador ✓ (golden ✓).

---

## Fase 6 · Familias de efectos (continuo)

Lo que hay (92 ✓): color y grado ✓, nitidez y desenfoque ✓, estilización
(glitch, VHS, CRT, pop-art ✓), distorsión ✓, luces y resplandores ✓, degradados ✓
(sombras, brillos, destellos ✓), canal ✓, modos de fusión ✓ (los 32 de AE ✓),
más 19 efectos y 23 *looks* del pack ✓. Nuevos: **twirl** ✓ (espiral centrada),
**bulge** ✓ (domo/lente convexa), **roughen** ✓ (ruido turbulento tipo Fractal
Brownian Motion), **channel_mixer** ✓ (matriz RGB recombina canales), **echo** ✓
(estelas temporales con 7 operadores), **time_difference** ✓ (diferencia
temporal absoluta o con signo) y **channel_grain** ✓ (grano fotoquímico por
canal R/G/B y respuesta en sombras/luces).

Lo que falta, por familia de AE:
- **Time**: *posterize temporal* ✓ (`posterizeFps`: la imagen solo cambia N
  veces por segundo; no necesita historial porque se cuantiza el instante que
  se pide a la fuente) y *time stretch* con congelación ✓ (ralentizar + el
  posterize; el inspector tiene los presets ½× y ¼×).
  *timewarp* ✓ (`time_warp`: el historial de fotogramas ✓ —un anillo por capa
  en la GPU, `render/frame_history.h`— y el efecto con los tres métodos de
  After Effects: fotogramas enteros, mezcla y movimiento de píxeles ✓; la
  matemática en el núcleo ✓, `core/timeline/frame_history.h`, con 79
  comprobaciones ✓ y 2 casos golden ✓).
  *time difference* ✓ (`time_difference`: diferencia absoluta o con signo entre
  el fotograma actual y el del historial, con contraste y mezcla sobre el
  original ✓; matemática en `dcore::time_diff` ✓ y 2 casos golden ✓) y *echo* ✓
  (`echo`: combina hasta 8 copias retardadas con decaimiento e intensidad
  inicial y los 7 operadores de After Effects —Add, Maximum, Minimum, Screen,
  Composite in Back, Composite in Front, Blend— ✓; matemática en `dcore::echo`
  ✓ y 2 casos golden ✓).
- **Stylize**: *turbulent displace* ✓ (`turbulent_displace`: el ruido del
  roughen con el desplazamiento grande y lento, que deforma en vez de asperar),
  *animate* ✗. (`roughen` ✓ y `twirl` ✓.)
- **Distort**: *mesh warp* ✓ (la imagen se deforma como una malla elástica: el
  centro quieto y los bordes abombados, con ruido suave animado); el *displace*
  turbulento ✓ (arriba). (`bulge` ✓, `ripple` propio ya estaba ✓.)
- **Noise y grano**: el *grain* avanzado (por canal ✓, animado ✓) ✓
  (`channel_grain`: intensidad independiente en R/G/B, tamaño con interpolación
  bilineal suave, saturación y peso en sombras/altas luces ✓; `film_grain` ✓).
- **Channel**: *shuffle* ✓ (`channel_shuffle`: R←G, G←B, B←R, o el inverso),
  *mixer* y *channel mixer* ✓ (`channel_mixer`: la matriz 3×3 permite cualquier
  combinación, incluida la identidad, la escala de gris, invertir canales o la
  mezcla artística libre).
- **Simulation**: las partículas ✗ (el sistema de AE ✓ — requiere motor de física).
- **Content-aware fill** ✗ (requiere IA/ML).
- Los **CC de pago** ✗ (no son un diferencial ✗).

**Orden**: por lo que se usa en un proyecto real ✓ (`twirl` y `bulge` son los más
solicitados después de `roughen`). Para los de Time hace falta exponer buffer de
historial al compositor (pase intermedio o cola circular de frames).

---

## Fase 7 · Audio fino (1-2 semanas)

Lo que hay: mezcla ✓, EQ de 3 bandas ✓, gate de ruido ✓, reverb ✓, pitch
granular ✓, volumen ✓, audio en vivo ✓, sincronía A/V ✓, audio dentro de
precomps (aplanado ✓), **sidechain por clip** ✓ (`duckRole`: según pista / voz /
música, `sidechainSourceId` para escuchar a un clip de voz concreto y
`duckAttackMs` / `duckReleaseMs` animables por clip en `AudioMixer` y
`AudioPanel.qml` ✓) y **normalización de sonoridad** (EBU R128 ✓ — con presets
de plataforma en el núcleo `loudnessPresetForPlatform`, en el medidor en vivo y
en la exportación: −14 LUFS Redes, −16 Música, −20 Cine, −23 Podcast/TV ✓).

Lo que falta: el **audio anidado en las precomposiciones** sin aplanar ✗.
El **multicanal** ✓ ya está: las fuentes 5.1/7.1 se pliegan a estéreo con la
tabla de BS.775 ✓ (`core/audio/channels.h` ✓, k = 1/√2 ✓, con los cuatro
plegados de Premiere ✓) y antes perdían el canal central —los diálogos—,
el LFE y los envolventes ✗; ahora el central sale por los dos lados a −3 dB ✓
(`dcore_audio_channels_tests` ✓, 16 comprobaciones ✓).

**Cómo se comprueba**: un test de loudness (con señal de referencia y presets de
plataforma ✓) y un test del ducking y sidechain por clip (`dcore_audio_sidechain_tests` ✓).

---

## Fase 8 · El programa como programa (1-2 semanas)

- **Panel de preferencias** ✓: idioma ✓, la carpeta de exportación ✓, la
  calidad por defecto ✓, el espacio de trabajo flotante ✓, el atajo de la
  captura ✓ y la **GPU** ✓ (por nombre, estable entre arranques ✓).
- **Onboarding** a medias: el diálogo de atajos ✓ y la bienvenida ✓ (con la
  escena de ejemplo ✓) existen; falta el recorrido guiado del primer arranque
  ✗ y el "¿qué es esto?" por panel ✗.
- **Windows**: el núcleo compila y se prueba en el CI ✓; la app completa no
  está verificada ✗ (el job está en `continue-on-error` ✗). El empaquetado sí
  está ✓ (`tools/package_windows.ps1` ✓).
- **Ayuda**: el manual integrado ✓ (`ManualDialog.qml` ✓, 12 secciones ✓, en
  Ayuda › Manual ✓ y con F1 ✓), además del README ✓ y del diálogo de atajos ✓.

---

## Cómo se trabaja cada fase (las reglas que no se rompen)

1. **Un gesto = un paso de deshacer** ✓ (`beginGesture`/`endGesture` ✓).
2. **El núcleo no toca la GPU ni la plataforma** ✓ (`tools/check_layers.py` ✓
   lo vigila en cada build ✓).
3. **La verdad de los datos está en el núcleo** ✓; la interfaz y la GPU son
   vistas ✓. Si una forma de datos aparece en dos sitios ✗ → el bug viene
   luego ✗.
4. **El golden no se regenera sin motivo** ✓ (`tools/golden.sh` ✓ falla si
   cambia un píxel ✓): si cambia, es un cambio de verdad ✓ y se explica ✓.
5. **Cada fase trae su prueba** ✓: un test del núcleo ✓, un golden ✓ o una
   medida ✓ (con el número ✓).
6. **Nada de "mañana lo hago"** ✗: lo que no cabe, se anota en el README ✓.

## Los diez siguientes pasos concretos

(Los que estaban aquí antes — el modelo de caminos en el núcleo, la máscara en
el clip, el panel de máscaras, el plumín y los puntos de control, el ProRes 4444
en PQ, el loudness R128, el panel de preferencias, el renderizador de caminos en
la GPU, los efectos de tiempo, el sidechain por clip, el atajo de captura, el
selector de GPU, el manual y la captura desde la interfaz — ya están ✓.)

**El inventario completo, fase por fase y comprobado en el código, está en
[ESTADO.md](ESTADO.md)** ✓. Estos son los que quedan, por dependencia:

1. ~~Las formas en la GPU~~ ✓ (hecho el 30 de octubre ✓: la forma es
   geometría del núcleo ✓ y la rasteriza la GPU ✓, con el mismo
   `PathRenderer` que las máscaras ✓).
2. **Los grupos de formas en el editor** (fase 2.1): el modelo ya está ✓ (una
   forma con una lista de partes, recursivo, con su estilo propio ✓), la IA lo
   edita ✓ y el PANEL ✓ (la lista de partes con añadir, quitar, elegir y mover
   el ORDEN z ✓). Falta: los degradados/recortes/fusiones por grupo (el modelo
   de Lottie los tiene ✓; el editor no ✗) y que el camino de una parte se pueda
   editar en el lienzo (ahora solo el de la principal ✗).
3. ~~El z-buffer del 3D~~ ✓ (hecho el 30 de octubre ✓: dos planos que se
   cruzan se recortan píxel a píxel ✓).
4. **La fusión 3D** ✗: los modos que en AE se rompen con la cámara, calculados
   en el espacio de la cámara ✗.
5. ~~El tracker de un punto~~ ✓ (hecho el 30 de octubre ✓: `core/tracking/` ✓
   y `dcore_tracking_tests` ✓).
6. **El tracker planar** ✗ y la estabilización de cámara ✗ (con él, el
   «estabilizar» de AE ✗) y la rotoscopia ✗.
7. **La copia cero del decodificador a la GPU** ✗ (el decoder sigue pasando por
   la CPU ✗) y el **preview sin copia a la CPU** ✗ (cada fotograma se lee a la
   CPU para pintarlo ✗: 33 MB por fotograma a 4K ✗).
8. **El fotograma en vuelo** ✗: el pipeline de render es síncrono ✗ (cambiar
   solo la espera es una regresión: 232 → 66 fps a 4K ✓).
9. **La app en Windows** ✗: el job de CI que compila y prueba la app completa
   ✓ ya está (con `continue-on-error` hasta que esté verde ✗) y el empaquetado
   ✓ (`tools/package_windows.ps1` ✓). Falta que el job esté VERDE: eso solo se
   puede saber en un Windows de verdad, y ajustar lo que salga ✗.
10. **Los efectos que faltan**: *animate* ✗, las partículas ✗ (el sistema de
    AE, con motor de física ✗) y el relleno consciente del contenido ✗.
11. **El onboarding**: el primer arranque con un proyecto de ejemplo ✓ (la
    bienvenida ✓ y la escena de ejemplo ✓ ya existen), un "¿qué es esto?" por
    el panel ✗ y el recorrido guiado ✗.
12. *(detalle)* Guardar los valores 3D aunque el clip esté en 2D ✗: hoy
    `project_io` los escribe solo si el clip es 3D ✗, así que al volver a 3D
    aparecen a cero ✗.
13. *(detalle)* La **capa, más completa** (fase 2): el transform de la capa vive
    en la pista ✓, se compone con el de cada clip ✓, se puede animar ✓, el
    inspector muestra sus valores con su ◆ ✓, tiene ANCLAJE propio ✓, en el
    visor se maneja como un todo ✓ y tiene entrada y salida propias ✓
    (`Track::layerIn`/`layerOut` ✓, con la orden `set_layer_transition` ✓).
    Falta: poco más aquí ✓.
