import QtQuick
import QtQuick.Layouts
import DeathcoreStudio

// Barra inferior estilo Moga Video Edit:
// - Izquierda (ancho de cabeceras): RowScaleBar para escalar la altura de pistas (36–112 px).
// - Derecha (ancho del lienzo): ZoomScrollBar con cuerpo arrastrable (pan) y tiradores
//   izquierdo/derecho para acercar o alejar; doble clic ajusta al 100 %.
Rectangle {
    id: root
    implicitHeight: 22
    color: Theme.surface0

    property real headerWidth: Theme.trackHeaderWidth
    property real rowHeight: 64
    property real minRowHeight: 36
    property real maxRowHeight: 112

    // Fracción visible [viewStart, viewEnd] dentro de [0, 1]
    property real viewStart: 0.0
    property real viewSpan: 1.0

    signal rowHeightEdited(real h)
    signal rangeEdited(real start, real span)
    signal fitRequested()

    Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // ── RowScaleBar (altura de pistas) ───────────────────────────
        Item {
            Layout.preferredWidth: root.headerWidth
            Layout.fillHeight: true

            Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

            RowLayout {
                anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                spacing: 6

                Text {
                    text: "≡"
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: 13 }
                }

                Item {
                    id: rowTrack
                    Layout.fillWidth: true
                    height: 12

                    readonly property real norm: Math.max(0, Math.min(1,
                        (root.rowHeight - root.minRowHeight) / Math.max(1, root.maxRowHeight - root.minRowHeight)))

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width; height: 4; radius: 2
                        color: Theme.surface2
                    }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(8, parent.width * rowTrack.norm)
                        height: 4; radius: 2
                        color: Theme.accent
                    }
                    Rectangle {
                        x: Math.max(0, Math.min(parent.width - width, parent.width * rowTrack.norm - width / 2))
                        anchors.verticalCenter: parent.verticalCenter
                        width: 10; height: 10; radius: 5
                        color: rowMa.containsMouse || rowMa.pressed ? Theme.text1 : Theme.text2
                    }

                    MouseArea {
                        id: rowMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        function apply(mx) {
                            const f = Math.max(0, Math.min(1, mx / Math.max(1, width)))
                            root.rowHeightEdited(Math.round(root.minRowHeight + f * (root.maxRowHeight - root.minRowHeight)))
                        }
                        onPressed: (m) => apply(m.x)
                        onPositionChanged: (m) => { if (pressed) apply(m.x) }
                        onDoubleClicked: root.rowHeightEdited(64)
                    }
                }

                Text {
                    text: Math.round(root.rowHeight) + "px"
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: 12 }
                }
            }
        }

        // ── ZoomScrollBar (pan + zoom por extremos) ──────────────────
        Item {
            id: zoomTrack
            Layout.fillWidth: true
            Layout.fillHeight: true

            readonly property real pad: 8
            readonly property real usableW: Math.max(20, width - pad * 2)
            readonly property real clampedSpan: Math.max(0.03, Math.min(1.0, root.viewSpan))
            readonly property real clampedStart: Math.max(0.0, Math.min(1.0 - clampedSpan, root.viewStart))
            readonly property real thumbX: pad + clampedStart * usableW
            readonly property real thumbW: Math.max(22, clampedSpan * usableW)

            Rectangle {
                anchors { left: parent.left; right: parent.right; leftMargin: zoomTrack.pad; rightMargin: zoomTrack.pad; verticalCenter: parent.verticalCenter }
                height: 8; radius: 4
                color: Theme.surface1
                border { width: 1; color: Theme.line }
            }

            Rectangle {
                id: thumb
                x: zoomTrack.thumbX
                width: zoomTrack.thumbW
                height: 10; radius: 5
                anchors.verticalCenter: parent.verticalCenter
                color: zoomMa.pressed ? Theme.interactive : (zoomMa.containsMouse ? Theme.surface3 : Theme.surface2)
                border { width: 1; color: zoomMa.containsMouse || zoomMa.pressed ? Theme.interactive : Theme.lineStrong }

                // Tiradores visuales en los extremos
                Rectangle {
                    anchors { left: parent.left; leftMargin: 4; verticalCenter: parent.verticalCenter }
                    width: 2; height: 6; radius: 1; color: Theme.text2; opacity: 0.7
                }
                Rectangle {
                    anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                    width: 2; height: 6; radius: 1; color: Theme.text2; opacity: 0.7
                }
            }

            MouseArea {
                id: zoomMa
                anchors.fill: parent
                hoverEnabled: true
                property string mode: ""     // "pan" | "left" | "right"
                property real pressX: 0
                property real origStart: 0
                property real origSpan: 1

                function hitMode(mx) {
                    if (mx >= zoomTrack.thumbX - 4 && mx <= zoomTrack.thumbX + 10) return "left"
                    if (mx >= zoomTrack.thumbX + zoomTrack.thumbW - 10 && mx <= zoomTrack.thumbX + zoomTrack.thumbW + 4) return "right"
                    if (mx >= zoomTrack.thumbX && mx <= zoomTrack.thumbX + zoomTrack.thumbW) return "pan"
                    return "jump"
                }

                cursorShape: {
                    const hm = pressed ? mode : hitMode(mouseX)
                    return (hm === "left" || hm === "right") ? Qt.SizeHorCursor : Qt.PointingHandCursor
                }

                onPressed: (m) => {
                    pressX = m.x
                    origStart = zoomTrack.clampedStart
                    origSpan = zoomTrack.clampedSpan
                    mode = hitMode(m.x)
                    if (mode === "jump") {
                        const f = Math.max(0, Math.min(1, (m.x - zoomTrack.pad) / zoomTrack.usableW))
                        const ns = Math.max(0, Math.min(1 - origSpan, f - origSpan / 2))
                        root.rangeEdited(ns, origSpan)
                        mode = "pan"
                        origStart = ns
                    }
                }
                onPositionChanged: (m) => {
                    if (!pressed) return
                    const df = (m.x - pressX) / zoomTrack.usableW
                    if (mode === "pan") {
                        const ns = Math.max(0, Math.min(1 - origSpan, origStart + df))
                        root.rangeEdited(ns, origSpan)
                    } else if (mode === "left") {
                        const origEnd = origStart + origSpan
                        const ns = Math.max(0, Math.min(origEnd - 0.03, origStart + df))
                        root.rangeEdited(ns, origEnd - ns)
                    } else if (mode === "right") {
                        const ne = Math.max(origStart + 0.03, Math.min(1, origStart + origSpan + df))
                        root.rangeEdited(origStart, ne - origStart)
                    }
                }
                onDoubleClicked: root.fitRequested()
            }
        }
    }
}
