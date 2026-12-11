import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Barra de alineación rápida respecto al lienzo (estilo After Effects / Figma):
// Izquierda · Centro H · Derecha  |  Arriba · Centro V · Abajo.
RowLayout {
    id: bar
    // Tipado como Item (no InspectorPanel): el inspector instancia esta barra
    // y un tipo QML propio aquí cerraría un ciclo de resolución de tipos que
    // Qt 6.10 rechaza ("Cyclic dependency"). Se usa por búsqueda dinámica.
    property Item insp
    Layout.fillWidth: true
    spacing: 4

    function align(mode) {
        if (!insp || insp.clipId <= 0 || !insp.clipData) return
        const c = insp.clipData
        const sx = Math.abs(Project.evaluate(insp.propData("scale_x"), Studio.position))
        const sy = Math.abs(Project.evaluate(insp.propData("scale_y"), Studio.position))
        let hw = sx, hh = sy, cx = 0, cy = 0

        if (c.contentRect && c.contentRect.length === 4) {
            const cr = c.contentRect
            hw = Math.abs(cr[2] - cr[0]) * 0.5 * sx
            hh = Math.abs(cr[3] - cr[1]) * 0.5 * sy
            cx = (cr[0] + cr[2]) * 0.5 * sx
            cy = (cr[1] + cr[3]) * 0.5 * sy
        } else if ((c.srcW || 0) > 0 && (c.srcH || 0) > 0 && Studio.frameWidth > 0 && Studio.frameHeight > 0) {
            const aSrc = c.srcW / c.srcH
            const aComp = Studio.frameWidth / Studio.frameHeight
            const baseW = aSrc >= aComp ? 1.0 : aSrc / aComp
            const baseH = aSrc >= aComp ? aComp / aSrc : 1.0
            hw = baseW * sx
            hh = baseH * sy
        }

        const send = (prop, val) => {
            if (insp.layerEdit) Studio.setLayerTransform(insp.clipId, prop, val)
            else Studio.setProperty(insp.clipId, -1, prop, val)
        }

        Studio.beginGesture()
        if (mode === "left")         send("pos_x", -1.0 + hw - cx)
        else if (mode === "centerH") send("pos_x", -cx)
        else if (mode === "right")   send("pos_x",  1.0 - hw - cx)
        else if (mode === "top")     send("pos_y", -1.0 + hh - cy)
        else if (mode === "centerV") send("pos_y", -cy)
        else if (mode === "bottom")  send("pos_y",  1.0 - hh - cy)
        Studio.endGesture(true)
    }

    Text {
        Layout.preferredWidth: 68
        text: qsTr("Alinear")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontSmall }
    }

    component AlignBtn: AbstractButton {
        id: ab
        property string mode
        property string tip
        Layout.fillWidth: true
        Layout.preferredHeight: 26
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        ToolTip.visible: hovered
        ToolTip.delay: 350
        ToolTip.text: tip
        Accessible.name: tip
        onClicked: bar.align(mode)
        scale: down ? 0.94 : 1.0
        Behavior on scale { NumberAnimation { duration: 80; easing.type: Easing.OutCubic } }

        background: Rectangle {
            radius: 6
            color: ab.hovered ? Theme.glassHover : Theme.glassBgSoft
            border.width: 0
            Behavior on color { ColorAnimation { duration: Theme.quick } }
        }

        // Icono geométrico vectorial nítido (sin emojis, precisión de píxel estilo Figma/AE)
        contentItem: Item {
            readonly property color fg: ab.hovered ? Theme.text1 : Theme.text2
            readonly property color refLine: ab.hovered ? Theme.accentLight : Theme.text3

            // Línea de referencia (borde o eje central)
            Rectangle {
                visible: ab.mode === "left" || ab.mode === "centerH" || ab.mode === "right"
                width: 1.5; height: 14; radius: 0.75
                anchors.verticalCenter: parent.verticalCenter
                x: ab.mode === "left" ? (parent.width / 2 - 6)
                 : (ab.mode === "right" ? (parent.width / 2 + 5) : (parent.width / 2 - 0.75))
                color: parent.refLine
            }
            Rectangle {
                visible: ab.mode === "top" || ab.mode === "centerV" || ab.mode === "bottom"
                width: 14; height: 1.5; radius: 0.75
                anchors.horizontalCenter: parent.horizontalCenter
                y: ab.mode === "top" ? (parent.height / 2 - 6)
                 : (ab.mode === "bottom" ? (parent.height / 2 + 5) : (parent.height / 2 - 0.75))
                color: parent.refLine
            }

            // Barras de objeto alineado (horizontal)
            Rectangle {
                visible: ab.mode === "left" || ab.mode === "centerH" || ab.mode === "right"
                width: 9; height: 3; radius: 1
                y: parent.height / 2 - 4
                x: ab.mode === "left" ? (parent.width / 2 - 3)
                 : (ab.mode === "right" ? (parent.width / 2 - 6) : (parent.width / 2 - 4.5))
                color: parent.fg
            }
            Rectangle {
                visible: ab.mode === "left" || ab.mode === "centerH" || ab.mode === "right"
                width: 6; height: 3; radius: 1
                y: parent.height / 2 + 1
                x: ab.mode === "left" ? (parent.width / 2 - 3)
                 : (ab.mode === "right" ? (parent.width / 2 - 3) : (parent.width / 2 - 3))
                color: parent.fg
            }

            // Barras de objeto alineado (vertical)
            Rectangle {
                visible: ab.mode === "top" || ab.mode === "centerV" || ab.mode === "bottom"
                width: 3; height: 9; radius: 1
                x: parent.width / 2 - 4
                y: ab.mode === "top" ? (parent.height / 2 - 3)
                 : (ab.mode === "bottom" ? (parent.height / 2 - 6) : (parent.height / 2 - 4.5))
                color: parent.fg
            }
            Rectangle {
                visible: ab.mode === "top" || ab.mode === "centerV" || ab.mode === "bottom"
                width: 3; height: 6; radius: 1
                x: parent.width / 2 + 1
                y: ab.mode === "top" ? (parent.height / 2 - 3)
                 : (ab.mode === "bottom" ? (parent.height / 2 - 3) : (parent.height / 2 - 3))
                color: parent.fg
            }
        }
    }

    AlignBtn { mode: "left";    tip: qsTr("Alinear a la izquierda del lienzo") }
    AlignBtn { mode: "centerH"; tip: qsTr("Centrar horizontalmente") }
    AlignBtn { mode: "right";   tip: qsTr("Alinear a la derecha del lienzo") }
    Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 16; color: Theme.line }
    AlignBtn { mode: "top";     tip: qsTr("Alinear arriba del lienzo") }
    AlignBtn { mode: "centerV"; tip: qsTr("Centrar verticalmente") }
    AlignBtn { mode: "bottom";  tip: qsTr("Alinear abajo del lienzo") }
}
