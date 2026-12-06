import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import DeathcoreStudio

// Botón/opción compacta con icono SVG opcional + etiqueta clara.
AbstractButton {
    id: chip
    property bool current: false
    property string sub: ""
    property string iconName: ""
    implicitHeight: sub ? 44 : 28
    implicitWidth: Math.max(34, chipRow.implicitWidth + 14)
    Layout.fillWidth: true
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.role: Accessible.RadioButton
    Accessible.name: sub ? text + ", " + sub : text
    Accessible.checked: current
    ToolTip.visible: hovered && ToolTip.text.length > 0
    ToolTip.delay: 450

    contentItem: Item {
        implicitWidth: chipRow.implicitWidth
        implicitHeight: chipRow.implicitHeight
        Row {
            id: chipRow
            anchors.centerIn: parent
            spacing: 5
            IconImage {
                visible: chip.iconName.length > 0
                anchors.verticalCenter: parent.verticalCenter
                source: chip.iconName.length > 0 ? "icons/" + chip.iconName + ".svg" : ""
                sourceSize: Qt.size(14, 14)
                color: chip.current ? Theme.accentLight : (chip.hovered ? Theme.text1 : Theme.text2)
            }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                Text {
                    id: lbl
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: chip.text
                    color: chip.current ? Theme.text1 : (chip.hovered ? Theme.text1 : Theme.text2)
                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: chip.current ? Font.Bold : Font.DemiBold }
                }
                Text {
                    visible: chip.sub.length > 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: chip.sub
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: 10 }
                }
            }
        }
    }
    scale: chip.down ? 0.97 : 1.0
    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }

    background: Rectangle {
        radius: Theme.radiusControl
        color: chip.current ? Theme.glassAccentBg : (chip.hovered ? Theme.glassHover : Theme.glassBgSoft)
        border.width: chip.visualFocus ? 2 : 1
        border.color: chip.current || chip.visualFocus ? Theme.accentLight : (chip.hovered ? Theme.glassBorderStrong : Theme.glassBorder)
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        Behavior on border.color { ColorAnimation { duration: Theme.quick } }
    }
}
