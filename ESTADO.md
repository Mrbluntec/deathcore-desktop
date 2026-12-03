# Deathcore Studio · Estado verificado (2026-12-03)

Qué **está** y qué **falta**, comprobado **en el código** y no en la memoria de nadie:

- ✓ **Icono nativo + Pantalla inicial de proyectos (`ProjectHub.qml`) + Arranque vacío** (`app/studio/icons/{app_icon.png,DeathcoreStudio.icns}`, `app/studio/ProjectHub.qml`, `TopBar.qml`, `WelcomeDialog.qml`, `studio_controller.*`, `preview_worker.*`, `main.cpp`): icono macOS/Qt integrado al paquete y barra superior, inicio en galería de proyectos creados (con buscador, selector de formato y acciones rápidas) y lienzo/timeline completamente vacíos al entrar al editor en uso normal (conservando `--video`/`--effect`/pruebas).
- ✓ **Deep Glow 2 (`deep_glow`) + Lienzo `21:9` + Escala X/Y independiente** (`core/effects/deepglow2.*`, `render/effects/deepglow2.*`, `shaders/deepglow2.frag`, `TopBar.qml`, `CompositionDialog.qml`, `InspTransformTab.qml`, `InspectorPanel.qml`, `engine/edit_session.cpp`, `commands_builtin.cpp`): resplandor físico multi-nivel Kawase con caída inversa y umbral cuadrático suave (`dcore_deepglow2_tests` 20/20, golden `118`), selector `21:9` (`2520×1080`) con preservación estricta de aspecto y botón de proporción para editar `Escala X` / `Escala Y` por unidad (`%`).
- ✓ **Pack Animador EffectCraft + Z-order UI flotante** (`shaders/*.frag`, `render/effects/catalog.cpp`, `app/studio/{ViewerPanel,ScopesPanel,LibraryPanel,Theme}.qml`, `preview_worker.cpp`): 6 efectos GPU animables estilo After Effects (`light_sweep`, `directional_blur`, `drop_shadow`, `linear_wipe`, `venetian_blinds`, `bend_it`) integrados en `Animar → Ajustes` y catálogo (`106` efectos totales), más `Curva de easing`/`ScopesPanel`/panel EQ elevados sobre las manijas del visor sin clics pasantes.
- ✓ **Interfaz de 5 espacios de trabajo contextuales** (`Editar`, `Animar`, `Color`, `Audio`, `Subtítulos` en `app/studio/` ✓): barra superior de 5 espacios, paneles izquierdo/central/derecho e inferior sincronizados por espacio (analizador EQ multibanda interactivo y medidor estéreo L/R + mezclador de canales en `Audio`, tarjeta `Curva de easing` + pila de efectos + gráfica integrada en `Animar`, barra NLE In/Out/Recorte + transiciones rápidas en `Editar`, transcripción izquierda + estilos/rejilla 3×3/animación 4×2 + ajuste ±0,1s/±1,0s en `Subtítulos`), verificado en capturas en vivo con 0 avisos QML.
- ✓ **Partículas GPU + Stylize EffectCraft**: 7 sprites (`0..6`), herencia de color de capa, tiempo relativo al clip (`clipStartUs`), `motion_tile` y `brush_strokes`.

## Cómo se comprobó

```
DCORE_REQUIRE_GPU=1 ctest --test-dir build --output-on-failure   → 38/38 suites
bash tools/golden.sh                                              → 118 casos idénticos
python3 tools/check_layers.py                                    → capas: ok
./build/dcore_render_still --list-effects                        → 107 efectos
```

Las 38 suites: núcleo, JSON, pool de hilos, edición, transformación 3D,
tracker de un punto, tracker planar y estabilización de cámara, historial temporal, audio (DSP, sonoridad, sidechain,
multicanal), color, alfa, Lottie, subtítulos, formas (CPU y GPU), expresiones,
video, rasterizado de caminos en la GPU, paridad de los 32 modos de fusión, un fotograma real dibujado con las
capas de validación, el smoke de render, el golden, la interfaz por `--action`,
el protocolo MCP, las traducciones, el análisis del material, la auto-edición,
la exportación FCPXML, la rotoscopia, el historial con nombre, el sable de luz
y los atajos.

Convención: ✓ está, ✗ falta.

---

## El cuadro

| Fase | Qué es | Estado | Lo que queda |
|---|---|---|---|
| 0 | Cimientos: 10 bits y espacio flotante | **Hecha** | la copia cero del decodificador a la GPU |
| 1 | Máscara vectorial por capa | **Hecha** | — |
| 2 | Sistema de formas completo | **Hecha** | — (los degradados, el recorte y la fusión por sub-grupo, y el camino de una parte: 31 de octubre ✓) |
| 3 | 3D (capas, cámaras, luces, fusión) | **Hecha** | — (la fusión 3D, en el espacio de la cámara, el 31 de octubre ✓) |
| 4 | Rotoscopia y trackers | **Hecha** | — (la rotoscopia, con la muestra medida en `Mask::track` ✓, el 3 de diciembre ✓) |
| 5 | Texto fino | **Hecha** | — |
| 6 | Familias de efectos | **Continua** | *animate* ✗, las partículas (1.ª rebanada ✓), el sable de luz ✓ (3-dic), el relleno consciente del contenido ✗, los CC de pago ✗ |
| 7 | Audio fino | **Hecha** | el audio anidado en las precomposiciones sin aplanar |
| 8 | El programa como programa | **Casi hecha** | la app en Windows y el onboarding con proyecto de ejemplo |

---

## Lo que se movió el 3 de diciembre (verificado en el código)

Seis frentes nuevos más el de los atajos, todos con su prueba. Salieron de una
**auditoría independiente** (de sólo lectura, hecha por otro agente: quien
audita no produce) que dictaminó cinco «apto con observaciones», dos «no apto»
—la rotoscopia y el deshacer con nombre, porque el núcleo estaba bien pero la
producción no cableada— y un hallazgo **grave**: la puerta `FileAccess` vivía
sólo en el asistente, así que por MCP se podía importar y mirar cualquier
archivo del disco. Los seis dictámenes volvieron a la sesión dueña de cada
fichero y se corrigieron ✓.

✓ **La superficie MCP sustituye al asistente embebido**: la percepción (mirar
el visor, leer los scopes, ver y escuchar un clip, transcribir) sale de
`ai/assistant.cpp` a la capa compartida (`app/studio/perception.{h,cpp}`) y
vuelve al registro de órdenes, con la espera ACOTADA (el servidor MCP no se
cuelga esperando al motor) ✓. La puerta `FileAccess` cierra ahora en las dos
puertas ✓ (`dcore_mcp_tests` 13/13 ✓). **El asistente embebido se retiró
entero** (3-dic): `app/studio/ai/` y `AssistantPanel.qml` ya no existen; la app
no lee la llavero de macOS ni manda nada a un modelo remoto, y todo lo que
hacía se hace por MCP (`--mcp`), verificado en vivo ✓.

✓ **La auto-edición determinista** (`core/media/media_analysis.*`,
`core/media/auto_edit.*`): se MIDE el material (cortes de plano, brillo,
movimiento) y se deriva un plan de edición SIN modelo de lenguaje ✓. La orden
`auto_edit` tiene dos modos —`plan` (devuelve el plan y no toca nada) y `apply`
(lo aplica en UN gesto, un paso de deshacer)—, y cada acción lleva su `reason` ✓.
El plan se calcula **acción a acción sobre el estado real** (`planAutoEdit` ✓),
porque el recorte del motor propaga y un plan calculado de golpe dejaba los
objetivos de las acciones siguientes anticuados ✓. La medida sale de miniaturas
en caché: sólo entran en las reglas de material las fuentes **medidas enteras** ✓,
y la orden publica el alcance (`measured_sources`/`unmeasured_sources` ✓) y avisa
de lo que quedó sin medir ✓. El alcance de cada regla (`RuleScope` ✓) separa
vídeo de audio y deja la MÚSICA en paz: es la referencia del beat, así que si
se moviera los cortes se quedarían sin beat ✓. `dcore_auto_edit_tests` 90/90 ✓.
**Hallazgo propio**: recortar por la CABERA desplazaba los clips posteriores y
los metía DENTRO del clip recortado (invariante de «sin solapes» roto) ✓;
corregido en `core/timeline/timeline.cpp`: el hueco queda delante (como Premiere
sin ripple) y lo de detrás no se mueve ✓.

**Alcance ampliado (3-dic)**: las reglas cubren **todas** las pistas, no sólo la de
imagen: en el audio se limpian las tomas malas y los huecos, y la música queda
fuera de la regla pero no del cálculo ✓. Los beats son **desfases desde el inicio
de la música**: si el recorte arrastra la música, los cortes van con ella ✓. Si la
persona no da la lista de beats, se **detectan** en la onda (`detectBeats`:
fuerza de ataques + autocorrelación, 60–180 lpm) ✓. El recorte respeta la
**velocidad variable** del clip: los planos se miden en la fuente y el recorte se
propone en el tiempo de la línea de tiempo, con el mapa de tiempo del clip ✓.
La sincronía entre pistas se simula como en el motor (las pistas bloqueadas no se
mueven) ✓. Pruebas: `dcore_auto_edit_tests` **90/90** ✓ (recorte por la cabeza
sin solapes, sincronía y pista bloqueada, beats relativos a la música, detector
sobre una envolvente sintética, regla de audio con la música intacta, y recorte
con velocidad variable) ✓.

✓ **La exportación a FCPXML 1.10** (`core/interchange/fcpxml.*`): el formato con
el que Resolve y Premiere abren una línea de tiempo ✓. FCPXML no tiene pistas:
las de más encima y las de audio son líneas ANCLADAS (`<spine lane="n">`) ✓; los
tiempos son racionales exactos (`1/30s`, `1001/30000s` en NTSC, con el helper
de `core/time/frame_rate.h` ✓) y la ruta lleva `%20` ✓. Avisa de todo lo que no
tiene equivalente (efectos propios, máscaras, 3D, cambio de velocidad…) ✓.
`dcore_fcpxml_tests` 77/77 ✓. **HUECO declarado**: nadie ha abierto un `.fcpxml`
en Resolve o Premiere ✓.

✓ **El sable de luz** (`core/effects/saber.*`, `render/effects/saber.*`,
`shaders/saber.frag`): la matemática en el núcleo y el pintado en la GPU ✓, con
el bloque de push coincidente campo por campo entre C++ y GLSL ✓ (60 B). Golden:
sin casos nuevos (no altera un solo hash existente ✓). `dcore_saber_tests` 86/86 ✓.

✓ **La rotoscopia**: la máscara sigue al rasgo medido ✓, con las muestras en
`Mask::track` ✓, el interruptor `followsTrack` en el modelo, en el proyecto
guardado y en la UI ✓, y la orden `rotoscope_mask` ✓. `dcore_rotoscope_tests` ✓.

✓ **El deshacer con nombre**: cada paso del historial lleva su nombre ✓
(`core/resilience/snapshot_store.h`), el motor lo publica ✓ y el puente con el
historial está instalado ✓ (`studio_controller.cpp` → `Commands` → la interfaz,
que muestra «Deshacer «%1»» ✓). `dcore_undo_label_tests` ✓.

△ **El formato del código** (a medias): `.clang-format` ya refleja el estilo
real del repo (puntero a la izquierda `Type* p`, continuación sin alinear,
bloques cortos en una línea) ✓ y `tools/check_format.sh` ya ignora los ficheros
`._*` que macOS escribe en exFAT ✓, pero el código heredado NO está
normalizado: `225` ficheros se desvían (`bash tools/check_format.sh`) ✓. La CI
lo informa sin bloquear (`continue-on-error`) ✓. Normalizar el resto es un
cambio de estilo general: mejor por lotes, con su propio commit ✓.

✓ **Los atajos editables y buscables** (`app/studio/ShortcutRegistry.qml`): un
registro único del que salen los elementos `Shortcut` y el diálogo, que ya no
es una lista escrita a mano ✓; se busca, se reasigna y se restablece ✓, y la
asignación persiste ✓ (`dcore_shortcut_tests` ✓).

Y tres **arreglos de fondo** que estaban escondidos:
· El extractor de traducciones llevaba roto desde el 10 de noviembre (`lupdate`
recibía los `.ts` como fuentes en vez de con `-ts`): los catálogos estaban
congelados y la puerta del CI pasaba sin poder fallar ✓. Corregido y
regenerados (439 cadenas nuevas) ✓.
· `tools/golden.sh` comparaba en silencio con un `build/` configurado para la
ruta ANTERIOR del repo (dibujaba con un binario de otro código) ✓: ahora se
niega con el motivo ✓.
· `cmake/shaders.cmake` compilaba como shaders los ficheros AppleDouble (`._*`)
que macOS escribe en el volumen exFAT ✓.

Y la **regularización de GitHub** (3-dic): el repositorio llevaba en ROJO desde
el 31 de octubre sin que nadie lo viera —el último push era de esa fecha y el
trabajo se hace en local—. Los dos fallos que lo tumbaban están corregidos ✓
(ver «El CI» más abajo): el `M_PI` que MSVC no da en
`core/effects/particles.cpp` ✓ y el `pip` de Homebrew, que no deja instalar
`aqtinstall` ✓. Y se limpiaron las `21` ramas que las sesiones viejas habían
dejado (7 remotas y 14 locales): su trabajo estaba ya incorporado en `main` (el
tracker, los proxies, los subtítulos, el z-buffer, la cámara como capa y los
arreglos de CI), comprobado commit a commit con `git cherry` y con la
funcionalidad presente en `main` ANTES de borrar ✓.

**Verificado en Mac**: `38/38` suites con `DCORE_REQUIRE_GPU=1` ✓ · `118` casos
golden idénticos ✓ · `capas: ok` ✓ · los `.spv` versionados coinciden con los
que compila el build ✓. Dos pruebas (expresiones y la de interfaz) son
sensibles a la carga de la máquina: con varias compilaciones en paralelo fallan
y en solitario pasan ✓.

---

## Lo que se movió el 30 de octubre (verificado en el código)

✓ **El tracker de un punto** (`core/tracking/` ✓): el bloque de correlación
con la pirámide ✓, la estimación del movimiento ✓ y el seguimiento con la
máscara ✓, que es exactamente el punto 1 del plan de la fase 4 ✓.

La prueba `dcore_tracking_tests` ✓ (39 comprobaciones ✓) sigue un rasgo
sintético que se mueve **3,4 px en x y −2,6 px en y** (números no enteros ✓)
con un error de **0,004 px** ✓; el plan pedía menos de 1 px ✓.

Lo que **no** trae: la interfaz ✗ (el recuadro, el punto y la curva están en
la app ✗), la rotoscopia ✗ y la interfaz del estabilizador ✗.

✓ **Las formas en la GPU** (fase 2.2 ✓): la forma ya no es una imagen, es
**geometría** ✓, y la rasteriza la GPU con el mismo `PathRenderer` que las
máscaras ✓ (MSAA 4× + *stencil* ✓). La geometría paramétrica vive en el
núcleo ✓ (`core/graphics/path.h` ✓: rectángulo, elipse, estrella, polígono,
línea, flecha y camino libre ✓) y lo que viaja es `dcore::ShapeDraw` ✓
(`core/graphics/shape.h` ✓), igual que las máscaras ✓. El recorte de
trazados y el «Dibujar trazo» van también a la GPU ✓.

La prueba `dcore_shape_gpu_tests` ✓ (61 comprobaciones ✓) compara la imagen
nueva (GPU) contra la vieja (QPainter ✓) píxel a píxel ✓: error medio del alfa
≤ 2/255 (medido ≤ 0,11 ✓) y píxeles con alfa > 64 de diferencia ≤ 0,2 %
(medido ≤ 0,037 %, solo el borde ✓). `dcore_shape_tests` ✓ sigue probando el
plan B de CPU ✓ (113 comprobaciones ✓, ninguna se aflojó ✓).

✓ **El z-buffer del compositor** (lo último de la fase 3 ✓): dos planos 3D que
se cruzan ahora se recortan **píxel a píxel** ✓. Para eso el compositor lleva
una imagen de profundidad propia ✓ (`D32_SFLOAT` ✓) como *attachment* de la
validación dinámica ✓, y el búfer guarda `1/Z_cam` ✓ y no `Z_cam` ✓ (para un
plano, `1/Z_cam` es afín en pantalla ✓, así que la interpolación del
hardware no lo deforma ✓). La matemática está en el núcleo ✓
(`layerDepth3DRange` ✓, `depth3DMap` ✓) y las capas 3D forman bloques
separados por las 2D ✓, con el bloque de más arriba siempre por delante ✓.

El golden tiene **88 casos** ✓: los 86 anteriores byte a byte ✓ y dos nuevos ✓
(`scene_3d_cruce` ✓: dos planos cruzados ✓).

## Lo que se movió el 28 de octubre (verificado en el código)

✓ **El inspector es un armazón de pestañas** (`app/studio/InspectorPanel.qml` ✓):
solo la cabecera, el **riel de pestañas** y un `Loader` por pestaña — lo que no se
ve no existe ✓. Las pestañas son **contextuales al tipo de clip** ✓:
Transformar ✓, Texto o Forma ✓, **Color** ✓ (ruedas, curvas y LUT), Efectos ✓,
Animación ✓, **Máscaras** ✓, **3D** ✓, **Audio** ✓, Clip ✓ y Subtítulos ✓; al
elegir una pista, un inspector de pista propio (estado, capa y clips ✓) con sus
pestañas Pista y Subtítulos ✓.

✓ **Una sola tabla de propiedades animables** (`core/timeline/anim_props.h` ✓,
26 filas ✓) leída **por los dos motores** (escritorio y Android ✓): antes había
dos listas a mano que se separaron en silencio — el escritorio animaba el 3D, la
escala uniforme, los fundidos y el sidechain, y Android no conocía esos
nombres ✗ — así que un proyecto, una orden MCP o una expresión funcionaba en
una plataforma y no en la otra ✓. Ahora `dcore_core_tests` recorre la tabla
entera y lo verifica ✓ (`test_anim_props_contract` ✓).

✓ **Semántica de ripple corregida y verificada** (`core/timeline/timeline.cpp` ✓):
· *Recortar el borde izquierdo* desplaza ahora los clips **posteriores** para
  cerrar el hueco (antes movía los anteriores ✗) y sincroniza el resto de
  pistas ✓.
· *Cerrar espacio* elimina la **capa que vivía entera dentro del tramo
  borrado** (antes se quedaba, bloqueaba a las de su pista y quedaba
  desfasada ✗); el resto de su pista corre la fila completa ✓.
· El cambio tuvo un **bug propio** que las pruebas destaparon: el barrido de
  huérfanos incluía la pista origen y era capaz de borrar el clip que acababa
  de correr al hueco ✗ → corregido excluyendo el origen ✓. Verificado:
  `dcore_core_tests` **111/0** ✓ y `dcore_edit_tests` **82/0** ✓.

✗ **El sistema de proxies** (nuevo, pedido el 28 de octubre ✗): hoy la
edición, la vista previa y hasta las miniaturas decodifican el **4K a
resolución nativa** ✗. Medido en una sesión real con dos clips 4K (29.97 fps,
77 s y 29 s): reproducción en tiempo real ✓ (134 fotogramas, 0 saltados, dibujo
medio 5.2 ms ✓), pero **arrastrar el cabezal a una zona fría** cuesta hasta
**964 ms** (202 fotogramas decodificados y 7 saltos de golpe ✓) y el análisis de
miniaturas tarda **20 s** por archivo 4K ✓ (120 miniaturas ✓). Con un proxy
(1/4 de línea) la edición y la vista previa se aligeran; la exportación debe
seguir usando el original ✗ (el exportador **comparte** la tubería de
decodificación con el visor ✓, así que el cambio de fuente tiene que ocurrir
en los límites de la exportación ✗).

---

## Fase 0 · Cimientos: 10 bits y espacio flotante — **hecha**

✓ El espacio de trabajo flotante (RGBA16F) es un ajuste del proyecto
(`set_float_workspace` ✓, `FrameRenderer::setFloatWorkspace` ✓) y el
compositor usa RGBA16F en los intermedios ✓ (`render/vk/effect_node.cpp` ✓).
✓ La fuente se decodifica a **16 bits por canal** cuando el espacio tiene
margen (una fuente p010le de 10 bits no se recorta a 8 por el camino ✓).
✓ La exportación a 10 bits sale: el exportador lee un destino de display de
16 bits (`R16G16B16A16_UNORM` ✓, `FrameReadback::read16` ✓) y convierte a
YUV a mano ✓.
✓ El ProRes 4444 con alfa sale en HDR: con un proyecto PQ/HLG el archivo
lleva la señal tal cual y se marca **BT.2020 / PQ** ✓
(`platform/desktop/exporter.cpp` ✓).
✓ En SDR el camino flotante da **exactamente los mismos píxeles** que el de 8
bits (hash ✓).

✗ **La copia cero del decodificador a la GPU**: el decoder sigue pasando por
la CPU (no hay copia cero en `platform/` ✓ ni en `render/` ✓). En el visor,
además, cada fotograma se **lee a la CPU** para pintarlo (ver «transversales»).

## Fase 1 · Máscara vectorial por capa — **hecha**

✓ El camino del núcleo (`core/graphics/path.h` ✓) con su longitud y su recorte
por longitud de arco ✓, y `Clip::masks` ✓ (camino, modo, difuminado, engorde,
opacidad, inversión ✓) serializado en el `.dcproj` ✓.
✓ **Todo el recorte va por la GPU**: el camino se rasteriza en la GPU
(`render/vk/path_renderer.*` ✓, con MSAA 4× y stencil ✓) y el refinado
también (`shaders/mask_refine.frag` ✓, `render/effects/mask_refine.*` ✓), a la
resolución de cada lienzo ✓ (antes se rasterizaba en CPU y salía borroso al
exportar ✗).
✓ **Varias máscaras por capa**, combinadas (sumar, restar, intersecar,
diferencia) con un acumulador de dos imágenes ✓; el inspector elige cuál se
edita en el visor ✓; una malla por clave con retiro diferido ✓.
✓ El **editor de caminos** en el lienzo ✓: los puntos se arrastran ✓, con ⌥ se
añade uno (el plumín ✓) y con ⌥clic se quita ✓; las **tangentes Bézier** con
sus tiradores ✓ y el nodo de curva (simétrico ✓).
✓ Las órdenes para la IA y los agentes (`add_mask`, `set_mask`,
`remove_mask`, `edit_mask_point`, `add_mask_point`, `remove_mask_point`,
`edit_mask_tangent` ✓).
✓ Pruebas: `dcore_path_render_tests` (44 comprobaciones ✓, con las capas de
validación de Vulkan encendidas ✓).

## Fase 2 · Sistema de formas completo — **a medias**

✓ Las formas paramétricas (rectángulo, elipse, línea, estrella, polígono,
flecha ✓) y el **camino libre Bézier** ✓ (`type: "path"` ✓, con sus puntos y
tangentes editables en el lienzo ✓, «Convertir en camino» ✓, y el exportador a
Lottie lo escribe como vector ✓).
✓ El **modelo de grupos** (una forma con una lista de partes, recursivo, con
su estilo propio y el mismo lenguaje de árbol que el importador de Lottie ✓),
el panel con el orden z ✓ y la edición por la IA (`add_part`, `remove_part`,
`part`, `move_part` ✓).
✓ El **recorte de trazados** (el «Dibujar trazo» de AE ✓: inicio, fin y
desplazamiento en grados sobre la longitud real ✓) y la **fusión de caminos**
al importar Lottie ✓.

✗ **2.1 — El editor de grupos**: los degradados, los recortes y las fusiones
**por sub-grupo** solo existen al importar Lottie (el modelo las tiene ✓, el
editor no ✗), y el camino de una **parte** del grupo no se puede editar en el
lienzo (solo el de la principal ✗).
✓ **2.2 — Las formas en la GPU** (2026-10-30): las formas ya se rasterizan en
la **GPU** ✓, con el **mismo renderizador de caminos que las máscaras** ✓
(`render/vk/path_renderer.*` ✓: MSAA 4× ✓ y stencil ✓), a la resolución de
cada lienzo ✓ (la del visor o la de la exportación ✓). La app ya no pinta
píxeles: pasa la **geometría** (los caminos y el estilo ✓) y el motor la
dibuja ✓ (`ShapeDraw` en `core/graphics/shape.h` ✓, la forma en la
`SourceFrame` ✓ y `FrameRenderer::drawShapes` ✓). La geometría de las formas
paramétricas vive en el **núcleo** ✓ (`core/graphics/path.h` ✓: elipse,
estrella, polígono, línea y flecha ✓), como la de las máscaras ✓ (una sola
verdad ✓). El **relleno, el trazo y el recorte de trazados** van por la GPU ✓
(el recorte, por la longitud real del trazado ✓, `core/interchange/path_trim.cpp`
✓); el «Dibujar trazo» también ✓ (el trazo avanza con el recorte ✓). Sin
rasterizador de caminos en la GPU, la forma se sigue pintando en CPU ✓ (el
plan B ✓, el mismo código de geometría ✓). Prueba:
`dcore_shape_gpu_tests` (61 comprobaciones ✓: la imagen de la GPU contra la
de CPU ✓, con la tolerancia declarada ✓).

## Fase 3 · 3D — **hecha**

✓ La **transformación 3D por capa** (`Layer3D` en `core/timeline/layer3d.h` ✓:
`is3D`, `acceptLights`, `posZ`, `rotX`, `rotY`, `rotZ`, `anchorZ` ✓), con
**pivote 3D** (`anchor_z` ✓) y **emparentado 3D en cadena**
(`worldModelMatrix3D` ✓, `worldLayerDepth` ✓).
✓ La **proyección perspectiva real en el compositor**: una capa 3D es un plano,
así que su proyección cabe en una **homografía 3×3 exacta**
(`projectModelMatrix3D` ✓) que viaja en el mismo `mat3 transform` del
compositor ✓; `compositor.vert` escribe `gl_Position = vec4(t.xy, 0.0,
max(t.z, 1e-4))` ✓ → la GPU divide por *w* e interpola las UV **con
corrección de perspectiva** ✓. En 2D `t.z = 1.0` → **idéntico bit a bit** ✓
(lo comprueba `dcore_transform3d_tests` ✓, 78 comprobaciones).
✓ La **ordenación por profundidad** en bloques contiguos de capas 3D, con las
2D como separadores (estilo After Effects ✓) en `FrameRenderer::render` ✓.
✓ La **cámara 3D de 1/2 nodos** (posición, orientación, punto de interés y FOV
✓, animables con keyframes en el inspector ✓ y con la orden `set_camera` ✓) y
su **profundidad de campo** ✓ (foco, apertura, nivel, iris de 0/3..10 lados y
giro ✓; el radio sale exacto por texel del plano de profundidad ✓, así que una
capa inclinada se desenfoca progresivamente ✓; `shaders/dof_bokeh.frag` ✓, caso
golden `scene_3d_dof` ✓; las capas 2D no se desenfocan, como en AE ✓).
✓ La **luz puntual 3D** (`Light3DData` ✓: posición, intensidad, luz ambiente,
brillo especular y dureza ✓, animables ✓ y con la orden `set_light` ✓), con
sombreado **Lambertiano + especular Blinn-Phong de doble cara** evaluado en
`layer3DLighting` ✓ y aplicado en `shaders/copy.frag` ✓ (`Push::lightMult` /
`Push::lightAdd` ✓) cuando la capa tiene `acceptLights` ✓.
✓ La matemática contrastada con **EffectCraft** ✓ (MIT/Apache-2.0 ✓, con su
atribución en `licenses/` ✓): sus rotaciones por eje son idénticas a las
nuestras ✓ y el orden de orientación (X, luego Y, luego Z ✓) es el de After
Effects ✓.

✗ El **z-buffer**: no hay oclusión entre planos 3D que se intersectan (la
profundidad ordena las capas, no las oculta ✗; no hay nada de depth en
`render/` ✗).
✓ Las **MÁSCARAS 3D**: una máscara puede tener **plano propio** ✓ (su
profundidad `posZ` ✓ y sus giros `rotX`/`rotY` ✓, relativos a la capa ✓ y
animables ✓). Su camino se proyecta con ese plano ✓ (vértice a vértice ✓) y el
recorte va **después** de la proyección de la capa ✓ — si no, la máscara se
recortaría en el espacio de la fuente ✗ y la capa 3D perdería la perspectiva
✗. Caso golden `scene_3d_mask` ✓ (y el plano propio se guarda en el proyecto
✓).

✓ La **fusión 3D**: una capa 3D con un modo de fusión distinto de Normal se
mezcla en el **espacio de la cámara** (After Effects ✓): el patrón es el que ve
la cámara, sin la deformación de la perspectiva ✓, y la silueta sigue en
perspectiva ✓. Va en un shader aparte (`shaders/copy_camera.frag` ✓) para que
`copy.frag` —el camino de todas las capas ✓— no cambie ni un píxel ✓ (el
golden es de hash bit-exacto ✓). La profundidad del punto del plano que se ve
en cada píxel sale de la afín de 1/Z_cam en la pantalla ✓
(`cameraSpaceDepthCoeffs` ✓, en `core/timeline/layer3d.h` ✓; la afín es
EXACTA ✓, no una aproximación por puntos ✓). Caso golden `scene_3d_blend` ✓.
✓ Al pasar un clip a 2D, sus valores 3D (profundidad, orientación y ancla)
**se siguen guardando** ✓ (`project_io` ✓ los escribe siempre ✓), así que el
3D→2D→3D no los pierde ✗.

## Fase 4 · Rotoscopia y trackers — **hecha**

✓ **El tracker de un punto** está, y es núcleo puro (`core/tracking/` ✓: sin
GPU ni plataforma ✓, solo la biblioteca estándar ✓):

- `core/tracking/image_pyramid.h` ✓: la imagen de un solo canal (`GrayImage` ✓)
  y su pirámide (`ImagePyramid` ✓), con un desenfoque binomial de cinco taps
  antes de reducir a la mitad (sin él, el rasgo aparece con aliasing ✓).
- `core/tracking/correlation.h` ✓: la **correlación normalizada** ✓ con sus
  momentos en tablas acumuladas (`ImageMoments` ✓, la media y la varianza de
  una ventana salen en O(1) ✓) y el bloque de plantilla con **máscara**
  (`CorrelationBlock` ✓: los píxeles marcados como «no me importa» no cuentan
  ✓). La NCC es la que hace que el tracker aguante un cambio de luz ✓.
- `core/tracking/point_tracker.h` ✓: `PointTracker::follow(previousFrame,
  currentFrame)` ✓ devuelve el desplazamiento ✓. La búsqueda es una
  **cascada en pirámide** ✓ (de la escala más gruesa a la más fina ✓) y el
  subpíxel sale de un **ajuste por mínimos cuadrados** (Gauss-Newton ✓) con
  modelo de luz afín (ganancia y nivel ✓: si no, un cambio de luz llevaría el
  tracker hacia la parte plana del fondo ✗). La plantilla se corta con
  precisión de subpíxel ✓, para que el desplazamiento no arrastre medio píxel
  de redondeo ✓.
- La prueba `dcore_tracking_tests` ✓ (41 comprobaciones ✓) sigue un rasgo
  sintético que se mueve un número **no entero** de píxeles con un error de
  **0,004 px** ✓ (el plan pedía < 1 px ✓), y comprueba la secuencia de
  fotogramas ✓, el cambio de luz ✓, la máscara ✓, el caso sin rasgo ✓ y el
  **ajuste fino sin cerraduras falsas** ✓: sobre ruido puro el descenso de
  Gauss-Newton se deslizaba a CIENTOS de píxeles de la respuesta correcta
  (score alto, `tracked=true` ✓, imposible de detectar por su cuenta ✓); si
  el afinado se aleja del pico de la correlación más que el **doble del radio
  de búsqueda** ✓, gana el pico (acotado por la ventana ✓). Lo destapó la
  prueba real del estabilizador: en el fotograma 62 el seguimiento medía un
  salto de **345 px** con score decente y la ventana centrada del
  estabilizador fabricaba claves hasta ±0,49 NDC ✗; con la cota, las claves
  quedan dentro del temblor teórico ✓ (±0,06 de NDC ✓).

✓ **El tracker planar y la estabilización de cámara** (nuevo): `core/tracking/
planar_tracker.{h,cpp}` ✓. Sigue una SUPERFICIE con una **homografía** (3×3,
ocho grados de libertad ✓) y la hace robusta con un **RANSAC** propio ✓.
Encima, el **estabilizador de cámara** (`CameraStabilizer` ✓): separa el
temblor del avance suavizando la trayectoria con una ventana centrada, con
**retraso fijo** (la corrección de un fotograma se entrega cuando ya han
llegado los `windowSize/2` siguientes ✓ — sin ese retraso la ventana queda de
un solo lado y el temblor atraviesa la media ✓); la cola la entrega `flush`
✓. La prueba `dcore_planar_tracking_tests` ✓ (24 comprobaciones ✓): la
homografía exacta, la robustez a los mentirosos, un temblor de 1,2 px y 20
fotogramas de periodo que se queda en menos de medio píxel ✓ conservando el
avance de la cámara ✓ (unos 40 px en 40 fotogramas ✓), y los bordes ✓.

✓ **La interfaz del seguimiento en la app** (reciente): pestaña «Seguimiento»
del inspector (`InspTrackTab.qml` ✓, visible en clips de vídeo ✓) con el
recuadro del rasgo en porcentajes del fotograma ✓ (persistente en el
proyecto ✓, `trackCx/Cy/W/H` en `project_io.cpp` ✓), los botones «Seguir
rasgo», «Estabilizar la cámara», «Cancelar» y «Quitar el seguimiento» ✓, la
barra de progreso ✓ y el icono `icons/target.svg` ✓. El análisis corre en
**hilo aparte** (`app/studio/preview_worker_tracks.cpp` ✓: decodifica el
ORIGINAL con Nv12 ✓ — plano 0 = luminancia ✓ — en software ✓; el proxy solo
sirve para la vista ✓); un toque = **un paso de deshacer** ✓ (`removeKeysBetween`
del rango del clip antes de escribir ✓; una base constante en t=0 sobrevive ✓).

**La regla del signo** (verificada con claves reales en los dos modos ✓):
- «Seguir rasgo» **clava** el punto: la clave de posición vale el **NEGATIVO**
  del desplazamiento acumulado del rasgo (`−M·Δc` ✓): primera clave 0 ✓;
  con +8 px/f de avance y escala 1, la clave corre −0,0250/fotograma ✓
  (verificado: 60 claves, Δ −0,0249, σ 0,005, y a cero exacto ✓).
- «Estabilizar la cámara» **deshace el temblor** (no el avance deliberado):
  corrección `+C.tx` en NDC del contenido ✓. La clave lleva multiplicada la
  escala sx/sy de la capa al aplicar ✓. La prueba: un videoclip sintético
  (640×360, ruido envolvente ✓) con temblor senoidal de ±20 px y periodo 8 ✓
  produce claves de ±0,06 NDC ✓ que siguen la corrección teórica
  `2·20·sin(2πf/8)/640` con desv 0,006 ✓ (la amortiguación ~15 % es el
  suavizado con ventana centrada ✓). Un paneo CONSTANTE de +8 px/f produce
  claves casi nulas (σ 0,004 ✓): el suavizado deja pasar el avance ✓.
  El mapeo del tiempo del clip es COORDENADA LOCAL (`timelineForSource(pts −
  clipIn) + start` ✓): la primera versión mapeó con `pts` absoluto y las
  claves no salían ✗.
- «Quitar el seguimiento» solo borra claves dentro del rango del clip ✓.
- Las órdenes de la IA (`set_tracker_region`, `track_point`,
  `stabilize_motion`, `clear_tracking` ✓) van por el mismo camino
  (`execute_command` con `params` ✓) que la persona ✓.

✓ **La máscara que sigue un rasgo** (verificada con claves reales ✓): la
pestaña «Seguimiento» gana el selector **«Aplicar a»** (`InspTrackTab.qml`,
fichas `ChoiceChip` ✓): «Posición del clip» (clavar ✓) o la máscara K (desde
1 ✓, visible solo si la capa tiene máscaras ✓). Solo «Seguir rasgo» admite
destino máscara (el estabilizador mueve el CONTENTIDO entero ✓). La orden IA
`track_point` toma `mask: índice (desde 1)` ✓.

- `Mask` gana offsets animables `px`/`py` (`core/timeline/clip.h` ✓) en
  **píxeles de la composición** (el mismo espacio del camino ✓), con
  serialización condicional (`project_io.cpp`: solo si hay claves; los
  proyectos viejos quedan idénticos ✓).
- El tracker apuntado a máscara escribe el desplazamiento **BRUTO del rasgo
  (+Δ)**, no la corrección del clavado: clave `mask.px/py = −s.vx·compW/2`
  (px de LIENZO ✓, sin escala de capa: el camino vive en el lienzo ✓) con
  `Interp::Linear` y tiempo de línea ✓; la primera clave vale 0 ✓. El
  CONTENTIDO se queda quieto (verificado: 60 claves de máscara a +24 px/f
  con lienzo 1920 y rasgo de +8 px/f de fuente, σ 0,42 px ✓; el transform
  sin claves nuevas ✓; la muestra trae −Δ NDC ✓: vx −0,0250/f → offset
  +24 px/f ✓).
- `refreshMasks(tl, head)` evalúa los offsets **por cabezal** y los mete en
  la firma ✓ (solo se redibuja la máscara que se mueve ✓); `GpuMask` lleva
  `offX/offY`, la firma del worker los cuenta y el desplazamiento se aplica
  al camino en espacio de composición ANTES de la conversión de espacio
  (`frame_renderer.cpp` ✓). El Plan B (sin rasterizador GPU ✓) también los
  aplica ✓. «Quitar el seguimiento» borra también los offsets de las
  máscaras del rango ✓.
- El estado publicado para la IA (`get_project` ✓) describe las máscaras con
las máscaras con `offset_x/offset_y` en píxeles del lienzo y las claves como
MAPAS por clave (`{"t","v","c"}` ✓, tiempo en SEGUNDOS, nombre
`offset_px_[t_s,value,curve]` ✓). OJO: los mapas que viajan por
QVariant NO pueden ser listas de listas (se aplana en la cadena ✓): lista
de MAPAS por clave ✓ (como los puntos del camino ✓).

✓ **El estabilizador PLANAR en la interfaz** (nuevo, 10 de noviembre ✓): la
pestaña gana las fichas **«Posición» / «Planar completo»** ✓ y la orden IA
`stabilize_motion` el parámetro **`planar`** ✓. El camino planar (`job.planar` ✓,
solo con estabilizador ✓): malla de parches NCC que VIAJA con el plano
(≤36 nodos, `cols/rows = clamp(caja/60, 2, 6)` ✓; plantilla del fotograma
ANTERIOR ✓, umbral NCC 0,45 ✓; un parche que pierde su casamiento sale de los
pares ESE fotograma ✓) → `PlanarTracker::estimate` (RANSAC ✓) →
`CameraStabilizer::addAndCorrect` ✓ → la corrección se DESCOMPONE (giro
`atan2(C.h[3], C.h[0])` ✓, escala la norma del 2×2 ✓) y escribe claves
`rot/sx/sy` ARRIBA de las bases evaluadas en el arranque ✓. La traslación va
RE-ANCLADA al centro (`T'' = (D−I)·centro + C.t` en px analizados ✓).
`TrackSample` gana `rot` (rad ✓)/`scl` (1 = nada ✓); en los modos de
traslación valen 0/1 ✓. **Guardas**: giro de la fuente o recuadro pequeño →
cae a traslación con aviso ✓; RANSAC sin confianza o <4 pares → fotograma
con identidad ✓. `clear_tracking` también borra giro/escala del rango ✓.
**Verificado con vídeo sintético** (ruido + cuadrícula, rampa + temblor
blanco): giro err σ 0,41°, escala err σ 0,015, la cuadrícula del render
estática ✓; el signo del giro fijado empíricamente ✓ (`rot = baseRot − θ_C` ✓).

✗ Falta lo demás de la fase: la **rotoscopia** ✓ (3 de diciembre: la máscara
persigue al rasgo medido, con las muestras en `Mask::track` ✓, el interruptor
`followsTrack` en el modelo, en el proyecto y en la UI ✓, y la orden
`rotoscope_mask` ✓).

## Fase 5 · Texto fino — **hecha**

✓ La tipografía, el estilo, el contorno, la sombra, la caja, el ajuste
automático, el typewriter, el **texto sobre un camino** (con las letras girando
con la tangente ✓ y ajustadas al 95 % de la curva ✓), el rango por grupos
(«Desde/Hasta» ✓) y la **serie de pases apilados** (hasta 8 ✓, cada uno con su
preset, grupo y rango ✓) están ✓. Las órdenes para la IA y los agentes
(`edit_text_path_point`, `add_text_path_point`… ✓) también ✓.

## Fase 6 · Familias de efectos — **continua**

✓ **99 efectos** en el catálogo ✓: color y grado ✓, nitidez y desenfoque ✓,
estilización (glitch, VHS, CRT, **motion_tile** ✓, **brush_strokes** ✓), distorsión ✓, luces y resplandores ✓,
degradados ✓, canal ✓, los 32 modos de fusión de AE ✓, más los 19 efectos y
23 *looks* del pack ✓. Los de **tiempo** están ✓: *posterize* temporal ✓,
*time stretch* con congelación ✓, *timewarp* ✓ (el historial circular en GPU ✓,
`render/frame_history.h` ✓, con la matemática en el núcleo ✓), *echo* ✓ (los 7
operadores de AE ✓), *time difference* ✓ y el grano por canal ✓. También
*twirl* ✓, *bulge* ✓, *roughen* ✓, *turbulent displace* ✓, *mesh warp* ✓,
*channel mixer* ✓, *channel shuffle* ✓, *motion tile* ✓ y *brush strokes* ✓ (porte de EffectCraft `stylize2.rs`).

✗ *animate* ✗. ✓ **Las partículas (pulido completo, porte de EffectCraft `sprites.rs`)** ✓: la simulación es
FUNCIÓN PURA del instante en el núcleo (`core/effects/particles.h` ✓, sin
GPU, sin motor de física: balística cerrada con gravedad y rozamiento ✓ +
turbulencia como desplazamiento por octavas ✓ + hash entero splitmix64 ✓,
coordenadas de nacimiento `birthX/birthY` ✓, determinismo bit a bit ✓ en `dcore_particle_tests` ✓, 36 comprobaciones ✓).
La GPU pinta sprites instanciados (`render/effects/particles.cpp` ✓,
`shaders/particles.vert/.frag` ✓): quad de 6 vértices desde
`gl_VertexIndex` ✓ (sin vertex buffers ✓), datos por partícula en un
STORAGE_BUFFER escrito por CPU cada fotograma ✓ (buffer host-visible
mapeado, por instancia ✓), **7 formas de sprite** (`shape` 0..6: disco suave, disco nítido, esfera iluminada, burbuja, estrella, cuadrado, triángulo ✓), **herencia del color de la capa** (`inheritColor` + sampler en `binding = 1` ✓) y **tiempo relativo al clip** (`FrameContext::clipStartUs` ✓),
mezcla premultiplicada sobre la copia de la capa ✓, programa al caché
compartido de `GpuEffectNode` (clave `particles#formato` ✓). Casos golden `particles`, `motion_tile` y `brush_strokes` a 0,5 s y 1,5 s ✓ (104 casos ✓).
✗ El **relleno consciente del contenido** ✗ (requiere IA ✗).
✗ Los **CC de pago** ✗ (no son un diferencial ✗).

## Fase 7 · Audio fino — **hecha**

✓ La mezcla ✓, el EQ de 3 bandas ✓, el gate ✓, el reverb ✓, el pitch granular
✓, el volumen ✓, el audio en vivo ✓, la sincronía A/V ✓ y el audio dentro de
las precomposiciones (aplanado ✓).
✓ El **sidechain por clip** (`duckRole` ✓: según pista / voz / música;
`sidechainSourceId` ✓: el clip de voz concreto; `duckAttackMs` /
`duckReleaseMs` ✓ animables).
✓ La **sonoridad EBU R128** ✓ con presets por plataforma en el núcleo ✓
(`loudnessPresetForPlatform` ✓), en el medidor en vivo ✓ y en la exportación ✓.
✓ El **multicanal**: las fuentes 5.1/7.1 se pliegan a estéreo con la tabla
de **BS.775** (`core/audio/channels.h` ✓, k = 1/√2 ✓, con los cuatro plegados
de Premiere ✓): antes el mezclador se quedaba con los canales 0 y 1 y un
máster 5.1 **perdía el canal central** (los diálogos), el LFE y los envolventes
✗ → ahora el central sale por los dos lados a −3 dB ✓, los envolventes por su
lado ✓ y el LFE fuera ✓ (`dcore_audio_channels_tests` ✓, 16 comprobaciones ✓).

✗ El **audio anidado en las precomposiciones sin aplanar** ✗ (hoy se aplana ✓).

## Fase 8 · El programa como programa — **casi hecha**

✓ El **panel de preferencias** ✓ (`SettingsDialog.qml` ✓): idioma ✓, carpeta
de exportación ✓, calidad por defecto ✓, espacio de trabajo flotante ✓, atajo
de captura ✓ y **selector de GPU** ✓ (`VulkanContext::setPreferredGpu` ✓ /
`availableGpus` ✓, por nombre, estable entre arranques ✓).
✓ El **manual de uso integrado** ✓ (`ManualDialog.qml` ✓, 12 secciones ✓, con
índice ✓, en Ayuda › Manual ✓ y con F1 ✓); cada atajo, orden y propiedad que
nombra se comprobó contra el código ✓.
✓ La **captura de la ventana desde la interfaz** ✓ (`capture_window` ✓, ⌥⌘C ✓,
a Imágenes/Deathcore Studio ✓).
✓ El diálogo de atajos ✓ y la bienvenida ✓ (`WelcomeDialog.qml` ✓, con la
escena de ejemplo ✓).
✓ El **servidor MCP** ✓ (`dcore_studio --mcp` ✓); el asistente de IA se retiró
  (3-dic) y su lugar lo ocupa el MCP ✓
(Claude, ChatGPT, Gemini, Ollama o cualquier API compatible con OpenAI ✓).
✓ El **CI** ✓: macOS con las validaciones de Vulkan ✓, el núcleo en Linux ✓ y
en Windows ✓, la app en Windows ✓ (con `continue-on-error` ✗). **NO hay jobs de
sanitizers** ✗: la opción `-DDCORE_SANITIZE=address|thread` existe ✓ y se usa en
local, pero ningún job la activa ✗.
  **OJO: esto es lo que el CI COMPRUEBA, no lo que comprobaba.** La CI llevaba
  en ROJO desde el 31 de octubre y nadie lo vio, porque el trabajo se hace en
  local y el push era de hace un mes. Los dos fallos que la tumbaban (3-dic,
  corregidos ✓):
  · **Windows**: `core/effects/particles.cpp` usaba `M_PI` sin incluir
    `core/util/pi.h` — MSVC no lo define (sólo con `_USE_MATH_DEFINES`) y el
    núcleo no puede depender de Qt, que sí lo daba. Era el único error de toda
    la compilación de Windows ✓.
  · **macOS**: el paso «Instalar herramientas» moría con
    «error: externally-managed-environment» (PEP 668): pip no instala en el
    Python de Homebrew, que Homebrew marca como gestionado. Como el paso moría
    ahí, `aqtinstall` (que trae Qt) nunca se instalaba y el job entero se caía
    ANTES de compilar: la app, la comprobación de las capas y la de las
    traducciones no llegaban a correr nunca. Ahora va en un entorno virtual ✓.
✓ El **empaquetado** ✓ (`tools/package_macos.sh` ✓, `tools/package_windows.ps1` ✓).

✗ La **app completa en Windows**: el núcleo compila y se prueba en el CI ✓,
pero la app (Qt + FFmpeg + el Vulkan de Windows) no está verificada ✗ y su job
del CI está en `continue-on-error` ✗.
✗ El **onboarding interactivo** con proyecto de ejemplo: la bienvenida ✓ y la
escena de ejemplo ✓ existen, pero no hay el recorrido guiado ✗ ni el «¿qué es
esto?» por panel ✗.

---

## Los subtítulos (tienen su propio bloque)

✓ El **estilo compartido** (el tamaño, la alineación, el ancho de línea, el
máximo de líneas, la velocidad de lectura y la animación ✓), que vive en el
proyecto (`app.subtitleStyle` ✓) y se aplica a todos los subtítulos con un
botón ✓ (un paso de deshacer ✓).
✓ El **ancho de línea**: el texto se reparte solo por palabras (`wrapByChars`
✓) en vez de depender de los saltos que puso quien lo escribió ✓.
✓ Las **doce animaciones** de entrada y salida del subtítulo (fundido, subir,
bajar, crecer, encoger, rebote, pop, escribir, palabra a palabra, barrido,
lateral y vibración ✓) en `app/studio/text_letters.cpp` ✓.
✓ La **transcripción con el motor de voz** (Vosk ✓, Apache-2.0 ✓): la app
baja la biblioteca y el **modelo del idioma que elija el usuario** ✓ (los
pequeños, de 40-50 MB ✓, en 28 idiomas ✓) y transcribe el audio del clip en
subtítulos con su tiempo ✓. Funciona **sin conexión** ✓ y va en un
**proceso aparte** ✓ (una biblioteca de terceros no puede tumbar la app ✓).
El modelo se descomprime con el lector de archivos comprimidos de Qt ✓ y la
biblioteca se carga en caliente (`dlopen` ✓). Órdenes: `transcribe_subtitles`
y `download_voice_model` ✓.

## Transversales (no son de ninguna fase)

- El **preview copia cada fotograma a la CPU** (33 MB por fotograma a 4K):
  `readbackRgba` ✓ en `app/studio/preview_worker.cpp` ✓. La vista previa
  adaptativa lo mitiga ✓; el arreglo de fondo es un swapchain sobre el handle
  nativo de la ventana ✗. Choca con que Qt Quick tenga su propio dispositivo
  Vulkan ✗.
- El **pipeline de render es síncrono** (cada fotograma espera a la GPU ✓).
  Poner varios fotogramas en vuelo es lo que lo mejoraría ✗; cambiar solo la
  espera es una regresión (medido: 232 → 66 fps a 4K ✓).
- **Dos vistas de la línea de tiempo** (`TimelinePanel.qml` ✓ y
  `LayerTimeline.qml` ✓): lo copiado ya es un componente compartido ✓
  (`TimelineRuler.qml` ✓), pero son dos layouts con atajos distintos ✗ y
  unificarlos del todo es reescribirlos ✗.
- Los **tiradores de canvas** (posición, escala y giro) siguen siendo solo de
  ratón ✗; con teclado lo que hay es mover el clip con las flechas ✓ y las
  órdenes `nudge_clip` / `select_clip` / `press_key` ✓.
- La **exportación usa la GPU** para H.264, HEVC y ProRes 422 ✓; el ProRes
  4444 con alfa sigue por software ✗ (el codificador de Apple lo pide a
  través de un `CVPixelBuffer` ✗), y la conversión de color y la lectura del
  lienzo a la CPU son en CPU ✗.

## La lista corta de "lo que queda", por dependencia

1. **Los grupos de formas en el editor** (2.1): degradados, recortes y fusiones
   por sub-grupo ✗ y editar el camino de una parte ✗.
2. ~~**La fusión 3D**~~ ✓ (hecho el 31 de octubre ✓: la mezcla en el espacio
   de la cámara ✓, en su propio shader ✓).
3. ~~**La interfaz del tracker planar y del estabilizador**~~ ✓ (hecho el 10
   de noviembre ✓: el planar completo —giro+escala— en la pestaña y en la
   orden `stabilize_motion planar` ✓; la rotoscopia, el 3 de diciembre ✓).
4. **La copia cero del decodificador a la GPU** ✗ y el preview sin copia a la
   CPU ✗ (33 MB por fotograma a 4K ✗).
5. **El fotograma en vuelo** ✗ (el pipeline de render es síncrono ✗).
6. **La app en Windows** ✗: el núcleo ya compila y se prueba en el CI ✓, pero
   la app completa no está verificada ✗ y su job va en `continue-on-error` ✗.
7. **Los efectos que faltan**: *animate* ✗ y el relleno consciente del
   contenido ✗ (partículas pulidas con 7 formas, herencia de color y tiempo
   del clip ✓; `motion_tile` y `brush_strokes` añadidos ✓).
8. ~~El onboarding interactivo~~ ✓ (hecho el 30 de octubre ✓: la
   bienvenida ✓, la escena de ejemplo ✓ y el **recorrido guiado** ✓ — seis
   pantallas con una acción por paso ✓, en Ayuda › «Recorrido guiado» ✓).
9. ~~**La interfaz del tracker**~~ ✓ (hecho en tandas previas ✓: el recuadro,
   el punto, la máscara perseguidora y el estabilizador planar completo ✓).
10. *(detalles, ya hechos ✓)* El z-buffer del 3D ✓, las formas en la GPU ✓, el
    tracker de un punto ✓, el sistema de proxies ✓ y el guardado de los valores
    3D en 2D ✓.

## Cómo se revisa este trabajo

Por decisión del usuario (30 de octubre de 2026 ✓), el trabajo se **commitea en
local** ✓ y **no se sube al remoto** ✓ hasta que él lo pida ✓: cada rama de
agente se integra en `main` con un `merge --no-ff` ✓ y se verifica en local ✓
(`ctest` ✓ + `tools/golden.sh` ✓ + `tools/check_layers.py` ✓). El `push` ✓ y la
apertura del PR ✓ son un paso aparte ✓, siempre a pedido ✓.

Consecuencia práctica: el PR #7 ✓ (el recorrido guiado ✓) quedó abierto en
GitHub ✓ con una rama que ya está integrada en el `main` local ✓ — al
fusionarlo allí no hay nada nuevo que traer ✓ y el conflicto con el `main` local
se resuelve tomando el `main` local ✓.
