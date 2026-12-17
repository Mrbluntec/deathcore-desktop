import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import QtQuick.Dialogs
import Qt.labs.platform as Platform
import DeathcoreStudio

// Biblioteca contextual: adapta sus subpestañas y secciones según el espacio
// de trabajo activo (0 Editar · 1 Animar · 2 Color · 3 Audio · 4 Subtítulos).
Rectangle {
    id: lib
    signal importRequested()
    signal selectClip(int id)
    signal penToolRequested()
    signal previewMedia(var media)
    property int workspace: 0
    property int tab: 0
    property int selectedClipId: 0
    property int selectedMediaId: 0
    property string elementGroup: "shapes"     // shapes | shaders | presets
    readonly property bool mediaFocused: mediaGrid.activeFocus || audioMediaList.activeFocus

    property string mediaCategory: "all"       // all | video | image | audio | comp
    property string mediaSearch: ""
    property string fxSearch: ""
    property string fxCategory: "all"          // all | motion | blur | color | stylize | sim | time
    property string audioFxSearch: ""
    property string subSearch: ""

    onWorkspaceChanged: {
        tab = 0
        mediaCategory = "all"
        if (workspace === 1 || workspace === 2) refreshThumbs()
    }

    readonly property var tabTitles: {
        switch (workspace) {
        case 0: return [qsTr("Medios"), qsTr("Transiciones"), qsTr("Títulos"), qsTr("Efectos"), qsTr("Elementos")]
        case 1: return [qsTr("Medios"), qsTr("Efectos"), qsTr("Elementos")]
        case 2: return [qsTr("Medios"), qsTr("Efectos"), qsTr("Looks")]
        case 3: return [qsTr("Audio del proyecto"), qsTr("Efectos de audio")]
        case 4: return [qsTr("Transcripción"), qsTr("Subtítulos"), qsTr("Estilos")]
        }
        return [qsTr("Medios"), qsTr("Efectos")]
    }

    readonly property bool showFullEffectsGrid: (workspace === 0 && tab === 3) || ((workspace === 1 || workspace === 2) && tab === 1)

    // Hay miniaturas si hay un clip seleccionado o uno bajo el cabezal.
    readonly property bool thumbsAvailable: {
        Studio.tracks
        return selectedClipId > 0 || Studio.tracks.some(t => t.clips.some(c => c.start <= Studio.position && Studio.position < c.start + c.duration))
    }

    function refreshThumbs() {
        if (showFullEffectsGrid && !Studio.playing) thumbTimer.restart()
    }
    // Insertar un medio en la línea de tiempo: si tiene un rango In/Out
    // memorizado (el Monitor de Origen los recuerda por medio), se inserta
    // el SUBCLIP; si no, el medio entero. En las imágenes, los modelos 3D y
    // las composiciones el rango no aplica.
    function insertMedia(m) {
        if (!m) return
        const rango = (m.kind === "video" || m.kind === "audio") ? WorkspaceLayout.rangeUs(m.id) : null
        if (rango) Studio.addSourceToTimelineRange(m.id, rango["in"], rango["out"])
        else Studio.addSourceToTimeline(m.id)
    }
    // El rótulo dice lo que va a pasar DE VERDAD (no dice «al final de la
    // pista principal» si el medio tiene rango: con rango el subclip entra en
    // el cabezal). El menú y el botón «+» usan el mismo texto.
    function textoInsertar(m) {
        if (!m) return ""
        const conRango = (m.kind === "video" || m.kind === "audio") && !!WorkspaceLayout.rangeUs(m.id)
        if (m.kind === "video")
            return conRango ? qsTr("Añadir el tramo In/Out al cabezal")
                            : qsTr("Añadir al final de la pista principal")
        if (m.kind === "audio")
            return conRango ? qsTr("Añadir el tramo In/Out a música y voz, en el cabezal")
                            : qsTr("Añadir a música y voz en el cabezal")
        return qsTr("Añadir como capa en el cabezal")
    }
    function elegido() {
        if (selectedMediaId > 0) {
            for (const m of (Studio.media || [])) if (m.id === selectedMediaId) return m
        }
        if (mediaGrid.currentIndex >= 0 && mediaGrid.currentIndex < filteredMedia.length)
            return filteredMedia[mediaGrid.currentIndex]
        return null
    }
    function quitarElegido() {
        const m = elegido()
        if (!m) return
        Studio.removeMedia(m.id)
        if (selectedMediaId === m.id) selectedMediaId = 0
    }

    // Aplica una transición rápida al clip seleccionado (a su unión siguiente si existe,
    // o como entrada de su pista en caso contrario).
    function applyQuickTransition(transType, layerType) {
        const targetId = selectedClipId > 0 ? selectedClipId : 0
        const info = targetId > 0 ? Project.find(targetId) : null
        if (info && info.track && info.clip) {
            const clips = info.track.clips || []
            for (const other of clips) {
                if (other.id !== info.clip.id && Math.abs(other.start - (info.clip.start + info.clip.duration)) <= 1000) {
                    Studio.setTransition(info.clip.id, other.id, transType, 500000, -1)
                    return
                }
                if (other.id !== info.clip.id && Math.abs((other.start + other.duration) - info.clip.start) <= 1000) {
                    Studio.setTransition(other.id, info.clip.id, transType, 500000, -1)
                    return
                }
            }
            if (!info.track.isAudio) {
                Studio.setLayerTransition(info.track.index, true, layerType, 0.5)
                return
            }
        }
        Studio.setLayerTransition(0, true, layerType, 0.5)
    }

    // Categorización del catálogo real del motor (Studio.effectNames) para la vista Animar/Editar.
    function effectCategoryOf(id) {
        if (/blur|glow|vignette|motion/.test(id)) return "blur"
        if (/color|sepia|black_white|wheel|curve|lut|hsl|day_night|teal|cinematic|invert/.test(id)) return "color"
        if (/time|echo|posterize/.test(id)) return "time"
        if (/particles/.test(id)) return "sim"
        if (/warp|twirl|bulge|displace|transform|tile|fisheye|light_sweep|linear_wipe|venetian_blinds|bend_it/.test(id)) return "motion"
        return "stylize"
    }

    readonly property var filteredMedia: {
        const list = Studio.media || []
        const q = mediaSearch.trim().toLowerCase()
        const cat = workspace === 3 ? (mediaCategory === "all" ? "audio_scope" : mediaCategory) : mediaCategory
        return list.filter(m => {
            if (cat === "audio_scope") {
                if (m.kind !== "audio" && m.kind !== "video") return false
            } else if (cat !== "all" && m.kind !== cat) {
                return false
            }
            if (q.length > 0 && !(m.name || "").toLowerCase().includes(q) && !(m.detail || "").toLowerCase().includes(q))
                return false
            return true
        })
    }

    readonly property var filteredEffects: {
        const all = Studio.effectNames || []
        const q = fxSearch.trim().toLowerCase()
        const cat = workspace === 2 ? "color" : fxCategory
        return all.filter(n => {
            if (cat !== "all" && effectCategoryOf(n) !== cat) return false
            if (q.length > 0 && !n.toLowerCase().includes(q) && !Theme.effectLabel(n).toLowerCase().includes(q)) return false
            return true
        })
    }

    readonly property var selectedEffects: {
        Studio.tracks
        const info = Project.find(selectedClipId)
        return info && info.clip ? info.clip.effects : []
    }

    readonly property var selClipInfo: {
        Studio.tracks
        return selectedClipId > 0 ? Project.find(selectedClipId) : null
    }
    readonly property var selClip: selClipInfo ? selClipInfo.clip : null

    readonly property var subtitleItems: {
        Studio.tracks
        const q = subSearch.trim().toLowerCase()
        const out = []
        for (const t of Studio.tracks) {
            for (const c of (t.clips || [])) {
                if (c.kind === "text") {
                    const txt = c.text ? (c.text.text || "") : (c.name || "")
                    if (q.length === 0 || txt.toLowerCase().includes(q))
                        out.push(c)
                }
            }
        }
        out.sort((a, b) => a.start - b.start)
        return out
    }

    onTabChanged: refreshThumbs()
    onSelectedClipIdChanged: refreshThumbs()
    Connections {
        target: Studio
        function onProjectChanged() { lib.refreshThumbs() }
        function onPositionChanged() { if (!Studio.playing && Math.abs(Studio.position - lib.thumbPos) > 1000) lib.refreshThumbs() }
        function onPlayingChanged() { lib.refreshThumbs() }
    }
    property real thumbPos: -1
    Timer { id: thumbTimer; interval: 350; onTriggered: { lib.thumbPos = Studio.position; Studio.requestFxThumbs(lib.selectedClipId) } }

    color: "transparent"
    Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

    // ── componentes reutilizables internos ─────────────────────────────────
    component SearchBox: TextField {
        id: sb
        Layout.fillWidth: true
        placeholderTextColor: Theme.text3
        color: Theme.text1
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
        leftPadding: 28
        rightPadding: 8
        background: Rectangle {
            implicitHeight: 32
            radius: Theme.radiusControl
            color: Theme.surface1
            border { width: sb.activeFocus ? 1.5 : 1; color: sb.activeFocus ? Theme.accent : Theme.lineStrong }
            IconImage {
                x: 8; anchors.verticalCenter: parent.verticalCenter
                source: "icons/search.svg"; sourceSize: Qt.size(13, 13); color: Theme.text3
            }
        }
    }

    component CategoryTree: ColumnLayout {
        id: ctree
        property var rowsData: []
        property string currentKey: "all"
        signal selected(string key)
        Layout.fillWidth: true
        spacing: 2
        Repeater {
            model: ctree.rowsData
            delegate: Rectangle {
                id: crow
                required property var modelData
                readonly property bool active: ctree.currentKey === modelData.key
                Layout.fillWidth: true
                Layout.preferredHeight: 24
                radius: 4
                color: active ? "#1d1933" : (cma.containsMouse ? Theme.surface2 : "transparent")
                RowLayout {
                    anchors { fill: parent; leftMargin: 6; rightMargin: 6 }
                    spacing: 6
                    Text { text: crow.active ? "▾" : "▸"; color: crow.active ? "#b9a0ff" : Theme.text4; font.pixelSize: 10 }
                    Text { text: crow.modelData.icon || "📁"; color: crow.active ? "#b9a0ff" : Theme.text3; font.pixelSize: 11 }
                    Text {
                        Layout.fillWidth: true
                        text: crow.modelData.label
                        elide: Text.ElideRight
                        color: crow.active ? Theme.text1 : Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: crow.active ? Font.DemiBold : Font.Normal }
                    }
                    Text {
                        visible: crow.modelData.count !== undefined
                        text: String(crow.modelData.count)
                        color: crow.active ? "#b9a0ff" : Theme.text4
                        font { family: Theme.mono; pixelSize: 10 }
                    }
                }
                MouseArea { id: cma; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: ctree.selected(crow.modelData.key) }
            }
        }
    }

    component MediaCardGrid: GridView {
        id: mg
        property var items: []
        signal rightClicked(var item)
        cellWidth: Math.max(160, width)
        cellHeight: 64
        clip: true
        activeFocusOnTab: true
        keyNavigationEnabled: true
        model: items
        Keys.onReturnPressed: if (currentIndex >= 0 && items[currentIndex]) lib.insertMedia(items[currentIndex])
        Keys.onEnterPressed: if (currentIndex >= 0 && items[currentIndex]) lib.insertMedia(items[currentIndex])
        Keys.onShortcutOverride: (e) => {
            if (e.key === Qt.Key_Delete || e.key === Qt.Key_Backspace || e.key === Qt.Key_Return || e.key === Qt.Key_Enter)
                e.accepted = true
        }
        Keys.onPressed: (e) => {
            if (e.key === Qt.Key_Delete || e.key === Qt.Key_Backspace) {
                lib.quitarElegido()
                e.accepted = true
            }
        }
        delegate: Item {
            id: cardWrap
            required property var modelData
            required property int index
            width: GridView.view.cellWidth
            height: GridView.view.cellHeight
            readonly property bool selectedCard: modelData.id === lib.selectedMediaId || (GridView.isCurrentItem && mg.activeFocus)
            // El medio tiene un rango In/Out memorizado en el Monitor de
            // Origen: al insertarlo entra el subclip, no el medio entero.
            readonly property bool hasRange: (modelData.kind === "video" || modelData.kind === "audio")
                                             && !!WorkspaceLayout.rangeOf(modelData.id)
            Rectangle {
                anchors { fill: parent; topMargin: 3; bottomMargin: 3; leftMargin: 1; rightMargin: 1 }
                radius: 10
                color: cardWrap.selectedCard ? Theme.glassAccentBg : (hov.containsMouse ? Theme.glassHover : Theme.glassBgSoft)
                border.width: 1
                border.color: cardWrap.selectedCard ? Theme.accentLight : (hov.containsMouse ? Theme.glassBorderStrong : Theme.glassBorder)
                Behavior on color { ColorAnimation { duration: Theme.quick } }

                RowLayout {
                    anchors { fill: parent; leftMargin: 7; rightMargin: 8; topMargin: 6; bottomMargin: 6 }
                    spacing: 10

                    // Miniatura 16:9 redondeada a la izquierda (referencias 2 y 3)
                    Rectangle {
                        Layout.preferredWidth: 68
                        Layout.preferredHeight: 44
                        radius: 6
                        clip: true
                        readonly property var look: ({
                            missing: [Theme.dangerTint, "icons/alert.svg", Theme.danger],
                            video:   ["#0f2d24", "icons/film.svg", Theme.interactive],
                            audio:   ["#1a1738", "icons/volume.svg", Theme.accentLight],
                            model3d: ["#1c193d", "icons/cube.svg", Theme.accentLight],
                            comp:    ["#2a1d4a", "icons/layers.svg", "#c9b2ff"],
                            image:   ["#151c2e", "icons/image.svg", "#b9a0ff"]
                        })[cardWrap.modelData.kind] || ["#151c2e", "icons/image.svg", "#b9a0ff"]
                        color: look[0]
                        border.color: Theme.line

                        Image {
                            anchors.fill: parent
                            visible: cardWrap.modelData.kind === "image" && !!(cardWrap.modelData.path && cardWrap.modelData.path.length > 0)
                            source: visible ? ("file://" + cardWrap.modelData.path) : ""
                            fillMode: Image.PreserveAspectCrop
                            smooth: true
                            mipmap: true
                        }
                        IconImage {
                            visible: !(cardWrap.modelData.kind === "image" && !!(cardWrap.modelData.path && cardWrap.modelData.path.length > 0))
                            anchors.centerIn: parent
                            source: parent.look[1]
                            sourceSize: Qt.size(20, 20)
                            color: parent.look[2]
                        }
                        Rectangle {
                            visible: !!cardWrap.modelData.inTimeline
                            anchors { left: parent.left; top: parent.top; margins: 4 }
                            width: 7; height: 7; radius: 3.5; color: Theme.interactive
                        }
                        // La insignia del rango: el medio tiene In/Out
                        // memorizados, así que se inserta el subclip.
                        Rectangle {
                            visible: cardWrap.hasRange
                            anchors { right: parent.right; top: parent.top; margins: 3 }
                            width: rangeTag.implicitWidth + 8; height: 13; radius: 3
                            color: Theme.accentTint
                            border.color: Theme.accent
                            border.width: 1
                            Text {
                                id: rangeTag
                                anchors.centerIn: parent
                                text: "IN/OUT"
                                color: Theme.accentLight
                                font { family: Theme.mono; pixelSize: 8; weight: Font.Bold }
                            }
                        }
                    }

                    // Nombre + subtítulo técnico
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            Layout.fillWidth: true
                            text: cardWrap.modelData.name
                            elide: Text.ElideMiddle
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: cardWrap.modelData.detail || (cardWrap.modelData.kind || "").toUpperCase()
                            elide: Text.ElideRight
                            color: Theme.text3
                            font { family: Theme.sans; pixelSize: 10 }
                        }
                    }

                    // Duración o acciones rápidas en hover
                    Text {
                        visible: !hov.containsMouse && (cardWrap.modelData.duration || 0) > 0
                        text: Studio.timecode(cardWrap.modelData.duration || 0).slice(0, 8)
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: 10 }
                    }
                    Row {
                        visible: hov.containsMouse || cardWrap.selectedCard
                        spacing: 2
                        IconButton {
                            name: "plus"; size: 22; tint: Theme.interactive
                            tip: lib.textoInsertar(cardWrap.modelData)
                            onClicked: lib.insertMedia(cardWrap.modelData)
                        }
                        IconButton {
                            name: "trash"; size: 22; tint: Theme.danger
                            tip: qsTr("Eliminar del proyecto (Supr / ⌫)")
                            onClicked: {
                                if (lib.selectedMediaId === cardWrap.modelData.id) lib.selectedMediaId = 0
                                Studio.removeMedia(cardWrap.modelData.id)
                            }
                        }
                    }
                }

                MouseArea {
                    id: hov
                    anchors.fill: parent
                    anchors.rightMargin: (hov.containsMouse || cardWrap.selectedCard) ? 54 : 0
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor
                    onClicked: (m) => {
                        mg.currentIndex = cardWrap.index
                        lib.selectedMediaId = cardWrap.modelData.id
                        mg.forceActiveFocus()
                        if (m.button === Qt.RightButton) { mg.rightClicked(cardWrap.modelData); return }
                        WorkspaceLayout.sourceMedia = cardWrap.modelData
                        WorkspaceLayout.sourceMediaId = cardWrap.modelData.id
                    }
                    onDoubleClicked: (m) => { if (m.button === Qt.LeftButton) lib.insertMedia(cardWrap.modelData) }
                }
                ToolTip.visible: hov.containsMouse
                ToolTip.delay: 700
                ToolTip.text: cardWrap.modelData.name + " · " + (cardWrap.modelData.detail || "") + "\n" + qsTr("Clic: ver en Origen · Doble clic: bajar al timeline")
            }
        }
    }

    component QuickTransCard: AbstractButton {
        id: qtc
        property string title
        property int transType: 1
        property int layerType: 1
        Layout.fillWidth: true
        Layout.preferredHeight: 54
        focusPolicy: Qt.StrongFocus
        onClicked: lib.applyQuickTransition(transType, layerType)
        ToolTip.visible: hovered; ToolTip.delay: 500
        ToolTip.text: qsTr("Aplicar transición «%1» al clip seleccionado").arg(title)
        background: Rectangle {
            radius: Theme.radiusControl
            color: qtc.hovered ? "#271f42" : Theme.surface1
            border.color: qtc.hovered ? Theme.accent : Theme.line
        }
        contentItem: ColumnLayout {
            spacing: 4
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: 4
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: "#2b2048" }
                    GradientStop { position: 0.5; color: "#4d3580" }
                    GradientStop { position: 1.0; color: "#191c28" }
                }
            }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qtc.title
                elide: Text.ElideRight
                color: Theme.text1
                font { family: Theme.sans; pixelSize: 10; weight: Font.DemiBold }
            }
        }
    }

    function tabIconOf(title) {
        if (title.indexOf("Medio") >= 0) return "film"
        if (title.indexOf("Transic") >= 0) return "sync"
        if (title.indexOf("Título") >= 0) return "text"
        if (title.indexOf("Efecto") >= 0) return "sparkle"
        if (title.indexOf("Elemento") >= 0) return "cube"
        if (title.indexOf("Look") >= 0) return "color"
        if (title.indexOf("Audio") >= 0) return "volume"
        return "captions"
    }
    function shortTabLabel(title) {
        if (title === qsTr("Transiciones")) return qsTr("Transic.")
        if (title === qsTr("Elementos")) return qsTr("3D / FX")
        if (title === qsTr("Audio del proyecto")) return qsTr("Audio")
        if (title === qsTr("Efectos de audio")) return qsTr("FX Audio")
        if (title === qsTr("Transcripción")) return qsTr("Voz→Txt")
        return title
    }

    // ── cuerpo principal (ancho completo limpio como en las referencias) ──
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Selector compacto de secciones internas de Biblioteca (Medios · Transic. · Títulos · Efectos · 3D/FX)
        Flickable {
            visible: lib.tabTitles.length > 1
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            contentWidth: libSecRow.implicitWidth + 16
            contentHeight: height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Row {
                id: libSecRow
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                Repeater {
                    model: lib.tabTitles
                    delegate: ChoiceChip {
                        required property string modelData
                        required property int index
                        Layout.fillWidth: false
                        implicitHeight: 26
                        iconName: lib.tabIconOf(modelData)
                        text: lib.shortTabLabel(modelData)
                        current: lib.tab === index
                        onClicked: lib.tab = index
                    }
                }
            }
        }

        // ─────────────────────────────────────────────────────────────────
        // VISTA 1: MEDIOS + CONTEXTO INFERIOR (Editar=Transiciones, Animar/Color=Efectos)
        // ─────────────────────────────────────────────────────────────────
        ColumnLayout {
            visible: lib.workspace !== 3 && lib.workspace !== 4 && lib.tab === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s2
            spacing: Theme.s2

            // Botón prominente ancho completo "↑ Importar" (exacto a las referencias)
            AbstractButton {
                id: bigImportBtn
                Layout.fillWidth: true
                implicitHeight: 38
                hoverEnabled: true
                onClicked: lib.importRequested()
                ToolTip.visible: hovered; ToolTip.delay: 400
                ToolTip.text: qsTr("Importar video, audio, imágenes o modelos 3D (⌘I)")
                scale: bigImportBtn.down ? 0.98 : 1.0
                Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
                contentItem: Item {
                    Row {
                        anchors.centerIn: parent
                        spacing: 7
                        IconImage {
                            anchors.verticalCenter: parent.verticalCenter
                            source: "icons/import.svg"
                            sourceSize: Qt.size(15, 15)
                            color: Theme.ink
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Importar")
                            color: Theme.ink
                            font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
                        }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusButton
                    color: bigImportBtn.hovered ? "#48f0b4" : Theme.interactive
                    Behavior on color { ColorAnimation { duration: Theme.quick } }
                }
            }

            SearchBox {
                Layout.fillWidth: true
                placeholderText: qsTr("Buscar archivos…")
                onTextChanged: lib.mediaSearch = text
            }

            // Filtros compactos sin emojis (deja 3× más espacio para las miniaturas)
            Flow {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: [
                        { key: "all",     label: qsTr("Todos") },
                        { key: "video",   label: qsTr("Video") },
                        { key: "image",   label: qsTr("Img") },
                        { key: "audio",   label: qsTr("Audio") },
                        { key: "model3d", label: qsTr("3D") }
                    ]
                    delegate: ChoiceChip {
                        required property var modelData
                        text: modelData.label
                        current: lib.mediaCategory === modelData.key
                        Layout.fillWidth: false
                        implicitHeight: 24
                        onClicked: lib.mediaCategory = modelData.key
                    }
                }
            }

            // Rejilla de medios (con Drag&Drop integrado)
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: 170
                MediaCardGrid {
                    id: mediaGrid
                    anchors.fill: parent
                    items: lib.filteredMedia
                    visible: items.length > 0
                    onRightClicked: (item) => mediaMenu.openFor(item)
                }
                Rectangle {
                    anchors.fill: parent
                    visible: mediaGrid.items.length === 0
                    radius: Theme.radiusButton
                    color: dropAreaMain.containsDrag ? Theme.interactiveTint : Theme.surface1
                    border { width: 1; color: dropAreaMain.containsDrag ? Theme.interactive : Theme.lineStrong }
                    ColumnLayout {
                        anchors.centerIn: parent
                        width: parent.width - 24
                        spacing: 6
                        IconImage { Layout.alignment: Qt.AlignHCenter; source: "icons/import.svg"; sourceSize: Qt.size(20, 20); color: Theme.text3 }
                        Text {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            text: dropAreaMain.containsDrag ? qsTr("Suelte los archivos aquí") : qsTr("Arrastre aquí video, audio o imágenes o pulse Importar")
                            color: Theme.text3
                            font { family: Theme.sans; pixelSize: Theme.fontMeta }
                        }
                    }
                }
                DropArea {
                    id: dropAreaMain
                    anchors.fill: parent
                    keys: ["text/uri-list"]
                    onDropped: (ev) => { if (ev.hasUrls) for (const u of ev.urls) Studio.importMedia(u) }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }

            // Mitad inferior en EDITAR (0): oculta aquí porque ya tiene su propia pestaña "Transic." en el riel
            ColumnLayout {
                visible: false
                Layout.fillWidth: true
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: qsTr("Transiciones rápidas"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                    Item { Layout.fillWidth: true }
                    Text { text: String(Theme.transitions.length); color: Theme.text4; font { family: Theme.mono; pixelSize: 10 } }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: 4
                    rowSpacing: 4
                    QuickTransCard { title: qsTr("Disolución"); transType: 1; layerType: 1 }
                    QuickTransCard { title: qsTr("Barrido"); transType: 103; layerType: 2 }
                    QuickTransCard { title: qsTr("Zoom"); transType: 104; layerType: 6 }
                    QuickTransCard { title: qsTr("Empuje"); transType: 113; layerType: 3 }
                    QuickTransCard { title: qsTr("Desenfoque"); transType: 128; layerType: 1 }
                    QuickTransCard { title: qsTr("Destello"); transType: 118; layerType: 1 }
                }
                AbstractButton {
                    id: allTrBtn
                    Layout.fillWidth: true
                    implicitHeight: 24
                    hoverEnabled: true
                    onClicked: lib.tab = 1
                    contentItem: Text { text: qsTr("Ver las %1 transiciones →").arg(Theme.transitions.length); horizontalAlignment: Text.AlignHCenter; color: "#b9a0ff"; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold } }
                    background: Rectangle { radius: 4; color: allTrBtn.hovered ? Theme.surface2 : Theme.surface1; border.color: Theme.line }
                }
            }

            // Mitad inferior en ANIMAR (1) / COLOR (2): Buscador y árbol rápido de efectos
            ColumnLayout {
                visible: lib.workspace === 1 || lib.workspace === 2
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: 210
                spacing: 6
                SearchBox {
                    placeholderText: lib.workspace === 2 ? qsTr("Buscar efectos de color…") : qsTr("Buscar efectos…")
                    onTextChanged: lib.fxSearch = text
                }
                Row {
                    visible: lib.workspace === 1
                    Layout.fillWidth: true
                    spacing: 3
                    Repeater {
                        model: [
                            { k: "all", t: qsTr("Todos") },
                            { k: "motion", t: qsTr("Mov.") },
                            { k: "blur", t: qsTr("Luz/Blur") },
                            { k: "color", t: qsTr("Color") },
                            { k: "stylize", t: qsTr("Estilo") },
                            { k: "sim", t: qsTr("Partíc.") }
                        ]
                        delegate: AbstractButton {
                            required property var modelData
                            readonly property bool cur: lib.fxCategory === modelData.k
                            implicitHeight: 20
                            leftPadding: 6; rightPadding: 6
                            onClicked: lib.fxCategory = modelData.k
                            contentItem: Text { text: modelData.t; color: cur ? Theme.text1 : Theme.text3; font { family: Theme.sans; pixelSize: 10; weight: cur ? Font.Bold : Font.Normal } }
                            background: Rectangle { radius: 4; color: cur ? "#241c3d" : Theme.surface1; border.color: cur ? Theme.accent : Theme.line }
                        }
                    }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 2
                    model: lib.filteredEffects
                    delegate: Rectangle {
                        required property string modelData
                        Layout.fillWidth: true
                        width: ListView.view.width
                        height: 26
                        radius: 4
                        readonly property bool applied: lib.selectedEffects.includes(modelData)
                        color: efMa.containsMouse ? Theme.surface2 : (applied ? Theme.interactiveTint : "transparent")
                        RowLayout {
                            anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                            spacing: 6
                            Text { text: applied ? "✓" : "✦"; color: applied ? Theme.interactive : "#b9a0ff"; font.pixelSize: 10 }
                            Text {
                                Layout.fillWidth: true
                                text: Theme.effectLabel(modelData)
                                elide: Text.ElideRight
                                color: Theme.text1
                                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: applied ? Font.Bold : Font.Normal }
                            }
                            Text { text: "+"; color: efMa.containsMouse ? Theme.interactive : Theme.text4; font { family: Theme.mono; pixelSize: 12 } }
                        }
                        MouseArea {
                            id: efMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onDoubleClicked: Studio.addEffect(lib.selectedClipId, modelData)
                            onClicked: Studio.addEffect(lib.selectedClipId, modelData)
                        }
                    }
                }
            }
        }

        // ─────────────────────────────────────────────────────────────────
        // VISTA 2: TRANSICIONES COMPLETAS (Editar -> tab 1)
        // ─────────────────────────────────────────────────────────────────
        ColumnLayout {
            visible: lib.workspace === 0 && lib.tab === 1
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s2
            spacing: Theme.s2
            Text {
                Layout.fillWidth: true
                text: qsTr("Haga clic para aplicar la transición al clip o unión elegida.")
                wrapMode: Text.WordWrap
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            GridView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                cellWidth: Math.max(84, Math.floor(width / 3))
                cellHeight: 60
                model: Theme.transitions
                delegate: Item {
                    required property var modelData
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight
                    QuickTransCard {
                        anchors { fill: parent; margins: 2 }
                        title: modelData.name
                        transType: modelData.type
                        layerType: modelData.type === 104 ? 6 : (modelData.type === 103 ? 2 : 1)
                    }
                }
            }
        }

        // ─────────────────────────────────────────────────────────────────
        // VISTA 3: TÍTULOS Y PLANTILLAS (Editar -> tab 2 o tab 4, Animar/Color -> tab 2)
        // ─────────────────────────────────────────────────────────────────
        ColumnLayout {
            visible: (lib.workspace === 0 && (lib.tab === 2 || lib.tab === 4)) || ((lib.workspace === 1 || lib.workspace === 2) && lib.tab === 2)
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s3
            spacing: Theme.s2
            Text {
                text: lib.workspace === 0 && lib.tab === 2 ? qsTr("TÍTULOS Y GRÁFICOS EN EL CABEZAL")
                    : lib.workspace === 2 ? qsTr("AJUSTES DE COLOR Y LOOKS")
                    : qsTr("FIGURAS, SHADERS Y ELEMENTOS")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
            }
            RowLayout {
                visible: (lib.workspace === 0 && lib.tab === 4) || (lib.workspace === 1 && lib.tab === 2)
                Layout.fillWidth: true
                spacing: 5
                ChoiceChip { text: qsTr("Figuras"); current: lib.elementGroup === "shapes"; onClicked: lib.elementGroup = "shapes" }
                ChoiceChip { text: qsTr("3D"); current: lib.elementGroup === "3d"; onClicked: lib.elementGroup = "3d" }
                ChoiceChip { text: qsTr("Shaders"); current: lib.elementGroup === "shaders"; onClicked: lib.elementGroup = "shaders" }
                ChoiceChip { text: qsTr("Plantillas"); current: lib.elementGroup === "presets"; onClicked: lib.elementGroup = "presets" }
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 8
                clip: true
                model: {
                    if (lib.workspace === 0 && lib.tab === 2) return [
                        { title: qsTr("Título principal (Hero)"), desc: qsTr("Tipografía audaz centrada con pop de entrada"), run: () => Studio.addTitle({ text: qsTr("TÍTULO PRINCIPAL"), style: { size: 120, weight: 800, align: 1 } }) },
                        { title: qsTr("Zócalo / Lower Third"), desc: qsTr("Rótulo inferior con caja oscura translúcida"), run: () => Studio.addTitle({ text: qsTr("Nombre · Cargo"), pos_y: 0.65, style: { size: 54, weight: 700, align: 0, box: true } }) },
                        { title: qsTr("Llamada de marca"), desc: qsTr("Subtítulo minimalista en la parte baja"), run: () => Studio.addTitle({ text: qsTr("MÁS ALLÁ DEL RENDIMIENTO"), pos_y: 0.72, style: { size: 42, weight: 600, align: 1 } }) },
                        { title: qsTr("Rectángulo de fondo"), desc: qsTr("Forma vectorial editable en el cabezal"), run: () => Studio.addShape({ type: "rect", style: { w: 0.6, h: 0.2 } }) },
                        { title: qsTr("Flecha señaladora"), desc: qsTr("Trazo animado para destacar un detalle"), run: () => Studio.addShape({ type: "arrow", style: { w: 0.45, h: 0.12, draw: "in" }, anim: { "in": "none", "out": "none" } }) }
                    ]
                    if (lib.workspace === 2) return [
                        { title: qsTr("Pila de etalonaje completa"), desc: qsTr("Añade ruedas de color + curvas + LUT"), run: () => Studio.ensureColorGrade(lib.selectedClipId) },
                        { title: qsTr("Teal y naranja (Cinemático)"), desc: qsTr("Contraste frío/cálido para comerciales"), run: () => Studio.addEffect(lib.selectedClipId, "look_teal_orange") },
                        { title: qsTr("Look Cinemático"), desc: qsTr("Curva fílmica con suaves sombras elevadas"), run: () => Studio.addEffect(lib.selectedClipId, "cinematic") },
                        { title: qsTr("Grano de película"), desc: qsTr("Textura orgánica de 35 mm"), run: () => Studio.addEffect(lib.selectedClipId, "film_grain") },
                        { title: qsTr("Viñeta suave"), desc: qsTr("Oscurece las esquinas para centrar la mirada"), run: () => Studio.addEffect(lib.selectedClipId, "vignette") },
                        { title: qsTr("Esquinas redondas"), desc: qsTr("Curva las esquinas de la capa; el radio es animable"), run: () => Studio.addEffect(lib.selectedClipId, "round_corners") }
                    ]
                    if (lib.elementGroup === "shapes") return [
                        { title: qsTr("✒ Dibujar con Pluma (Pen Tool)"), desc: qsTr("Crea cualquier figura Bézier personalizada en el visor"), run: () => lib.penToolRequested() },
                        { title: qsTr("Rectángulo"), desc: qsTr("Forma geométrica con relleno, borde y degradado"), run: () => Studio.addShape({ type: "rect", style: { w: 0.45, h: 0.28, fill: true, fillColor: "#ff8b5cf6" } }) },
                        { title: qsTr("Rectángulo redondeado"), desc: qsTr("Tarjeta o cápsula suave con esquinas redondeadas"), run: () => Studio.addShape({ type: "rect", style: { w: 0.50, h: 0.22, cornerRadius: 0.08, fill: true, fillColor: "#ff06d6a0" } }) },
                        { title: qsTr("Círculo / Elipse"), desc: qsTr("Círculo vectorial perfecto o elipse animable"), run: () => Studio.addShape({ type: "ellipse", style: { w: 0.34, h: 0.34, fill: true, fillColor: "#ff5ab4ff" } }) },
                        { title: qsTr("Triángulo"), desc: qsTr("Polígono regular de 3 lados editable"), run: () => Studio.addShape({ type: "polygon", style: { w: 0.36, h: 0.36, points: 3, fill: true, fillColor: "#ffffb547" } }) },
                        { title: qsTr("Pentágono"), desc: qsTr("Polígono regular de 5 lados"), run: () => Studio.addShape({ type: "polygon", style: { w: 0.36, h: 0.36, points: 5, fill: true, fillColor: "#ffff5a6e" } }) },
                        { title: qsTr("Hexágono"), desc: qsTr("Polígono regular de 6 lados"), run: () => Studio.addShape({ type: "polygon", style: { w: 0.36, h: 0.36, points: 6, fill: true, fillColor: "#ff8b5cf6" } }) },
                        { title: qsTr("Estrella (5 puntas)"), desc: qsTr("Estrella vectorial con radio interior ajustable"), run: () => Studio.addShape({ type: "star", style: { w: 0.38, h: 0.38, points: 5, fill: true, fillColor: "#ffffb547" } }) },
                        { title: qsTr("Flecha animada"), desc: qsTr("Flecha con Trim Path de entrada"), run: () => Studio.addShape({ type: "arrow", style: { w: 0.48, h: 0.14, stroke: true, strokeColor: "#ffffffff", strokeWidth: 8, draw: "in" }, anim: { "in": "none", "out": "none" } }) },
                        { title: qsTr("Línea / Separador"), desc: qsTr("Trazo limpio con animación de dibujado"), run: () => Studio.addShape({ type: "line", style: { w: 0.55, h: 0.02, stroke: true, strokeColor: "#ff06d6a0", strokeWidth: 6, draw: "in" }, anim: { "in": "none", "out": "none" } }) }
                    ]
                    if (lib.elementGroup === "3d") return [
                        { title: qsTr("Cámara 3D (Capa After Effects)"), desc: qsTr("Añade una capa de cámara 3D con FOV, enfoque y profundidad de campo animables"), run: () => { Studio.addCamera({}); WorkspaceLayout.focusPanel("3d", "right") } },
                        { title: qsTr("Luz 3D Foco / Spot (Capa AE)"), desc: qsTr("Crea una capa de luz Spot con cono, color RGB y sombras proyectadas reales"), run: () => { Studio.addLightLayer({ light_type: 1, pos_x: 380, pos_y: -320, pos_z: -550, intensity: 1.6, casts_shadows: 1 }); WorkspaceLayout.focusPanel("3d", "right") } },
                        { title: qsTr("Luz 3D Contraluz Neón (Capa AE)"), desc: qsTr("Añade una segunda luz puntual violeta/azul para iluminación de estudio 3 puntos"), run: () => { Studio.addLightLayer({ light_type: 0, pos_x: -440, pos_y: -180, pos_z: 360, color_r: 0.55, color_g: 0.42, color_b: 1.0, intensity: 1.5, casts_shadows: 0 }); WorkspaceLayout.focusPanel("3d", "right") } },
                        { title: qsTr("Plano / Suelo 3D (Sombras)"), desc: qsTr("Superficie 3D horizontal para recibir sombras reales proyectadas por tus modelos"), run: () => Studio.addModel3D("primitive:plane") },
                        { title: qsTr("Luz 3D de Estudio"), desc: qsTr("Activa iluminación 3D animable (posición X/Y/Z, intensidad, ambiente y brillo)"), run: () => { Studio.setLightEnabled(true); Studio.setLightProperty("pos_x", 360); Studio.setLightProperty("pos_y", -280); Studio.setLightProperty("pos_z", -600); Studio.setLightProperty("intensity", 1.4); Studio.setLightProperty("ambient", 0.28); Studio.setLightProperty("specular", 0.9); WorkspaceLayout.focusPanel("3d", "right") } },
                        { title: qsTr("Luz 3D Dramática"), desc: qsTr("Luz clave intensa de alto contraste especular para escenas 3D"), run: () => { Studio.setLightEnabled(true); Studio.setLightProperty("pos_x", -420); Studio.setLightProperty("pos_y", -320); Studio.setLightProperty("pos_z", -500); Studio.setLightProperty("intensity", 2.0); Studio.setLightProperty("ambient", 0.12); Studio.setLightProperty("specular", 1.5); WorkspaceLayout.focusPanel("3d", "right") } },
                        { title: qsTr("Objeto Nulo (Null 3D)"), desc: qsTr("Controlador invisible 3D para emparentar múltiples capas y animarlas juntas"), run: () => Studio.addNullLayer(5.0) },
                        { title: qsTr("Capa de Ajuste (Adjustment Layer)"), desc: qsTr("Aplica sus efectos y color a todas las capas debajo en el rango de tiempo"), run: () => Studio.addAdjustmentLayer(5.0) },
                        { title: qsTr("Sólido de color"), desc: qsTr("Capa de fondo o mate sólido con color HEX editable"), run: () => Studio.addSolid("#1e1b4b", 5.0) },
                        { title: qsTr("Letras 3D (Texto extruido)"), desc: qsTr("Crea texto 3D sólido con luz PBR, bisel y rotación animable"), run: () => Studio.addText3D("DEATHCORE") },
                        { title: qsTr("Extrudir gráfico seleccionado a 3D"), desc: qsTr("Convierte el Texto, Forma, Pluma o Logo PNG seleccionado en objeto 3D"), run: () => { if (lib.selectedClipId > 0) Studio.extrudeClipTo3D(lib.selectedClipId, 0.28) } },
                        { title: qsTr("Importar modelo .OBJ / .GLB…"), desc: qsTr("Carga cualquier malla 3D con materiales y texturas PBR"), run: () => lib.importRequested() },
                        { title: qsTr("Cubo 3D"), desc: qsTr("Primitiva 3D animable con iluminación PBR y canal alfa"), run: () => Studio.addModel3D("primitive:cube") },
                        { title: qsTr("Esfera 3D"), desc: qsTr("Esfera suave 3D con brillo especular y rim Fresnel"), run: () => Studio.addModel3D("primitive:sphere") },
                        { title: qsTr("Toroide 3D"), desc: qsTr("Anillo 3D ideal para motion graphics y títulos"), run: () => Studio.addModel3D("primitive:torus") },
                        { title: qsTr("Cilindro 3D"), desc: qsTr("Cilindro 3D con tapas y sombreado de estudio"), run: () => Studio.addModel3D("primitive:cylinder") },
                        { title: qsTr("Cono 3D"), desc: qsTr("Cono 3D animable en el espacio de cámara"), run: () => Studio.addModel3D("primitive:cone") },
                        { title: qsTr("Pirámide 3D"), desc: qsTr("Pirámide geométrica 3D con rotación continua"), run: () => Studio.addModel3D("primitive:pyramid") }
                    ]
                    if (lib.elementGroup === "shaders") return [
                        { title: qsTr("Aurora Mesh"), desc: qsTr("Degradado orgánico animado multicolor en tiempo real"), run: () => Studio.addShaderElement("aurora") },
                        { title: qsTr("Plasma / Nebulosa"), desc: qsTr("Flujo cromático procedural de energía"), run: () => Studio.addShaderElement("plasma") },
                        { title: qsTr("Retícula Cyber 3D"), desc: qsTr("Horizonte synthwave en perspectiva con neón"), run: () => Studio.addShaderElement("cyber_grid") },
                        { title: qsTr("Ondas Líquidas"), desc: qsTr("Superficie fluida iridiscente con brillos especulares"), run: () => Studio.addShaderElement("liquid_waves") },
                        { title: qsTr("Campo de Estrellas (Alfa)"), desc: qsTr("Estrellas en paralaje con transparencia para superponer"), run: () => Studio.addShaderElement("starfield") },
                        { title: qsTr("Pulso Neón (Alfa)"), desc: qsTr("Anillos concéntricos luminosos con canal alfa"), run: () => Studio.addShaderElement("neon_rings") },
                        { title: qsTr("Rayos de Luz (Alfa)"), desc: qsTr("Haces volumétricos radiales ideales en modo Pantalla/Añadir"), run: () => Studio.addShaderElement("light_rays") },
                        { title: qsTr("Espectro de Audio (Alfa)"), desc: qsTr("Barras de frecuencias animadas con brillo neón (estilo AE)"), run: () => Studio.addShaderElement("audio_spectrum") },
                        { title: qsTr("Forma de Onda Audio (Alfa)"), desc: qsTr("Osciloscopio luminoso continuo con transparencia (estilo AE)"), run: () => Studio.addShaderElement("audio_waveform") },
                        { title: qsTr("Halftone / Scanlines"), desc: qsTr("Trama de puntos animada + líneas CRT retro"), run: () => Studio.addShaderElement("halftone_scan") },
                        { title: qsTr("Esquinas redondas (clip elegido)"), desc: qsTr("Curva las esquinas del cuadro de shader seleccionado"), run: () => Studio.addEffect(lib.selectedClipId, "round_corners") }
                    ]
                    return [
                        { title: qsTr("Suavizar keyframes (Easy Ease · F9)"), desc: qsTr("Curva cúbica natural en las claves del clip"), run: () => { if (lib.selectedClipId > 0) Studio.setKeyInterp(lib.selectedClipId, -1, "*", 2, true) } },
                        { title: qsTr("Resplandor profundo (Deep Glow 2)"), desc: qsTr("Glow físico multi-nivel con caída óptica y anamórfico"), run: () => Studio.addEffect(lib.selectedClipId, "deep_glow") },
                        { title: qsTr("Estallido de luz (CC Light Burst)"), desc: qsTr("Rayos volumétricos radiales desde zonas iluminadas y alfa"), run: () => Studio.addEffect(lib.selectedClipId, "cc_light_burst") },
                        { title: qsTr("Vidrio líquido (CC Glass)"), desc: qsTr("Refracción especular y relieve de cristal 3D estilo CycoreFX"), run: () => Studio.addEffect(lib.selectedClipId, "cc_glass") },
                        { title: qsTr("Tritono (CC Toner)"), desc: qsTr("Mapeo tonal de sombras, medios tonos y luces de estudio"), run: () => Studio.addEffect(lib.selectedClipId, "cc_toner") },
                        { title: qsTr("Doblez de página 3D (CC Page Turn)"), desc: qsTr("Pliegue cilíndrico 3D animado con sombra y reverso"), run: () => Studio.addEffect(lib.selectedClipId, "cc_page_turn") },
                        { title: qsTr("Cartoon / Cómic (Cel Shading)"), desc: qsTr("Bandas de color cómic y contorno de tinta automático"), run: () => Studio.addEffect(lib.selectedClipId, "cel_toon") },
                        { title: qsTr("Destello óptico (Lens Flare)"), desc: qsTr("Flare anamórfico con fantasmas de iris y control de calidez"), run: () => Studio.addEffect(lib.selectedClipId, "lens_flare") },
                        { title: qsTr("Envoltura de luz (Light Wrap)"), desc: qsTr("Luz ambiental que envuelve bordes alfa para integración VFX"), run: () => Studio.addEffect(lib.selectedClipId, "light_wrap") },
                        { title: qsTr("Bisel Alfa 3D (Bevel Alpha)"), desc: qsTr("Relieve especular 3D en bordes de textos, logos y formas"), run: () => Studio.addEffect(lib.selectedClipId, "bevel_alpha") },
                        { title: qsTr("Perspectiva 4 esquinas (Corner Pin)"), desc: qsTr("Deformación proyectiva de 4 esquinas para mockups y pantallas"), run: () => Studio.addEffect(lib.selectedClipId, "corner_pin") },
                        { title: qsTr("Desenfoque radial (Radial Blur)"), desc: qsTr("Zoom y giro radial de alta velocidad para transiciones"), run: () => Studio.addEffect(lib.selectedClipId, "radial_blur") },
                        { title: qsTr("Barrido de luz (Light Sweep)"), desc: qsTr("Haz especular animable para logos y rótulos"), run: () => Studio.addEffect(lib.selectedClipId, "light_sweep") },
                        { title: qsTr("Desenfoque direccional"), desc: qsTr("Motion blur direccional para entradas rápidas"), run: () => Studio.addEffect(lib.selectedClipId, "directional_blur") },
                        { title: qsTr("Sombra paralela (Drop Shadow)"), desc: qsTr("Sombra suave sobre el canal alfa de la capa"), run: () => Studio.addEffect(lib.selectedClipId, "drop_shadow") },
                        { title: qsTr("Barrido lineal (Reveal)"), desc: qsTr("Revelado progresivo con borde difuminado"), run: () => Studio.addEffect(lib.selectedClipId, "linear_wipe") },
                        { title: qsTr("Persianas venecianas"), desc: qsTr("Transición o revelado en lamas paralelas"), run: () => Studio.addEffect(lib.selectedClipId, "venetian_blinds") },
                        { title: qsTr("Curvar capa (Bend It)"), desc: qsTr("Deformación elástica en arco entre dos anclas"), run: () => Studio.addEffect(lib.selectedClipId, "bend_it") },
                        { title: qsTr("Añadir capa de cámara 3D"), desc: qsTr("Cámara animable en profundidad y enfoque"), run: () => Studio.addCamera({}) },
                        { title: qsTr("Mosaico en movimiento"), desc: qsTr("Repetición en espejo para transiciones rápidas"), run: () => Studio.addEffect(lib.selectedClipId, "motion_tile") },
                        { title: qsTr("Resplandor de estudio (Glow)"), desc: qsTr("Halo luminoso en altas luces"), run: () => Studio.addEffect(lib.selectedClipId, "glow") },
                        { title: qsTr("Partículas en el cabezal"), desc: qsTr("Sistema de partículas GPU configurables"), run: () => Studio.addEffect(lib.selectedClipId, "particles") },
                        { title: qsTr("Formato vertical 9:16 (Reels / TikTok)"), desc: qsTr("Ajusta el lienzo a 720×1280"), run: () => Studio.setCanvas(720, 1280) }
                    ]
                }
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 66
                    radius: Theme.radiusButton
                    color: pma.containsMouse ? Theme.surface2 : Theme.surface1
                    border.color: pma.containsMouse ? Theme.accent : Theme.line
                    ColumnLayout {
                        anchors { fill: parent; margins: 12 }
                        spacing: 3
                        Text { Layout.fillWidth: true; text: modelData.title; elide: Text.ElideRight; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                        Text { Layout.fillWidth: true; text: modelData.desc; elide: Text.ElideRight; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    }
                    MouseArea { id: pma; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: modelData.run() }
                }
            }
        }

        // ─────────────────────────────────────────────────────────────────
        // VISTA 4: CATÁLOGO COMPLETO DE EFECTOS CON MINIATURAS (Editar tab 3, Animar/Color tab 1)
        // ─────────────────────────────────────────────────────────────────
        ColumnLayout {
            visible: lib.showFullEffectsGrid
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s3
            spacing: Theme.s2

            SearchBox {
                id: search
                placeholderText: qsTr("Buscar %1 efectos").arg(Studio.effectNames.length)
                onTextChanged: lib.fxSearch = text
            }

            GridView {
                id: grid
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                cellWidth: Math.floor(width / 2)
                cellHeight: Math.round(cellWidth * 9 / 16) + 28
                activeFocusOnTab: true
                keyNavigationEnabled: true
                model: lib.filteredEffects
                Keys.onShortcutOverride: (e) => { if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter) e.accepted = true }
                Keys.onReturnPressed: if (currentIndex >= 0) Studio.addEffect(lib.selectedClipId, model[currentIndex])
                Keys.onEnterPressed: if (currentIndex >= 0) Studio.addEffect(lib.selectedClipId, model[currentIndex])
                delegate: Item {
                    id: fx
                    required property string modelData
                    required property int index
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight
                    readonly property bool applied: lib.selectedEffects.includes(modelData)
                    readonly property int version: Studio.thumbVersions[modelData] || 0
                    Rectangle {
                        id: thumbFrame
                        x: 3; y: 3
                        width: parent.width - 6
                        height: Math.round(width * 9 / 16)
                        radius: Theme.radiusControl
                        color: Theme.surface2
                        clip: true
                        Rectangle {
                            anchors.fill: parent
                            visible: fx.version === 0
                            color: Theme.surface1
                            Text {
                                anchors.centerIn: parent
                                text: lib.thumbsAvailable ? qsTr("Dibujando…") : qsTr("Sin clip")
                                color: Theme.text4
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                        }
                        Image {
                            anchors.fill: parent
                            visible: fx.version > 0
                            source: fx.version > 0 ? "image://fx/" + fx.modelData + "?" + fx.version : ""
                            cache: false
                            asynchronous: true
                            fillMode: Image.PreserveAspectCrop
                            sourceSize: Qt.size(224, 126)
                        }
                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: "transparent"
                            border.width: (fx.GridView.isCurrentItem && grid.activeFocus) || fx.applied ? 2 : (fxHover.containsMouse ? 1 : 0)
                            border.color: fx.applied || grid.activeFocus ? Theme.interactive : Theme.lineStrong
                        }
                        Rectangle {
                            visible: fx.applied
                            anchors { right: parent.right; top: parent.top; margins: 4 }
                            width: 16; height: 16; radius: 8
                            color: Theme.interactive
                            Text { anchors.centerIn: parent; text: "✓"; color: Theme.ink; font { pixelSize: 10; weight: Font.Bold } }
                        }
                    }
                    Text {
                        anchors { left: parent.left; right: parent.right; top: thumbFrame.bottom; topMargin: 4; leftMargin: 4; rightMargin: 4 }
                        text: Theme.effectLabel(fx.modelData)
                        elide: Text.ElideRight
                        color: fx.applied ? Theme.interactive : Theme.text1
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                    }
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Aplicar %1").arg(Theme.effectLabel(modelData))
                    ToolTip.visible: fxHover.containsMouse
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Doble clic para aplicar al clip seleccionado · %1").arg(modelData)
                    MouseArea {
                        id: fxHover
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: grid.currentIndex = fx.index
                        onDoubleClicked: Studio.addEffect(lib.selectedClipId, fx.modelData)
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: lib.selectedClipId > 0 ? qsTr("Doble clic o Intro aplica el efecto al clip seleccionado.") : qsTr("Sin clip seleccionado: el efecto va al clip que está bajo el cabezal.")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }

        // ─────────────────────────────────────────────────────────────────
        // VISTA 5: ESPACIO DE AUDIO (workspace === 3)
        // ─────────────────────────────────────────────────────────────────
        ColumnLayout {
            visible: lib.workspace === 3
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s2
            spacing: Theme.s2

            // Pistas / activos de audio (en tab 0)
            ColumnLayout {
                visible: lib.tab === 0
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    SearchBox {
                        placeholderText: qsTr("Buscar en audio…")
                        onTextChanged: lib.mediaSearch = text
                    }
                    IconButton { name: "import"; size: 28; tip: qsTr("Importar audio…"); onClicked: lib.importRequested() }
                    IconButton {
                        name: "trash"; size: 28
                        enabled: lib.selectedMediaId > 0
                        tint: enabled ? Theme.danger : Theme.text4
                        tip: qsTr("Eliminar elemento seleccionado del proyecto (Supr / ⌫)")
                        onClicked: lib.quitarElegido()
                    }
                }

                CategoryTree {
                    currentKey: lib.mediaCategory
                    onSelected: (k) => lib.mediaCategory = k
                    rowsData: {
                        const m = Studio.media || []
                        const audios = m.filter(x => x.kind === "audio").length
                        const videos = m.filter(x => x.kind === "video").length
                        return [
                            { key: "all",   icon: "♫", label: qsTr("Activos de audio y vídeo"), count: audios + videos },
                            { key: "audio", icon: "🎵", label: qsTr("Solo pistas de audio"), count: audios },
                            { key: "video", icon: "🎞", label: qsTr("Vídeo con audio"), count: videos }
                        ]
                    }
                }

                ListView {
                    id: audioMediaList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 4
                    clip: true
                    activeFocusOnTab: true
                    model: lib.filteredMedia
                    Keys.onShortcutOverride: (e) => { if (e.key === Qt.Key_Delete || e.key === Qt.Key_Backspace) e.accepted = true }
                    Keys.onPressed: (e) => {
                        if (e.key === Qt.Key_Delete || e.key === Qt.Key_Backspace) {
                            lib.quitarElegido()
                            e.accepted = true
                        }
                    }
                    delegate: Rectangle {
                        id: audioRow
                        required property var modelData
                        required property int index
                        readonly property bool selAudio: modelData.id === lib.selectedMediaId
                        width: ListView.view.width
                        height: 44
                        radius: Theme.radiusControl
                        color: selAudio ? Theme.surface3 : (ama.containsMouse ? Theme.surface2 : Theme.surface1)
                        border.color: selAudio ? Theme.accent : (ama.containsMouse ? Theme.lineStrong : Theme.line)
                        RowLayout {
                            anchors { fill: parent; leftMargin: 8; rightMargin: 6 }
                            spacing: 8
                            IconImage { source: "icons/volume.svg"; sourceSize: Qt.size(15, 15); color: modelData.kind === "audio" ? "#5ab4ff" : Theme.interactive }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Text { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideMiddle; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold } }
                                Text { Layout.fillWidth: true; text: modelData.detail; elide: Text.ElideRight; color: Theme.text3; font { family: Theme.mono; pixelSize: 10 } }
                            }
                            IconButton {
                                visible: ama.containsMouse || audioRow.selAudio
                                name: "trash"; size: 22
                                tint: Theme.danger
                                tip: qsTr("Eliminar del proyecto (Supr / ⌫)")
                                onClicked: {
                                    if (lib.selectedMediaId === audioRow.modelData.id) lib.selectedMediaId = 0
                                    Studio.removeMedia(audioRow.modelData.id)
                                }
                            }
                        }
                        MouseArea {
                            id: ama
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (m) => {
                                audioMediaList.currentIndex = audioRow.index
                                lib.selectedMediaId = audioRow.modelData.id
                                audioMediaList.forceActiveFocus()
                                if (m.button === Qt.RightButton) mediaMenu.openFor(modelData)
                            }
                            onDoubleClicked: Studio.addSourceToTimeline(modelData.id)
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
            }

            // Efectos de audio (visible abajo en tab 0 y pantalla completa en tab 1)
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: lib.tab === 1
                Layout.preferredHeight: lib.tab === 0 ? 270 : -1
                spacing: 6
                Text { text: qsTr("Efectos de audio"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                SearchBox { placeholderText: qsTr("Buscar efectos de audio…"); onTextChanged: lib.audioFxSearch = text }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 4
                    clip: true
                    model: {
                        const q = lib.audioFxSearch.trim().toLowerCase()
                        const c = lib.selClip
                        const hasClip = !!c && (c.kind === "video" || c.kind === "audio" || c.kind === "comp")
                        const items = [
                            { title: qsTr("EQ (Ecualizador)"), desc: qsTr("Ajusta graves, medios y agudos"), badge: "EQ", active: false,
                              run: () => { if (hasClip) Studio.setProperty(c.id, -1, "eq_mid", (Project.evaluate(c.props.eq_mid, Studio.position) || 0) === 0 ? 3 : 0) } },
                            { title: qsTr("Puerta de ruido"), desc: qsTr("Elimina ruido de fondo"), badge: "NR", active: hasClip && !!c.gateOn,
                              run: () => { if (hasClip) Studio.setClipAudioFlags(c.id, !!c.reverbOn, !c.gateOn) } },
                            { title: qsTr("Sidechain / Ducking"), desc: qsTr("La música baja ante la voz"), badge: "SC", active: Studio.ducking,
                              run: () => Studio.setDucking(!Studio.ducking, Studio.duckingAmount) },
                            { title: qsTr("Reverberación"), desc: qsTr("Añade espacio y profundidad"), badge: "RV", active: hasClip && !!c.reverbOn,
                              run: () => { if (hasClip) Studio.setClipAudioFlags(c.id, !c.reverbOn, !!c.gateOn) } },
                            { title: qsTr("Fundidos suaves (In / Out)"), desc: qsTr("Aplica 300 ms al entrar y salir"), badge: "FD", active: false,
                              run: () => { if (hasClip) { Studio.setProperty(c.id, -1, "fade_in", 300); Studio.setProperty(c.id, -1, "fade_out", 300) } } },
                            { title: qsTr("Quitar silencios"), desc: qsTr("Corta pausas largas del clip"), badge: "✂", active: false,
                              run: () => { if (hasClip) Studio.removeSilences(c.id, 0.35, 0.12) } }
                        ]
                        return q.length === 0 ? items : items.filter(it => it.title.toLowerCase().includes(q) || it.desc.toLowerCase().includes(q))
                    }
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 48
                        radius: Theme.radiusControl
                        color: afxMa.containsMouse ? "#1d1a30" : (modelData.active ? "#241c3d" : Theme.surface1)
                        border.color: modelData.active ? Theme.accent : (afxMa.containsMouse ? Theme.lineStrong : Theme.line)
                        RowLayout {
                            anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                            spacing: 8
                            Rectangle {
                                Layout.preferredWidth: 30; Layout.preferredHeight: 30; radius: 6
                                color: modelData.active ? Theme.accent : "#1a1f2c"
                                Text { anchors.centerIn: parent; text: modelData.badge; color: Theme.text1; font { family: Theme.mono; pixelSize: 10; weight: Font.Bold } }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Text { Layout.fillWidth: true; text: modelData.title; elide: Text.ElideRight; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold } }
                                Text { Layout.fillWidth: true; text: modelData.desc; elide: Text.ElideRight; color: Theme.text3; font { family: Theme.sans; pixelSize: 10 } }
                            }
                            Text { visible: modelData.active; text: "ON"; color: Theme.interactive; font { family: Theme.mono; pixelSize: 9; weight: Font.Bold } }
                        }
                        MouseArea { id: afxMa; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: modelData.run() }
                    }
                }
            }
        }

        // ─────────────────────────────────────────────────────────────────
        // VISTA 6: ESPACIO DE SUBTÍTULOS (workspace === 4)
        // ─────────────────────────────────────────────────────────────────
        ColumnLayout {
            id: subPane
            visible: lib.workspace === 4
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s2
            spacing: Theme.s2

            readonly property var voiceList: Studio.voiceModels()
            function voiceReady(id) {
                for (const m of voiceList) if (m.id === id) return !!m.ready
                return false
            }

            SearchBox {
                placeholderText: qsTr("Buscar en la transcripción…")
                onTextChanged: lib.subSearch = text
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text { text: qsTr("Idioma"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                ComboBox {
                    id: subLangBox
                    Layout.fillWidth: true
                    implicitHeight: 28
                    model: subPane.voiceList
                    textRole: "name"
                    valueRole: "id"
                    currentIndex: Math.max(0, subPane.voiceList.findIndex(m => m.id === "es"))
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                AbstractButton {
                    id: autoTransBtn
                    Layout.fillWidth: true
                    implicitHeight: 32
                    focusPolicy: Qt.StrongFocus
                    hoverEnabled: true
                    onClicked: {
                        const id = subLangBox.currentValue
                        if (!id) return
                        if (!subPane.voiceReady(id)) Studio.downloadVoiceModel(id)
                        else Studio.transcribeMedia(lib.selectedClipId, id)
                    }
                    background: Rectangle {
                        radius: Theme.radiusControl
                        color: autoTransBtn.hovered ? "#7c4dff" : Theme.accent
                        border.color: "#b9a0ff"
                    }
                    contentItem: Row {
                        anchors.centerIn: parent
                        spacing: 6
                        Text { anchors.verticalCenter: parent.verticalCenter; text: "✦"; color: Theme.text1; font.pixelSize: 12 }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: subLangBox.currentValue && !subPane.voiceReady(subLangBox.currentValue)
                                  ? qsTr("Descargar modelo") : qsTr("Transcribir")
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                        }
                    }
                }
                TextButton {
                    implicitHeight: 32
                    text: qsTr("Importar SRT")
                    onClicked: srtImportLeft.open()
                }
            }

            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 4
                clip: true
                model: lib.subtitleItems
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    readonly property bool active: modelData.id === lib.selectedClipId
                    implicitHeight: segCol.implicitHeight + 12
                    radius: Theme.radiusControl
                    color: active ? "#1e1934" : (segMa.containsMouse ? Theme.surface2 : Theme.surface1)
                    border.width: active ? 1.5 : 1
                    border.color: active ? Theme.accent : Theme.line
                    ColumnLayout {
                        id: segCol
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 6 }
                        spacing: 3
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Rectangle {
                                width: 14; height: 14; radius: 3
                                color: active ? Theme.accent : Theme.surface3
                                Text { visible: active; anchors.centerIn: parent; text: "✓"; color: Theme.text1; font { pixelSize: 9; weight: Font.Bold } }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: Studio.timecode(modelData.start) + " – " + Studio.timecode(modelData.start + modelData.duration)
                                color: Theme.text3
                                font { family: Theme.mono; pixelSize: 10 }
                            }
                            IconButton {
                                visible: active
                                name: "trash"; size: 20
                                tip: qsTr("Eliminar subtítulo")
                                onClicked: Studio.removeClip(modelData.id, false)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Rectangle {
                                height: 16; width: nlbl.implicitWidth + 10; radius: 3; color: Theme.surface3
                                Text { id: nlbl; anchors.centerIn: parent; text: qsTr("Narrador"); color: Theme.text2; font { family: Theme.sans; pixelSize: 9 } }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: (modelData.text && modelData.text.text) ? modelData.text.text : (modelData.name || qsTr("(vacío)"))
                                wrapMode: Text.WordWrap
                                color: Theme.text1
                                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: active ? Font.DemiBold : Font.Normal }
                            }
                        }
                    }
                    MouseArea {
                        id: segMa
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            Studio.seek(modelData.start)
                            lib.selectClip(modelData.id)
                        }
                    }
                }
            }

            // Pie de resumen de subtítulos + añadir nuevo
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                radius: 4
                color: Theme.surface1
                border.color: Theme.line
                RowLayout {
                    anchors { fill: parent; leftMargin: 8; rightMargin: 6 }
                    Text {
                        text: qsTr("%1 segmentos").arg(lib.subtitleItems.length)
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: 10 }
                    }
                    Item { Layout.fillWidth: true }
                    IconButton { name: "plus"; size: 24; tip: qsTr("Añadir subtítulo en el cabezal (T)"); onClicked: Studio.addText() }
                }
            }

            FileDialog {
                id: srtImportLeft
                title: qsTr("Importar subtítulos")
                fileMode: FileDialog.OpenFile
                nameFilters: [qsTr("Subtítulos (*.srt *.vtt)"), qsTr("Todos los archivos (*)")]
                onAccepted: Studio.importSubtitles(selectedFile.toString().replace("file://", ""))
            }
        }
    }

    // ── clic derecho sobre un medio (menú nativo del sistema) ──────────────
    Platform.Menu {
        id: mediaMenu
        property var item: null
        function openFor(it) { item = it; open() }
        readonly property string kind: item ? item.kind : ""
        Platform.MenuItem {
            // El rótulo cambia con el medio: con un In/Out memorizado el
            // subclip entra en el cabezal; sin él, el vídeo entra al final de
            // la pista principal. (Decir una cosa y hacer otra es peor que no
            // decir nada.)
            text: lib.textoInsertar(mediaMenu.item)
            enabled: mediaMenu.kind !== "missing"
            onTriggered: lib.insertMedia(mediaMenu.item)
        }
        Platform.MenuItem {
            visible: mediaMenu.kind === "video"
            text: qsTr("Añadir como capa en el cabezal")
            onTriggered: Studio.addSourceAsLayer(mediaMenu.item.id)
        }
        Platform.MenuItem {
            visible: mediaMenu.kind === "comp"
            text: qsTr("Abrir la precomposición")
            onTriggered: Studio.openComp(mediaMenu.item.id)
        }
        Platform.MenuSeparator {}
        Platform.MenuItem { text: qsTr("Renombrar…"); onTriggered: renamer.openFor(mediaMenu.item) }
        Platform.MenuItem {
            text: Qt.platform.os === "osx" ? qsTr("Mostrar en Finder") : qsTr("Mostrar en el explorador")
            enabled: !!mediaMenu.item && !!mediaMenu.item.path
            onTriggered: Studio.revealInFinder(mediaMenu.item.path)
        }
        Platform.MenuSeparator {}
        Platform.MenuItem {
            text: qsTr("Eliminar del proyecto (Supr / ⌫)")
            enabled: !!mediaMenu.item
            onTriggered: {
                if (lib.selectedMediaId === mediaMenu.item.id) lib.selectedMediaId = 0
                Studio.removeMedia(mediaMenu.item.id)
            }
        }
        Platform.MenuItem {
            text: qsTr("Borrar el archivo del disco…")
            enabled: !!mediaMenu.item && !mediaMenu.item.inTimeline && !!mediaMenu.item.path
            onTriggered: borrador.openFor(mediaMenu.item)
        }
    }
    Popup {
        id: borrador
        property var item: null
        function openFor(it) { item = it; open() }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        padding: 20
        background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }
        ColumnLayout {
            anchors.fill: parent
            spacing: Theme.s2
            Text {
                Layout.fillWidth: true
                text: qsTr("¿Borrar «%1» del disco?").arg(borrador.item ? borrador.item.name : "")
                wrapMode: Text.WordWrap
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("El archivo se borra de forma permanente. El proyecto no lo usa, así que no se rompe nada.")
                wrapMode: Text.WordWrap
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                TextButton { text: qsTr("Cancelar"); onClicked: borrador.close() }
                TextButton { kind: "danger"; text: qsTr("Borrar del disco"); onClicked: { Studio.deleteMediaFile(borrador.item.id); borrador.close() } }
            }
        }
    }
    Popup {
        id: renamer
        property var item: null
        function openFor(it) { item = it; nameField.text = it ? it.name : ""; open(); nameField.forceActiveFocus(); nameField.selectAll() }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 360
        modal: true
        focus: true
        padding: Theme.s4
        background: Rectangle { radius: Theme.radiusCard; color: Theme.surface1; border.color: Theme.lineStrong }
        Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.5) }
        contentItem: ColumnLayout {
            spacing: Theme.s3
            Text { text: qsTr("Renombrar medio"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold } }
            TextField {
                id: nameField
                Layout.fillWidth: true
                color: Theme.text1
                font { family: Theme.sans; pixelSize: 13 }
                background: Rectangle { radius: 6; color: Theme.surface2; border { width: nameField.activeFocus ? 2 : 1; color: nameField.activeFocus ? Theme.interactive : Theme.line } }
                onAccepted: { Studio.renameMedia(renamer.item.id, text); renamer.close() }
                Accessible.name: qsTr("Nombre nuevo")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                TextButton { text: qsTr("Cancelar"); onClicked: renamer.close() }
                TextButton { text: qsTr("Renombrar"); enabled: nameField.text.trim().length > 0; onClicked: { Studio.renameMedia(renamer.item.id, nameField.text); renamer.close() } }
            }
        }
    }
}
