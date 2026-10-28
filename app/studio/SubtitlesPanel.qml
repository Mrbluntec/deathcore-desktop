import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import DeathcoreStudio

// Espacio de trabajo Subtítulos: todos los textos del proyecto en orden
// cronológico. Clic sitúa el cabezal y selecciona; el editor de abajo escribe
// sobre el texto seleccionado. Vive FUERA de la lista a propósito: al
// escribir, cada publicación del motor reconstruye el modelo y un editor
// dentro de un delegado moriría con cada tecla (el de TextPanel, que es el
// patrón copiado, tampoco está en un delegado). Escribir = un paso de
// deshacer y redibujo a los 120 ms de la última tecla. Estilos y animación
// por letra siguen en el inspector del clip (pestañas Texto y Animación).
ColumnLayout {
    id: panel
    property int clipId: 0
    signal selectClip(int id)     // Main lo conecta a la selección global

    readonly property var found: clipId > 0 ? Project.find(clipId) : null
    readonly property var selClip: found && found.clip.kind === "text" ? found.clip : null

    // Lo usa Main tras «Añadir en el cabezal»: la intención del usuario es
    // escribir, así que el editor recibe el foco sin esperar un clic.
    function focusEditor() { subtitleArea.forceActiveFocus() }

    // todos los clips de texto, por orden de inicio; la lista se rehace
    // sola porque Studio.tracks avisa en cada cambio del proyecto
    readonly property var items: {
        const out = []
        for (const t of Studio.tracks)
            for (const c of t.clips)
                if (c.kind === "text") out.push(c)
        out.sort((a, b) => a.start - b.start)
        return out
    }

    spacing: 8

    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        Text {
            Layout.fillWidth: true
            text: qsTr("SUBTÍTULOS Y TÍTULOS")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        TextButton {
            text: qsTr("Añadir en el cabezal")
            onClicked: Studio.addText()      // clipCreated lo selecciona solo
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        TextButton {
            text: qsTr("Importar SRT…")
            onClicked: srtImport.open()
        }
        TextButton {
            text: qsTr("Exportar SRT…")
            onClicked: srtExport.open()
        }
        Item { Layout.fillWidth: true }
    }
    Text {
        visible: panel.items.length === 0
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Aún no hay textos. «Añadir en el cabezal» crea uno en el instante actual; luego escríbalo aquí o en la pestaña Texto del inspector.")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // Intercambio con reproductores y editores: SRT y WebVTT al entrar, SRT al
    // salir (el formato que aceptan YouTube, VLC y cualquier editor).
    FileDialog {
        id: srtImport
        title: qsTr("Importar subtítulos")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Subtítulos (*.srt *.vtt)"), qsTr("Todos los archivos (*)")]
        onAccepted: Studio.importSubtitles(selectedFile.toString().replace("file://", ""))
    }
    FileDialog {
        id: srtExport
        title: qsTr("Exportar subtítulos")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Subtítulos (*.srt)")]
        defaultSuffix: "srt"
        currentFolder: Studio.defaultExportFolder()
        onAccepted: {
            let p = selectedFile.toString().replace("file://", "")
            if (!p.toLowerCase().endsWith(".srt")) p += ".srt"
            Studio.exportSubtitles(p)
        }
    }

    ListView {
        visible: panel.items.length > 0
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 2
        model: panel.items
        ScrollBar.vertical: ScrollBar { }

        delegate: Rectangle {
            id: row
            required property var modelData
            width: ListView.view.width
            readonly property bool active: modelData.id === panel.clipId
            implicitHeight: rowLayout.implicitHeight + 8
            radius: Theme.radiusButton
            color: row.active ? Theme.surface2 : (rowMa.containsMouse ? Theme.surface1 : "transparent")
            border.width: row.active ? 1 : 0
            border.color: Theme.line

            RowLayout {
                id: rowLayout
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 4 }
                spacing: 6
                Text {
                    text: Studio.timecode(row.modelData.start)
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
                Text {
                    Layout.fillWidth: true
                    text: row.modelData.name || qsTr("(vacío)")
                    elide: Text.ElideRight
                    color: row.modelData.name ? Theme.text1 : Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                Text {
                    text: Studio.timecode(row.modelData.duration)
                    color: Theme.text4
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
                IconButton {
                    visible: row.active
                    name: "trash"; size: 22
                    tip: qsTr("Quitar este texto")
                    onClicked: Studio.removeClip(row.modelData.id, false)
                }
            }

            MouseArea {
                id: rowMa
                anchors.fill: parent
                hoverEnabled: true
                onClicked: {
                    // desenfocar PRIMERO: si se estaba escribiendo, esto cierra
                    // el gesto y confirma el texto del clip VIEJO antes de
                    // seleccionar el nuevo (si no, lo tecleado tras el clic
                    // acabaría dentro del paso de deshacer del anterior)
                    if (subtitleArea.activeFocus) subtitleArea.focus = false
                    Studio.seek(row.modelData.start)
                    panel.selectClip(row.modelData.id)
                }
            }
        }
    }

    // ── editor del texto seleccionado (persistente: fuera de la lista) ──
    Rectangle {
        visible: !!panel.selClip
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(160, Math.max(56, subtitleArea.implicitHeight + 12))
        radius: Theme.radiusControl
        color: Theme.ink
        border.color: subtitleArea.activeFocus ? Theme.interactive : Theme.line
        TextArea {
            id: subtitleArea
            anchors.fill: parent
            anchors.margins: 4
            wrapMode: TextArea.Wrap
            color: Theme.text1
            selectionColor: Theme.interactive
            selectedTextColor: Theme.ink
            font { family: Theme.sans; pixelSize: Theme.fontBase }
            placeholderText: qsTr("Escriba el texto del subtítulo seleccionado…")
            placeholderTextColor: Theme.text3
            // El texto publicado entra solo cuando no se está escribiendo: cada
            // guardado republica y pisaba lo tecleado entre medias (cursor al final).
            Binding on text { value: panel.selClip && panel.selClip.text ? panel.selClip.text.text : ""; when: !subtitleArea.activeFocus; restoreMode: Binding.RestoreNone }
            // Una ráfaga de tecleo = un paso de deshacer: el gesto abre con la
            // primera tecla y cierra a 1,2 s de la última (no mientras dure el
            // foco: si no, otras ediciones se colaban en el mismo paso).
            property bool burst: false
            onActiveFocusChanged: if (!activeFocus) finish()
            onTextChanged: if (activeFocus) {
                if (!burst) { burst = true; Studio.beginGesture() }
                typing.restart(); idle.restart()
            }
            Keys.onShortcutOverride: (e) => e.accepted = (e.key === Qt.Key_Escape)   // Esc suelta el editor, no deselecciona
            Keys.onEscapePressed: focus = false
            function commit() {
                // sin cambio real no se edita: un paso vacío borraría la pila de rehacer
                if (panel.selClip && panel.selClip.text && panel.selClip.text.text !== subtitleArea.text)
                    Studio.setTextStyle(panel.selClip.id, { text: subtitleArea.text })
            }
            function finish() {
                if (typing.running) { typing.stop(); commit() }
                idle.stop()
                if (burst) { burst = false; Studio.endGesture(true) }
            }
            Timer { id: typing; interval: 120; onTriggered: subtitleArea.commit() }
            Timer { id: idle; interval: 1200; onTriggered: subtitleArea.finish() }
        }
    }
}