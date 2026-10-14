import QtQuick
import QtQuick.Controls.Basic

// Botón de icono de la barra de herramientas. `name` es el archivo de icons/.
// Con `checkable` muestra el estado activo en esmeralda (y no solo por color:
// también cambia el fondo y el borde).
Button {
    id: control
    property string name
    property string tip
    property int size: 30
    property color tint: Theme.text2

    implicitWidth: size
    implicitHeight: size - 2
    padding: 0
    display: AbstractButton.IconOnly
    focusPolicy: Qt.StrongFocus
    icon.source: name ? "icons/" + name + ".svg" : ""
    icon.width: 16
    icon.height: 16
    icon.color: !enabled ? Theme.text4 : checked ? Theme.interactive : (hovered ? Theme.text1 : tint)

    Accessible.name: tip
    ToolTip.visible: hovered && tip.length > 0
    ToolTip.delay: 500
    ToolTip.text: tip

    background: Rectangle {
        radius: Theme.radiusControl
        color: control.checked ? Theme.surface3 : (control.down ? Theme.surface3 : (control.hovered ? Theme.surface2 : "transparent"))
        border.width: control.visualFocus ? 2 : (control.checked ? 1 : 0)
        border.color: control.visualFocus ? Theme.interactive : Qt.rgba(52 / 255, 229 / 255, 160 / 255, 0.5)
        Behavior on color { ColorAnimation { duration: Theme.quick } }
    }
}
