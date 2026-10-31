import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// RECORRIDO GUIADO (Fase 8, D2): seis pantallas, en el orden en que se usan
// las cosas, cuando se ve la aplicación por primera vez. No explica nada que
// el manual no explique mejor: lo que hace es poner al usuario delante de
// la parte correcta del programa, con una acción por pantalla.
//
// Se abre desde la bienvenida (el botón «Recorrido rápido») y desde el menú
// Ayuda › «Recorrido guiado». Cada paso se salta con Esc y el último deja el
// proyecto abierto, sin nada en medio.
Popup {
    id: dlg
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 620
    modal: true
    focus: true
    padding: 28
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.65) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 16; color: Theme.surface1; border.color: Theme.lineStrong }

    signal manualRequested()
    signal assistantRequested()

    // Los pasos: cada uno nombra la parte, dice para qué sirve y termina en
    // la acción que la abre (el último no abre nada: deja editar).
    readonly property var steps: [
        { icon: "▤", zona: qsTr("La línea de tiempo"),
          cuerpo: qsTr("Aquí viven los clips, por pistas: la de abajo es la base y las de arriba van encima. Corta donde esté el cabezal con Ctrl+B, recorta los bordes arrastrándolos y une o desliza clips con roll y slide en las uniones."),
          accion: "" },
        { icon: "▣", zona: qsTr("El visor"),
          cuerpo: qsTr("Es el lienzo: lo que se ve es lo que se exporta. La caja del clip se arrastra para colocarlo, y sus tiradores cambian posición, escala y giro — también con las flechas del teclado."),
          accion: "" },
        { icon: "☰", zona: qsTr("El inspector, por pestañas"),
          cuerpo: qsTr("A la derecha del visor: cada pestaña edita una cosa de lo que está elegido — transformar, texto o forma, color, efectos, animación, máscaras, 3D y audio. El rombo ◆ anima cualquier propiedad."),
          accion: "" },
        { icon: "◫", zona: qsTr("Los espacios de trabajo"),
          cuerpo: qsTr("Editar, Color y Audio no son tres programas: son tres juegos de paneles sobre el mismo proyecto. La barra superior cambia de espacio y el inspector recuerda en qué pestaña estabas."),
          accion: "" },
        { icon: "✦", zona: qsTr("El asistente de IA"),
          cuerpo: qsTr("Con ⌘J se pide en lenguaje natural: «pon un título con sombra», «exporta a ProRes 4444 con alfa». El asistente usa las mismas órdenes que tú: lo que hace se puede deshacer."),
          accion: qsTr("Abrir el asistente") },
        { icon: "→", zona: qsTr("Y para entregarlo"),
          cuerpo: qsTr("El video se exporta con Archivo › Exportar (ProRes 4444 con alfa, H.264, HEVC, PNG o Lottie para la web). El manual completo, con cada atajo y cada orden, está en Ayuda › Manual."),
          accion: qsTr("Abrir el manual") }
    ]

    property int paso: 0

    function abrir() { paso = 0; open() }

    contentItem: ColumnLayout {
        spacing: Theme.s2

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Rectangle {
                Layout.preferredWidth: 44; Layout.preferredHeight: 44; radius: 12
                color: Theme.surface2
                border { width: 1; color: Theme.line }
                Text {
                    anchors.centerIn: parent
                    text: dlg.steps[dlg.paso].icon
                    color: Theme.interactive
                    font { family: Theme.sans; pixelSize: 20; weight: Font.Bold }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: dlg.steps[dlg.paso].zona
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
                }
                Text {
                    text: qsTr("Paso %1 de %2").arg(dlg.paso + 1).arg(dlg.steps.length)
                    color: Theme.text4
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line; Layout.topMargin: 8; Layout.bottomMargin: 8 }

        Text {
            Layout.fillWidth: true
            text: dlg.steps[dlg.paso].cuerpo
            wrapMode: Text.WordWrap
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontSmall }
            lineHeight: 1.25
        }

        // La acción del paso (si la tiene): se ejecuta y cierra el recorrido,
        // que es más útil que dejar al usuario buscándola.
        TextButton {
            visible: dlg.steps[dlg.paso].accion !== ""
            text: dlg.steps[dlg.paso].accion
            onClicked: {
                const a = dlg.steps[dlg.paso].accion
                dlg.close()
                if (a === qsTr("Abrir el asistente")) dlg.assistantRequested()
                else if (a === qsTr("Abrir el manual")) dlg.manualRequested()
            }
        }

        Item { Layout.fillWidth: true; Layout.preferredHeight: 4 }

        // Los puntos: dónde está el usuario dentro del recorrido.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: dlg.steps.length
                Rectangle {
                    required property int index
                    Layout.preferredWidth: index === dlg.paso ? 18 : 7
                    Layout.preferredHeight: 7
                    radius: 4
                    color: index === dlg.paso ? Theme.interactive : Theme.line
                    Behavior on Layout.preferredWidth { NumberAnimation { duration: Theme.fast; easing.type: Easing.OutCubic } }
                }
            }
            Item { Layout.fillWidth: true }
            TextButton {
                visible: dlg.paso < dlg.steps.length - 1
                text: qsTr("Saltarse el recorrido")
                onClicked: dlg.close()
            }
            TextButton {
                kind: "primary"
                text: dlg.paso < dlg.steps.length - 1 ? qsTr("Siguiente") : qsTr("Listo")
                onClicked: dlg.paso < dlg.steps.length - 1 ? dlg.paso++ : dlg.close()
            }
        }
    }

    Keys.onEscapePressed: close()
}
