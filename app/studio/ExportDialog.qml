import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import DeathcoreStudio

// Exportar: ajustes → progreso en vivo → resultado. El motor dibuja a tamaño
// de exportación mientras el color, los codificadores y el audio trabajan en
// sus propios hilos; aquí solo se elige y se observa.
Popup {
    id: dlg
    // Sin este nombre, el gancho de pruebas «--action exportdialog» (que
    // busca el diálogo por objectName) no lo encontraba y se quedaba callado:
    // la prueba de la interfaz nunca llegaba al diálogo.
    objectName: "exportDialog"
    property string phase: "setup"          // setup · running · done · error
    property string resultPath
    property string resultMessage

    // ajustes
    property int resIndex: 0                 // 0 = tamaño de la composición
    // Mismas proporciones que el lienzo del proyecto; el lado corto manda (720/1080/2160).
    function dims(shortSide) {
        const a = Studio.frameWidth / Math.max(1, Studio.frameHeight)
        const even = (v) => Math.round(v / 2) * 2
        return a >= 1 ? { w: even(shortSide * a), h: shortSide } : { w: shortSide, h: even(shortSide / a) }
    }
    readonly property var resolutions: [
        { label: qsTr("Composición"), w: Studio.frameWidth, h: Studio.frameHeight },
        Object.assign({ label: "720p" }, dims(720)), Object.assign({ label: "1080p" }, dims(1080)), Object.assign({ label: "4K" }, dims(2160))
    ]
    property int fps: 30
    readonly property bool hevc: format === "hevc"
    // "h264" · "hevc" · "prores" · "prores422" · "dnxhr" · "qtrle" · "gif" · "png" · "exr" · "wav" · "mp3"
    property string format: "h264"
    property int quality: 1
    property bool audio: true
    // El codificador MP3 que hay en este FFmpeg ("libmp3lame", "shine") o ""
    // si no trae ninguno: el de Windows es un binario precompilado, así que
    // no se puede suponer. Sin codificador, la opción MP3 se desactiva.
    readonly property string mp3Encoder: Studio.exportMp3Encoder()
    readonly property int mp3Kbps: Math.round(Studio.exportBitrate(0, 0, 30, false, quality, "mp3") / 1000)
    // Normalización de sonoridad (EBU R128): el objetivo que pide cada
    // plataforma. 0 = no normalizar.
    property bool loudness: false
    property double loudnessTarget: -14
    readonly property var loudnessPresets: [
        { label: qsTr("Redes (TikTok, YouTube, Instagram)"), lufs: -14 },
        { label: qsTr("Música (Spotify, Apple Music)"), lufs: -16 },
        { label: qsTr("Cine"), lufs: -20 },
        { label: qsTr("Podcast"), lufs: -23 }
    ]
    property bool workOnly: false            // solo el área de trabajo (modo capas)
    readonly property bool hasWork: Studio.workEnd > 0
    property string folder: Studio.defaultExportFolder()
    property string name: Studio.projectName

    readonly property var res: resolutions[resIndex]
    // La extensión depende del formato (ProRes va en .mov; la secuencia de
    // PNG es una carpeta).
    readonly property string baseName: name.trim().length ? name.trim() : "video"
    readonly property bool isSequence: format === "png" || format === "exr"
    // Los dos formatos de SOLO AUDIO (WAV y MP3): ni resolución, ni fps, ni video.
    readonly property bool isAudioOnly: format === "wav" || format === "mp3"
    readonly property bool noAudioFmt: isSequence || format === "gif"
    readonly property string ext: (format === "prores" || format === "prores422" || format === "dnxhr" || format === "qtrle") ? ".mov"
                                : (format === "gif" ? ".gif"
                                : (format === "wav" ? ".wav" : (format === "mp3" ? ".mp3" : ".mp4")))
    readonly property string path: isSequence
        ? folder + "/" + baseName
        : folder + "/" + baseName + ext
    readonly property double seconds: (workOnly && hasWork ? Studio.workEnd - Studio.workStart : Studio.duration) / 1e6
    readonly property double estBytes: format === "png"
        ? res.w * res.h * 4 * fps * seconds
        : (format === "exr" ? res.w * res.h * 8 * fps * seconds
        : (format === "wav" ? 48000 * 2 * 3 * seconds
        // El MP3 es solo audio: el tamaño sale de SU bitrate (128/192/320 kb/s),
        // no del video ni del bitrate del AAC que se sumaría en un MP4.
        : (format === "mp3" ? Studio.exportBitrate(res.w, res.h, fps, hevc, quality, format) * seconds / 8
        : (Studio.exportBitrate(res.w, res.h, fps, hevc, quality, format) + (audio && !noAudioFmt ? (quality >= 2 ? 320000 : 192000) : 0)) * seconds / 8)))

    function openSetup() {
        if (Studio.exporting) { phase = "running"; open(); return }
        phase = "setup"
        name = Studio.projectName          // editar el nombre rompe el binding: se re-sincroniza al abrir
        const pf = Math.round(Studio.fps)
        fps = [24, 25, 30, 60].indexOf(pf) >= 0 ? pf : 30
        // Las preferencias mandan: calidad y sonoridad por defecto.
        quality = Studio.exportQuality
        loudness = Studio.exportLoudness
        loudnessTarget = Studio.loudnessTarget
        // Como en Premiere, si hay área de trabajo se exporta ESA: el rango
        // viene marcado de fábrica (se puede quitar a mano).
        workOnly = hasWork
        open()
    }
    function formatBytes(b) {
        return b >= 1e9 ? (b / 1e9).toFixed(2) + " GB" : b >= 1e6 ? (b / 1e6).toFixed(1) + " MB" : Math.max(0, b / 1e3).toFixed(0) + " KB"
    }
    function formatTime(s) {
        if (!(s >= 0)) return "—"
        s = Math.round(s)
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0")
    }
    function start() {
        phase = "running"
        const m = { path: path, width: res.w, height: res.h, fps: fps, hevc: hevc, format: format, quality: quality, audio: isAudioOnly || (audio && !noAudioFmt) }
        if (workOnly && hasWork) { m.start = Studio.workStart; m.end = Studio.workEnd }
        // Normalización de sonoridad: solo si hay audio en el archivo.
        if (loudness && m.audio) { m.loudness = true; m.loudnessTarget = loudnessTarget }
        Studio.startExport(m)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 560
    modal: true
    focus: true
    padding: 24
    closePolicy: phase === "running" ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }

    Connections {
        target: Studio
        // También si la exportación se lanzó por otra vía (menú, prueba): se muestra el progreso.
        function onExportChanged() { if (Studio.exporting && dlg.phase !== "running") dlg.phase = "running" }
        function onExportFinished(ok, path, message) {
            dlg.resultPath = path
            dlg.resultMessage = message
            dlg.phase = ok ? "done" : (message === qsTr("cancelada") ? "setup" : "error")
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Carpeta de destino")
        onAccepted: dlg.folder = Studio.urlToPath(selectedFolder)   // ruta nativa (Windows: C:\…, UNC)
    }

    // Opción de un grupo (segmentado). Tecla Tab entre grupos, Espacio elige.
    component Choice: AbstractButton {
        id: ch
        property string sub
        // sin checkable: un clic en la opción ya elegida la «apagaba» y rompía su binding
        implicitHeight: sub ? 44 : 32
        Layout.fillWidth: true
        Layout.preferredWidth: 10          // todas las opciones del grupo, del mismo ancho
        focusPolicy: Qt.StrongFocus
        Accessible.name: sub ? text + ", " + sub : text
        contentItem: Item {   // centrado vertical (una Column directa queda pegada arriba)
            implicitWidth: choiceCol.implicitWidth
            implicitHeight: choiceCol.implicitHeight
            Column {
                id: choiceCol
                anchors.centerIn: parent
                spacing: 1
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: ch.text
                    color: ch.checked ? Theme.text1 : (ch.hovered ? Theme.text1 : Theme.text2)
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: ch.checked ? Font.Bold : Font.DemiBold }
                }
                Text {
                    visible: ch.sub.length > 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: ch.sub
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: 10 }
                }
                }
        }
        background: Rectangle {
            radius: Theme.radiusControl
            color: ch.checked ? Theme.interactiveTint : (ch.hovered ? Theme.surface3 : Theme.surface2)
            border.width: ch.visualFocus ? 2 : 1
            border.color: ch.checked || ch.visualFocus ? Theme.interactive : Theme.line
        }
    }
    component FieldLabel: Text {
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }

    contentItem: ColumnLayout {
        spacing: Theme.s4

        // ── cabecera ──────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: dlg.availableWidth
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: dlg.phase === "running" ? qsTr("Exportando…") : dlg.phase === "done" ? qsTr("Exportado") : qsTr("Exportar")
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
                }
                Text {
                    text: qsTr("%1 · %2 de duración").arg(Studio.projectName).arg(Studio.timecode(Studio.duration))
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
            }
            IconButton { visible: dlg.phase !== "running"; name: "close"; tip: qsTr("Cerrar (Esc)"); onClicked: dlg.close() }
        }

        // ── ajustes ───────────────────────────────────────────────────
        ColumnLayout {
            visible: dlg.phase === "setup"
            Layout.fillWidth: true
            spacing: Theme.s3

            FieldLabel { text: qsTr("Archivo") }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.s2
                TextField {
                    id: nameField
                    Layout.fillWidth: true
                    implicitHeight: 32
                    text: dlg.name
                    onTextEdited: dlg.name = text
                    color: Theme.text1
                    selectionColor: Theme.interactiveTint
                    font { family: Theme.sans; pixelSize: Theme.fontBase }
                    Accessible.name: qsTr("Nombre del archivo")
                    background: Rectangle {
                        radius: Theme.radiusControl; color: Theme.surface2
                        border.width: nameField.activeFocus ? 2 : 1
                        border.color: nameField.activeFocus ? Theme.interactive : Theme.line
                    }
                }
                Text {
                    text: dlg.isSequence ? qsTr("(carpeta)")
                        : dlg.ext
                    color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontSmall }
                }
                TextButton { kind: "secondary"; text: qsTr("Carpeta…"); onClicked: folderDialog.open() }
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                text: Studio.fileExists(dlg.path) ? qsTr("%1 — ya existe: se reemplazará").arg(dlg.path) : dlg.path
                color: Studio.fileExists(dlg.path) ? Theme.snap : Theme.text3
                font { family: Theme.mono; pixelSize: Theme.fontMeta }
            }

            FieldLabel { text: qsTr("Resolución"); visible: !dlg.isAudioOnly }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.s2
                visible: !dlg.isAudioOnly
                Repeater {
                    model: dlg.resolutions
                    Choice {
                        required property var modelData
                        required property int index
                        text: modelData.label
                        sub: modelData.w + "×" + modelData.h
                        checked: dlg.resIndex === index
                        onClicked: dlg.resIndex = index
                    }
                }
            }

            FieldLabel { text: qsTr("Fotogramas por segundo"); visible: !dlg.isAudioOnly }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.s2
                visible: !dlg.isAudioOnly
                Repeater {
                    model: [24, 25, 30, 60]
                    Choice {
                        required property int modelData
                        text: modelData + (Math.round(Studio.fps) === modelData ? qsTr(" (proyecto)") : "")
                        checked: dlg.fps === modelData
                        onClicked: dlg.fps = modelData
                    }
                }
            }

            FieldLabel { text: qsTr("Formato") }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.s2
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    Choice { text: "H.264"; sub: qsTr("se abre en todas partes"); checked: dlg.format === "h264"; onClicked: dlg.format = "h264" }
                    Choice { text: "HEVC (H.265)"; sub: qsTr("más liviano, QuickTime"); checked: dlg.format === "hevc"; onClicked: dlg.format = "hevc" }
                    Choice { text: "GIF"; sub: qsTr("animado para web"); checked: dlg.format === "gif"; onClicked: dlg.format = "gif" }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    Choice { text: "ProRes 4444"; sub: qsTr("con alfa, composición"); checked: dlg.format === "prores"; onClicked: dlg.format = "prores" }
                    Choice { text: "ProRes 422"; sub: qsTr("10 bits, hardware"); checked: dlg.format === "prores422"; onClicked: dlg.format = "prores422" }
                    Choice { text: "DNxHR"; sub: qsTr("Avid / Resolve / Premiere"); checked: dlg.format === "dnxhr"; onClicked: dlg.format = "dnxhr" }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    Choice { text: "QT Animation"; sub: qsTr("sin pérdida con alfa"); checked: dlg.format === "qtrle"; onClicked: dlg.format = "qtrle" }
                    Choice { text: qsTr("Secuencia PNG"); sub: qsTr("con alfa"); checked: dlg.format === "png"; onClicked: dlg.format = "png" }
                    Choice { text: qsTr("Secuencia EXR"); sub: qsTr("float32 VFX con alfa"); checked: dlg.format === "exr"; onClicked: dlg.format = "exr" }
                }
                // ── SOLO AUDIO: los dos formatos van juntos (mismo camino de
                // exportación: el mezclador del programa, sin video). ──
                FieldLabel { text: qsTr("Solo audio") }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    Choice {
                        text: "Audio WAV"; sub: qsTr("sin pérdida, 24-bit")
                        checked: dlg.format === "wav"; onClicked: dlg.format = "wav"
                    }
                    Choice {
                        text: "Audio MP3"; sub: dlg.mp3Encoder === "" ? qsTr("este FFmpeg no trae codificador MP3")
                                                                   : qsTr("compacto, %1 kb/s").arg(dlg.mp3Kbps)
                        enabled: dlg.mp3Encoder !== ""
                        checked: dlg.format === "mp3"; onClicked: dlg.format = "mp3"
                    }
                }
            }

            FieldLabel { text: qsTr("Calidad") }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.s2
                Repeater {
                    model: [qsTr("Normal"), qsTr("Alta"), qsTr("Máxima")]
                    Choice {
                        required property string modelData
                        required property int index
                        text: modelData
                        // En solo audio la calidad es la del AUDIO (el MP3 va
                        // a 128/192/320 kb/s), no la del video.
                        sub: dlg.isAudioOnly
                            ? (dlg.format === "mp3"
                                ? Math.round(Studio.exportBitrate(dlg.res.w, dlg.res.h, dlg.fps, dlg.hevc, index, dlg.format) / 1000) + " kb/s"
                                : (Studio.exportBitrate(dlg.res.w, dlg.res.h, dlg.fps, dlg.hevc, index, dlg.format) / 1e6).toFixed(1) + " Mb/s")
                            : (Studio.exportBitrate(dlg.res.w, dlg.res.h, dlg.fps, dlg.hevc, index) / 1e6).toFixed(1) + " Mb/s"
                        checked: dlg.quality === index
                        onClicked: dlg.quality = index
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                CheckBox {
                    id: audioBox
                    enabled: !dlg.noAudioFmt && !dlg.isAudioOnly
                    checked: dlg.isAudioOnly || (dlg.audio && !dlg.noAudioFmt)
                    onToggled: dlg.audio = checked
                    text: dlg.isAudioOnly ? (dlg.format === "mp3" ? qsTr("Audio MP3 estéreo (48 kHz)")
                                                               : qsTr("Audio PCM 24-bit estéreo (48 kHz)"))
                        : (dlg.noAudioFmt ? qsTr("Este formato no lleva audio")
                                          : qsTr("Incluir audio (AAC)"))
                    Accessible.name: text
                    indicator: Rectangle {
                        x: audioBox.leftPadding; anchors.verticalCenter: parent.verticalCenter
                        width: 16; height: 16; radius: 4
                        color: audioBox.checked ? Theme.interactive : Theme.surface2
                        border.width: audioBox.visualFocus ? 2 : 1
                        border.color: audioBox.checked || audioBox.visualFocus ? Theme.interactive : Theme.lineStrong
                        Text { anchors.centerIn: parent; visible: audioBox.checked; text: "✓"; color: Theme.ink; font { pixelSize: 11; weight: Font.Bold } }
                    }
                    contentItem: Text {
                        leftPadding: audioBox.indicator.width + 8
                        text: audioBox.text
                        color: audioBox.enabled ? Theme.text1 : Theme.text3
                        verticalAlignment: Text.AlignVCenter
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                }
                CheckBox {
                    id: workBox
                    visible: dlg.hasWork
                    checked: dlg.workOnly
                    onToggled: dlg.workOnly = checked
                    text: qsTr("Solo el área de trabajo (%1 s · %2 → %3)")
                          .arg(((Studio.workEnd - Studio.workStart) / 1e6).toFixed(1))
                          .arg(Studio.timecode(Studio.workStart))
                          .arg(Studio.timecode(Studio.workEnd))
                    Accessible.name: text
                    indicator: Rectangle {
                        x: workBox.leftPadding; anchors.verticalCenter: parent.verticalCenter
                        width: 16; height: 16; radius: 4
                        color: workBox.checked ? Theme.interactive : Theme.surface2
                        border.width: workBox.visualFocus ? 2 : 1
                        border.color: workBox.checked || workBox.visualFocus ? Theme.interactive : Theme.lineStrong
                        Text { anchors.centerIn: parent; visible: workBox.checked; text: "✓"; color: Theme.ink; font { pixelSize: 11; weight: Font.Bold } }
                    }
                    contentItem: Text {
                        leftPadding: workBox.indicator.width + 8
                        text: workBox.text
                        color: Theme.text1
                        verticalAlignment: Text.AlignVCenter
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: qsTr("≈ %1").arg(dlg.formatBytes(dlg.estBytes))
                    color: Theme.text2
                    font { family: Theme.mono; pixelSize: Theme.fontSmall }
                }
            }

            // ── sonoridad (EBU R128) ────────────────────────────────
            // El nivel que pide cada plataforma. Se mide el programa antes
            // de exportar y se ajusta al objetivo sin saturar.
            RowLayout {
                Layout.fillWidth: true
                visible: !dlg.isSequence
                spacing: 8
                CheckBox {
                    id: loudBox
                    enabled: dlg.audio
                    checked: dlg.loudness && dlg.audio
                    onToggled: dlg.loudness = checked
                    text: qsTr("Normalizar sonoridad")
                    Accessible.name: text
                    indicator: Rectangle {
                        x: loudBox.leftPadding; anchors.verticalCenter: parent.verticalCenter
                        width: 16; height: 16; radius: 4
                        color: loudBox.checked ? Theme.interactive : Theme.surface2
                        border.width: loudBox.visualFocus ? 2 : 1
                        border.color: loudBox.checked || loudBox.visualFocus ? Theme.interactive : Theme.lineStrong
                        Text { anchors.centerIn: parent; visible: loudBox.checked; text: "✓"; color: Theme.ink; font { pixelSize: 11; weight: Font.Bold } }
                    }
                    contentItem: Text {
                        leftPadding: loudBox.indicator.width + 8
                        text: loudBox.text
                        color: loudBox.enabled ? Theme.text1 : Theme.text3
                        verticalAlignment: Text.AlignVCenter
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                }
                ComboBox {
                    id: loudTarget
                    visible: dlg.loudness && dlg.audio
                    Layout.preferredWidth: 240
                    enabled: dlg.audio
                    model: dlg.loudnessPresets
                    textRole: "label"
                    valueRole: "lufs"
                    // Sigue al objetivo (que puede venir de las preferencias).
                    currentIndex: Math.max(0, dlg.loudnessPresets.findIndex(p => Math.abs(p.lufs - dlg.loudnessTarget) < 0.01))
                    onActivated: (i) => dlg.loudnessTarget = dlg.loudnessPresets[i].lufs
                    Accessible.name: qsTr("Objetivo de sonoridad")
                }
                Text {
                    visible: dlg.loudness && dlg.audio
                    text: dlg.loudnessTarget.toFixed(0) + " LUFS"
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontSmall }
                }
                Item { Layout.fillWidth: true }
            }
        }

        // ── progreso ──────────────────────────────────────────────────
        ColumnLayout {
            visible: dlg.phase === "running"
            Layout.fillWidth: true
            spacing: Theme.s2
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 8
                radius: 4
                color: Theme.surface3
                Accessible.role: Accessible.ProgressBar
                Accessible.name: qsTr("Progreso de la exportación")
                Rectangle {
                    width: parent.width * (Studio.exportTotal > 0 ? Math.min(1, Studio.exportDone / Studio.exportTotal) : 0)
                    height: parent.height
                    radius: 4
                    color: Theme.interactive
                    Behavior on width { NumberAnimation { duration: Theme.medium } }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("Fotograma %1 de %2").arg(Studio.exportDone).arg(Studio.exportTotal)
                    color: Theme.text1
                    font { family: Theme.mono; pixelSize: Theme.fontSmall }
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: Studio.exportTotal > 0 ? Math.floor(100 * Studio.exportDone / Studio.exportTotal) + " %" : ""
                    color: Theme.interactive
                    font { family: Theme.mono; pixelSize: Theme.fontSmall; weight: Font.Medium }
                }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("%1 fps · quedan %2 · %3 escritos").arg(Studio.exportFps.toFixed(0))
                          .arg(dlg.formatTime(Studio.exportEta)).arg(dlg.formatBytes(Studio.exportBytes))
                color: Theme.text3
                font { family: Theme.mono; pixelSize: Theme.fontMeta }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Codificador: %1. El visor se detiene mientras tanto; el resto de la app sigue respondiendo.").arg(Studio.exportEncoder)
                color: Theme.text4
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }

        // ── resultado ─────────────────────────────────────────────────
        ColumnLayout {
            visible: dlg.phase === "done" || dlg.phase === "error"
            Layout.fillWidth: true
            spacing: Theme.s2
            RowLayout {
                spacing: Theme.s2
                Rectangle {
                    Layout.preferredWidth: 22; Layout.preferredHeight: 22; radius: 11
                    color: dlg.phase === "done" ? Theme.interactiveTint : Theme.dangerTint
                    Text {
                        anchors.centerIn: parent
                        text: dlg.phase === "done" ? "✓" : "!"
                        color: dlg.phase === "done" ? Theme.interactive : Theme.danger
                        font { pixelSize: 12; weight: Font.Bold }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: dlg.phase === "done" ? dlg.resultMessage : qsTr("No se pudo exportar: %1").arg(dlg.resultMessage)
                    color: dlg.phase === "done" ? Theme.text1 : Theme.danger
                    font { family: Theme.sans; pixelSize: Theme.fontBase }
                }
            }
            Text {
                visible: dlg.phase === "done"
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                text: dlg.resultPath
                color: Theme.text3
                font { family: Theme.mono; pixelSize: Theme.fontMeta }
            }
        }

        // ── botones ───────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.s2
            spacing: Theme.s2
            Item { Layout.fillWidth: true }
            TextButton {
                visible: dlg.phase === "running"
                kind: "danger"
                text: qsTr("Cancelar exportación")
                onClicked: Studio.cancelExport()
            }
            TextButton {
                visible: dlg.phase === "done"
                kind: "secondary"
                text: Qt.platform.os === "osx" ? qsTr("Mostrar en Finder") : qsTr("Mostrar en la carpeta")
                onClicked: Studio.revealInFinder(dlg.resultPath)
            }
            TextButton {
                visible: dlg.phase === "setup"
                kind: "ghost"
                text: qsTr("Cancelar")
                onClicked: dlg.close()
            }
            TextButton {
                visible: dlg.phase === "setup"
                kind: "primary"
                text: qsTr("Exportar")
                enabled: Studio.engineReady && Studio.duration > 0
                onClicked: dlg.start()
            }
            TextButton {
                visible: dlg.phase === "done" || dlg.phase === "error"
                kind: dlg.phase === "done" ? "primary" : "secondary"
                text: qsTr("Cerrar")
                onClicked: dlg.close()
            }
        }
    }
}
