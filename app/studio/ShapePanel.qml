import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Forma animada: tipo, tamaño, relleno, contorno y "Dibujar trazo" (Trim
// Paths de After Effects en un interruptor). Un arrastre de deslizador = un
// paso de deshacer; la forma se repinta en vivo mientras se arrastra.
ColumnLayout {
    id: sp
    property int clipId: 0
    property var shape: null
    spacing: Theme.s2

    readonly property var swatches: ["#ff34e5a0", "#ffffffff", "#ff0a0b0f", "#ff8b5cf6", "#ffffb547", "#ffff5a6e", "#ff5ab4ff", "#ffda291c"]
    function set(k, v) { const m = {}; m[k] = v; Studio.setShapeStyle(sp.clipId, m) }
    readonly property bool isLine: !!shape && (shape.type === "line" || shape.type === "arrow")

    component Lbl: Text { color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }
    component Swatches: Row {
        id: sw
        property string current
        signal picked(string c)
        spacing: 4
        Repeater {
            model: sp.swatches
            AbstractButton {
                required property string modelData
                width: 22; height: 22
                focusPolicy: Qt.StrongFocus
                Accessible.name: qsTr("Color %1").arg(modelData)
                onClicked: sw.picked(modelData)
                background: Rectangle {
                    radius: 11; color: parent.modelData
                    border { width: sw.current.toLowerCase() === parent.modelData.toLowerCase() || parent.visualFocus ? 2 : 1
                             color: sw.current.toLowerCase() === parent.modelData.toLowerCase() || parent.visualFocus ? Theme.interactive : Theme.lineStrong }
                }
            }
        }
    }
    component Slide: RowLayout {
        id: sr
        property string label
        property string key
        property real value
        property real from: 0
        property real to: 1
        property real step: 0.01
        property string suffix: ""
        property real shown: value
        Layout.fillWidth: true
        Text { Layout.preferredWidth: 70; text: sr.label; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
        Slider {
            id: sl
            Layout.fillWidth: true
            from: sr.from; to: sr.to; stepSize: sr.step
            value: sr.value
            onPressedChanged: pressed ? Studio.beginGesture() : Studio.endGesture(true)
            onMoved: sp.set(sr.key, value)
            Accessible.name: sr.label
            background: Rectangle {
                x: sl.leftPadding; y: sl.topPadding + sl.availableHeight / 2 - 2
                width: sl.availableWidth; height: 4; radius: 2; color: Theme.surface3
                Rectangle { width: sl.visualPosition * parent.width; height: 4; radius: 2; color: "#2dd4bf" }
            }
            handle: Rectangle {
                x: sl.leftPadding + sl.visualPosition * (sl.availableWidth - width)
                y: sl.topPadding + sl.availableHeight / 2 - 6
                width: 12; height: 12; radius: 6; color: Theme.text1
                border { width: sl.visualFocus ? 2 : 0; color: Theme.interactive }
            }
        }
        Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: sl.value.toFixed(sr.step >= 1 ? 0 : 2) + sr.suffix; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: 3
        columnSpacing: 4
        rowSpacing: 4
        Repeater {
            model: [["rect", qsTr("Rectángulo")], ["ellipse", qsTr("Elipse")], ["line", qsTr("Línea")],
                    ["star", qsTr("Estrella")], ["polygon", qsTr("Polígono")], ["arrow", qsTr("Flecha")],
                    ["path", qsTr("Camino")]]
            ChoiceChip { required property var modelData; text: modelData[1]; current: !!sp.shape && sp.shape.type === modelData[0]; onClicked: sp.set("type", modelData[0]) }
        }
    }
    Text {
        visible: !!sp.shape && sp.shape.type === "path"
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Camino Bézier editable: arrastra los puntos en el lienzo y las tangentes para curvar. Con ⌥ clic añades un punto (y al arrastrar pones la curva); con ⌥ clic sobre un punto lo quitas.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
    Slide { visible: !!sp.shape && sp.shape.type !== "path"; label: qsTr("Ancho"); key: "w"; value: sp.shape ? sp.shape.w : 0.5; from: 0.02; to: 1.8 }
    Slide { visible: !sp.isLine && !!sp.shape && sp.shape.type !== "path"; label: qsTr("Alto"); key: "h"; value: sp.shape ? sp.shape.h : 0.3; from: 0.02; to: 1.8 }
    Slide { visible: !!sp.shape && sp.shape.type === "rect"; label: qsTr("Esquinas"); key: "radius"; value: sp.shape ? sp.shape.radius : 0.1; from: 0; to: 0.5 }
    Slide { visible: !!sp.shape && (sp.shape.type === "star" || sp.shape.type === "polygon"); label: qsTr("Puntas"); key: "points"; value: sp.shape ? sp.shape.points : 5; from: 3; to: 12; step: 1 }

    RowLayout {
        visible: !sp.isLine
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Relleno") }
        AppSwitch { checked: !!sp.shape && sp.shape.fill; onToggled: sp.set("fill", checked); Accessible.name: qsTr("Relleno") }
    }
    Swatches { visible: !sp.isLine && !!sp.shape && sp.shape.fill || sp.isLine; current: sp.shape ? sp.shape.fillColor : ""; onPicked: (c) => sp.set("fillColor", c) }
    RowLayout {
        visible: !sp.isLine
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Contorno") }
        AppSwitch { checked: !!sp.shape && sp.shape.stroke; onToggled: sp.set("stroke", checked); Accessible.name: qsTr("Contorno") }
    }
    Swatches { visible: !sp.isLine && !!sp.shape && sp.shape.stroke; current: sp.shape ? sp.shape.strokeColor : ""; onPicked: (c) => sp.set("strokeColor", c) }
    Slide { visible: sp.isLine || (!!sp.shape && sp.shape.stroke) || (!!sp.shape && sp.shape.draw !== "none"); label: qsTr("Grosor"); key: "strokeWidth"; value: sp.shape ? sp.shape.strokeWidth : 10; from: 1; to: 60; step: 1; suffix: " px" }

    Lbl { text: qsTr("Dibujar trazo") }
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: [["none", qsTr("No")], ["in", qsTr("Al entrar")], ["inout", qsTr("Entrar y salir")]]
            ChoiceChip { required property var modelData; text: modelData[1]; current: !!sp.shape && sp.shape.draw === modelData[0]; onClicked: sp.set("draw", modelData[0]) }
        }
    }
    Slide { visible: !!sp.shape && sp.shape.draw !== "none"; label: qsTr("Duración"); key: "drawIn"; value: sp.shape ? sp.shape.drawIn : 0.8; from: 0.1; to: 3; suffix: " s" }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Como «Recortar trazados» de After Effects: el contorno se dibuja solo y el relleno aparece al cerrarse.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // Recorte de trazados: el tramo del contorno que se ve, con su
    // desplazamiento (en grados) alrededor del trazado.
    RowLayout {
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Recorte de trazados") }
        AppSwitch {
            checked: !!sp.shape && sp.shape.trim
            onToggled: sp.set("trim", checked)
            Accessible.name: qsTr("Recorte de trazados")
        }
    }
    Slide {
        visible: !!sp.shape && sp.shape.trim
        label: qsTr("Inicio"); key: "trimStart"
        value: sp.shape ? sp.shape.trimStart : 0; from: 0; to: 1; step: 0.01; suffix: " %"
    }
    Slide {
        visible: !!sp.shape && sp.shape.trim
        label: qsTr("Fin"); key: "trimEnd"
        value: sp.shape ? sp.shape.trimEnd : 1; from: 0; to: 1; step: 0.01; suffix: " %"
    }
    Slide {
        visible: !!sp.shape && sp.shape.trim
        label: qsTr("Giro"); key: "trimOffset"
        value: sp.shape ? sp.shape.trimOffset : 0; from: -180; to: 180; step: 1; suffix: "°"
    }
    Text {
        visible: !!sp.shape && sp.shape.trim
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Como en After Effects: el recorte se mide sobre la longitud del trazado y solo afecta al contorno, no al relleno.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
}
