import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Herramienta Pluma (Pen Tool) en el visor para crear figuras vectoriales Bézier
// (Shape de tipo "path") directamente sobre el lienzo: clic = esquina,
// clic y arrastre = curva suave con tangentes, clic en el primer punto = cerrar figura.
Item {
    id: pen
    property bool active: false
    property rect frame: Qt.rect(0, 0, 1, 1)
    signal finished()

    visible: active
    focus: active

    // Puntos en coordenadas del lienzo del Shape: centro (0,0), escala = min(W, H)
    property var points: []
    property bool dragging: false
    property point hoverPx: Qt.point(-1000, -1000)
    property bool hoveringFirst: false

    readonly property real unitPx: Math.max(1, Math.min(frame.width, frame.height))

    function pxToShape(px, py) {
        return {
            x: (px - frame.x - frame.width * 0.5) / unitPx,
            y: (py - frame.y - frame.height * 0.5) / unitPx
        }
    }
    function shapeToPx(sx, sy) {
        return Qt.point(frame.x + frame.width * 0.5 + sx * unitPx,
                        frame.y + frame.height * 0.5 + sy * unitPx)
    }

    function reset() {
        points = []
        dragging = false
        hoveringFirst = false
        penCanvas.requestPaint()
    }

    function commit(closed) {
        if (points.length < (closed ? 3 : 2)) {
            reset()
            pen.finished()
            return
        }
        const list = []
        for (let i = 0; i < points.length; ++i) {
            const p = points[i]
            list.push({
                x: p.x, y: p.y,
                inX: p.inX, inY: p.inY,
                outX: p.outX, outY: p.outY,
                closed: (i === 0) ? closed : false
            })
        }
        Studio.addShape({
            type: "path",
            style: {
                type: "path",
                path: list,
                fill: closed,
                fillColor: "#ff8b5cf6",
                stroke: true,
                strokeColor: "#ffffffff",
                strokeWidth: closed ? 4 : 6
            }
        })
        reset()
        pen.finished()
    }

    onActiveChanged: if (!active) reset()

    Keys.onEscapePressed: { reset(); pen.finished() }
    Keys.onReturnPressed: commit(points.length >= 3)
    Keys.onEnterPressed: commit(points.length >= 3)
    Keys.onPressed: (e) => {
        if ((e.key === Qt.Key_Backspace || e.key === Qt.Key_Delete) && points.length > 0) {
            points = points.slice(0, points.length - 1)
            penCanvas.requestPaint()
            e.accepted = true
        }
    }

    Canvas {
        id: penCanvas
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            const pts = pen.points
            if (!pts || pts.length === 0) return

            // Relleno translúcido de vista previa cuando hay >= 3 puntos
            if (pts.length >= 3) {
                ctx.beginPath()
                const p0 = pen.shapeToPx(pts[0].x, pts[0].y)
                ctx.moveTo(p0.x, p0.y)
                for (let i = 1; i < pts.length; ++i) {
                    const a = pts[i - 1], b = pts[i]
                    const c1 = pen.shapeToPx(a.x + a.outX, a.y + a.outY)
                    const c2 = pen.shapeToPx(b.x + b.inX, b.y + b.inY)
                    const bp = pen.shapeToPx(b.x, b.y)
                    ctx.bezierCurveTo(c1.x, c1.y, c2.x, c2.y, bp.x, bp.y)
                }
                ctx.closePath()
                ctx.fillStyle = "rgba(139, 92, 246, 0.22)"
                ctx.fill()
            }

            // Trazo principal Bézier
            ctx.beginPath()
            const s0 = pen.shapeToPx(pts[0].x, pts[0].y)
            ctx.moveTo(s0.x, s0.y)
            for (let i = 1; i < pts.length; ++i) {
                const a = pts[i - 1], b = pts[i]
                const c1 = pen.shapeToPx(a.x + a.outX, a.y + a.outY)
                const c2 = pen.shapeToPx(b.x + b.inX, b.y + b.inY)
                const bp = pen.shapeToPx(b.x, b.y)
                ctx.bezierCurveTo(c1.x, c1.y, c2.x, c2.y, bp.x, bp.y)
            }
            ctx.strokeStyle = "#ffffff"
            ctx.lineWidth = 2
            ctx.stroke()

            // Segmento guía hasta el cursor
            if (!pen.dragging && pen.hoverPx.x > -500) {
                const last = pts[pts.length - 1]
                const lp = pen.shapeToPx(last.x, last.y)
                const lc = pen.shapeToPx(last.x + last.outX, last.y + last.outY)
                ctx.beginPath()
                ctx.moveTo(lp.x, lp.y)
                ctx.quadraticCurveTo(lc.x, lc.y, pen.hoverPx.x, pen.hoverPx.y)
                ctx.strokeStyle = pen.hoveringFirst ? "#06d6a0" : "rgba(192, 132, 252, 0.75)"
                ctx.lineWidth = 1.5
                ctx.setLineDash([5, 4])
                ctx.stroke()
                ctx.setLineDash([])
            }

            // Tangentes y vértices
            for (let i = 0; i < pts.length; ++i) {
                const p = pts[i]
                const vp = pen.shapeToPx(p.x, p.y)
                if (Math.hypot(p.inX, p.inY) > 1e-4 || Math.hypot(p.outX, p.outY) > 1e-4) {
                    const ip = pen.shapeToPx(p.x + p.inX, p.y + p.inY)
                    const op = pen.shapeToPx(p.x + p.outX, p.y + p.outY)
                    ctx.beginPath()
                    ctx.moveTo(ip.x, ip.y)
                    ctx.lineTo(op.x, op.y)
                    ctx.strokeStyle = "#c084fc"
                    ctx.lineWidth = 1.2
                    ctx.stroke()
                    for (const hp of [ip, op]) {
                        ctx.beginPath()
                        ctx.arc(hp.x, hp.y, 3.5, 0, Math.PI * 2)
                        ctx.fillStyle = "#c084fc"
                        ctx.fill()
                    }
                }
                const isFirst = (i === 0)
                ctx.beginPath()
                ctx.arc(vp.x, vp.y, isFirst && pen.hoveringFirst ? 7 : 4.5, 0, Math.PI * 2)
                ctx.fillStyle = isFirst && pen.hoveringFirst ? "#06d6a0" : (isFirst ? "#8b5cf6" : "#ffffff")
                ctx.fill()
                ctx.strokeStyle = "#06090f"
                ctx.lineWidth = 1.5
                ctx.stroke()
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.CrossCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        onPositionChanged: (m) => {
            pen.hoverPx = Qt.point(m.x, m.y)
            if (pen.dragging && pen.points.length > 0) {
                const idx = pen.points.length - 1
                const sp = pen.pxToShape(m.x, m.y)
                const copy = pen.points.slice(0)
                const p = Object.assign({}, copy[idx])
                p.outX = sp.x - p.x
                p.outY = sp.y - p.y
                p.inX = -p.outX
                p.inY = -p.outY
                copy[idx] = p
                pen.points = copy
                penCanvas.requestPaint()
                return
            }
            if (pen.points.length >= 3) {
                const p0 = pen.shapeToPx(pen.points[0].x, pen.points[0].y)
                pen.hoveringFirst = Math.hypot(m.x - p0.x, m.y - p0.y) <= 14
            } else {
                pen.hoveringFirst = false
            }
            penCanvas.requestPaint()
        }

        onPressed: (m) => {
            pen.forceActiveFocus()
            if (m.button === Qt.RightButton) {
                pen.commit(pen.points.length >= 3)
                return
            }
            if (pen.points.length >= 3) {
                const p0 = pen.shapeToPx(pen.points[0].x, pen.points[0].y)
                if (Math.hypot(m.x - p0.x, m.y - p0.y) <= 14) {
                    pen.commit(true)
                    return
                }
            }
            const sp = pen.pxToShape(m.x, m.y)
            const copy = pen.points.slice(0)
            copy.push({ x: sp.x, y: sp.y, inX: 0, inY: 0, outX: 0, outY: 0 })
            pen.points = copy
            pen.dragging = true
            penCanvas.requestPaint()
        }

        onReleased: {
            pen.dragging = false
            penCanvas.requestPaint()
        }

        onDoubleClicked: {
            if (pen.points.length >= 2) pen.commit(pen.points.length >= 3)
        }
    }

    // Barra flotante contextual de la Pluma
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        height: 36
        width: barRow.implicitWidth + 20
        radius: 18
        color: Qt.rgba(11 / 255, 14 / 255, 23 / 255, 0.94)
        border.width: 1
        border.color: Theme.accent

        RowLayout {
            id: barRow
            anchors { fill: parent; leftMargin: 12; rightMargin: 8 }
            spacing: 8

            Text {
                text: pen.points.length === 0
                      ? qsTr("Pluma: haz clic en el lienzo (arrastra para curvas Bézier)")
                      : qsTr("Pluma · %1 puntos").arg(pen.points.length)
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
            }
            ChoiceChip {
                visible: pen.points.length >= 3
                text: qsTr("Cerrar figura")
                current: true
                Layout.fillWidth: false
                onClicked: pen.commit(true)
            }
            ChoiceChip {
                visible: pen.points.length >= 2
                text: qsTr("Trazo abierto")
                current: false
                Layout.fillWidth: false
                onClicked: pen.commit(false)
            }
            ChoiceChip {
                visible: pen.points.length > 0
                text: qsTr("Deshacer punto")
                current: false
                Layout.fillWidth: false
                onClicked: { pen.points = pen.points.slice(0, pen.points.length - 1); penCanvas.requestPaint() }
            }
            ChoiceChip {
                text: qsTr("Salir (Esc)")
                current: false
                Layout.fillWidth: false
                onClicked: { pen.reset(); pen.finished() }
            }
        }
    }
}
