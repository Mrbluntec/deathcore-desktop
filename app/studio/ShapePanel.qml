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

    // ── El GRUPO de formas ──────────────────────────────────────────────
    // Una forma puede ser un grupo: la principal más una lista de PARTES que
    // se dibujan encima, cada una con su propio estilo. Los controles de
    // abajo editan la parte elegida (o la principal si no hay ninguna
    // elegida) — el motor hace lo mismo con los cambios.
    readonly property var parts: (!!shape && shape.parts) ? shape.parts : []
    readonly property int partIndex: (!!shape && shape.partIndex !== undefined) ? shape.partIndex : -1
    // La forma que se está editando ahora mismo.
    readonly property var current: (partIndex >= 0 && partIndex < parts.length) ? parts[partIndex] : shape
    // Los colores con los que se van creando las partes (para que se vean
    // unas de otras).
    readonly property var partColors: ["#ff8b5cf6", "#ffffb547", "#ff5ab4ff", "#ffff5a6e", "#ff34e5a0", "#ffda291c"]

    function selectPart(i) { const m = {}; m.partIndex = i; Studio.setShapeStyle(sp.clipId, m) }
    function addPart() {
        const m = {}
        m.addPart = { "type": "ellipse", "fill": true, "fillColor": sp.partColors[sp.parts.length % sp.partColors.length] }
        Studio.setShapeStyle(sp.clipId, m)
    }
    function removePart(i) { const m = {}; m.removePart = i; Studio.setShapeStyle(sp.clipId, m) }
    // El orden z: las partes se dibujan en el orden de la lista, así que
    // subir una en la lista la trae delante.
    function movePart(from, to) {
        if (to < 0 || to >= sp.parts.length || from === to) return
        const m = {}
        m.movePart = { "from": from, "to": to }
        Studio.setShapeStyle(sp.clipId, m)
    }

    readonly property bool isLine: !!current && (current.type === "line" || current.type === "arrow")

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
            ChoiceChip { required property var modelData; text: modelData[1]; current: !!sp.current && sp.current.type === modelData[0]; onClicked: sp.set("type", modelData[0]) }
        }
    }
    Text {
        visible: !!sp.current && sp.current.type === "path"
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Camino Bézier editable: arrastra los puntos en el lienzo y las tangentes para curvar. Con ⌥ clic añades un punto (y al arrastrar pones la curva); con ⌥ clic sobre un punto lo quitas.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // ── El GRUPO de formas ──────────────────────────────────────────────
    Rectangle { visible: !!sp.shape; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }
    RowLayout {
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Grupo de formas") }
        TextButton { text: qsTr("Añadir"); iconName: "plus"; onClicked: sp.addPart() }
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: sp.parts.length === 0
            ? qsTr("Un grupo apila varias formas: cada una con su estilo. Se dibujan en orden, y la última queda encima.")
            : qsTr("%1 parte(s). La última de la lista es la de delante: con las flechas cambias el orden.").arg(sp.parts.length)
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // La forma principal del grupo (la de abajo del todo).
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 28
        radius: Theme.radiusButton
        color: sp.partIndex < 0 ? Theme.surface2 : "transparent"
        border { width: 1; color: sp.partIndex < 0 ? Theme.interactive : Theme.line }
        MouseArea { anchors.fill: parent; onClicked: sp.selectPart(-1) }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 6
            Text {
                Layout.fillWidth: true
                text: qsTr("Principal")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
            }
        }
    }

    // Las partes del grupo, en orden de dibujo (la última, encima).
    Repeater {
        model: sp.parts.length
        delegate: Rectangle {
            id: prow
            required property int index
            readonly property var part: index >= 0 && index < sp.parts.length ? sp.parts[index] : null
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            radius: Theme.radiusButton
            color: sp.partIndex === index ? Theme.surface2 : "transparent"
            border { width: 1; color: sp.partIndex === index ? Theme.interactive : Theme.line }
            MouseArea { anchors.fill: parent; onClicked: sp.selectPart(prow.index) }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 2
                spacing: 4
                Rectangle {
                    width: 12
                    height: 12
                    radius: 3
                    color: prow.part && prow.part.fillColor ? prow.part.fillColor : Theme.surface3
                    border { width: 1; color: Theme.lineStrong }
                }
                Text {
                    Layout.fillWidth: true
                    text: prow.part ? qsTr("Parte %1 · %2").arg(prow.index + 1).arg(prow.part.type) : ""
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                IconButton {
                    name: "chevron-up"
                    tip: qsTr("Traer delante")
                    size: 24
                    enabled: prow.index < sp.parts.length - 1
                    onClicked: sp.movePart(prow.index, prow.index + 1)
                }
                IconButton {
                    name: "chevron-down"
                    tip: qsTr("Enviar atrás")
                    size: 24
                    enabled: prow.index > 0
                    onClicked: sp.movePart(prow.index, prow.index - 1)
                }
                IconButton {
                    name: "trash"
                    tip: qsTr("Quitar del grupo")
                    size: 24
                    onClicked: sp.removePart(prow.index)
                }
            }
        }
    }
    Slide { visible: !!sp.current && sp.current.type !== "path"; label: qsTr("Ancho"); key: "w"; value: sp.current ? sp.current.w : 0.5; from: 0.02; to: 1.8 }
    Slide { visible: !sp.isLine && !!sp.current && sp.current.type !== "path"; label: qsTr("Alto"); key: "h"; value: sp.current ? sp.current.h : 0.3; from: 0.02; to: 1.8 }
    Slide { visible: !!sp.current && sp.current.type === "rect"; label: qsTr("Esquinas"); key: "radius"; value: sp.current ? sp.current.radius : 0.1; from: 0; to: 0.5 }
    Slide { visible: !!sp.current && (sp.current.type === "star" || sp.current.type === "polygon"); label: qsTr("Puntas"); key: "points"; value: sp.current ? sp.current.points : 5; from: 3; to: 12; step: 1 }

    RowLayout {
        visible: !sp.isLine
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Relleno") }
        AppSwitch { checked: !!sp.current && sp.current.fill; onToggled: sp.set("fill", checked); Accessible.name: qsTr("Relleno") }
    }
    Swatches { visible: !sp.isLine && !!sp.current && sp.current.fill || sp.isLine; current: sp.current ? sp.current.fillColor : ""; onPicked: (c) => sp.set("fillColor", c) }
    RowLayout {
        visible: !sp.isLine
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Contorno") }
        AppSwitch { checked: !!sp.current && sp.current.stroke; onToggled: sp.set("stroke", checked); Accessible.name: qsTr("Contorno") }
    }
    Swatches { visible: !sp.isLine && !!sp.current && sp.current.stroke; current: sp.current ? sp.current.strokeColor : ""; onPicked: (c) => sp.set("strokeColor", c) }
    Slide { visible: sp.isLine || (!!sp.current && sp.current.stroke) || (!!sp.current && sp.current.draw !== "none"); label: qsTr("Grosor"); key: "strokeWidth"; value: sp.current ? sp.current.strokeWidth : 10; from: 1; to: 60; step: 1; suffix: " px" }

    Lbl { text: qsTr("Dibujar trazo") }
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: [["none", qsTr("No")], ["in", qsTr("Al entrar")], ["inout", qsTr("Entrar y salir")]]
            ChoiceChip { required property var modelData; text: modelData[1]; current: !!sp.current && sp.current.draw === modelData[0]; onClicked: sp.set("draw", modelData[0]) }
        }
    }
    Slide { visible: !!sp.current && sp.current.draw !== "none"; label: qsTr("Duración"); key: "drawIn"; value: sp.current ? sp.current.drawIn : 0.8; from: 0.1; to: 3; suffix: " s" }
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
            checked: !!sp.current && sp.current.trim
            onToggled: sp.set("trim", checked)
            Accessible.name: qsTr("Recorte de trazados")
        }
    }
    Slide {
        visible: !!sp.current && sp.current.trim
        label: qsTr("Inicio"); key: "trimStart"
        value: sp.current ? sp.current.trimStart : 0; from: 0; to: 1; step: 0.01; suffix: " %"
    }
    Slide {
        visible: !!sp.current && sp.current.trim
        label: qsTr("Fin"); key: "trimEnd"
        value: sp.current ? sp.current.trimEnd : 1; from: 0; to: 1; step: 0.01; suffix: " %"
    }
    Slide {
        visible: !!sp.current && sp.current.trim
        label: qsTr("Giro"); key: "trimOffset"
        value: sp.current ? sp.current.trimOffset : 0; from: -180; to: 180; step: 1; suffix: "°"
    }
    Text {
        visible: !!sp.current && sp.current.trim
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Como en After Effects: el recorte se mide sobre la longitud del trazado y solo afecta al contorno, no al relleno.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

}
