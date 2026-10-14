import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl

// Botón con texto. kind: "primary" (esmeralda, uno por zona), "secondary",
// "ghost" o "danger".
Button {
    id: control
    property string kind: "secondary"
    property string iconName

    implicitHeight: 32
    leftPadding: iconName ? 10 : 14
    rightPadding: 14
    spacing: 6
    focusPolicy: Qt.StrongFocus
    font.family: Theme.sans
    font.pixelSize: Theme.fontBase
    font.weight: kind === "primary" ? Font.ExtraBold : Font.DemiBold
    icon.source: iconName ? "icons/" + iconName + ".svg" : ""
    icon.width: 15
    icon.height: 15
    icon.color: contentColor

    readonly property color contentColor: !enabled ? Theme.text4
        : kind === "primary" ? Theme.ink
        : kind === "danger" ? Theme.danger
        : kind === "ghost" ? (hovered ? Theme.text1 : Theme.text2) : Theme.text1

    contentItem: Row {
        spacing: control.spacing
        IconImage {
            visible: control.iconName.length > 0
            anchors.verticalCenter: parent.verticalCenter
            source: control.icon.source
            sourceSize: Qt.size(15, 15)
            color: control.contentColor
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            font: control.font
            color: control.contentColor
        }
    }

    background: Rectangle {
        radius: Theme.radiusButton
        color: !control.enabled ? Theme.surface2
             : control.kind === "primary" ? (control.down ? "#2bc98b" : (control.hovered ? "#55ebb2" : Theme.interactive))
             : control.kind === "secondary" ? (control.hovered ? Theme.surface3 : Theme.surface2)
             : (control.hovered ? Theme.surface2 : "transparent")
        border.width: control.visualFocus ? 2 : (control.kind === "secondary" || control.kind === "danger" ? 1 : 0)
        border.color: control.visualFocus ? Theme.interactive
                    : control.kind === "danger" ? Qt.rgba(1, 90 / 255, 110 / 255, 0.5) : Theme.lineStrong
        Behavior on color { ColorAnimation { duration: Theme.quick } }
    }
}
