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

    // El estilo que comparten los subtítulos ✓ (la fuente, el ancho de línea,
    // la velocidad de lectura y la animación).
    readonly property var style: Studio.subtitleStyle
    function setStyle(changes) { Studio.setSubtitleStyle(changes) }

    // Los modelos de voz que se ofrecen ✓ (con los que ya están en la
    // máquina ✓).
    readonly property var voiceModels: Studio.voiceModels()
    property bool compactWorkspaceMode: false
    function modelReady(id) {
        for (const m of voiceModels) if (m.id === id) return m.ready
        return false
    }
    // Transcribe el clip elegido (el que está seleccionado en la línea de
    // tiempo ✓): su audio se vuelve subtítulos ✓.
    function transcribe() {
        if (!langBox.currentValue) return
        Studio.transcribeMedia(panel.clipId, langBox.currentValue)
    }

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

    // Los controles del estilo de los subtítulos (los mismos del diálogo de
    // composición ✓).
    component Num: TextField {
        implicitWidth: 84; implicitHeight: 26
        color: Theme.text1
        font { family: Theme.mono; pixelSize: 13 }
        selectByMouse: true
        background: Rectangle { radius: 5; color: Theme.ink; border.color: parent.activeFocus ? Theme.interactive : Theme.line }
    }
    component Combo: ComboBox {
        implicitHeight: 26
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    RowLayout {
        visible: !panel.compactWorkspaceMode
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
        visible: !panel.compactWorkspaceMode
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

    // ── El estilo de los subtítulos (desplazable en espacio Subtítulos) ─────
    Flickable {
        Layout.fillWidth: true
        Layout.fillHeight: panel.compactWorkspaceMode
        Layout.preferredHeight: panel.compactWorkspaceMode ? -1 : styleCard.implicitHeight
        contentWidth: width
        contentHeight: styleCard.implicitHeight
        clip: true
        interactive: panel.compactWorkspaceMode && contentHeight > height
        ScrollBar.vertical: ScrollBar { policy: panel.compactWorkspaceMode && parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
        Rectangle {
            id: styleCard
            width: parent.width
            implicitHeight: styleCol.implicitHeight + 16
            radius: Theme.radiusControl
            color: Theme.surface1
            border.color: Theme.line
            ColumnLayout {
                id: styleCol
            anchors { fill: parent; margins: 8 }
            spacing: 6
            Text {
                text: qsTr("ESTILO DE SUBTÍTULOS")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 8
                rowSpacing: 6
                Text { text: qsTr("Fuente"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                Combo {
                    Layout.fillWidth: true
                    model: Studio.fontFamilies()
                    currentIndex: Math.max(0, model.indexOf(panel.style.family || "Manrope"))
                    onActivated: panel.setStyle({ family: currentText })
                }
                Text { text: qsTr("Tamaño"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                Num {
                    Layout.fillWidth: true
                    text: String(Math.round(panel.style.size || 96))
                    validator: DoubleValidator { bottom: 8; top: 600 }
                    onEditingFinished: panel.setStyle({ size: Number(text) })
                }
                Text { text: qsTr("Peso"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                Combo {
                    Layout.fillWidth: true
                    model: [{ t: qsTr("Regular"), v: 400 }, { t: qsTr("Semi"), v: 600 }, { t: qsTr("Bold"), v: 700 }, { t: qsTr("Extra"), v: 800 }]
                    textRole: "t"; valueRole: "v"
                    currentIndex: Math.max(0, model.findIndex(m => m.v === (panel.style.weight || 800)))
                    onActivated: panel.setStyle({ weight: model[currentIndex].v })
                }
                Text { text: qsTr("Color texto"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                Row {
                    spacing: 4
                    Repeater {
                        model: ["#ffffffff", "#ffffeb3b", "#ff34e5a0", "#ff8b5cf6", "#ffff5a6e", "#ff0a0b0f"]
                        delegate: Rectangle {
                            required property string modelData
                            width: 18; height: 18; radius: 4
                            color: "#" + modelData.slice(3)
                            border.width: (panel.style.color || "").toLowerCase().slice(-6) === modelData.toLowerCase().slice(-6) ? 2 : 1
                            border.color: border.width === 2 ? Theme.accent : Theme.lineStrong
                            MouseArea { anchors.fill: parent; onClicked: panel.setStyle({ color: modelData }) }
                        }
                    }
                }
                Text { text: qsTr("Contorno"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                RowLayout {
                    spacing: 6
                    AppSwitch {
                        checked: !!panel.style.stroke
                        onToggled: panel.setStyle({ stroke: checked })
                        Accessible.name: qsTr("Activar contorno")
                    }
                    Num {
                        visible: !!panel.style.stroke
                        implicitWidth: 52
                        text: String(Math.round(panel.style.strokeWidth || 6))
                        validator: DoubleValidator { bottom: 1; top: 30 }
                        onEditingFinished: panel.setStyle({ strokeWidth: Number(text) })
                    }
                }
                Text { text: qsTr("Fondo caja"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                RowLayout {
                    spacing: 6
                    AppSwitch {
                        checked: !!panel.style.box
                        onToggled: panel.setStyle({ box: checked })
                        Accessible.name: qsTr("Activar fondo")
                    }
                    Slider {
                        visible: !!panel.style.box
                        Layout.fillWidth: true
                        from: 0.1; to: 1.0; stepSize: 0.05
                        value: 0.82
                        onMoved: {
                            const alpha = Math.round(value * 255).toString(16).padStart(2, "0")
                            panel.setStyle({ boxColor: "#" + alpha + "0a0b0f" })
                        }
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

            // Posición y márgenes (rejilla 3x3 + límites de líneas)
            Text {
                text: qsTr("POSICIÓN Y MÁRGENES")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                GridLayout {
                    columns: 3
                    columnSpacing: 3
                    rowSpacing: 3
                    Repeater {
                        model: 9
                        delegate: Rectangle {
                            required property int index
                            readonly property int col: index % 3
                            readonly property int rw: Math.floor(index / 3)
                            readonly property bool cur: (panel.style.align === undefined ? 1 : panel.style.align) === col && rw === 2
                            width: 22; height: 18; radius: 3
                            color: cur ? "#241c3d" : Theme.surface2
                            border.color: cur ? Theme.accent : Theme.line
                            Rectangle { anchors.centerIn: parent; width: 4; height: 4; radius: 2; color: cur ? "#b9a0ff" : Theme.text4 }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    panel.setStyle({ align: col })
                                    if (panel.clipId > 0) Studio.setProperty(panel.clipId, -1, "pos_y", [-0.72, 0.0, 0.0][rw])
                                }
                            }
                        }
                    }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 6
                    rowSpacing: 4
                    Text { text: qsTr("Car./línea"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                    Num {
                        implicitWidth: 54
                        text: String(panel.style.maxCharsPerLine || 0)
                        validator: IntValidator { bottom: 0; top: 200 }
                        onEditingFinished: panel.setStyle({ maxCharsPerLine: Math.round(Number(text)) })
                    }
                    Text { text: qsTr("Máx. líneas"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                    Num {
                        implicitWidth: 54
                        text: String(panel.style.maxLines || 0)
                        validator: IntValidator { bottom: 0; top: 10 }
                        onEditingFinished: panel.setStyle({ maxLines: Math.round(Number(text)) })
                    }
                    Text { text: qsTr("Vel. lect."); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                    Num {
                        implicitWidth: 54
                        text: String(panel.style.readingSpeed || 0)
                        validator: DoubleValidator { bottom: 0; top: 60 }
                        onEditingFinished: panel.setStyle({ readingSpeed: Number(text) })
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

            // Rejilla visual 4x2 de Animación de texto
            RowLayout {
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: qsTr("ANIMACIÓN DE TEXTO"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold } }
                Num {
                    implicitWidth: 52
                    text: String(panel.style.subAnimDur || 0.35)
                    validator: DoubleValidator { bottom: 0.05; top: 3 }
                    onEditingFinished: panel.setStyle({ subAnimDur: Number(text) })
                    ToolTip.visible: hovered; ToolTip.text: qsTr("Duración de la animación (s)")
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 4
                columnSpacing: 4
                rowSpacing: 4
                Repeater {
                    model: [
                        { v: "none", glyph: "⊘", t: qsTr("Ninguna") },
                        { v: "fade", glyph: "Aa", t: qsTr("Aparición") },
                        { v: "rise", glyph: "Aa↑", t: qsTr("Subir") },
                        { v: "slide", glyph: "Aa→", t: qsTr("Deslizar") },
                        { v: "grow", glyph: "Aa+", t: qsTr("Escala") },
                        { v: "bounce", glyph: "Aa⤴", t: qsTr("Rebote") },
                        { v: "pop", glyph: "Aa!", t: qsTr("Pop") },
                        { v: "typewriter", glyph: "A|", t: qsTr("Máquina") }
                    ]
                    delegate: AbstractButton {
                        id: animCardBtn
                        required property var modelData
                        readonly property bool cur: (panel.style.subAnim || "none") === modelData.v
                        Layout.fillWidth: true
                        implicitHeight: 40
                        hoverEnabled: true
                        onClicked: panel.setStyle({ subAnim: modelData.v })
                        background: Rectangle {
                            radius: 5
                            color: animCardBtn.cur ? "#241c3d" : (animCardBtn.hovered ? Theme.surface2 : Theme.ink)
                            border.width: animCardBtn.cur ? 1.5 : 1
                            border.color: animCardBtn.cur ? Theme.accent : Theme.line
                        }
                        contentItem: Column {
                            anchors.centerIn: parent
                            spacing: 2
                            Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.glyph; color: animCardBtn.cur ? Theme.text1 : "#b9a0ff"; font { family: Theme.sans; pixelSize: 13; weight: Font.Bold } }
                            Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.t; color: animCardBtn.cur ? Theme.text1 : Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                TextButton {
                    Layout.fillWidth: true
                    text: qsTr("Aplicar a todos")
                    onClicked: Studio.applySubtitleStyleToAll()
                }
                AbstractButton {
                    id: exportSrtBtn
                    Layout.fillWidth: true
                    implicitHeight: 32
                    hoverEnabled: true
                    onClicked: srtExport.open()
                    background: Rectangle { radius: Theme.radiusButton; color: exportSrtBtn.hovered ? "#7c4dff" : Theme.accent; border.color: "#b9a0ff" }
                    contentItem: Text { text: qsTr("Exportar SRT"); horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                }
            }
            }
        }
    }

    Text {
        visible: !panel.compactWorkspaceMode && panel.items.length === 0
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
        visible: !panel.compactWorkspaceMode && panel.items.length > 0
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

    // ── la transcripción (Vosk ✓, sin conexión ✓) ──────────────────────
    // El modelo de voz del idioma que se elija (se descarga la primera vez ✓)
    // y la transcripción del clip seleccionado: su audio se convierte en
    // subtítulos ✓.
    Rectangle {
        visible: !panel.compactWorkspaceMode
        Layout.fillWidth: true
        implicitHeight: vozCol.implicitHeight + 16
        radius: Theme.radiusControl
        color: Theme.surface1
        border.color: Theme.line
        ColumnLayout {
            id: vozCol
            anchors { fill: parent; margins: 8 }
            spacing: 6
            Text {
                text: qsTr("TRANSCRIPCIÓN")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("El motor de voz (Vosk) funciona sin conexión: se baja una vez el modelo del idioma y después transcribe el clip elegido.")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            Combo {
                id: langBox
                Layout.fillWidth: true
                model: panel.voiceModels
                textRole: "name"
                valueRole: "id"
            }
            RowLayout {
                spacing: 6
                TextButton {
                    text: qsTr("Descargar el modelo")
                    onClicked: Studio.downloadVoiceModel(langBox.currentValue)
                }
                Text {
                    Layout.fillWidth: true
                    visible: langBox.currentValue !== "" && panel.modelReady(langBox.currentValue)
                    text: qsTr("El modelo ya está en la máquina.")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
            }
            TextButton {
                text: qsTr("Transcribir el clip seleccionado")
                onClicked: panel.transcribe()
            }
        }
    }

    Item { visible: false; Layout.fillHeight: false }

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