import QtQuick
import DeathcoreStudio

// El seguimiento en el visor (fase B4): el RECUADRO de la plantilla y el
// PUNTO que se arrastra sobre el rasgo. Clic = poner el punto (y arrastrar =
// moverlo vivo); los tiradores de las esquinas = el tamaño de la plantilla.
// Como las manijas de la transformación (TransformOverlay ✓): el estado vive
// en TrackerState en NDC del lienzo, así la herramienta no depende de qué
// ventana ni de qué resolución del visor haya ✓.
Item {
    id: to
    property rect frame: Qt.rect(0, 0, 0, 0)          // el lienzo dentro del visor (px)
    readonly property real cw: Math.max(1, Studio.frameWidth)
    readonly property real ch: Math.max(1, Studio.frameHeight)
    readonly property bool on: TrackerState.mode && Studio.engineReady && !Studio.exporting
    visible: on && frame.width > 0

    // El punto, en px del visor (NDC a pantalla, igual que TransformOverlay ✓).
    function toPx(nx, ny) {
        return Qt.point(frame.x + (nx + 1) / 2 * frame.width, frame.y + (ny + 1) / 2 * frame.height)
    }
    function toNdcOf(px, py) {
        return Qt.point((px - frame.x) / frame.width * 2 - 1, (py - frame.y) / frame.height * 2 - 1)
    }
    readonly property point centerPx: toPx(TrackerState.ndcX, TrackerState.ndcY)
    // La plantilla, escalada del lienzo a la pantalla del visor ✓.
    readonly property real boxPxW: TrackerState.boxW / cw * frame.width
    readonly property real boxPxH: TrackerState.boxH / ch * frame.height
    readonly property bool running: TrackerState.running
    property int cornerDragging: -1

    // El lienzo se le pasa al estado (para convertir px a porcentaje ✓) y el
    // recuadro se escribe al motor al soltar ✓.
    onCwChanged: TrackerState.cw = cw
    onChChanged: TrackerState.ch = ch
    Component.onCompleted: { TrackerState.cw = cw; TrackerState.ch = ch }

    // Encender y apagar la herramienta (las pruebas de interfaz la usan ✓).
    function beginTool() {
        TrackerState.begin()
        TrackerState.clipId = Studio.activeTrackTarget > 0 ? Studio.activeTrackTarget : -1
    }
    function endTool() {
        TrackerState.end()
        TrackerState.clipId = -1
    }

    // El recuadro (y el punto): dibujo del lienzo del seguimiento.
    Canvas {
        id: box
        anchors.fill: parent
        onPaint: {
            const g = getContext("2d")
            g.reset()
            if (!to.visible) return
            const cx = to.centerPx.x, cy = to.centerPx.y
            const w = to.boxPxW, h = to.boxPxH
            // La plantilla: borde y relleno tenue (lo que mide la correlación ✓).
            g.fillStyle = "rgba(52,229,160,0.10)"
            g.fillRect(cx - w / 2, cy - h / 2, w, h)
            g.strokeStyle = "rgba(52,229,160,0.95)"
            g.lineWidth = 1.5
            g.strokeRect(cx - w / 2, cy - h / 2, w, h)
            // La cruz del punto y su aro: que no se pierda en el material ✓.
            g.beginPath()
            g.moveTo(cx - 9, cy); g.lineTo(cx + 9, cy)
            g.moveTo(cx, cy - 9); g.lineTo(cx, cy + 9)
            g.stroke()
            g.strokeStyle = "rgba(52,229,160,0.5)"
            g.beginPath(); g.arc(cx, cy, 12, 0, 2 * Math.PI); g.stroke()
        }
        Connections {
            target: TrackerState
            function onNdcXChanged() { paintSoon() }
            function onNdcYChanged() { paintSoon() }
            function onBoxWChanged() { paintSoon() }
            function onBoxHChanged() { paintSoon() }
        }
        function paintSoon() { box.requestPaint() }
        onVisibleChanged: requestPaint()
    }

    // La zona entera: clic = poner el punto, arrastrar = moverlo ✓.
    MouseArea {
        id: stage
        anchors.fill: parent
        enabled: to.on && !to.running
        cursorShape: Qt.CrossCursor
        property bool dragging: false
        onPressed: (m) => {
            if (m.x < to.frame.x || m.x > to.frame.x + to.frame.width ||
                m.y < to.frame.y || m.y > to.frame.y + to.frame.height) return
            dragging = true
            const n = to.toNdcOf(m.x, m.y)
            TrackerState.movePoint(n.x, n.y, TrackerState.boxW, TrackerState.boxH, to.cw, to.ch)
        }
        onPositionChanged: (m) => {
            if (!dragging) return
            const n = to.toNdcOf(m.x, m.y)
            TrackerState.movePoint(n.x, n.y, TrackerState.boxW, TrackerState.boxH, to.cw, to.ch)
        }
        onReleased: { dragging = false; TrackerState.commitRegion() }
        onCanceled: { dragging = false }
    }

    // Los tiradores de las esquinas: el tamaño de la plantilla alrededor del
    // punto (en AE la zona se estira y el punto no se mueve ✓).
    Repeater {
        model: !to.running && to.on ? 4 : 0
        Rectangle {
            id: cornerHandle
            required property int index
            readonly property point p: Qt.point(
                index % 2 === 0 ? to.centerPx.x - to.boxPxW / 2 : to.centerPx.x + to.boxPxW / 2,
                index < 2 ? to.centerPx.y - to.boxPxH / 2 : to.centerPx.y + to.boxPxH / 2)
            x: p.x - 4; y: p.y - 4
            width: 9; height: 9; radius: 2
            color: Theme.surface0
            border { width: 1.5; color: "#34e5a0" }
            z: 7
            MouseArea {
                anchors.fill: parent
                anchors.margins: -4
                cursorShape: cornerHandle.index % 2 === 0 ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                onPressed: if (!to.running) to.cornerDragging = cornerHandle.index
                onPositionChanged: (m) => {
                    if (to.cornerDragging < 0) return
                    const g = mapToItem(to, m.x, m.y)
                    const w = Math.abs(g.x - to.centerPx.x) * 2 * to.cw / to.frame.width
                    const h = Math.abs(g.y - to.centerPx.y) * 2 * to.ch / to.frame.height
                    TrackerState.boxW = Math.max(16, Math.min(1024, Math.round(w)))
                    TrackerState.boxH = Math.max(16, Math.min(1024, Math.round(h)))
                }
                onReleased: { to.cornerDragging = -1; TrackerState.commitRegion() }
                onCanceled: to.cornerDragging = -1
            }
        }
    }
}