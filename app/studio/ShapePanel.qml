import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Forma animada: tipo, tamaño, relleno, contorno y "Dibujar trazo" (Trim
// Paths de After Effects en un interruptor). Un arrastre de deslizador = un
// paso de deshacer; la forma se repinta en vivo mientras se arrastra.
ColumnLayout {
    id: sp
    property var insp: null
    property int clipId: 0
    property var shape: null
    property bool showAdvancedStroke: false
    spacing: Theme.s2

    function trimPropKey(suffix) {
        return sp.partIndex >= 0 ? ("trim_p" + sp.partIndex + "_" + suffix) : ("trim_" + suffix)
    }
    function trimPropData(suffix, fallback) {
        const key = sp.trimPropKey(suffix)
        let p = sp.insp ? sp.insp.propData(key) : null
        if (!p && sp.clipId > 0) {
            const f = Project.find(sp.clipId)
            p = (f && f.clip && f.clip.props) ? f.clip.props[key] : null
        }
        return p ? p : { def: fallback, keys: [] }
    }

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

    // ── El DEGRADADO (el gf/gs de Lottie ✓) ───────────────────────────
    // El degradado de una forma (el del relleno o el del trazo ✓): el que
    // lleva, con sus paradas y sus dos puntos. Se edita el mapa ENTERO (para
    // cambiar una cosa sin perder el resto ✓) y el motor lo sustituye ✓.
    function gradOf(which) {
        if (!sp.current) return null
        const g = which === "stroke" ? sp.current.strokeGradient : sp.current.fillGradient
        return (g && g.kind && g.kind !== "none") ? g : null
    }
    function gradKind(which) {
        const g = sp.gradOf(which)
        return g ? g.kind : "none"
    }
    // Poner el degradado (o quitarlo): uno nuevo va de un borde al otro de
    // la forma ✓, con dos paradas (la del color de la forma y la blanca ✓).
    function setGradientKind(which, kind) {
        const key = which === "stroke" ? "strokeGradient" : "fillGradient"
        const g = sp.gradOf(which)
        const m = {}
        if (kind === "none") {
            m[key] = { "kind": "none" }
        } else {
            const s = sp.current
            const w = s && s.w ? s.w : 0.6
            const p0 = g ? g.p0 : [-w / 2, 0]
            const p1 = g ? g.p1 : [w / 2, 0]
            const stops = (g && g.stops && g.stops.length)
                ? g.stops
                : [ { "pos": 0, "color": "#ffffffff" },
                    { "pos": 1, "color": (s && (which === "stroke" ? s.strokeColor : s.fillColor)) ? (which === "stroke" ? s.strokeColor : s.fillColor) : "#ffffffff" } ]
            m[key] = { "kind": kind, "p0": p0, "p1": p1, "stops": stops }
        }
        sp.set(key, m[key])
    }
    // Cambiar UNA cosa del degradado (una parada, un punto) y devolverlo
    // entero ✓.
    function setGradient(which, grad) {
        const key = which === "stroke" ? "strokeGradient" : "fillGradient"
        sp.set(key, grad)
    }
    function stopColor(which, i) {
        const g = sp.gradOf(which)
        return (g && g.stops && g.stops[i]) ? g.stops[i].color : "#ffffffff"
    }
    function setStopColor(which, i, color) {
        const g = sp.gradOf(which)
        if (!g) return
        const stops = g.stops.map(function (st, k) {
            return k === i ? { "pos": st.pos, "color": color } : { "pos": st.pos, "color": st.color }
        })
        sp.setGradient(which, { "kind": g.kind, "p0": g.p0, "p1": g.p1, "stops": stops })
    }
    function setStopPos(which, i, pos) {
        const g = sp.gradOf(which)
        if (!g) return
        const stops = g.stops.map(function (st, k) {
            return k === i ? { "pos": pos, "color": st.color } : { "pos": st.pos, "color": st.color }
        })
        sp.setGradient(which, { "kind": g.kind, "p0": g.p0, "p1": g.p1, "stops": stops })
    }
    function addStop(which) {
        const g = sp.gradOf(which)
        if (!g) return
        const stops = g.stops.slice(0)
        if (stops.length >= 4) return      // las que lleva la GPU ✓
        const last = stops.length ? stops[stops.length - 1] : { "pos": 1, "color": "#ffffffff" }
        stops.push({ "pos": Math.min(1, last.pos + 0.001), "color": last.color })
        sp.setGradient(which, { "kind": g.kind, "p0": g.p0, "p1": g.p1, "stops": stops })
    }
    function removeStop(which, i) {
        const g = sp.gradOf(which)
        if (!g || g.stops.length <= 1) return
        const stops = g.stops.filter(function (st, k) { return k !== i })
        sp.setGradient(which, { "kind": g.kind, "p0": g.p0, "p1": g.p1, "stops": stops })
    }
    function setGradPoint(which, which2, x, y) {
        const g = sp.gradOf(which)
        if (!g) return
        const p0 = which2 === "p0" ? [x, y] : g.p0
        const p1 = which2 === "p1" ? [x, y] : g.p1
        sp.setGradient(which, { "kind": g.kind, "p0": p0, "p1": p1, "stops": g.stops })
    }
    // El booleano del GRUPO (el mm de Lottie ✓): cada parte borra o acota el
    // relleno de lo que hay debajo de ella ✓.
    function setMerge(v) { const m = {}; m.merge = v; Studio.setShapeStyle(sp.clipId, m) }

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
    // El editor de un degradado: sus paradas (se elige una y se cambia su
    // color y su sitio ✓) y sus dos puntos ✓.
    component GradientEditor: ColumnLayout {
        id: ge
        property string which: "fill"          // fill · stroke
        property int stopSel: 0
        spacing: Theme.s2
        visible: sp.gradKind(ge.which) !== "none"
        readonly property var g: sp.gradOf(ge.which)
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: ge.g && ge.g.stops ? ge.g.stops.length : 0
                delegate: Rectangle {
                    required property int index
                    width: 22; height: 22; radius: 11
                    color: ge.g && ge.g.stops[index] ? ge.g.stops[index].color : "transparent"
                    border { width: ge.stopSel === index ? 2 : 1
                             color: ge.stopSel === index ? Theme.interactive : Theme.lineStrong }
                    MouseArea { anchors.fill: parent; onClicked: ge.stopSel = index }
                }
            }
            TextButton { text: qsTr("Añadir parada"); onClicked: ge.add() }
            TextButton { text: qsTr("Quitar"); enabled: ge.g && ge.g.stops && ge.g.stops.length > 1
                         onClicked: ge.remove(ge.stopSel) }
        }
        Swatches {
            Layout.fillWidth: true
            current: sp.stopColor(ge.which, ge.stopSel)
            onPicked: (c) => ge.paint(c)
        }
        Slide {
            Layout.fillWidth: true
            custom: true
            onValueMoved: (v) => ge.moveStop(v)
            label: qsTr("Parada"); key: "pos"; from: 0; to: 1; step: 0.01
            value: ge.g && ge.g.stops && ge.g.stops[ge.stopSel] ? ge.g.stops[ge.stopSel].pos : 0
        }
        Slide {
            Layout.fillWidth: true
            custom: true
            onValueMoved: (v) => ge.movePoint("p0", v, ge.g && ge.g.p0 ? ge.g.p0[1] : 0)
            label: qsTr("Inicio X"); key: "x0"; from: -1; to: 1; step: 0.01
            value: ge.g && ge.g.p0 ? ge.g.p0[0] : 0
        }
        Slide {
            Layout.fillWidth: true
            custom: true
            onValueMoved: (v) => ge.movePoint("p0", ge.g && ge.g.p0 ? ge.g.p0[0] : 0, v)
            label: qsTr("Inicio Y"); key: "y0"; from: -1; to: 1; step: 0.01
            value: ge.g && ge.g.p0 ? ge.g.p0[1] : 0
        }
        Slide {
            Layout.fillWidth: true
            custom: true
            onValueMoved: (v) => ge.movePoint("p1", v, ge.g && ge.g.p1 ? ge.g.p1[1] : 0)
            label: qsTr("Fin X"); key: "x1"; from: -1; to: 1; step: 0.01
            value: ge.g && ge.g.p1 ? ge.g.p1[0] : 0
        }
        Slide {
            Layout.fillWidth: true
            custom: true
            onValueMoved: (v) => ge.movePoint("p1", ge.g && ge.g.p1 ? ge.g.p1[0] : 0, v)
            label: qsTr("Fin Y"); key: "y1"; from: -1; to: 1; step: 0.01
            value: ge.g && ge.g.p1 ? ge.g.p1[1] : 0
        }
        function paint(c) { sp.setStopColor(ge.which, ge.stopSel, c) }
        function moveStop(v) { sp.setStopPos(ge.which, ge.stopSel, v) }
        function add() { sp.addStop(ge.which); ge.stopSel = Math.max(0, (sp.gradOf(ge.which).stops.length) - 1) }
        function remove(i) { sp.removeStop(ge.which, i) }
        function movePoint(which, x, y) { sp.setGradPoint(ge.which, which, x, y) }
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
        // Cuando es true, el que lo usa recibe el valor (valueMoved ✓) en vez
        // de mandarse la clave al estilo (el degradado lo necesita ✓).
        property bool custom: false
        signal valueMoved(real v)
        Layout.fillWidth: true
        Text { Layout.preferredWidth: 70; text: sr.label; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
        Slider {
            id: sl
            Layout.fillWidth: true
            from: sr.from; to: sr.to; stepSize: sr.step
            value: sr.value
            onPressedChanged: pressed ? Studio.beginGesture() : Studio.endGesture(true)
            onMoved: sr.custom ? sr.valueMoved(value) : sp.set(sr.key, value)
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
    // El booleano del GRUPO (el mm de Lottie ✓): cada parte borra o acota el
    // relleno de lo que hay debajo de ella ✓.
    RowLayout {
        Layout.fillWidth: true
        visible: sp.parts.length > 0
        Lbl { Layout.fillWidth: true; text: qsTr("Combinar") }
        Repeater {
            model: [["none", qsTr("Apilar")], ["subtract", qsTr("Resta")], ["intersect", qsTr("Intersección")]]
            ChoiceChip {
                required property var modelData
                text: modelData[1]
                current: (!!sp.shape && (sp.shape.merge || "none") === modelData[0])
                onClicked: sp.setMerge(modelData[0])
            }
        }
    }
    Text {
        visible: sp.parts.length > 0 && !!sp.shape && !!sp.shape.merge && sp.shape.merge !== "none"
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Como el «Combinar trazados» de After Effects: cada parte borra (Resta) o acota (Intersección) el relleno de lo que tiene debajo en el grupo.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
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
        Layout.fillWidth: true
        visible: !sp.isLine && !!sp.current && sp.current.fill
        Lbl { Layout.fillWidth: true; text: qsTr("Degradado") }
        Repeater {
            model: [["none", qsTr("Plano")], ["linear", qsTr("Lineal")], ["radial", qsTr("Radial")]]
            ChoiceChip {
                required property var modelData
                text: modelData[1]
                current: sp.gradKind("fill") === modelData[0]
                onClicked: sp.setGradientKind("fill", modelData[0])
            }
        }
    }
    GradientEditor { which: "fill" }
    RowLayout {
        visible: !sp.isLine
        Layout.fillWidth: true
        Lbl { Layout.fillWidth: true; text: qsTr("Contorno") }
        AppSwitch { checked: !!sp.current && sp.current.stroke; onToggled: sp.set("stroke", checked); Accessible.name: qsTr("Contorno") }
    }
    Swatches { visible: !sp.isLine && !!sp.current && sp.current.stroke; current: sp.current ? sp.current.strokeColor : ""; onPicked: (c) => sp.set("strokeColor", c) }
    RowLayout {
        Layout.fillWidth: true
        visible: !sp.isLine && !!sp.current && sp.current.stroke
        Lbl { Layout.fillWidth: true; text: qsTr("Degradado del trazo") }
        Repeater {
            model: [["none", qsTr("Plano")], ["linear", qsTr("Lineal")], ["radial", qsTr("Radial")]]
            ChoiceChip {
                required property var modelData
                text: modelData[1]
                current: sp.gradKind("stroke") === modelData[0]
                onClicked: sp.setGradientKind("stroke", modelData[0])
            }
        }
    }
    GradientEditor { which: "stroke" }
    Slide { visible: sp.isLine || (!!sp.current && sp.current.stroke) || (!!sp.current && sp.current.draw !== "none"); label: qsTr("Grosor"); key: "strokeWidth"; value: sp.current ? sp.current.strokeWidth : 10; from: 1; to: 60; step: 1; suffix: " px" }

    // Estilo avanzado de trazo AE (Cap, Join, Guiones, Taper y Ondulación)
    readonly property bool hasVisibleStroke: sp.isLine || (!!sp.current && (sp.current.stroke || sp.current.draw !== "none" || sp.current.trim))
    RowLayout {
        Layout.fillWidth: true
        visible: sp.hasVisibleStroke
        Lbl { Layout.fillWidth: true; text: qsTr("Punta") }
        Repeater {
            model: [["round", qsTr("Redonda")], ["butt", qsTr("Plana")], ["square", qsTr("Cuadrada")]]
            ChoiceChip { required property var modelData; text: modelData[1]; current: (sp.current ? (sp.current.strokeCap || "round") : "round") === modelData[0]; onClicked: sp.set("strokeCap", modelData[0]) }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: sp.hasVisibleStroke
        Lbl { Layout.fillWidth: true; text: qsTr("Unión") }
        Repeater {
            model: [["round", qsTr("Redonda")], ["miter", qsTr("Inglete")], ["bevel", qsTr("Bisel")]]
            ChoiceChip { required property var modelData; text: modelData[1]; current: (sp.current ? (sp.current.strokeJoin || "round") : "round") === modelData[0]; onClicked: sp.set("strokeJoin", modelData[0]) }
        }
    }
    Slide { visible: sp.hasVisibleStroke && !!sp.current && sp.current.strokeJoin === "miter"; label: qsTr("Inglete"); key: "miterLimit"; value: sp.current && sp.current.miterLimit ? sp.current.miterLimit : 4; from: 1; to: 20; step: 0.5 }
    ChoiceChip {
        visible: sp.hasVisibleStroke
        Layout.fillWidth: true
        text: sp.showAdvancedStroke ? qsTr("▾ Ocultar guiones, Taper y Wave") : qsTr("▸ Guiones, Taper y Ondulación (AE)")
        current: sp.showAdvancedStroke || (!!sp.current && (sp.current.dashLength > 0 || sp.current.taperStartLength > 0 || sp.current.taperEndLength > 0 || sp.current.waveAmount > 0))
        onClicked: sp.showAdvancedStroke = !sp.showAdvancedStroke
    }
    ColumnLayout {
        visible: sp.hasVisibleStroke && (sp.showAdvancedStroke || (!!sp.current && (sp.current.dashLength > 0 || sp.current.taperStartLength > 0 || sp.current.taperEndLength > 0 || sp.current.waveAmount > 0)))
        Layout.fillWidth: true
        spacing: Theme.s1
        Slide { label: qsTr("Guion"); key: "dashLength"; value: sp.current ? (sp.current.dashLength || 0) : 0; from: 0; to: 120; step: 1; suffix: " px" }
        Slide { visible: !!sp.current && sp.current.dashLength > 0; label: qsTr("Hueco"); key: "dashGap"; value: sp.current ? (sp.current.dashGap || 0) : 0; from: 0; to: 120; step: 1; suffix: " px" }
        Slide { visible: !!sp.current && sp.current.dashLength > 0; label: qsTr("Fase"); key: "dashOffset"; value: sp.current ? (sp.current.dashOffset || 0) : 0; from: -200; to: 200; step: 1; suffix: " px" }
        Slide { label: qsTr("Taper inicio"); key: "taperStartLength"; value: sp.current ? (sp.current.taperStartLength || 0) : 0; from: 0; to: 100; step: 1; suffix: " %" }
        Slide { visible: !!sp.current && sp.current.taperStartLength > 0; label: qsTr("Ancho inicio"); key: "taperStartWidth"; value: sp.current ? (sp.current.taperStartWidth || 0) : 0; from: 0; to: 100; step: 1; suffix: " %" }
        Slide { label: qsTr("Taper fin"); key: "taperEndLength"; value: sp.current ? (sp.current.taperEndLength || 0) : 0; from: 0; to: 100; step: 1; suffix: " %" }
        Slide { visible: !!sp.current && sp.current.taperEndLength > 0; label: qsTr("Ancho fin"); key: "taperEndWidth"; value: sp.current ? (sp.current.taperEndWidth || 0) : 0; from: 0; to: 100; step: 1; suffix: " %" }
        Slide { label: qsTr("Onda"); key: "waveAmount"; value: sp.current ? (sp.current.waveAmount || 0) : 0; from: 0; to: 100; step: 1; suffix: " %" }
        Slide { visible: !!sp.current && sp.current.waveAmount > 0; label: qsTr("Long. onda"); key: "waveLength"; value: sp.current && sp.current.waveLength ? sp.current.waveLength : 60; from: 10; to: 300; step: 1; suffix: " px" }
        Slide { visible: !!sp.current && sp.current.waveAmount > 0; label: qsTr("Fase onda"); key: "wavePhase"; value: sp.current ? (sp.current.wavePhase || 0) : 0; from: -360; to: 360; step: 1; suffix: "°" }
    }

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
    PropertyRow {
        visible: !!sp.current && sp.current.trim
        label: qsTr("Inicio")
        clipId: sp.clipId
        prop: sp.trimPropKey("start")
        pdata: sp.trimPropData("start", sp.current ? sp.current.trimStart : 0)
        min: 0; max: 1; factor: 100; stepSize: 1; decimals: 0; unit: " %"
    }
    PropertyRow {
        visible: !!sp.current && sp.current.trim
        label: qsTr("Fin")
        clipId: sp.clipId
        prop: sp.trimPropKey("end")
        pdata: sp.trimPropData("end", sp.current ? sp.current.trimEnd : 1)
        min: 0; max: 1; factor: 100; stepSize: 1; decimals: 0; unit: " %"
    }
    PropertyRow {
        visible: !!sp.current && sp.current.trim
        label: qsTr("Giro")
        clipId: sp.clipId
        prop: sp.trimPropKey("offset")
        pdata: sp.trimPropData("offset", sp.current ? sp.current.trimOffset : 0)
        min: -180; max: 180; factor: 1; stepSize: 1; decimals: 0; unit: "°"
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
