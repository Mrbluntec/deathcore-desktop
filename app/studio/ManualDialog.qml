import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// El manual de uso, dentro de la app (Ayuda › Manual, F1). Índice a la
// izquierda, la sección a la derecha. Esc o clic fuera lo cierran.
// Cada sección describe lo que la app hace HOY (las órdenes y atajos están
// comprobados contra el código): si una función cambia, se cambia aquí.
Popup {
    id: dlg
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(860, parent ? parent.width - 80 : 860)
    height: Math.min(620, parent ? parent.height - 80 : 620)
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property int section: 0
    function openAt(i) { section = Math.max(0, Math.min(sections.length - 1, i)); open() }

    readonly property var sections: [
        { title: qsTr("Primeros pasos"), body: qsTr(
"<b>Deathcore Studio</b> es un editor de vídeo y motion graphics: una línea de tiempo con pistas, capas animables al estilo After Effects, efectos que se dibujan en la GPU y un asistente de IA que trabaja sobre el mismo proyecto que usted.<br><br>" +
"<b>1. Traiga material.</b> Arrastre vídeo, audio o imágenes a la ventana, o use Archivo › Importar medios (⌘I). Lo importado aparece en <i>Medios</i>, a la izquierda; arrástrelo a la línea de tiempo.<br>" +
"<b>2. Monte.</b> Corte en el cabezal con ⌘K (o ⌘B), recorte hasta el cabezal con Q y W, y borre con ⌫ (con ⇧⌫ se cierra el hueco).<br>" +
"<b>3. Ajuste.</b> Elija un clip: el <i>Inspector</i> (derecha) lo ajusta en pestañas, con un riel de iconos: <i>Transformar</i>, <i>Texto</i>/<i>Forma</i>, <i>Color</i>, <i>Efectos</i>, <i>Animación</i>, <i>Máscaras</i>, <i>3D</i>, <i>Audio</i>, <i>Clip</i> y <i>Subtítulos</i>. Solo aparecen las que aplican al clip; los grupos se pliegan y lo recuerdan. Clic en la cabecera de una pista: el Inspector muestra la pista entera.<br>" +
"<b>4. Exporte.</b> Archivo › Exportar (⌘E).<br><br>" +
"Un proyecto nuevo trae una escena de ejemplo (una carta de ajuste y una insignia animada) para probar sin material propio.") },
        { title: qsTr("La línea de tiempo"), body: qsTr(
"<b>Herramientas:</b> V selecciona, C corta con un clic. N activa o desactiva el imán.<br>" +
"<b>Recortar:</b> arrastre los bordes de un clip; Q y W lo recortan por delante o por detrás hasta el cabezal.<br>" +
"<b>Mover con precisión:</b> las flechas mueven el clip elegido un píxel de la composición (con ⇧, diez).<br>" +
"<b>Varios clips:</b> ⇧clic añade a la selección.<br>" +
"<b>Acercar:</b> ⌘+ y ⌘−; ⇧Z ajusta toda la línea de tiempo a la ventana.<br>" +
"<b>Pistas y Capas:</b> el botón <i>Capas</i> cambia a la vista de capas, al estilo After Effects: cada pista es una capa con sus propiedades desplegables. En esa vista: P posición, S escala, R giro, T opacidad, A anclaje, U las propiedades animadas; B y N marcan el inicio y el fin del área de trabajo; ⌘] y ⌘[ cambian el orden.<br>" +
"<b>Precomponer:</b> elija clips y pulse ⇧⌘C; doble clic entra en la precomposición y Esc sale.") },
        { title: qsTr("Animar"), body: qsTr(
"Cada propiedad del Inspector tiene un rombo ◆: púlselo para poner una clave en el cabezal. Mueva el cabezal, cambie el valor y la app interpola entre claves.<br><br>" +
"<b>Curvas:</b> F9 suaviza (ease) las claves elegidas. El editor de gráficas de la pestaña <i>Animación</i> ajusta la curva entre dos claves.<br>" +
"<b>Presets:</b> la pestaña <i>Animación</i> tiene entradas, salidas y bucles listos (aparecer, deslizar, rebotar…) para cualquier capa.<br>" +
"<b>Comportamientos:</b> oscilar, temblar (wiggle), latir… generan movimiento sin claves; se ajustan con intensidad y velocidad.<br>" +
"<b>Expresiones:</b> código corto al estilo After Effects sobre una propiedad: <tt>value</tt>, <tt>time</tt>, <tt>wiggle(frec, amp)</tt>, <tt>linear()</tt>, <tt>ease()</tt>, <tt>Math.sin()</tt>… La última línea es el resultado.<br>" +
"<b>Desenfoque de movimiento:</b> se activa por capa (menú del clip o Inspector).") },
        { title: qsTr("Títulos y formas"), body: qsTr(
"<b>Títulos:</b> T añade un título en el cabezal; doble clic sobre él en el visor para editar el texto. El Inspector cambia tipografía, color, contorno, sombra y la animación letra a letra.<br><br>" +
"<b>Formas:</b> el botón de formas de la barra de la línea de tiempo (o clic derecho en un hueco › Añadir forma aquí) crea un rectángulo, una elipse, una estrella, un polígono, una línea, una flecha o un camino libre. Cada forma tiene relleno, contorno, «Dibujar trazo» (el contorno se dibuja al entrar) y recorte de trazado (inicio, fin y desplazamiento, como Trim Paths).<br>" +
"<b>Camino libre:</b> en el visor, clic añade puntos; arrastrar un punto lo mueve y sus tiradores curvan el tramo.<br>" +
"<b>Grupos:</b> una forma puede tener partes, cada una con su estilo y su orden.") },
        { title: qsTr("Máscaras"), body: qsTr(
"Una máscara recorta una capa con un camino, como en After Effects.<br><br>" +
"<b>Añadir:</b> en el Inspector, pestaña <i>Máscaras</i>, botón <i>Añadir</i>. La nueva queda elegida: sus puntos se editan en el visor.<br>" +
"<b>Varias máscaras:</b> una capa puede tener varias. Cada una se combina con las anteriores según su modo: <i>Sumar</i>, <i>Restar</i>, <i>Intersecar</i> o <i>Diferencia</i>. Pulse una tarjeta (o su botón de selección) para editar su camino en el visor.<br>" +
"<b>Ajustes:</b> difuminado del borde, engorde (positivo agranda, negativo encoge), opacidad e invertir.<br><br>" +
"Todo se dibuja en la GPU a la resolución de salida: la máscara sale nítida también al exportar en alta resolución.") },
        { title: qsTr("Efectos y color"), body: qsTr(
"<b>Efectos:</b> la pestaña <i>Efectos</i> (a la izquierda) tiene el catálogo: desenfoques, resplandor, viñeta, grano, glitch, distorsiones, efectos de tiempo (Timewarp, Echo, diferencia temporal)… Arrastre uno sobre un clip o añádalo desde el Inspector. Sus parámetros se animan igual que el resto.<br>" +
"<b>Modos de fusión:</b> los 32 de After Effects, por capa.<br>" +
"<b>Color:</b> la pestaña <i>Color</i> del Inspector (o <i>Color</i> arriba, que además abre los scopes) reúne el etalonaje del clip elegido: ruedas de color, curvas y LUT (.cube); los <i>Scopes</i> del visor muestran el fotograma del cabezal. HSL, mezclador de canales y looks están en el catálogo de efectos.<br>" +
"<b>Copiar y pegar atributos:</b> copie un clip y pegue sus atributos en otro con ⌥⌘V.") },
        { title: qsTr("3D: capas, cámara y luz"), body: qsTr(
"Active <i>Capa 3D</i> en la pestaña <i>3D</i> del Inspector (allí están también la cámara, la profundidad de campo y la luz): la capa gana profundidad (Z) y giro en los tres ejes, todos animables.<br><br>" +
"Las capas 3D se ordenan por su profundidad respecto a la cámara; una capa 2D entre ellas hace de separador, como en After Effects.<br>" +
"<b>Cámara:</b> de uno o dos nodos (con punto de interés), con su posición, giro y campo de visión, animables con claves.<br>" +
"<b>Luz:</b> una luz puntual con posición, intensidad, luz ambiente, especular y brillo, animables; las capas 3D que aceptan luces se iluminan con sombreado difuso y reflejo especular.") },
        { title: qsTr("Audio"), body: qsTr(
"La pestaña <i>Audio</i> del Inspector (o <i>Audio</i> arriba) reúne volumen, ecualizador, tono, reverberación y puerta de ruido por clip, todo animable.<br><br>" +
"<b>Ducking:</b> la música baja sola cuando hay voz. Cada pista puede marcarse como la que cede (botón ⇣ en su cabecera), y cada clip puede elegir su papel (voz o música), ante qué clip de voz cede y su ataque y relajación.<br>" +
"<b>Sonoridad:</b> el medidor muestra la sonoridad momentánea e integrada (EBU R128). Al exportar, el audio se puede normalizar al objetivo de cada plataforma: redes −14 LUFS, música −16, cine −20, podcast −23.") },
        { title: qsTr("Subtítulos"), body: qsTr(
"La pestaña <i>Subtítulos</i> del Inspector (o <i>Subtítulos</i> arriba) crea y edita subtítulos sobre la línea de tiempo. Se importan y exportan en SRT y WebVTT.<br><br>" +
"El asistente puede transcribir un clip (palabra a palabra si hace falta) y montar los subtítulos con sus tiempos.") },
        { title: qsTr("Exportar"), body: qsTr(
"Archivo › Exportar (⌘E). Formatos:<br>" +
"• <b>H.264</b> y <b>HEVC</b>: para publicar.<br>" +
"• <b>ProRes 4444</b> (.mov): con transparencia (alfa), para composición o para otro editor; con una fuente HDR conserva el PQ.<br>" +
"• <b>ProRes 422</b>: intermedio de alta calidad, sin alfa.<br>" +
"• <b>Secuencia de PNG</b>: una imagen por fotograma, con alfa.<br><br>" +
"La exportación escribe a un archivo temporal y lo renombra al terminar: si se interrumpe, no deja un archivo roto con el nombre final. Las cadencias 23,976, 29,97 y 59,94 salen exactas (24000/1001, 30000/1001, 60000/1001).<br><br>" +
"<b>Lottie:</b> Archivo › Exportar a Lottie escribe las capas de texto, imagen, sólido y forma (como vectores) con su animación; After Effects no puede exportar a Lottie. También se puede <i>importar</i> un Lottie.") },
        { title: qsTr("El asistente de IA"), body: qsTr(
"El asistente (⌘J) entiende el proyecto y usa las mismas órdenes que usted: «pon un título que diga Hola», «oscurece el fondo», «quita los silencios de este clip», «exporta a ProRes con alfa».<br><br>" +
"Todo lo que hace se deshace con ⌘Z. Las órdenes que leen archivos de su disco piden su permiso antes.<br>" +
"Se configura en el propio panel: el proveedor (Anthropic u otro compatible con OpenAI) y su llave, que se guarda en el llavero del sistema.<br><br>" +
"<b>Buscar orden (⌘P):</b> cualquier orden de la app, escribiendo su nombre.<br>" +
"<b>Agentes (MCP):</b> <tt>Deathcore Studio --mcp</tt> convierte la app en un servidor MCP: un agente externo hace exactamente lo mismo que usted.") },
        { title: qsTr("Preferencias y problemas"), body: qsTr(
"<b>Preferencias (⌘,):</b> idioma, carpeta y calidad de exportación, normalización de la sonoridad, espacio de trabajo flotante (HDR) y la <b>GPU</b>: automática (la mejor de la máquina) o una concreta, útil con dos tarjetas; se aplica al reiniciar.<br><br>" +
"<b>Si algo falla:</b> Ventana › Log (⌥⌘L) muestra lo que pasa por dentro (vídeo, audio, GPU, asistente); su contenido ayuda a diagnosticar.<br>" +
"<b>Recuperación:</b> el proyecto se autoguarda; si la app se cierra de golpe, al abrirla ofrece recuperar lo último.<br>" +
"<b>Captura:</b> ⌥⌘C guarda una imagen de la ventana en Imágenes › Deathcore Studio (útil para enseñar un problema).<br>" +
"<b>Atajos:</b> ? muestra la lista completa.") }
    ]

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }

    contentItem: RowLayout {
        spacing: 0
        // ── índice ──────────────────────────────────────────────────────
        Rectangle {
            Layout.preferredWidth: 220
            Layout.fillHeight: true
            color: Theme.surface0
            radius: 14
            Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 14; color: Theme.surface0 }
            ColumnLayout {
                anchors { fill: parent; margins: 16 }
                spacing: 2
                Text {
                    text: qsTr("MANUAL")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold; letterSpacing: 1 }
                    Layout.bottomMargin: 8
                }
                Repeater {
                    model: dlg.sections
                    delegate: AbstractButton {
                        required property var modelData
                        required property int index
                        readonly property bool current: index === dlg.section
                        Layout.fillWidth: true
                        implicitHeight: 32
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: modelData.title
                        onClicked: { dlg.section = index; body.contentY = 0 }
                        background: Rectangle {
                            radius: Theme.radiusControl
                            color: parent.current ? Theme.surface2 : (parent.hovered ? Theme.surface1 : "transparent")
                            border.color: parent.activeFocus ? Theme.interactive : "transparent"
                        }
                        contentItem: Text {
                            leftPadding: 10
                            text: parent.modelData.title
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            color: parent.current ? Theme.text1 : Theme.text2
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: parent.current ? Font.DemiBold : Font.Normal }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
            }
        }
        // ── sección ─────────────────────────────────────────────────────
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 28
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: dlg.sections[dlg.section].title
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: 22; weight: Font.Bold }
                }
                IconButton { name: "close"; tip: qsTr("Cerrar (Esc)"); size: 26; onClicked: dlg.close() }
            }
            Flickable {
                id: body
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentHeight: bodyText.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                Text {
                    id: bodyText
                    width: body.width - 12
                    text: dlg.sections[dlg.section].body
                    textFormat: Text.StyledText
                    wrapMode: Text.WordWrap
                    lineHeight: 1.35
                    color: Theme.text2
                    linkColor: Theme.interactive
                    font { family: Theme.sans; pixelSize: Theme.fontBase + 1 }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: qsTr("‹ Anterior")
                    enabled: dlg.section > 0
                    onClicked: { dlg.section -= 1; body.contentY = 0 }
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: qsTr("%1 de %2").arg(dlg.section + 1).arg(dlg.sections.length)
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Siguiente ›")
                    enabled: dlg.section < dlg.sections.length - 1
                    onClicked: { dlg.section += 1; body.contentY = 0 }
                }
            }
        }
    }
}
