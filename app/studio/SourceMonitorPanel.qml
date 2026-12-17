import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import QtMultimedia
import DeathcoreStudio

// Monitor de Origen estilo Premiere Pro: previsualiza cualquier medio de la
// Biblioteca (video, audio, imagen o modelo 3D) antes de bajarlo a la línea de
// tiempo, con reproducción en vivo, scrubber, puntos In/Out e inserción rápida.
Rectangle {
    id: srcMon
    color: "transparent"

    readonly property var mediaList: Studio.media || []
    property var currentMedia: WorkspaceLayout.sourceMedia
    readonly property string kind: currentMedia ? (currentMedia.kind || "") : ""
    readonly property string mediaPath: currentMedia ? (currentMedia.path || "") : ""
    readonly property bool isPlayable: (kind === "video" || kind === "audio") && mediaPath.length > 0
    readonly property bool isImage: kind === "image" && mediaPath.length > 0
    readonly property bool isModel3D: kind === "model3d"

    // Puntos In / Out en milisegundos (del archivo de origen)
    property real markInMs: -1
    property real markOutMs: -1

    function fileUrlOf(p) {
        if (!p || p.length === 0) return ""
        if (p.indexOf("file://") === 0) return p
        return "file://" + p
    }

    function fmtMs(ms) {
        const totalSec = Math.max(0, Math.floor(ms / 1000))
        const m = Math.floor(totalSec / 60)
        const s = totalSec % 60
        const f = Math.floor((Math.max(0, ms) % 1000) / (1000 / Math.max(1, Studio.fps)))
        return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s + ":" + (f < 10 ? "0" : "") + f
    }

    function loadMedia(m) {
        player.stop()
        markInMs = -1
        markOutMs = -1
        // El rango se recuerda POR MEDIO (Premiere): al volver a un medio, sus
        // puntos In/Out siguen donde estaban.
        if (m) {
            const r = WorkspaceLayout.rangeOf(m.id)
            if (r) { markInMs = r["in"]; markOutMs = r["out"] }
        }
        if (m && (m.kind === "video" || m.kind === "audio") && m.path) {
            player.source = fileUrlOf(m.path)
            player.pause()
        } else {
            player.source = ""
        }
    }

    // La duración del medio en ms (la del reproductor cuando ya se sabe; si
    // no, la del proyecto).
    function durationMs() {
        if (player.duration > 0) return player.duration
        return srcMon.currentMedia ? (srcMon.currentMedia.duration || 0) / 1000 : 0
    }

    // Guarda el rango del medio actual (o lo borra si no hay ninguno).
    function saveRange() {
        if (!srcMon.currentMedia || !srcMon.currentMedia.id) return
        const id = srcMon.currentMedia.id
        if (srcMon.markInMs < 0 && srcMon.markOutMs <= 0) { WorkspaceLayout.setRange(id, -1, -1); return }
        const inMs = srcMon.markInMs >= 0 ? srcMon.markInMs : 0
        const outMs = srcMon.markOutMs > 0 ? srcMon.markOutMs : srcMon.durationMs()
        WorkspaceLayout.setRange(id, inMs, outMs)
    }

    onCurrentMediaChanged: loadMedia(currentMedia)
    onVisibleChanged: if (!visible && player.playbackState === MediaPlayer.PlayingState) player.pause()

    // Si aún no hay medio elegido pero existen medios en el proyecto, cargar el primero
    Connections {
        target: Studio
        function onProjectChanged() {
            if (!WorkspaceLayout.sourceMedia && (Studio.media || []).length > 0) {
                WorkspaceLayout.sourceMedia = Studio.media[0]
                WorkspaceLayout.sourceMediaId = Studio.media[0].id
            }
        }
    }

    MediaPlayer {
        id: player
        audioOutput: AudioOutput {
            id: audioOut
            volume: muteBtn.checked ? 0.0 : 1.0
        }
        videoOutput: videoOut
        onPositionChanged: {
            if (srcMon.markOutMs > 0 && position >= srcMon.markOutMs && playbackState === MediaPlayer.PlayingState) {
                pause()
                position = srcMon.markOutMs
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── Cabecera: selector rápido de medio + metadatos ───────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            color: Theme.surface1
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }

            RowLayout {
                anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                spacing: 6

                ComboBox {
                    id: mediaPicker
                    Layout.fillWidth: true
                    implicitHeight: 26
                    model: srcMon.mediaList
                    textRole: "name"
                    displayText: srcMon.currentMedia ? srcMon.currentMedia.name : qsTr("Seleccionar medio de origen…")
                    onActivated: (idx) => {
                        if (idx >= 0 && idx < srcMon.mediaList.length) {
                            WorkspaceLayout.sourceMedia = srcMon.mediaList[idx]
                            WorkspaceLayout.sourceMediaId = srcMon.mediaList[idx].id
                        }
                    }
                    contentItem: Text {
                        leftPadding: 8; rightPadding: 20
                        text: mediaPicker.displayText
                        elide: Text.ElideMiddle
                        verticalAlignment: Text.AlignVCenter
                        color: srcMon.currentMedia ? Theme.text1 : Theme.text3
                        font { family: Theme.sans; pixelSize: 11; weight: Font.DemiBold }
                    }
                    background: Rectangle {
                        radius: 4
                        color: Theme.ink
                        border.color: Theme.line
                    }
                }

                Rectangle {
                    visible: !!srcMon.currentMedia
                    implicitHeight: 20
                    implicitWidth: kindTag.implicitWidth + 10
                    radius: 4
                    color: Theme.accentTint
                    border.color: Theme.accent
                    Text {
                        id: kindTag
                        anchors.centerIn: parent
                        text: srcMon.kind === "video" ? "VIDEO"
                            : srcMon.kind === "audio" ? "AUDIO"
                            : srcMon.kind === "model3d" ? "3D"
                            : srcMon.kind === "comp" ? "COMP" : "IMG"
                        color: Theme.accentLight
                        font { family: Theme.mono; pixelSize: 9; weight: Font.Bold }
                    }
                }
            }
        }

        // ── Pantalla del Monitor de Origen ───────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: "#05070c"

            // Video en vivo (QtMultimedia)
            VideoOutput {
                id: videoOut
                anchors.fill: parent
                anchors.margins: 6
                visible: srcMon.kind === "video" && srcMon.isPlayable
                fillMode: VideoOutput.PreserveAspectFit
            }

            // Imagen estática en alta nitidez
            Image {
                anchors.fill: parent
                anchors.margins: 8
                visible: srcMon.isImage
                source: srcMon.isImage ? srcMon.fileUrlOf(srcMon.mediaPath) : ""
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }

            // Tarjeta visual para Audio o Modelo 3D o Comp (iconos SVG nítidos)
            Column {
                anchors.centerIn: parent
                spacing: 8
                visible: !!srcMon.currentMedia && !srcMon.isImage && !(srcMon.kind === "video" && srcMon.isPlayable)
                IconImage {
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: srcMon.kind === "audio" ? "icons/volume.svg" : (srcMon.isModel3D ? "icons/cube.svg" : "icons/film.svg")
                    sourceSize: Qt.size(36, 36)
                    color: srcMon.kind === "audio" ? Theme.interactive : Theme.accentLight
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: srcMon.currentMedia ? srcMon.currentMedia.name : ""
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: srcMon.currentMedia ? (srcMon.currentMedia.detail || "") : ""
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
            }

            // Estado vacío
            Column {
                anchors.centerIn: parent
                spacing: 6
                visible: !srcMon.currentMedia
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Monitor de Origen")
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: 13; weight: Font.Bold }
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Haz clic en cualquier medio de la Biblioteca\npara previsualizarlo y marcar In / Out.")
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: 11 }
                }
            }

            // Clic sobre el visor alterna reproducción
            MouseArea {
                anchors.fill: parent
                enabled: srcMon.isPlayable
                onClicked: {
                    if (player.playbackState === MediaPlayer.PlayingState) player.pause()
                    else player.play()
                }
            }
        }

        // ── Scrubber + rango In/Out ──────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            color: Theme.surface1
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

            ColumnLayout {
                anchors { fill: parent; leftMargin: 10; rightMargin: 10; topMargin: 4; bottomMargin: 4 }
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        text: srcMon.fmtMs(player.position)
                        color: Theme.interactive
                        font { family: Theme.mono; pixelSize: 10; weight: Font.Bold }
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        visible: srcMon.markInMs >= 0 || srcMon.markOutMs > 0
                        text: qsTr("In %1 · Out %2")
                              .arg(srcMon.fmtMs(Math.max(0, srcMon.markInMs)))
                              .arg(srcMon.fmtMs(srcMon.markOutMs > 0 ? srcMon.markOutMs : player.duration))
                        color: Theme.accentLight
                        font { family: Theme.mono; pixelSize: 9 }
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: srcMon.fmtMs(player.duration > 0 ? player.duration : (srcMon.currentMedia ? (srcMon.currentMedia.duration || 0) / 1000 : 0))
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: 10 }
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 16

                    // Pista base
                    Rectangle {
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
                        height: 4; radius: 2
                        color: Theme.surface3
                    }
                    // Rango In..Out sombreado
                    Rectangle {
                        visible: player.duration > 0 && (srcMon.markInMs >= 0 || srcMon.markOutMs > 0)
                        readonly property real dur: Math.max(1, player.duration)
                        readonly property real inF: Math.max(0, srcMon.markInMs) / dur
                        readonly property real outF: (srcMon.markOutMs > 0 ? srcMon.markOutMs : dur) / dur
                        x: inF * parent.width
                        width: Math.max(2, (outF - inF) * parent.width)
                        anchors.verticalCenter: parent.verticalCenter
                        height: 6; radius: 2
                        color: Qt.rgba(139 / 255, 92 / 255, 246 / 255, 0.55)
                    }
                    // Cabezal
                    Rectangle {
                        visible: player.duration > 0
                        x: Math.max(0, Math.min(parent.width - 8, (player.position / Math.max(1, player.duration)) * parent.width - 4))
                        anchors.verticalCenter: parent.verticalCenter
                        width: 8; height: 12; radius: 2
                        color: Theme.interactive
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: srcMon.isPlayable && player.duration > 0
                        onPressed: (m) => player.position = Math.round(Math.max(0, Math.min(1, m.x / width)) * player.duration)
                        onPositionChanged: (m) => { if (pressed) player.position = Math.round(Math.max(0, Math.min(1, m.x / width)) * player.duration) }
                    }
                }
            }
        }

        // ── Controles de transporte + In/Out + Insertar en línea de tiempo ─
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 42
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

            RowLayout {
                anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                spacing: 4

                IconButton {
                    name: player.playbackState === MediaPlayer.PlayingState ? "pause" : "play"
                    size: 28
                    enabled: srcMon.isPlayable
                    tip: qsTr("Reproducir / Pausar origen")
                    onClicked: {
                        if (player.playbackState === MediaPlayer.PlayingState) player.pause()
                        else {
                            if (srcMon.markInMs >= 0 && (player.position < srcMon.markInMs || (srcMon.markOutMs > 0 && player.position >= srcMon.markOutMs)))
                                player.position = srcMon.markInMs
                            player.play()
                        }
                    }
                }
                IconButton {
                    name: "frame-prev"; size: 24; enabled: srcMon.isPlayable
                    tip: qsTr("Fotograma anterior")
                    onClicked: { player.pause(); player.position = Math.max(0, player.position - Math.round(1000 / Math.max(1, Studio.fps))) }
                }
                IconButton {
                    name: "frame-next"; size: 24; enabled: srcMon.isPlayable
                    tip: qsTr("Fotograma siguiente")
                    onClicked: { player.pause(); player.position = Math.min(player.duration, player.position + Math.round(1000 / Math.max(1, Studio.fps))) }
                }
                IconButton {
                    id: muteBtn
                    name: "volume"; size: 24; checkable: true; enabled: srcMon.isPlayable
                    tip: checked ? qsTr("Activar sonido de origen") : qsTr("Silenciar origen")
                }

                Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 18; color: Theme.line }

                ChoiceChip {
                    text: qsTr("In")
                    current: srcMon.markInMs >= 0
                    enabled: srcMon.isPlayable
                    Layout.fillWidth: false
                    ToolTip.text: qsTr("Marcar punto de entrada (In)")
                    onClicked: {
                        srcMon.markInMs = player.position
                        if (srcMon.markOutMs > 0 && srcMon.markOutMs <= srcMon.markInMs) srcMon.markOutMs = -1
                        srcMon.saveRange()
                    }
                }
                ChoiceChip {
                    text: qsTr("Out")
                    current: srcMon.markOutMs > 0
                    enabled: srcMon.isPlayable
                    Layout.fillWidth: false
                    ToolTip.text: qsTr("Marcar punto de salida (Out)")
                    onClicked: {
                        srcMon.markOutMs = player.position
                        if (srcMon.markInMs >= 0 && srcMon.markInMs >= srcMon.markOutMs) srcMon.markInMs = 0
                        srcMon.saveRange()
                    }
                }
                IconButton {
                    visible: srcMon.markInMs >= 0 || srcMon.markOutMs > 0
                    name: "close"; size: 24
                    tip: qsTr("Limpiar puntos In / Out")
                    onClicked: { srcMon.markInMs = -1; srcMon.markOutMs = -1; srcMon.saveRange() }
                }

                Item { Layout.fillWidth: true }

                AbstractButton {
                    id: insertBtn
                    enabled: !!srcMon.currentMedia
                    implicitHeight: 28
                    leftPadding: 10; rightPadding: 10
                    hoverEnabled: true
                    onClicked: {
                        if (!srcMon.currentMedia) return
                        const hasRange = srcMon.isPlayable && (srcMon.markInMs >= 0 || srcMon.markOutMs > 0)
                        if (hasRange) {
                            const inUs = Math.max(0, Math.round((srcMon.markInMs >= 0 ? srcMon.markInMs : 0) * 1000))
                            const outUs = Math.round((srcMon.markOutMs > 0 ? srcMon.markOutMs : player.duration) * 1000)
                            Studio.addSourceToTimelineRange(srcMon.currentMedia.id, inUs, outUs)
                        } else {
                            Studio.addSourceToTimeline(srcMon.currentMedia.id)
                        }
                    }
                    contentItem: Row {
                        spacing: 5
                        IconImage {
                            anchors.verticalCenter: parent.verticalCenter
                            source: "icons/import.svg"
                            sourceSize: Qt.size(13, 13)
                            color: insertBtn.enabled ? Theme.ink : Theme.text4
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Insertar")
                            color: insertBtn.enabled ? Theme.ink : Theme.text4
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                        }
                    }
                    background: Rectangle {
                        radius: 5
                        color: insertBtn.enabled ? (insertBtn.hovered ? "#55ebb2" : Theme.interactive) : Theme.surface2
                    }
                }
            }
        }
    }
}
