import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Curva de keyframe con su gráfica (como el editor de velocidad de After
// Effects): el trazo es exactamente Project.ease(mode). Al pasar el ratón un
// punto recorre la curva y una barra muestra el valor en el tiempo.
AbstractButton {
    id: cc
    property int mode: 0
    property bool current: false
    Layout.fillWidth: true
    Layout.preferredWidth: 10
    implicitHeight: 62
    focusPolicy: Qt.StrongFocus
    Accessible.role: Accessible.RadioButton
    Accessible.name: text
    Accessible.checked: current
    padding: 4

    property real t: 0
    NumberAnimation on t {
        from: 0; to: 1.25; duration: 1100
        loops: Animation.Infinite
        running: cc.hovered || cc.visualFocus
        onRunningChanged: if (!running) cc.t = 0
    }
    function valueAt(f) { return cc.mode === 1 ? (f >= 1 ? 1 : 0) : Project.ease(cc.mode, Math.max(0, Math.min(1, f))) }

    contentItem: ColumnLayout {
        spacing: 2
        Item {
            id: plot
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            // la curva con margen para lo que se pasa de 1 (Pasarse, Muelle)
            readonly property real yTop: 3
            readonly property real yBot: height - 3
            function yOf(v) { return yBot - (v + 0.12) / 1.52 * (yBot - yTop) }   // cabe lo que se pasa (Muelle llega a ~1,37)
            Canvas {
                id: cv
                anchors.fill: parent
                property color ink: cc.current ? Theme.interactive : (cc.hovered ? Theme.text1 : Theme.text2)
                onInkChanged: requestPaint()
                onWidthChanged: requestPaint()
                onPaint: {
                    const c = getContext("2d"); c.reset()
                    const w = width
                    c.strokeStyle = "rgba(255,255,255,0.08)"; c.lineWidth = 1
                    c.beginPath(); c.moveTo(0, plot.yOf(0)); c.lineTo(w, plot.yOf(0)); c.moveTo(0, plot.yOf(1)); c.lineTo(w, plot.yOf(1)); c.stroke()
                    c.strokeStyle = ink; c.lineWidth = 2; c.lineJoin = "round"
                    c.beginPath()
                    const n = 48
                    for (let i = 0; i <= n; ++i) {
                        const f = i / n
                        let v = cc.mode === 1 ? 0 : cc.valueAt(f)
                        const x = 3 + f * (w - 6), y = plot.yOf(v)
                        if (i === 0) c.moveTo(x, y); else c.lineTo(x, y)
                    }
                    if (cc.mode === 1) { c.lineTo(w - 3, plot.yOf(1)) }
                    c.stroke()
                    c.fillStyle = ink
                    c.beginPath(); c.arc(3, plot.yOf(0), 2.5, 0, 6.3); c.fill()
                    c.beginPath(); c.arc(w - 3, plot.yOf(1), 2.5, 0, 6.3); c.fill()
                }
            }
            Rectangle {   // punto que recorre la curva
                visible: cc.hovered || cc.visualFocus
                readonly property real f: Math.min(1, cc.t)
                x: 3 + f * (plot.width - 6) - 4
                y: plot.yOf(cc.valueAt(f)) - 4
                width: 8; height: 8; radius: 4
                color: Theme.snap
            }
        }
        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: cc.text
            color: cc.current ? Theme.interactive : (cc.hovered ? Theme.text1 : Theme.text2)
            font { family: Theme.sans; pixelSize: 10; weight: cc.current ? Font.Bold : Font.DemiBold }
        }
    }
    background: Rectangle {
        radius: Theme.radiusControl
        color: cc.current ? Theme.interactiveTint : (cc.hovered ? Theme.surface2 : "transparent")
        border.width: cc.current || cc.visualFocus ? 2 : 1
        border.color: cc.current || cc.visualFocus ? Theme.interactive : Theme.line
    }
}
