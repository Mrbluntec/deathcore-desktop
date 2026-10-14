import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Animación del clip, al estilo del navegador de "presets" de After Effects:
//   · Estilos: combinaciones listas (entrada + continuo + salida + tiempos).
//   · Cronograma: la vida del clip con la entrada, el bucle y la salida; las
//     asas se arrastran para cambiar las duraciones (un paso de deshacer).
//   · Pestañas Entrada / Continuo / Salida con tarjetas que MUESTRAN el
//     movimiento: al pasar el ratón (y la elegida) se reproduce en miniatura
//     con las mismas curvas que el motor; quietas enseñan un "fantasma" del
//     punto de partida para leer la dirección sin moverse.
// Todo genera keyframes reales: se ven como rombos y se pueden retocar.
ColumnLayout {
    id: ap
    objectName: "animPanel"
    property int clipId: 0
    property var clip: null
    property var anim: null          // {animIn, animOut, inDur, outDur, loop, loopAmt}
    property bool isText: false
    property string tab: "in"        // in · loop · out
    spacing: Theme.s3

    readonly property real clipSec: clip ? Math.max(0.1, clip.duration / 1e6) : 3
    readonly property real maxDur: Math.max(0.1, Math.min(5, clipSec * 0.45))
    readonly property string sample: {
        if (!isText || !clip || !clip.text) return ""
        const t = clip.text.text.split("\n")[0].trim()
        return t.length > 0 ? t : "Aa"
    }

    // ── catálogo (dur = duración recomendada al elegirlo: entra > sale) ──
    readonly property var ins: [
        { id: "none", name: qsTr("Ninguna") },
        { id: "fade", name: qsTr("Aparecer"), dur: 0.5 },
        { id: "rise", name: qsTr("Elevar"), dur: 0.7 },
        { id: "pop", name: qsTr("Rebote"), dur: 0.5 },
        { id: "stamp", name: qsTr("Sello"), dur: 0.4 },
        { id: "elastic", name: qsTr("Muelle"), dur: 0.8 },
        { id: "slide_up", name: qsTr("Subir"), dur: 0.5 },
        { id: "slide_down", name: qsTr("Bajar"), dur: 0.5 },
        { id: "slide_left", name: qsTr("Desde la der."), dur: 0.55 },
        { id: "slide_right", name: qsTr("Desde la izq."), dur: 0.55 },
        { id: "zoom", name: qsTr("Zoom"), dur: 0.6 },
        { id: "drop", name: qsTr("Caer"), dur: 0.7 },
        { id: "flip", name: qsTr("Voltear"), dur: 0.55 },
        { id: "spin", name: qsTr("Girar"), dur: 0.7 },
        { id: "typewriter", name: qsTr("Escribir"), dur: 1.2, text: true }
    ]
    readonly property var outs: [
        { id: "none", name: qsTr("Ninguna") },
        { id: "fade", name: qsTr("Desvanecer"), dur: 0.4 },
        { id: "rise", name: qsTr("Elevar"), dur: 0.45 },
        { id: "pop", name: qsTr("Encoger"), dur: 0.35 },
        { id: "slide_up", name: qsTr("Subir"), dur: 0.4 },
        { id: "slide_down", name: qsTr("Bajar"), dur: 0.4 },
        { id: "slide_left", name: qsTr("A la izq."), dur: 0.4 },
        { id: "slide_right", name: qsTr("A la der."), dur: 0.4 },
        { id: "zoom", name: qsTr("Zoom"), dur: 0.35 },
        { id: "drop", name: qsTr("Caer"), dur: 0.45 },
        { id: "flip", name: qsTr("Voltear"), dur: 0.4 },
        { id: "spin", name: qsTr("Girar"), dur: 0.5 },
        { id: "typewriter", name: qsTr("Borrar"), dur: 0.8, text: true }
    ]
    readonly property var loops: [
        { id: "none", name: qsTr("Ninguno") },
        { id: "float", name: qsTr("Flotar") },
        { id: "breathe", name: qsTr("Respirar") },
        { id: "pulse", name: qsTr("Latido") },
        { id: "swing", name: qsTr("Péndulo") },
        { id: "wiggle", name: qsTr("Temblor") },
        { id: "kenburns", name: qsTr("Ken Burns") },
        { id: "spin", name: qsTr("Rotar") }
    ]
    // Estilos completos, pensados por personalidad de movimiento.
    readonly property var styles: [
        { name: qsTr("Comercial"), tint: "#34e5a0", m: { animIn: "pop", inDur: 0.5, loop: "pulse", loopAmt: 0.5, animOut: "pop", outDur: 0.35 } },
        { name: qsTr("Elegante"), tint: "#b9a0ff", m: { animIn: "rise", inDur: 0.8, loop: "float", loopAmt: 0.6, animOut: "fade", outDur: 0.6 } },
        { name: qsTr("Impacto"), tint: "#ff5a6e", m: { animIn: "stamp", inDur: 0.35, loop: "wiggle", loopAmt: 0.6, animOut: "zoom", outDur: 0.3 } },
        { name: qsTr("Precio"), tint: "#ffb547", m: { animIn: "elastic", inDur: 0.75, loop: "pulse", loopAmt: 1, animOut: "drop", outDur: 0.4 } },
        { name: qsTr("Historia"), tint: "#5ab4ff", m: { animIn: "slide_right", inDur: 0.5, loop: "kenburns", loopAmt: 1, animOut: "slide_left", outDur: 0.4 } },
        { name: qsTr("Máquina"), tint: "#f3f4f8", text: true, m: { animIn: "typewriter", inDur: 1.2, loop: "none", animOut: "fade", outDur: 0.4 } }
    ]
    function nameOf(list, id) { for (const x of list) if (x.id === id) return x.name; return id }
    function set(m) { Studio.setClipAnimation(ap.clipId, m) }
    function setOne(k, v) { const m = {}; m[k] = v; set(m) }
    function pick(group, item) {
        const m = {}
        if (group === "in") { m.animIn = item.id; if (item.dur) m.inDur = Math.min(item.dur, maxDur) }
        else if (group === "out") { m.animOut = item.id; if (item.dur) m.outDur = Math.min(item.dur, maxDur) }
        else m.loop = item.id
        set(m)
    }
    function isStyle(st) {
        if (!anim) return false
        return anim.animIn === st.m.animIn && anim.animOut === st.m.animOut && anim.loop === st.m.loop
    }

    // ── el mismo movimiento que applyAnimation (text_render.cpp) ──────────
    // Devuelve la pose relativa a la de reposo: x/y en fracción del lienzo,
    // escala, giro en grados, opacidad y fracción revelada (Escribir).
    function clamp01(v) { return Math.max(0, Math.min(1, v)) }
    function poseIn(id, f) {
        const E = Project.ease, o = clamp01(f), eo = E(4, f)
        switch (id) {
        case "fade": return { o: o }
        case "rise": return { y: 0.05 * (1 - eo), s: 0.94 + 0.06 * eo, o: clamp01(f / 0.7) }
        case "pop": return { s: 0.3 + 0.7 * E(5, f), o: clamp01(f / 0.4) }
        case "stamp": return { s: 2.2 - 1.2 * E(5, f), o: clamp01(f / 0.3) }
        case "elastic": return { s: 0.2 + 0.8 * E(6, f), o: clamp01(f / 0.25) }
        case "slide_up": return { y: 0.14 * (1 - eo), o: o }
        case "slide_down": return { y: -0.14 * (1 - eo), o: o }
        case "slide_left": return { x: 0.3 * (1 - eo), o: o }
        case "slide_right": return { x: -0.3 * (1 - eo), o: o }
        case "zoom": return { s: 1.4 - 0.4 * eo, o: o }
        case "drop": return { y: -0.35 * (1 - E(7, f)), o: clamp01(f / 0.25) }
        case "flip": return { sx: 0.02 + 0.98 * E(5, f), o: clamp01(f / 0.3) }
        case "spin": return { r: -180 * (1 - eo), s: 0.2 + 0.8 * eo, o: o }
        case "typewriter": return { rev: f }
        default: return {}
        }
    }
    function poseOut(id, f) {
        const E = Project.ease, ei = E(3, f), o = 1 - ei
        switch (id) {
        case "fade": return { o: o }
        case "rise": return { y: -0.05 * ei, s: 1 - 0.04 * ei, o: o }
        case "pop": case "elastic": return { s: 1 - 0.8 * ei, o: f < 0.5 ? 1 : 1 - E(3, (f - 0.5) / 0.5) }
        case "slide_up": return { y: -0.14 * ei, o: o }
        case "slide_down": return { y: 0.14 * ei, o: o }
        case "slide_left": return { x: -0.3 * ei, o: o }
        case "slide_right": return { x: 0.3 * ei, o: o }
        case "zoom": return { s: 1 + 0.4 * ei, o: o }
        case "drop": return { y: 0.4 * ei, o: o }
        case "flip": return { sx: 1 - 0.98 * ei, o: f < 0.6 ? 1 : 1 - E(3, (f - 0.6) / 0.4) }
        case "spin": return { r: 180 * ei, s: 1 - 0.8 * ei, o: o }
        case "typewriter": return { rev: 1 - f }
        default: return {}
        }
    }
    // τ en segundos; en las miniaturas se exagera la amplitud (×2,5) para
    // que un temblor de 2 % del lienzo se lea en 90 px.
    function poseLoop(id, tau, amt) {
        const g = 2.5 * amt, sin2 = v => Math.pow(Math.sin(v), 2)
        switch (id) {
        case "wiggle": return { x: 0.02 * g * Math.sin(tau * 11) * Math.cos(tau * 7), y: 0.02 * g * Math.sin(tau * 13 + 1), r: 1.4 * g * Math.sin(tau * 9) }
        case "pulse": return { s: 1 + 0.06 * g * sin2(Math.PI * tau * 2) }
        case "float": return { y: -0.02 * g * sin2(Math.PI * tau / 2) }
        case "breathe": { const k = sin2(Math.PI * tau / 2.4); return { s: 1 + 0.025 * g * k, o: 1 - 0.12 * Math.min(amt, 2) * k } }
        case "swing": return { r: 3.4 * g * Math.sin(Math.PI * tau / 0.6) }
        case "kenburns": { const k = (tau % 3) / 3; return { s: 1 + 0.12 * g * k, x: -0.04 * g * k } }
        case "spin": return { r: 90 * amt * tau }
        default: return {}
        }
    }

    // Reloj común de todas las miniaturas (un solo temporizador): ciclo de
    // 2,4 s. Solo corre con el panel a la vista.
    readonly property real cycle: 2.4
    property real clock: 0
    NumberAnimation on clock {
        from: 0; to: 1; duration: ap.cycle * 1000
        loops: Animation.Infinite
        running: ap.visible && ap.clipId > 0
    }
    function liveFor(group, id, amt) {
        const t = clock * cycle
        if (group === "loop") return poseLoop(id, t, amt)
        const isCur = !!anim && (group === "in" ? anim.animIn : anim.animOut) === id
        const d = Math.min(1.6, isCur ? (group === "in" ? anim.inDur : anim.outDur) : (group === "in" ? 0.6 : 0.45))
        if (group === "in") return t < 0.25 ? { o: 0, rev: 0 } : poseIn(id, clamp01((t - 0.25) / d))
        const s0 = cycle - 0.35 - d
        return t > cycle - 0.35 ? { o: 0, rev: 0 } : poseOut(id, clamp01((t - s0) / d))
    }
    // Estela "piel de cebolla" (como el trazado de movimiento de AE): dos
    // poses del recorrido, la más lejana más tenue.
    function ghostFor(group, id, k) {
        if (group === "in") return poseIn(id, k === 0 ? 0.02 : 0.3)
        if (group === "out") return poseOut(id, k === 0 ? 0.98 : 0.7)
        return poseLoop(id, k === 0 ? 0.2 : 0.45, 1.4)
    }

    // Miniatura: escenario oscuro con el título (o una capa) en pose.
    component Glyph: Item {
        id: gl
        property var pose: ({})
        property bool ghost: false
        property real ghostAlpha: 0.28
        property string label: ""
        width: parent.width; height: parent.height
        readonly property real sc: pose.s === undefined ? 1 : pose.s
        // el fantasma ignora la opacidad de la pose: es la estela del recorrido
        opacity: ghost ? ghostAlpha : (pose.o === undefined ? 1 : Math.max(0, Math.min(1, pose.o)))
        Item {
            id: body
            x: gl.width / 2 - width / 2 + (gl.pose.x || 0) * gl.width
            y: gl.height / 2 - height / 2 + (gl.pose.y || 0) * gl.height
            width: gl.label ? Math.min(gl.width - 10, word.implicitWidth) : 30
            height: gl.label ? word.implicitHeight : 18
            rotation: gl.pose.r || 0
            transform: Scale {
                origin.x: body.width / 2; origin.y: body.height / 2
                xScale: gl.sc * (gl.pose.sx === undefined ? 1 : gl.pose.sx); yScale: gl.sc
            }
            Text {
                id: word
                visible: gl.label.length > 0
                width: parent.width
                clip: true
                text: gl.label
                elide: Text.ElideNone
                color: gl.ghost ? Theme.text2 : Theme.text1
                font { family: Theme.sans; pixelSize: gl.label.length > 3 ? 13 : 18; weight: Font.ExtraBold }
                // Escribir: se recorta a la fracción revelada, letra a letra
                readonly property real rev: gl.pose.rev === undefined ? 1 : gl.pose.rev
                Rectangle {
                    visible: word.rev < 1 && word.rev > 0 && !gl.ghost
                    x: Math.min(parent.width - 2, word.implicitWidth * Math.floor(word.rev * word.text.length) / Math.max(1, word.text.length))
                    y: 2; width: 2; height: parent.height - 4
                    color: Theme.interactive
                }
            }
            Rectangle {   // máscara de "Escribir": tapa lo aún no escrito
                visible: gl.label.length > 0 && word.rev < 1
                x: word.implicitWidth * Math.floor(word.rev * word.text.length) / Math.max(1, word.text.length) + 2
                width: Math.max(0, body.width - x + 2); height: body.height
                color: Theme.ink
            }
            Rectangle {   // capa (video, imagen, comp): una tarjeta con brillo
                visible: gl.label.length === 0
                anchors.fill: parent
                radius: 4
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: gl.ghost ? Theme.surface3 : "#6d47e0" }
                    GradientStop { position: 1; color: gl.ghost ? Theme.surface3 : "#34e5a0" }
                }
                Rectangle { x: 4; y: 4; width: 8; height: 8; radius: 4; color: Qt.rgba(1, 1, 1, 0.7); visible: !gl.ghost }
            }
        }
    }

    component PresetCard: AbstractButton {
        id: card
        property var item
        property string group
        readonly property bool current: !!ap.anim && (group === "in" ? ap.anim.animIn : group === "out" ? ap.anim.animOut : ap.anim.loop) === item.id
        readonly property bool live: (hovered || current || visualFocus) && item.id !== "none"
        Layout.fillWidth: true
        Layout.preferredWidth: 10
        implicitHeight: 70
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: item.name
        Accessible.checked: current
        onClicked: ap.pick(group, item)
        contentItem: ColumnLayout {
            spacing: 4
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                radius: 5
                color: Theme.ink
                clip: true
                border { width: 1; color: Qt.rgba(1, 1, 1, 0.05) }
                // guías del área segura, como en el visor
                Rectangle { anchors.centerIn: parent; width: parent.width * 0.8; height: parent.height * 0.7; color: "transparent"; border { width: 1; color: Qt.rgba(1, 1, 1, 0.04) } }
                Text {
                    visible: card.item.id === "none"
                    anchors.centerIn: parent
                    text: "⦸"
                    color: card.current ? Theme.interactive : Theme.text4
                    font { family: Theme.sans; pixelSize: 18 }
                }
                readonly property string glyphText: !ap.isText ? "" : card.item.id === "typewriter" ? ap.sample.slice(0, 7) : "Aa"
                Repeater {
                    model: card.item.id !== "none" && !card.live && card.item.id !== "typewriter" ? 2 : 0
                    Glyph {
                        required property int index
                        ghost: true
                        ghostAlpha: index === 0 ? 0.12 : 0.26
                        label: parent.glyphText
                        pose: ap.ghostFor(card.group, card.item.id, index)
                    }
                }
                Glyph {
                    visible: card.item.id !== "none"
                    label: parent.glyphText
                    pose: card.live ? ap.liveFor(card.group, card.item.id, ap.anim ? Math.max(0.5, ap.anim.loopAmt) : 1)
                                    : card.item.id === "typewriter" ? ({ rev: 0.6 }) : ({})
                }
            }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: card.item.name
                color: card.current ? Theme.interactive : (card.hovered ? Theme.text1 : Theme.text2)
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: card.current ? Font.Bold : Font.DemiBold }
            }
        }
        background: Rectangle {
            radius: Theme.radiusControl + 2
            color: card.current ? Theme.interactiveTint : (card.hovered ? Theme.surface2 : "transparent")
            border.width: card.current || card.visualFocus ? 2 : 1
            border.color: card.current || card.visualFocus ? Theme.interactive : Theme.line
            Behavior on color { ColorAnimation { duration: 120 } }
        }
        padding: 4
    }

    // asas del cronograma
    component Handle: Rectangle {
        id: hd
        property bool isIn: true
        property color tint: Theme.interactive
        y: track.y - 3
        width: 10; height: track.height + 6
        radius: 3
        color: hm.pressed || hm.containsMouse ? tint : Theme.text1
        border { width: 2; color: Theme.ink }
        Rectangle { anchors.centerIn: parent; width: 2; height: 10; radius: 1; color: Theme.ink }
        MouseArea {
            id: hm
            anchors.fill: parent
            anchors.margins: -4
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            preventStealing: true
            property real lastSent: -1
            onPressed: { Studio.beginGesture(); lastSent = -1 }
            onPositionChanged: (m) => {
                if (!pressed) return
                const px = hd.mapToItem(track, m.x, 0).x
                let sec = (hd.isIn ? px : track.width - px) / track.width * ap.clipSec
                sec = Math.round(Math.max(0.1, Math.min(ap.maxDur, sec)) * 20) / 20     // pasos de 0,05 s
                if (hd.isIn) tlBar.dragIn = sec; else tlBar.dragOut = sec
                if (sec !== lastSent) { lastSent = sec; ap.setOne(hd.isIn ? "inDur" : "outDur", sec) }
            }
            onReleased: { Studio.endGesture(true); tlBar.dragIn = -1; tlBar.dragOut = -1 }
            onCanceled: { Studio.endGesture(false); tlBar.dragIn = -1; tlBar.dragOut = -1 }
        }
    }

    component Label2: Text { color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }

    // ── 1 · Estilos rápidos ───────────────────────────────────────────
    RowLayout {
        Layout.fillWidth: true
        Label2 { Layout.fillWidth: true; text: qsTr("Estilos") }
        Text { text: qsTr("entrada · bucle · salida en un clic"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
    }
    Flow {
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: ap.styles.filter(s => !s.text || ap.isText)
            AbstractButton {
                id: stl
                required property var modelData
                readonly property bool on: ap.isStyle(modelData)
                implicitHeight: 28
                implicitWidth: stlRow.implicitWidth + 20
                focusPolicy: Qt.StrongFocus
                Accessible.name: qsTr("Estilo %1").arg(modelData.name)
                onClicked: { const m = Object.assign({}, modelData.m); m.inDur = Math.min(m.inDur, ap.maxDur); m.outDur = Math.min(m.outDur, ap.maxDur); ap.set(m) }
                ToolTip.visible: hovered
                ToolTip.delay: 400
                ToolTip.text: qsTr("%1 → %2 → %3").arg(ap.nameOf(ap.ins, modelData.m.animIn)).arg(ap.nameOf(ap.loops, modelData.m.loop)).arg(ap.nameOf(ap.outs, modelData.m.animOut))
                contentItem: Row {
                    id: stlRow
                    spacing: 6
                    Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 8; height: 8; radius: 4; color: stl.modelData.tint }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: stl.modelData.name; color: stl.on ? Theme.ink : Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold } }
                }
                background: Rectangle {
                    radius: 14
                    color: stl.on ? stl.modelData.tint : (stl.hovered ? Theme.surface3 : Theme.surface2)
                    border { width: stl.visualFocus ? 2 : 1; color: stl.visualFocus ? Theme.interactive : Theme.lineStrong }
                }
            }
        }
    }

    // ── 2 · Cronograma del clip ───────────────────────────────────────
    Item {
        id: tlBar
        Layout.fillWidth: true
        Layout.preferredHeight: 52
        readonly property real inSec: ap.anim && ap.anim.animIn !== "none" ? Math.min(dragIn >= 0 ? dragIn : ap.anim.inDur, ap.maxDur) : 0
        readonly property real outSec: ap.anim && ap.anim.animOut !== "none" ? Math.min(dragOut >= 0 ? dragOut : ap.anim.outDur, ap.maxDur) : 0
        property real dragIn: -1
        property real dragOut: -1
        readonly property real wIn: inSec / ap.clipSec * track.width
        readonly property real wOut: outSec / ap.clipSec * track.width
        Accessible.role: Accessible.Graphic
        Accessible.name: qsTr("Cronograma: entrada %1 s, salida %2 s, clip %3 s").arg(inSec.toFixed(2)).arg(outSec.toFixed(2)).arg(ap.clipSec.toFixed(2))

        Rectangle {
            id: track
            x: 0; y: 16
            width: parent.width; height: 24
            radius: 5
            color: Theme.surface2
            border { width: 1; color: Theme.line }
            clip: true
            // bucle: rayado en el tramo intermedio
            Canvas {
                id: hatch
                visible: !!ap.anim && ap.anim.loop !== "none"
                x: tlBar.wIn; width: Math.max(0, track.width - tlBar.wIn - tlBar.wOut); height: parent.height
                onWidthChanged: requestPaint()
                onVisibleChanged: requestPaint()
                onPaint: {
                    const c = getContext("2d"); c.reset()
                    c.strokeStyle = "rgba(139,92,246,0.35)"; c.lineWidth = 1.5
                    for (let x = -height; x < width; x += 7) { c.beginPath(); c.moveTo(x, height); c.lineTo(x + height, 0); c.stroke() }
                }
            }
            Rectangle {   // entrada
                width: tlBar.wIn; height: parent.height
                radius: 5
                color: Qt.rgba(52 / 255, 229 / 255, 160 / 255, 0.28)
                Rectangle { anchors.right: parent.right; width: 5; height: parent.height; color: parent.color }
            }
            Rectangle {   // salida
                x: track.width - width
                width: tlBar.wOut; height: parent.height
                radius: 5
                color: Qt.rgba(255 / 255, 90 / 255, 110 / 255, 0.26)
                Rectangle { width: 5; height: parent.height; color: parent.color }
            }
            Text {
                visible: tlBar.wIn > 44
                x: 6; anchors.verticalCenter: parent.verticalCenter
                text: tlBar.inSec.toFixed(2) + " s"
                color: Theme.interactive; font { family: Theme.mono; pixelSize: 10 }
            }
            Text {
                visible: tlBar.wOut > 44
                x: track.width - tlBar.wOut + 6; anchors.verticalCenter: parent.verticalCenter
                text: tlBar.outSec.toFixed(2) + " s"
                color: "#ff9aa8"; font { family: Theme.mono; pixelSize: 10 }
            }
            Text {
                visible: !!ap.anim && ap.anim.loop !== "none" && track.width - tlBar.wIn - tlBar.wOut > 70
                x: tlBar.wIn + (track.width - tlBar.wIn - tlBar.wOut - width) / 2
                anchors.verticalCenter: parent.verticalCenter
                text: ap.anim ? ap.nameOf(ap.loops, ap.anim.loop) : ""
                color: "#c9b2ff"; font { family: Theme.sans; pixelSize: 10; weight: Font.Bold }
            }
            // cabezal, si cae dentro del clip
            Rectangle {
                readonly property real rel: ap.clip ? (Studio.position - ap.clip.start) / Math.max(1, ap.clip.duration) : -1
                visible: rel >= 0 && rel <= 1
                x: rel * track.width - 1
                width: 2; height: parent.height
                color: Theme.text1
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: (m) => { if (ap.clip) Studio.seek(ap.clip.start + m.x / track.width * ap.clip.duration) }
            }
        }
        // etiquetas de arriba
        Text { x: 0; y: 0; text: qsTr("Entrada"); color: tlBar.inSec > 0 ? Theme.interactive : Theme.text4; font { family: Theme.sans; pixelSize: 10; weight: Font.Bold } }
        Text { anchors.horizontalCenter: parent.horizontalCenter; y: 0; text: qsTr("clip · %1 s").arg(ap.clipSec.toFixed(2)); color: Theme.text3; font { family: Theme.mono; pixelSize: 10 } }
        Text { anchors.right: parent.right; y: 0; text: qsTr("Salida"); color: tlBar.outSec > 0 ? "#ff9aa8" : Theme.text4; font { family: Theme.sans; pixelSize: 10; weight: Font.Bold } }
        Text {
            y: 42; x: 0
            text: tlBar.dragIn >= 0 || tlBar.dragOut >= 0 ? qsTr("Suelte para aplicar") : qsTr("Arrastre las asas para cambiar los tiempos")
            color: Theme.text4; font { family: Theme.sans; pixelSize: 10 }
        }

        Handle { visible: tlBar.inSec > 0; isIn: true; tint: Theme.interactive; x: tlBar.wIn - width / 2 }
        Handle { visible: tlBar.outSec > 0; isIn: false; tint: "#ff5a6e"; x: track.width - tlBar.wOut - width / 2 }
    }

    // ── 3 · Pestañas con las tarjetas ─────────────────────────────────
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 44
        radius: Theme.radiusControl + 2
        color: Theme.surface1
        border { width: 1; color: Theme.line }
        RowLayout {
            anchors.fill: parent
            anchors.margins: 3
            spacing: 3
            Repeater {
                model: [
                    { k: "in", t: qsTr("Entrada"), v: ap.anim ? ap.nameOf(ap.ins, ap.anim.animIn) : "", on: !!ap.anim && ap.anim.animIn !== "none", c: Theme.interactive },
                    { k: "loop", t: qsTr("Continuo"), v: ap.anim ? ap.nameOf(ap.loops, ap.anim.loop) : "", on: !!ap.anim && ap.anim.loop !== "none", c: "#b9a0ff" },
                    { k: "out", t: qsTr("Salida"), v: ap.anim ? ap.nameOf(ap.outs, ap.anim.animOut) : "", on: !!ap.anim && ap.anim.animOut !== "none", c: "#ff7a8a" }
                ]
                AbstractButton {
                    id: tb
                    required property var modelData
                    readonly property bool sel: ap.tab === modelData.k
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 10
                    focusPolicy: Qt.StrongFocus
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.t + ": " + modelData.v
                    onClicked: ap.tab = modelData.k
                    contentItem: Item {   // centrado vertical (una Column directa queda pegada arriba)
                        implicitWidth: tabCol.implicitWidth
                        implicitHeight: tabCol.implicitHeight
                        Column {
                            id: tabCol
                            anchors.centerIn: parent
                            spacing: 1
                            Row {
                                anchors.horizontalCenter: parent.horizontalCenter
                                spacing: 5
                                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 6; height: 6; radius: 3; color: tb.modelData.on ? tb.modelData.c : Theme.text4 }
                                Text { text: tb.modelData.t; color: tb.sel ? Theme.text1 : Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold } }
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: tb.width - 8
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                                text: tb.modelData.v
                                color: tb.modelData.on ? tb.modelData.c : Theme.text4
                                font { family: Theme.sans; pixelSize: 10 }
                            }
                            }
                    }
                    background: Rectangle {
                        radius: Theme.radiusControl
                        color: tb.sel ? Theme.surface3 : (tb.hovered ? Theme.surface2 : "transparent")
                        border { width: tb.visualFocus ? 2 : 0; color: Theme.interactive }
                        Behavior on color { ColorAnimation { duration: 120 } }
                    }
                }
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: 3
        columnSpacing: 6
        rowSpacing: 6
        Repeater {
            model: (ap.tab === "in" ? ap.ins : ap.tab === "out" ? ap.outs : ap.loops).filter(x => !x.text || ap.isText)
            PresetCard {
                required property var modelData
                item: modelData
                group: ap.tab
            }
        }
    }

    // duración / intensidad del grupo visible (también con teclado)
    RowLayout {
        Layout.fillWidth: true
        visible: !!ap.anim && (ap.tab === "in" ? ap.anim.animIn : ap.tab === "out" ? ap.anim.animOut : ap.anim.loop) !== "none"
        Text {
            Layout.preferredWidth: 70
            text: ap.tab === "loop" ? qsTr("Intensidad") : qsTr("Duración")
            color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Slider {
            id: amount
            Layout.fillWidth: true
            readonly property real cur: !ap.anim ? 0 : ap.tab === "in" ? ap.anim.inDur : ap.tab === "out" ? ap.anim.outDur : ap.anim.loopAmt
            from: ap.tab === "loop" ? 0.25 : 0.1
            to: ap.tab === "loop" ? 3 : ap.maxDur
            stepSize: 0.05
            value: cur
            onMoved: {}
            onPressedChanged: if (!pressed) ap.setOne(ap.tab === "in" ? "inDur" : ap.tab === "out" ? "outDur" : "loopAmt", value)
            Keys.onReleased: (e) => { if (e.key === Qt.Key_Left || e.key === Qt.Key_Right) ap.setOne(ap.tab === "in" ? "inDur" : ap.tab === "out" ? "outDur" : "loopAmt", value) }
            Accessible.name: ap.tab === "loop" ? qsTr("Intensidad del movimiento continuo") : qsTr("Duración de la animación")
            background: Rectangle {
                x: amount.leftPadding; y: amount.topPadding + amount.availableHeight / 2 - 2
                width: amount.availableWidth; height: 4; radius: 2; color: Theme.surface3
                Rectangle {
                    width: amount.visualPosition * parent.width; height: 4; radius: 2
                    color: ap.tab === "in" ? Theme.interactive : ap.tab === "out" ? "#ff7a8a" : "#b9a0ff"
                }
            }
            handle: Rectangle {
                x: amount.leftPadding + amount.visualPosition * (amount.availableWidth - width)
                y: amount.topPadding + amount.availableHeight / 2 - 7
                width: 14; height: 14; radius: 7; color: Theme.text1
                border { width: amount.visualFocus ? 2 : 0; color: Theme.interactive }
            }
        }
        Text {
            Layout.preferredWidth: 46
            horizontalAlignment: Text.AlignRight
            text: ap.tab === "loop" ? "×" + amount.value.toFixed(2) : amount.value.toFixed(2) + " s"
            color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta }
        }
    }

    // ── 4 · Ver y quitar ──────────────────────────────────────────────
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        AbstractButton {
            id: playBtn
            Layout.fillWidth: true
            implicitHeight: 32
            enabled: !!ap.clip
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Ver la animación del clip")
            onClicked: { Studio.seek(ap.clip.start); Studio.setPlaying(true); stopper.armed = true }
            contentItem: Row {
                spacing: 8
                anchors.centerIn: parent
                Text { text: "▶"; color: Theme.ink; font { family: Theme.sans; pixelSize: 11 } anchors.verticalCenter: parent.verticalCenter }
                Text { text: qsTr("Ver animación"); color: Theme.ink; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } anchors.verticalCenter: parent.verticalCenter }
            }
            background: Rectangle {
                radius: Theme.radiusControl
                color: playBtn.pressed ? "#2bc98b" : (playBtn.hovered ? "#4ff0b2" : Theme.interactive)
                border { width: playBtn.visualFocus ? 2 : 0; color: Theme.text1 }
            }
        }
        AbstractButton {
            id: clearBtn
            implicitHeight: 32
            implicitWidth: clearTxt.implicitWidth + 24
            enabled: !!ap.anim && (ap.anim.animIn !== "none" || ap.anim.animOut !== "none" || ap.anim.loop !== "none")
            focusPolicy: Qt.StrongFocus
            onClicked: ap.set({ animIn: "none", animOut: "none", loop: "none" })
            contentItem: Text { id: clearTxt; text: qsTr("Quitar"); horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: clearBtn.enabled ? Theme.text1 : Theme.text4; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }
            background: Rectangle {
                radius: Theme.radiusControl
                color: clearBtn.hovered && clearBtn.enabled ? Theme.surface3 : Theme.surface2
                border { width: clearBtn.visualFocus ? 2 : 1; color: clearBtn.visualFocus ? Theme.interactive : Theme.lineStrong }
            }
        }
    }
    // "Ver animación" se detiene sola al final del clip
    Connections {
        id: stopper
        property bool armed: false
        target: Studio
        function onPositionChanged() {
            if (!stopper.armed || !ap.clip) return
            if (!Studio.playing) { stopper.armed = false; return }
            if (Studio.position >= ap.clip.start + ap.clip.duration - 20000) {
                stopper.armed = false
                Studio.setPlaying(false)
                Studio.seek(ap.clip.start + ap.clip.duration - 40000)
            }
        }
    }
}
