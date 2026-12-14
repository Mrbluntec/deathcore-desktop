import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Gráfica de animación (el Editor de gráficas de After Effects, en pequeño):
// la curva de valor o de velocidad de una propiedad del clip a lo largo de su
// duración. Arrastrar una clave la mueve en el tiempo y en el valor (⇧ = solo
// valor); doble clic en la curva añade una clave; clic derecho en una clave =
// su curva (Easy Ease, Mantener…) o quitarla.
ColumnLayout {
    id: ge
    property var clip: null
    property string prop: "pos_y"
    property bool speedGraph: false
    property bool penMode: false
    spacing: 6

    readonly property var pdata: clip && clip.props ? clip.props[prop === "scale" ? "scale_x" : prop] : null
    readonly property real t0: clip ? clip.start : 0
    readonly property real t1: clip ? clip.start + clip.duration : 1
    readonly property var keys: pdata && pdata.keys ? pdata.keys : []

    // unidades de la interfaz (px, °, %)
    function toUi(v) {
        switch (prop) {
        case "pos_x": return v * Studio.frameWidth / 2
        case "pos_y": return v * Studio.frameHeight / 2
        case "rotation": return v * 180 / Math.PI
        case "pos_z": case "rot_x": case "rot_y": case "rot_z":
        case "m3d_rot_x": case "m3d_rot_y": case "m3d_rot_z": case "m3d_spin":
        case "m3d_light_az": case "m3d_light_el": case "m3d_scale": case "m3d_light_int":
        case "trim_offset":
            return v
        default: return prop.indexOf("trim_") === 0 && prop.endsWith("_offset") ? v : v * 100
        }
    }
    function fromUi(u) {
        switch (prop) {
        case "pos_x": return u * 2 / Studio.frameWidth
        case "pos_y": return u * 2 / Studio.frameHeight
        case "rotation": return u * Math.PI / 180
        case "pos_z": case "rot_x": case "rot_y": case "rot_z":
        case "m3d_rot_x": case "m3d_rot_y": case "m3d_rot_z": case "m3d_spin":
        case "m3d_light_az": case "m3d_light_el": case "m3d_scale": case "m3d_light_int":
        case "trim_offset":
            return u
        default: return prop.indexOf("trim_") === 0 && prop.endsWith("_offset") ? u : u / 100
        }
    }
    readonly property string unit: (prop === "rotation" || prop.indexOf("rot_") >= 0 || prop.indexOf("light_az") >= 0 || prop.indexOf("light_el") >= 0 || prop === "trim_offset" || (prop.indexOf("trim_") === 0 && prop.endsWith("_offset"))) ? "°"
                                 : (prop === "pos_x" || prop === "pos_y" || prop === "pos_z" ? " px"
                                 : (prop === "m3d_scale" ? "×" : " %"))
    function valueAt(t) { return toUi(Project.evaluate(pdata, t)) }
    function speedAt(t) { const h = 1e4; return (valueAt(t + h) - valueAt(t - h)) / (2 * h / 1e6) }   // unidades por segundo

    // rango vertical (con margen) a partir de la curva muestreada
    readonly property var range: {
        Studio.tracks
        if (!pdata) return [0, 1]
        let lo = Infinity, hi = -Infinity
        for (let i = 0; i <= 80; i++) {
            const t = t0 + (t1 - t0) * i / 80
            const v = speedGraph ? speedAt(t) : valueAt(t)
            lo = Math.min(lo, v); hi = Math.max(hi, v)
        }
        if (!isFinite(lo)) return [0, 1]
        if (hi - lo < 1e-6) { lo -= 1; hi += 1 }
        const m = (hi - lo) * 0.12
        return [lo - m, hi + m]
    }
    function xOf(t) { return (t - t0) / Math.max(1, t1 - t0) * plot.width }
    // el chip de volumen solo aparece en clips con audio (video, audio o
    // precomposición); al cambiar a uno sin audio, la gráfica vuelve a una
    // propiedad que exista
    readonly property bool clipHasAudio: !!clip && (clip.kind === "video" || clip.kind === "audio" || clip.kind === "comp")
    onClipHasAudioChanged: if (!clipHasAudio && prop === "volume") prop = "pos_y"
    function tOf(x) { return t0 + Math.max(0, Math.min(1, x / plot.width)) * (t1 - t0) }
    function yOf(u) { return (1 - (u - range[0]) / (range[1] - range[0])) * plot.height }
    function uOf(y) { return range[0] + (1 - y / plot.height) * (range[1] - range[0]) }

    Flow {
        Layout.fillWidth: true
        spacing: 3
        Repeater {
            model: {
                const base = [
                    { p: "pos_x", t: qsTr("X") },
                    { p: "pos_y", t: qsTr("Y") },
                    { p: "scale", t: qsTr("Escala") },
                    { p: "rotation", t: qsTr("Giro") },
                    { p: "opacity", t: qsTr("Opac.") }
                ]
                if (ge.clip && ge.clip.is3D) {
                    base.push({ p: "pos_z", t: qsTr("Z") })
                    base.push({ p: "rot_x", t: qsTr("Rot X") })
                    base.push({ p: "rot_y", t: qsTr("Rot Y") })
                }
                if (ge.clip && ge.clip.kind === "model3d") {
                    base.push({ p: "m3d_rot_x", t: qsTr("3D X") })
                    base.push({ p: "m3d_rot_y", t: qsTr("3D Y") })
                    base.push({ p: "m3d_scale", t: qsTr("3D Esc.") })
                }
                if (ge.clip && ge.clip.kind === "shape") {
                    base.push({ p: "trim_start", t: qsTr("Rec. inicio") })
                    base.push({ p: "trim_end", t: qsTr("Rec. fin") })
                    base.push({ p: "trim_offset", t: qsTr("Rec. giro") })
                }
                if (ge.clipHasAudio) base.push({ p: "volume", t: qsTr("Vol.") })
                return base
            }
            delegate: ChoiceChip {
                required property var modelData
                text: modelData.t
                current: ge.prop === modelData.p
                onClicked: ge.prop = modelData.p
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        ChoiceChip { iconName: "anim"; text: qsTr("Valor"); current: !ge.speedGraph; onClicked: ge.speedGraph = false }
        ChoiceChip { iconName: "clock"; text: qsTr("Velocidad"); current: ge.speedGraph; onClicked: { ge.speedGraph = true; ge.penMode = false } }
        ChoiceChip {
            iconName: "shape"
            text: qsTr("Pluma")
            current: ge.penMode
            onClicked: { ge.penMode = !ge.penMode; if (ge.penMode) ge.speedGraph = false }
            ToolTip.text: qsTr("Haz clic en cualquier punto de la gráfica para añadir claves Easy Ease directamente")
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 170
        radius: Theme.radiusControl
        color: Theme.ink
        border.color: Theme.line
        Item {
            id: plot
            anchors { fill: parent; margins: 8 }
            // cabezal
            Rectangle {
                x: ge.xOf(Studio.position); width: 1; height: parent.height
                visible: Studio.position >= ge.t0 && Studio.position <= ge.t1
                color: Theme.snap; opacity: 0.6
            }
            Canvas {
                id: cv
                anchors.fill: parent
                property var dep: [ge.pdata, ge.range, ge.speedGraph, width, height]
                onDepChanged: requestPaint()
                onPaint: {
                    const g = getContext("2d"); g.reset()
                    g.strokeStyle = "rgba(255,255,255,0.07)"; g.lineWidth = 1
                    for (let i = 1; i < 4; i++) { const y = i * height / 4; g.beginPath(); g.moveTo(0, y); g.lineTo(width, y); g.stroke() }
                    if (!ge.pdata) return
                    g.beginPath()
                    const N = Math.max(40, Math.floor(width))
                    for (let i = 0; i <= N; i++) {
                        const t = ge.t0 + (ge.t1 - ge.t0) * i / N
                        const v = ge.speedGraph ? ge.speedAt(t) : ge.valueAt(t)
                        const x = i / N * width, y = ge.yOf(v)
                        if (i === 0) g.moveTo(x, y); else g.lineTo(x, y)
                    }
                    g.strokeStyle = ge.speedGraph ? "#ffb547" : "#b9a0ff"; g.lineWidth = 2; g.stroke()
                }
            }
            Text { x: 2; y: 0; text: ge.range[1].toFixed(0) + ge.unit + (ge.speedGraph ? "/s" : ""); color: Theme.text4; font { family: Theme.mono; pixelSize: 12 } }
            Text { x: 2; anchors.bottom: parent.bottom; text: ge.range[0].toFixed(0) + ge.unit + (ge.speedGraph ? "/s" : ""); color: Theme.text4; font { family: Theme.mono; pixelSize: 12 } }

            MouseArea {
                anchors.fill: parent
                enabled: !ge.speedGraph && !!ge.clip
                cursorShape: ge.penMode ? Qt.CrossCursor : Qt.ArrowCursor
                onClicked: (m) => {
                    if (!ge.penMode) return
                    const t = ge.tOf(m.x)
                    const v = ge.fromUi(ge.uOf(m.y))
                    Studio.setKeyAt(ge.clip.id, -1, ge.prop, t, v, 2)
                }
                onDoubleClicked: (m) => {
                    if (ge.penMode) return
                    const t = ge.tOf(m.x)
                    Studio.setKeyAt(ge.clip.id, -1, ge.prop, t, Project.evaluate(ge.pdata, t), 2)
                }
            }
            // claves
            Repeater {
                model: ge.keys
                delegate: Rectangle {
                    id: key
                    required property var modelData
                    required property int index
                    readonly property real kt: modelData[0]
                    property real dragT: kt
                    property real dragU: ge.toUi(modelData[1])
                    width: 11; height: 11; rotation: 45
                    x: ge.xOf(ma.pressed ? dragT : kt) - 5.5
                    y: (ge.speedGraph ? ge.yOf(ge.speedAt(kt)) : ge.yOf(ma.pressed ? dragU : ge.toUi(modelData[1]))) - 5.5
                    color: ma.containsMouse || ma.pressed ? Theme.interactive : Theme.text1
                    border { width: 2; color: Theme.ink }
                    MouseArea {
                        id: ma
                        anchors.fill: parent
                        anchors.margins: -5
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        enabled: !ge.speedGraph
                        preventStealing: true
                        property point p0
                        onPressed: (m) => {
                            if (m.button === Qt.RightButton) { keyMenu.at = key.kt; keyMenu.mode = key.modelData[2]; keyMenu.popup(); return }
                            p0 = mapToItem(plot, m.x, m.y)
                            key.dragT = key.kt; key.dragU = ge.toUi(key.modelData[1])
                            Studio.seek(key.kt)
                        }
                        onPositionChanged: (m) => {
                            if (!pressed || m.buttons !== Qt.LeftButton) return
                            const p = mapToItem(plot, m.x, m.y)
                            if (!(m.modifiers & Qt.ShiftModifier)) key.dragT = ge.tOf(p.x)
                            key.dragU = ge.uOf(p.y)
                        }
                        onReleased: (m) => {
                            if (m.button !== Qt.LeftButton) return
                            Studio.editKey(ge.clip.id, ge.prop, key.kt, key.dragT, ge.fromUi(key.dragU), false)
                        }
                    }
                    ToolTip.visible: ma.containsMouse && !ma.pressed
                    ToolTip.text: Studio.timecode(kt) + " · " + ge.toUi(modelData[1]).toFixed(1) + ge.unit
                }
            }
        }
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: ge.penMode
              ? qsTr("Modo Pluma activo: haz clic en cualquier punto de la gráfica para crear un fotograma clave Easy Ease.")
              : (ge.keys.length < 2 ? qsTr("Esta propiedad no tiene animación: activa ✒ Pluma o haz doble clic para añadir claves.")
                                    : qsTr("Arrastrar = tiempo y valor (⇧ solo valor) · ✒ Pluma o doble clic = clave · clic derecho = curva"))
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    Menu {
        id: keyMenu
        property real at: 0
        property int mode: 0
        Repeater {
            model: [qsTr("Lineal"), qsTr("Mantener"), qsTr("Easy Ease"), qsTr("Acelerar"), qsTr("Frenar"), qsTr("Pasarse"), qsTr("Muelle"), qsTr("Rebote")]
            MenuItem {
                required property string modelData
                required property int index
                text: modelData
                checkable: true
                checked: keyMenu.mode === index
                onTriggered: { checked = Qt.binding(() => keyMenu.mode === index); Studio.setKeyInterpAt(ge.clip.id, ge.prop, index, keyMenu.at) }
            }
        }
        MenuSeparator {}
        MenuItem { text: qsTr("Quitar clave"); onTriggered: Studio.editKey(ge.clip.id, ge.prop, keyMenu.at, keyMenu.at, NaN, true) }
    }
}
