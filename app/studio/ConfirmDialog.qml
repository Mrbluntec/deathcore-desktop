import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Pregunta de tres salidas: la acción recomendada (primaria), la que descarta
// (secundaria) y Cancelar. Esc o clic fuera = Cancelar.
Popup {
    id: dlg
    property string title
    property string message
    property string acceptText: qsTr("Aceptar")
    property string discardText: ""
    signal accepted()
    signal discarded()

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 440
    modal: true
    focus: true
    padding: 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.medium; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.quick; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }
    onOpened: primary.forceActiveFocus()

    contentItem: ColumnLayout {
        spacing: Theme.s3
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: dlg.title
            color: Theme.text1
            font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: dlg.message
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontBase }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.s2
            spacing: Theme.s2
            TextButton {
                visible: dlg.discardText.length > 0
                kind: "ghost"
                text: dlg.discardText
                onClicked: { dlg.close(); dlg.discarded() }
            }
            Item { Layout.fillWidth: true }
            TextButton { kind: "secondary"; text: qsTr("Cancelar"); onClicked: dlg.close() }
            TextButton {
                id: primary
                kind: "primary"
                text: dlg.acceptText
                onClicked: { dlg.close(); dlg.accepted() }
                Keys.onShortcutOverride: (e) => { if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter) e.accepted = true }
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
            }
        }
    }
}
