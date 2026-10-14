import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Opción compacta de un grupo (curvas, animaciones, peso de letra…).
AbstractButton {
    id: chip
    property bool current: false
    property string sub: ""
    implicitHeight: sub ? 40 : 28
    implicitWidth: Math.max(44, lbl.implicitWidth + 16)
    Layout.fillWidth: true
    focusPolicy: Qt.StrongFocus
    Accessible.role: Accessible.RadioButton
    Accessible.name: sub ? text + ", " + sub : text
    Accessible.checked: current
    ToolTip.visible: hovered && ToolTip.text.length > 0
    ToolTip.delay: 500
    // centrado vertical: con una Column directa el texto quedaba pegado
    // arriba cuando el chip es más alto que su contenido (Pistas/Capas, Scopes)
    contentItem: Item {
        implicitWidth: chipCol.implicitWidth
        implicitHeight: chipCol.implicitHeight
    Column {
        id: chipCol
        anchors.centerIn: parent
        spacing: 0
        Text {
            id: lbl
            anchors.horizontalCenter: parent.horizontalCenter
            text: chip.text
            color: chip.current ? Theme.interactive : (chip.hovered ? Theme.text1 : Theme.text2)
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: chip.current ? Font.Bold : Font.DemiBold }
        }
        Text {
            visible: chip.sub.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            text: chip.sub
            color: Theme.text3
            font { family: Theme.mono; pixelSize: 9 }
        }
    }
    }
    background: Rectangle {
        radius: Theme.radiusControl
        color: chip.current ? Theme.interactiveTint : (chip.hovered ? Theme.surface2 : "transparent")
        border.width: chip.visualFocus ? 2 : 1
        border.color: chip.current || chip.visualFocus ? Theme.interactive : Theme.lineStrong
    }
}
