import QtQuick
import QtQuick.Controls.Basic
import DeathcoreStudio

// Cabeceras de pista sincronizadas con la geometría de TimelineCanvas (TimelineLayout).
// Incluye botones compactos M (Mute), L (Lock), ▼ (Duck), objetivo de pista y
// medidor de nivel de audio en las pistas de audio.
Rectangle {
    id: root
    color: Theme.surface0
    clip: true

    property var rows: []
    property var canvas: null          // referencia a TimelineCanvas para rowY / dividerY
    property real rulerHeight: 28
    property real rowHeight: 64
    property real scrollY: 0
    property int selectedTrack: -1
    property bool selectedTrackAudio: false
    property int dropTargetRow: -1

    signal selectTrack(int index, bool isAudio)

    Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

    // Esquina superior izquierda (alineada con la regla)
    Rectangle {
        id: corner
        width: parent.width - 1
        height: root.rulerHeight
        color: Theme.surface0
        z: 3
        Text {
            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
            text: qsTr("Pistas")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
    }

    // Contenedor de cabeceras desplazado con scrollY (bajo la regla)
    Item {
        anchors { left: parent.left; right: parent.right; rightMargin: 1; top: corner.bottom; bottom: parent.bottom }
        clip: true

        // Divisor visual Vídeo / Audio (misma Y exacta que TimelineCanvas)
        Rectangle {
            visible: !!root.canvas && root.canvas.hasDivider
            x: 0
            y: (root.canvas ? root.canvas.dividerY : 0) - root.scrollY
            width: parent.width
            height: 9
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter } height: 1; color: Theme.lineStrong }
        }

        Repeater {
            model: root.rows
            delegate: Rectangle {
                id: head
                required property var modelData
                required property int index

                x: 0
                // rowY es una función: nombrar contentHeight hace que la
                // cabecera se recoloque cuando cambia el alto de las filas.
                y: (root.canvas && root.canvas.contentHeight >= 0 ? root.canvas.rowY(index) : index * (root.rowHeight + 1)) - root.scrollY
                width: parent.width
                height: root.rowHeight

                readonly property bool chosen: !head.modelData.placeholder && root.selectedTrack === head.modelData.index
                                               && root.selectedTrackAudio === !!head.modelData.isAudio
                readonly property bool isDrop: root.dropTargetRow === index && !head.modelData.placeholder

                color: isDrop ? Theme.surface2
                     : chosen ? Theme.surface3
                     : (headMa.containsMouse && !head.modelData.placeholder ? Theme.surface1 : "transparent")

                MouseArea {
                    id: headMa
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: !head.modelData.placeholder
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.selectTrack(head.modelData.index, !!head.modelData.isAudio)
                }

                // Indicador de selección y barra de color por tipo
                Rectangle { visible: head.chosen; anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 2; color: Theme.interactive }
                Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
                Rectangle { width: 3; height: parent.height; color: Theme.trackColor(head.modelData.kind); opacity: head.modelData.placeholder ? 0.35 : 1 }

                // Desplegable de sub-filas de keyframes (Fase 2)
                AbstractButton {
                    id: expBtn
                    visible: !!root.canvas && !head.modelData.placeholder && root.canvas.rowHasKeyframes(index)
                    anchors { left: parent.left; leftMargin: 5; verticalCenter: parent.verticalCenter }
                    width: 16; height: 20
                    hoverEnabled: true
                    readonly property bool expanded: !!root.canvas && root.canvas.rowExpanded(index)
                    ToolTip.visible: hovered; ToolTip.delay: 450
                    ToolTip.text: expanded ? qsTr("Ocultar propiedades animadas") : qsTr("Desplegar propiedades animadas (keyframes)")
                    onClicked: if (root.canvas) root.canvas.toggleRowExpanded(index)
                    background: Rectangle { radius: 3; color: expBtn.hovered ? Theme.surface2 : "transparent" }
                    contentItem: Text {
                        text: expBtn.expanded ? "▾" : "▸"
                        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                        font { family: Theme.sans; pixelSize: 12; weight: Font.Bold }
                        color: expBtn.expanded ? Theme.snap : (expBtn.hovered ? Theme.text1 : Theme.text3)
                    }
                }

                // Título y metadatos
                Column {
                    anchors { left: parent.left; leftMargin: expBtn.visible ? 22 : 10; right: btnsRow.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: head.modelData.label + " · " + head.modelData.name
                        color: head.modelData.placeholder ? Theme.text3 : (head.modelData.muted ? Theme.text3 : Theme.text1)
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                    }
                    Text {
                        visible: root.rowHeight >= 46
                        width: parent.width
                        elide: Text.ElideRight
                        text: head.modelData.placeholder ? qsTr("Música y voz")
                            : (head.modelData.locked ? qsTr("Bloqueada · %n clip(s)", "", head.modelData.clips.length)
                                                     : qsTr("%n clip(s)", "", head.modelData.clips.length))
                        color: head.modelData.locked ? Theme.snap : Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                    // Medidor de nivel compacto en pistas de audio (estilo Moga Video Edit)
                    Rectangle {
                        visible: !!head.modelData.isAudio && !head.modelData.placeholder && root.rowHeight >= 56
                        width: Math.min(parent.width, 72); height: 3; radius: 1.5
                        color: Theme.surface2
                        readonly property real levelNorm: {
                            const lufs = Studio.loudnessLufs
                            if (head.modelData.muted || isNaN(lufs) || !isFinite(lufs)) return 0
                            return Math.max(0, Math.min(1, (lufs + 48) / 48))
                        }
                        Rectangle {
                            width: parent.width * parent.levelNorm
                            height: parent.height; radius: parent.radius
                            color: parent.levelNorm > 0.85 ? Theme.danger : Theme.interactive
                        }
                    }
                }

                // Controles compactos: Target · M (Mute) · ▼ (Duck) · L (Lock)
                Row {
                    id: btnsRow
                    visible: !head.modelData.placeholder
                    anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    spacing: 3

                    // Track target (sólo pistas de vídeo)
                    AbstractButton {
                        id: tgt
                        visible: head.modelData.kind === "main" || head.modelData.kind === "layer"
                        width: 20; height: 20
                        hoverEnabled: true
                        readonly property bool active: head.modelData.index === Studio.activeTrackTarget
                        ToolTip.visible: hovered; ToolTip.delay: 450
                        ToolTip.text: active ? qsTr("Pista objetivo activa") : qsTr("Marcar como pista objetivo")
                        onClicked: Studio.setActiveTrackTarget(head.modelData.index)
                        background: Rectangle { radius: 4; color: tgt.active ? Theme.warnTint : (tgt.hovered ? Theme.surface2 : "transparent") }
                        contentItem: Text {
                            text: head.modelData.index + 1
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            font { family: Theme.mono; pixelSize: 12; weight: tgt.active ? Font.Bold : Font.Normal }
                            color: tgt.active ? Theme.snap : (tgt.hovered ? Theme.text2 : Theme.text4)
                        }
                    }

                    // M (Mute)
                    AbstractButton {
                        id: muteBtn
                        width: 20; height: 20
                        hoverEnabled: true
                        readonly property bool on: !!head.modelData.muted
                        ToolTip.visible: hovered; ToolTip.delay: 450
                        ToolTip.text: on ? qsTr("Activar pista") : qsTr("Silenciar pista")
                        onClicked: Studio.setTrackMuted(head.modelData.index, !!head.modelData.isAudio, !on)
                        background: Rectangle { radius: 4; color: muteBtn.on ? Theme.dangerTint : (muteBtn.hovered ? Theme.surface2 : "transparent") }
                        contentItem: Text {
                            text: "M"
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            font { family: Theme.mono; pixelSize: 12; weight: Font.Bold }
                            color: muteBtn.on ? Theme.danger : (muteBtn.hovered ? Theme.text2 : Theme.text4)
                        }
                    }

                    // ▼ (Ducking)
                    AbstractButton {
                        id: duckBtn
                        visible: !!head.modelData.isAudio
                        width: 20; height: 20
                        hoverEnabled: true
                        readonly property bool on: !!head.modelData.ducked
                        ToolTip.visible: hovered; ToolTip.delay: 450
                        ToolTip.text: on ? qsTr("Deja de ceder ante la voz") : qsTr("Marcar como música (cede ante voz)")
                        onClicked: Studio.setTrackDucked(head.modelData.index, !!head.modelData.isAudio, !on)
                        background: Rectangle { radius: 4; color: duckBtn.on ? Theme.warnTint : (duckBtn.hovered ? Theme.surface2 : "transparent") }
                        contentItem: Text {
                            text: "▼"
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            font { family: Theme.sans; pixelSize: 12 }
                            color: duckBtn.on ? Theme.snap : (duckBtn.hovered ? Theme.text2 : Theme.text4)
                        }
                    }

                    // L (Lock)
                    AbstractButton {
                        id: lockBtn
                        width: 20; height: 20
                        hoverEnabled: true
                        readonly property bool on: !!head.modelData.locked
                        ToolTip.visible: hovered; ToolTip.delay: 450
                        ToolTip.text: on ? qsTr("Desbloquear pista") : qsTr("Bloquear pista")
                        onClicked: Studio.setTrackLocked(head.modelData.index, !!head.modelData.isAudio, !on)
                        background: Rectangle { radius: 4; color: lockBtn.on ? Theme.warnTint : (lockBtn.hovered ? Theme.surface2 : "transparent") }
                        contentItem: Text {
                            text: "L"
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            font { family: Theme.mono; pixelSize: 12; weight: Font.Bold }
                            color: lockBtn.on ? Theme.snap : (lockBtn.hovered ? Theme.text2 : Theme.text4)
                        }
                    }
                }
            }
        }

        // Sub-filas desplegadas de propiedades animadas (sincronizadas al píxel con TimelineCanvas)
        Repeater {
            model: root.canvas ? root.canvas.subRowsModel : []
            delegate: Rectangle {
                id: subHead
                required property var modelData
                x: 0
                y: subHead.modelData.y - root.scrollY
                width: parent.width
                height: subHead.modelData.height
                color: "#090c14"

                Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
                Rectangle { width: 2; height: parent.height; x: 12; color: Theme.snap; opacity: 0.45 }

                Text {
                    anchors { left: parent.left; leftMargin: 22; right: keyBtn.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    elide: Text.ElideRight
                    text: subHead.modelData.propLabel
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }

                AbstractButton {
                    id: keyBtn
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    width: 20; height: 18
                    hoverEnabled: true
                    ToolTip.visible: hovered; ToolTip.delay: 450
                    ToolTip.text: qsTr("Poner o quitar keyframe en el cabezal")
                    onClicked: Studio.toggleKeyframe(subHead.modelData.clipId, -1, subHead.modelData.propKey)
                    background: Rectangle { radius: 3; color: keyBtn.hovered ? Theme.surface2 : "transparent" }
                    contentItem: Text {
                        text: "◆"
                        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                        font { family: Theme.sans; pixelSize: 12 }
                        color: keyBtn.hovered ? Theme.interactive : Theme.snap
                    }
                }
            }
        }
    }
}
