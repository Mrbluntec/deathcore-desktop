import QtQuick
import QtQuick.Layouts
import DeathcoreStudio

// Editor de curvas (efecto «curves»): general, rojo, verde y azul. Arrastrar
// un punto lo mueve; doble clic en la curva añade uno; doble clic en un punto
// lo quita (los extremos se quedan). Al soltar se aplica (un paso de deshacer).
ColumnLayout {
    id: ce
    property int clipId: 0
    property int fxIndex: 0
    property var curves: []               // [[ [x,y], … ] × 4]
    property int channel: 0
    property var pts: []                  // puntos del canal en edición (copia local)
    readonly property var chColors: [Theme.text1, "#ff5a6e", "#34e5a0", "#5b8cff"]
    spacing: 6
    function load() {
        const c = ce.curves && ce.curves[ce.channel] && ce.curves[ce.channel].length >= 2 ? ce.curves[ce.channel] : [[0, 0], [1, 1]]
        ce.pts = c.map(p => [p[0], p[1]])
        canvas.requestPaint()
    }
    onCurvesChanged: if (!area.pressed) load()
    onChannelChanged: load()
    Component.onCompleted: load()
    function commit() {
        Studio.setCurvePoints(ce.clipId, ce.fxIndex, ce.channel, ce.pts.slice().sort((a, b) => a[0] - b[0]))
    }
    // mismo Catmull-Rom que el motor (CurvesEffect::evalCurve)
    function evalCurve(p, x) {
        const n = p.length
        if (n < 2) return x
        for (let i = 0; i < n - 1; i++) {
            const xi = p[i][0], xi1 = p[i + 1][0]
            if (x <= xi1 || i === n - 2) {
                const span = xi1 - xi, t = span > 1e-5 ? (x - xi) / span : 0
                const p0 = p[Math.max(i - 1, 0)][1], p1 = p[i][1], p2 = p[i + 1][1], p3 = p[Math.min(i + 2, n - 1)][1]
                const t2 = t * t, t3 = t2 * t
                return 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3)
            }
        }
        return x
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 2
        Repeater {
            model: [qsTr("General"), qsTr("Rojo"), qsTr("Verde"), qsTr("Azul")]
            delegate: ChoiceChip { required property string modelData; required property int index; text: modelData; current: ce.channel === index; onClicked: ce.channel = index }
        }
    }
    Item {
        Layout.fillWidth: true
        Layout.preferredHeight: width
        Canvas {
            id: canvas
            anchors.fill: parent
            onPaint: {
                const g = getContext("2d"), W = width, H = height
                g.reset()
                g.fillStyle = "#0b0c10"; g.fillRect(0, 0, W, H)
                g.strokeStyle = "rgba(255,255,255,0.08)"; g.lineWidth = 1
                for (let i = 1; i < 4; i++) { g.beginPath(); g.moveTo(i * W / 4, 0); g.lineTo(i * W / 4, H); g.moveTo(0, i * H / 4); g.lineTo(W, i * H / 4); g.stroke() }
                g.beginPath(); g.moveTo(0, H); g.lineTo(W, 0); g.strokeStyle = "rgba(255,255,255,0.12)"; g.stroke()
                const p = ce.pts.slice().sort((a, b) => a[0] - b[0])
                g.beginPath()
                for (let i = 0; i <= 128; i++) {
                    const x = i / 128, y = Math.max(0, Math.min(1, ce.evalCurve(p, x)))
                    if (i === 0) g.moveTo(x * W, (1 - y) * H); else g.lineTo(x * W, (1 - y) * H)
                }
                g.strokeStyle = ce.chColors[ce.channel]; g.lineWidth = 2; g.stroke()
                for (const q of p) { g.beginPath(); g.arc(q[0] * W, (1 - q[1]) * H, 5, 0, Math.PI * 2); g.fillStyle = "#0b0c10"; g.fill(); g.strokeStyle = ce.chColors[ce.channel]; g.lineWidth = 2; g.stroke() }
            }
        }
        MouseArea {
            id: area
            anchors.fill: parent
            property int drag: -1
            function hit(mx, my) {
                for (let i = 0; i < ce.pts.length; i++)
                    if (Math.abs(ce.pts[i][0] * width - mx) < 9 && Math.abs((1 - ce.pts[i][1]) * height - my) < 9) return i
                return -1
            }
            onPressed: (m) => { drag = hit(m.x, m.y) }
            onPositionChanged: (m) => {
                if (drag < 0) return
                const p = ce.pts.slice()
                const sorted = p.map((q, i) => [q[0], i]).sort((a, b) => a[0] - b[0])
                const isEnd = sorted[0][1] === drag || sorted[sorted.length - 1][1] === drag
                let x = Math.max(0, Math.min(1, m.x / width)), y = Math.max(0, Math.min(1, 1 - m.y / height))
                if (isEnd) x = p[drag][0]                          // los extremos solo suben y bajan
                p[drag] = [x, y]
                ce.pts = p
                canvas.requestPaint()
            }
            onReleased: { if (drag >= 0) ce.commit(); drag = -1 }
            onDoubleClicked: (m) => {
                const i = hit(m.x, m.y)
                const p = ce.pts.slice().sort((a, b) => a[0] - b[0])
                if (i >= 0) {
                    const q = ce.pts[i]
                    if (q === p[0] || q === p[p.length - 1]) return
                    ce.pts = ce.pts.filter((_, k) => k !== i)
                } else {
                    if (ce.pts.length >= 8) return
                    const x = Math.max(0.01, Math.min(0.99, m.x / width))
                    ce.pts = ce.pts.concat([[x, Math.max(0, Math.min(1, ce.evalCurve(p, x)))]])
                }
                canvas.requestPaint()
                ce.commit()
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        Text { Layout.fillWidth: true; text: qsTr("Doble clic: añadir o quitar punto"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
        TextButton { text: qsTr("Restablecer"); onClicked: { ce.pts = [[0, 0], [1, 1]]; canvas.requestPaint(); ce.commit() } }
    }
}
