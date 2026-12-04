import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Capa visual en tiempo real (como AgentPresence / MagicShow en Moga Video Edit):
// muestra el cursor del asistente (Claude, Codex, Antigravity) deslizándose hacia
// el área donde está editando, una pastilla de actividad en vivo y el resumen final.
// Nunca intercepta los clics del usuario salvo los botones explícitos de Detener / Deshacer.
Item {
    id: overlay
    anchors.fill: parent
    z: 90

    readonly property bool showPresence: Magic.showLiveWork && Magic.liveActive

    // Coordenadas destino del cursor según el área donde trabaja el asistente.
    readonly property real targetX: {
        if (Magic.liveArea === "library") return Math.min(Theme.libraryWidth * 0.55, width * 0.2)
        if (Magic.liveArea === "inspector") return width - Theme.inspectorWidth * 0.5
        if (Magic.liveArea === "viewer") return Theme.libraryWidth + (width - Theme.libraryWidth - Theme.inspectorWidth) * 0.5
        // timeline: seguir aproximadamente la posición del cabezal si hay duración
        const dur = Math.max(1, Studio.durationUs)
        const frac = Math.max(0.08, Math.min(0.92, Studio.positionUs / dur))
        return Theme.trackHeaderWidth + (width - Theme.trackHeaderWidth) * frac
    }
    readonly property real targetY: {
        if (Magic.liveArea === "timeline") return height - Theme.statusHeight - Theme.timelineHeight * 0.52
        return Theme.topBarHeight + (height - Theme.topBarHeight - Theme.timelineHeight - Theme.statusHeight) * 0.45
    }

    // ── Halo sutil en los bordes cuando el asistente está mutando el proyecto ──
    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.width: overlay.showPresence && Magic.liveBusy ? 2 : 0
        border.color: Magic.liveColor
        opacity: overlay.showPresence && Magic.liveBusy ? 0.55 : 0
        Behavior on opacity { NumberAnimation { duration: 220 } }
    }

    // ── Cursor animado del asistente + etiqueta con nombre y acción ──────────
    Item {
        id: agentCursor
        visible: opacity > 0.01
        opacity: overlay.showPresence ? 1.0 : 0.0
        x: overlay.targetX
        y: overlay.targetY + bobOffset

        property real bobOffset: 0
        SequentialAnimation on bobOffset {
            running: overlay.showPresence && !Magic.liveBusy
            loops: Animation.Infinite
            NumberAnimation { from: -2.5; to: 2.5; duration: 900; easing.type: Easing.InOutSine }
            NumberAnimation { from: 2.5; to: -2.5; duration: 900; easing.type: Easing.InOutSine }
        }

        Behavior on opacity { NumberAnimation { duration: 260 } }
        Behavior on x { NumberAnimation { duration: 360; easing.type: Easing.OutCubic } }
        Behavior on y { NumberAnimation { duration: 360; easing.type: Easing.OutCubic } }

        // Onda de pulso al ejecutar una orden
        Rectangle {
            x: -10; y: -10
            width: 24; height: 24; radius: 12
            color: "transparent"
            border.width: 2
            border.color: Magic.liveColor
            visible: Magic.liveBusy
            opacity: 0.7
            SequentialAnimation on scale {
                running: Magic.liveBusy
                loops: Animation.Infinite
                NumberAnimation { from: 0.5; to: 1.8; duration: 750; easing.type: Easing.OutCubic }
            }
            SequentialAnimation on opacity {
                running: Magic.liveBusy
                loops: Animation.Infinite
                NumberAnimation { from: 0.75; to: 0.0; duration: 750; easing.type: Easing.OutCubic }
            }
        }

        // Flecha vectorial del cursor del asistente
        Canvas {
            id: cursorCanvas
            width: 20
            height: 24
            property string tint: Magic.liveColor
            onTintChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                ctx.beginPath()
                ctx.moveTo(2, 2)
                ctx.lineTo(2, 19)
                ctx.lineTo(6.8, 14.5)
                ctx.lineTo(11.5, 21)
                ctx.lineTo(14, 19.6)
                ctx.lineTo(9.4, 13.2)
                ctx.lineTo(15.5, 13.2)
                ctx.closePath()
                ctx.fillStyle = tint || "#8B5CF6"
                ctx.fill()
                ctx.lineWidth = 1.5
                ctx.strokeStyle = "#ffffff"
                ctx.stroke()
            }
        }

        // Etiqueta flotante del agente
        Rectangle {
            x: 16
            y: 18
            height: 22
            width: tagRow.implicitWidth + 16
            radius: 11
            color: Magic.liveColor
            border.width: 1
            border.color: Qt.rgba(1, 1, 1, 0.25)

            Row {
                id: tagRow
                anchors.centerIn: parent
                spacing: 5
                Text {
                    text: Magic.liveAgent || "Magic"
                    color: "#ffffff"
                    font { family: Theme.sans; pixelSize: 11; weight: Font.Bold }
                }
                Text {
                    visible: Magic.liveStatus !== ""
                    text: "· " + Magic.liveStatus
                    color: Qt.rgba(1, 1, 1, 0.9)
                    font { family: Theme.sans; pixelSize: 11 }
                    elide: Text.ElideRight
                    maximumLineCount: 1
                }
            }
        }
    }

    // ── Pastilla superior central de actividad en vivo ───────────────────────
    Rectangle {
        id: livePill
        visible: opacity > 0.01
        opacity: overlay.showPresence ? 1.0 : 0.0
        anchors.horizontalCenter: parent.horizontalCenter
        y: Theme.topBarHeight + 12
        height: 36
        width: Math.min(parent.width - 40, liveRow.implicitWidth + 24)
        radius: 18
        color: Qt.rgba(11 / 255, 14 / 255, 23 / 255, 0.92)
        border.width: 1
        border.color: Magic.liveColor
        Behavior on opacity { NumberAnimation { duration: 200 } }

        RowLayout {
            id: liveRow
            anchors { fill: parent; leftMargin: 12; rightMargin: 10 }
            spacing: 8

            Rectangle {
                width: 8; height: 8; radius: 4
                color: Magic.liveColor
                SequentialAnimation on opacity {
                    running: Magic.liveBusy
                    loops: Animation.Infinite
                    NumberAnimation { from: 1.0; to: 0.25; duration: 450 }
                    NumberAnimation { from: 0.25; to: 1.0; duration: 450 }
                }
            }
            Text {
                text: Magic.liveAgent || "Magic"
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
            }
            Text {
                text: Magic.liveStatus || qsTr("Editando en vivo…")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
                elide: Text.ElideRight
                Layout.maximumWidth: 320
            }
            Rectangle {
                visible: Magic.liveStepCount > 0
                height: 18
                width: stepTxt.implicitWidth + 10
                radius: 9
                color: Theme.surface2
                Text {
                    id: stepTxt
                    anchors.centerIn: parent
                    text: qsTr("%1 pasos").arg(Magic.liveStepCount)
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: 10 }
                }
            }
            AbstractButton {
                visible: Magic.running
                implicitHeight: 22
                implicitWidth: stopLabel.implicitWidth + 14
                onClicked: Magic.stopMagic()
                contentItem: Text {
                    id: stopLabel
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Detener")
                    color: "#ffffff"
                    font { family: Theme.sans; pixelSize: 10; weight: Font.Bold }
                }
                background: Rectangle {
                    radius: 11
                    color: Theme.danger
                }
            }
        }
    }

    // ── Resumen al terminar una ejecución de Magic (con Deshacer rápido) ─────
    Rectangle {
        visible: Magic.lastNote !== "" && !Magic.running
        anchors.right: parent.right
        anchors.rightMargin: 18
        y: Theme.topBarHeight + 12
        width: Math.min(380, noteCol.implicitWidth + 28)
        height: noteCol.implicitHeight + 20
        radius: Theme.radiusCard
        color: Qt.rgba(16 / 255, 21 / 255, 32 / 255, 0.96)
        border.width: 1
        border.color: Theme.lineStrong

        ColumnLayout {
            id: noteCol
            anchors { fill: parent; margins: 12 }
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text { text: "✦"; color: "#c084fc"; font.pixelSize: 12 }
                Text {
                    text: Magic.lastNoteAgent || "Magic"
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: "✕"
                    color: Theme.text3
                    font.pixelSize: 12
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: Magic.clearNote() }
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.maximumWidth: 348
                text: Magic.lastNote
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
                wrapMode: Text.WordWrap
            }
            RowLayout {
                visible: Magic.lastNoteChanged && Studio.canUndo
                spacing: 8
                AbstractButton {
                    implicitHeight: 24
                    implicitWidth: undoTxt.implicitWidth + 16
                    onClicked: { Studio.undo(); Magic.clearNote() }
                    contentItem: Text {
                        id: undoTxt
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("Deshacer último cambio")
                        color: Theme.text1
                        font { family: Theme.sans; pixelSize: 11; weight: Font.DemiBold }
                    }
                    background: Rectangle {
                        radius: 6
                        color: Theme.surface3
                        border.width: 1
                        border.color: Theme.lineStrong
                    }
                }
            }
        }
    }
}
