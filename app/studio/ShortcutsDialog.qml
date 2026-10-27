import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Lista de atajos activos. Esc o clic fuera lo cierran.
Popup {
    id: dlg
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 480
    modal: true
    focus: true
    padding: 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }

    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }

    readonly property var entries: [
        [qsTr("Reproducir / pausa"), "Espacio · K"],
        [qsTr("Reproducir · detener"), "L · J"],
        [qsTr("Fotograma anterior / siguiente"), "← →"],
        [qsTr("Un segundo atrás / adelante"), "⇧← ⇧→"],
        [qsTr("Inicio / final"), "Inicio · Fin"],
        [qsTr("Importar medios (video, audio, imagen)"), "⌘I"],
        [qsTr("Seleccionar · cortar con clic"), "V · C"],
        [qsTr("Dividir en el cabezal"), "⌘K"],
        [qsTr("Eliminar · y cerrar el hueco"), "⌫ · ⇧⌫"],
        [qsTr("Duplicar"), "⌘D"],
        [qsTr("Deshacer · rehacer"), "⌘Z · ⇧⌘Z"],
        [qsTr("Imán"), "N"],
        [qsTr("Acercar / alejar la línea de tiempo"), "⌘+ ⌘−"],
        [qsTr("Ajustar la línea de tiempo"), "⇧Z"],
        [qsTr("Añadir título · editarlo"), "T · doble clic"],
        [qsTr("Elegir varios clips"), "⇧clic"],
        [qsTr("Precomponer · entrar · salir"), "⇧⌘C · doble clic · Esc"],
        [qsTr("Suavizar keyframes (ease)"), "F9"],
        [qsTr("Mover un keyframe"), "arrastrar el ◆"],
        [qsTr("Buscar y hacer cualquier orden"), "⌘P"],
        [qsTr("Asistente de IA"), "⌘J"],
        [qsTr("Capturar la ventana (PNG en Imágenes)"), "⌥⌘C"],
        [qsTr("Quitar la selección"), "Esc"],
        [qsTr("Capas · varias capas"), "⇧clic · ⌘clic · ⌘A"],
        [qsTr("Capas · traer adelante / atrás"), "⌘] ⌘[ · ⇧⌘] ⇧⌘["],
        [qsTr("Capas · área de trabajo inicio / fin"), "B · N"],
        [qsTr("Capas · marcador en el cabezal"), "⇧8 (*)"],
        [qsTr("Capas · ir a entrada / salida de la capa"), "I · O"],
        [qsTr("Capas · elemento anterior / siguiente"), "J · K"],
        [qsTr("Capas · fotograma anterior / siguiente"), "RePág · AvPág"],
        [qsTr("Esta ayuda"), "?"]
    ]

    contentItem: ColumnLayout {
        spacing: 0
        Text {
            text: qsTr("Atajos de teclado")
            color: Theme.text1
            font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
            Layout.bottomMargin: Theme.s3
        }
        Repeater {
            model: dlg.entries
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredHeight: 32
                Text { Layout.fillWidth: true; text: parent.modelData[0]; color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                Rectangle {
                    Layout.preferredHeight: 22
                    Layout.preferredWidth: key.implicitWidth + 14
                    radius: 5
                    color: Theme.surface3
                    border.color: Theme.lineStrong
                    Text { id: key; anchors.centerIn: parent; text: parent.parent.modelData[1]; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                }
            }
        }
        Text {
            Layout.topMargin: Theme.s3
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("En Windows, ⌘ es Ctrl.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }
}
