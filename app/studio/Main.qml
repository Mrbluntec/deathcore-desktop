import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Qt.labs.platform as Platform
import QtCore
import DeathcoreStudio

ApplicationWindow {
    id: win
    width: 1440
    height: 900
    minimumWidth: 1280
    minimumHeight: 720
    visible: true
    title: qsTr("Deathcore Studio — %1%2").arg(Studio.projectName).arg(Studio.modified ? " •" : "")
    color: Theme.ink
    font.family: Theme.sans
    font.pixelSize: Theme.fontBase

    property int selectedClipId: 0
    // La pista elegida por su cabecera (-1 = ninguna). Elegir un clip la suelta
    // y elegir una pista suelta el clip: el inspector muestra una cosa u otra.
    property int selectedTrack: -1
    property bool selectedTrackAudio: false
    function selectTrack(index, isAudio) {
        selectedClipId = 0
        timeline.selection = []
        selectedTrackAudio = isAudio
        selectedTrack = index
    }
    // La máscara de la capa elegida cuyo camino se edita en el visor (la
    // elige el inspector; vuelve a la primera al cambiar de capa).
    property int activeMask: 0
    onSelectedClipIdChanged: { activeMask = 0; if (selectedClipId > 0) selectedTrack = -1 }
    property bool assistantOpen: false
    // espacio de trabajo de la barra superior: 0 Editar · 1 Color · 2 Audio ·
    // 3 Subtítulos (TopBar es el dueño del estado; Main lo refleja)
    property int workspace: 0
    // la selección también la ven ⌘K y el asistente (registro de órdenes)
    Binding { target: Commands; property: "currentClip"; value: win.selectedClipId }
    Binding { target: Commands; property: "selection"; value: timeline.selection }
    function openAssistant(text) {
        assistantOpen = true
        if (text && text.length) Qt.callLater(() => assistant.ask(text))
    }

    // abre el asistente con un borrador en la caja (sin enviarlo)
    function openAssistantDraft(text) { assistantOpen = true; Qt.callLater(() => assistant.draft(text)) }
    // un aviso nuevo con el anterior aún visible lo sustituye y reinicia la
    // cuenta (antes se cerraba al poco porque open() no volvía a disparar)
    function notify(text, isError) { toast.show(text, !!isError) }
    function select(id) { selectedClipId = id }
    // Las flechas mueven lo que esté elegido, como en After Effects: si hay
    // claves elegidas (en la vista de capas), las mueven en el tiempo; si no,
    // mueven la posición del clip. Un píxel de la composición por pulsación y
    // con ⇧, diez.
    function isTextEditing() {
        const it = win.contentItem.activeFocusItem
        if (!it) return false
        const n = it.toString()
        return n.indexOf("TextInput") >= 0 || n.indexOf("TextEdit") >= 0
    }
    function nudge(dx, dy) {
        const ids = timeline.selection.length ? timeline.selection
                                              : (win.selectedClipId > 0 ? [win.selectedClipId] : [])
        if (!ids.length) return
        const px = (Qt.application.keyboardModifiers & Qt.ShiftModifier) ? 10 : 1
        for (const id of ids) Studio.nudgeClip(id, dx, dy, px)
    }
    function arrowKey(dx, dy) {
        const lv = timeline.layerView
        if (lv && lv.visible && lv.keySel.length > 0) {
            lv.moveSelectedKeys((dx !== 0 ? dx : dy) * lv.keyStepUs)
            return
        }
        win.nudge(dx, dy)
    }
    // Editar un texto desde cualquier sitio: el inspector abre su pestaña
    // Texto y le da el foco al cuadro.
    function editTextOf(id) {
        win.select(id)
        Qt.callLater(() => inspector.editText())
    }
    // F9 (Easy Ease): en modo capas, sobre las claves seleccionadas; si no hay, todas las del clip
    function easyEase() {
        if (Studio.layerMode && timeline.layerView && timeline.layerView.easeSelectedKeys()) return
        if (selectedClipId > 0) Studio.setKeyInterp(selectedClipId, -1, "*", 2, true)
    }
    function showLog() { logWindow.present() }

    // ── proyecto: guardar, abrir, cambios sin guardar ────────────────
    property var afterSave: null            // acción pendiente tras "Guardar como"
    property bool closingConfirmed: false
    function save(then) {
        if (Studio.saveProject()) { if (then) win.runAfterSaved(then); return }
        win.saveAs(then)
    }
    function saveAs(then) { win.afterSave = then; saveDialog.open() }
    function runAfterSaved(then) {
        // El guardado es asíncrono (lo hace el motor): se espera su confirmación.
        win.afterSave = then
    }
    function perform(action) {
        if (action === "new") Studio.newProject()
        else if (action === "open") openDialog.open()
        else if (action === "quit") { win.closingConfirmed = true; win.close() }
    }
    // Pide confirmación si hay cambios sin guardar; si no, actúa directamente.
    function guard(action) {
        if (Studio.modified) { unsaved.action = action; unsaved.open() }
        else win.perform(action)
    }
    onClosing: (close) => {
        if (Studio.modified && !win.closingConfirmed && !Studio.exporting) { close.accepted = false; win.guard("quit") }
    }

    // Menú nativo de macOS (la barra de arriba, junto a la manzana). Solo se
    // crea con la plataforma cocoa: sin ventana (capturas) o en Windows no hay
    // barra nativa, y allí el Log se abre con Ctrl+Alt+L o desde la barra de estado.
    Component {
        id: macMenu
        Platform.MenuBar {
            Platform.Menu {
                title: qsTr("Archivo")
                Platform.MenuItem { text: qsTr("Nuevo proyecto"); shortcut: "Ctrl+N"; onTriggered: win.guard("new") }
                Platform.MenuItem { text: qsTr("Abrir…"); shortcut: "Ctrl+O"; onTriggered: win.guard("open") }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Guardar"); shortcut: "Ctrl+S"; onTriggered: win.save(null) }
                Platform.MenuItem { text: qsTr("Guardar como…"); shortcut: "Ctrl+Shift+S"; onTriggered: win.saveAs(null) }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Importar medios…"); shortcut: "Ctrl+I"; onTriggered: fileDialog.open() }
                Platform.MenuItem { text: qsTr("Exportar…"); shortcut: "Ctrl+E"; onTriggered: exportDialog.openSetup() }
                Platform.MenuItem { text: qsTr("Exportar a Lottie…"); onTriggered: lottieDialog.open() }
                Platform.MenuItem { text: qsTr("Importar Lottie…"); onTriggered: lottieImportDialog.open() }
            }
            Platform.Menu {
                title: qsTr("Clip")
                Platform.MenuItem { text: qsTr("Añadir título  (T)"); onTriggered: Studio.addText() }
                Platform.MenuItem { text: qsTr("Precomponer"); shortcut: "Ctrl+Shift+C"; enabled: win.selectedClipId > 0 || timeline.selection.length > 0; onTriggered: timeline.precomposeSelection() }
                Platform.MenuItem { text: qsTr("Salir de la precomposición"); enabled: Studio.compPath.length > 1; onTriggered: Studio.closeComp(1) }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Encuadre: rellenar el lienzo"); enabled: win.selectedClipId > 0; onTriggered: Studio.setFitMode(win.selectedClipId, 1) }
                Platform.MenuItem { text: qsTr("Encuadre: ajustar dentro"); enabled: win.selectedClipId > 0; onTriggered: Studio.setFitMode(win.selectedClipId, 0) }
                Platform.MenuItem { text: qsTr("Suavizar todos los keyframes"); shortcut: "F9"; enabled: win.selectedClipId > 0 || Studio.layerMode; onTriggered: win.easyEase() }
            }
            Platform.Menu {
                title: qsTr("Ventana")
                Platform.MenuItem { text: qsTr("Log"); shortcut: "Ctrl+Alt+L"; onTriggered: win.showLog() }
                Platform.MenuItem { text: qsTr("Asistente de IA"); shortcut: "Ctrl+J"; onTriggered: win.assistantOpen = !win.assistantOpen }
                Platform.MenuItem { text: qsTr("Buscar orden… (⌘P)"); onTriggered: palette.open() }
            }
            Platform.Menu {
                title: qsTr("Ayuda")
                Platform.MenuItem { text: qsTr("Manual"); shortcut: "F1"; onTriggered: manual.open() }
                Platform.MenuItem { text: qsTr("¿Qué es esto?"); onTriggered: welcome.open() }
                Platform.MenuItem { text: qsTr("Recorrido guiado"); onTriggered: tour.abrir() }
                Platform.MenuItem { text: qsTr("Preferencias…"); shortcut: "Ctrl+,"; onTriggered: settings.open() }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Atajos de teclado"); onTriggered: help.open() }
            }
        }
    }
    // Se crea cuando la ventana ya existe en el sistema: antes, macOS no la
    // tiene y la barra no llega a engancharse.
    property var nativeMenu: null
    function ensureNativeMenu() {
        if (visible && !nativeMenu && Qt.platform.pluginName === "cocoa")
            nativeMenu = macMenu.createObject(win, { window: win })
    }
    onVisibleChanged: Qt.callLater(ensureNativeMenu)
    Component.onCompleted: {
        Qt.callLater(ensureNativeMenu)
        // La bienvenida, solo la PRIMERA vez (se recuerda en los ajustes).
        // Hay que esperar a que la ventana esté visible: si no, el diálogo
        // modal abriría detrás.
        Qt.callLater(function() {
            if (!Studio.firstRun) return
            Studio.markWelcomeSeen()
            welcome.open()
        })
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        TopBar {
            id: topBar
            objectName: "topBar"
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.topBarHeight
            onExportRequested: exportDialog.openSetup()
            onCompositionRequested: compDialog.openSetup()
            onHelpRequested: help.open()
            assistantOpen: win.assistantOpen
            onAssistantRequested: win.assistantOpen = !win.assistantOpen
            onWorkspaceChanged: {
                win.workspace = topBar.workspace
                // Cada espacio abre su pestaña del inspector (Editar: la de
                // trabajo general, si se estaba en Color/Audio/Subtítulos).
                const want = ["", "color", "audio", "subs"][win.workspace]
                if (want && inspector.current !== want) inspector.showTab(want)
                else if (!want && ["color", "audio", "subs"].indexOf(inspector.current) >= 0) inspector.showTab("transform")
                // la página Color abre con los scopes a la vista (convención de
                // Resolve); el visor recuerda el resto
                if (win.workspace === 1) viewer.scopesOpen = true
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            LibraryPanel {
                Layout.preferredWidth: Theme.libraryWidth
                Layout.fillHeight: true
                selectedClipId: win.selectedClipId
                onImportRequested: fileDialog.open()
            }
            ViewerPanel {
                id: viewer
                objectName: "viewerPanel"
                Layout.fillWidth: true
                Layout.fillHeight: true
                selectedClipId: win.selectedClipId
                activeMask: win.activeMask
                onSelectClip: (id) => win.select(id)
                onEditTextRequested: (id) => win.editTextOf(id)
            }
            // ── inspector: todo lo de la selección, en pestañas ─────────
            // Color, Audio y Subtítulos son pestañas suyas; la barra de
            // arriba solo las abre (ver workspaceTab).
            InspectorPanel {
                id: inspector
                Layout.preferredWidth: Theme.inspectorWidth
                Layout.fillHeight: true
                clipId: win.selectedClipId
                trackIndex: win.selectedTrack
                trackIsAudio: win.selectedTrackAudio
                activeMask: win.activeMask
                onMaskActivated: (index) => win.activeMask = index
                onSelectClip: (id) => win.select(id)
                // La pestaña abierta enciende su espacio en la barra de arriba.
                onCurrentChanged: {
                    const ws = current === "color" ? 1 : current === "audio" ? 2 : current === "subs" ? 3 : 0
                    if (topBar.workspace !== ws) topBar.workspace = ws
                }
            }
        }

        TimelinePanel {
            id: timeline
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.timelineHeight
            selectedClipId: win.selectedClipId
            selectedTrack: win.selectedTrack
            selectedTrackAudio: win.selectedTrackAudio
            onSelectClip: (id) => win.select(id)
            onSelectTrack: (index, isAudio) => win.selectTrack(index, isAudio)
            onTransitionRequested: (aId, bId) => transitions.openFor(aId, bId)
            onEditTextRequested: (id) => win.editTextOf(id)
            onAssistantRequested: (text) => win.openAssistantDraft(text)
        }

        StatusBar {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.statusHeight
            onLogRequested: win.showLog()
        }
    }

    FileDialog {
        id: openDialog
        title: qsTr("Abrir proyecto")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Proyecto de Deathcore (*.dcproj)")]
        onAccepted: Studio.openProject(selectedFile)
    }
    FileDialog {
        id: saveDialog
        title: qsTr("Guardar proyecto")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "dcproj"
        nameFilters: [qsTr("Proyecto de Deathcore (*.dcproj)")]
        onAccepted: Studio.saveProjectAs(selectedFile)
        onRejected: win.afterSave = null
    }
    FileDialog {
        id: fileDialog
        title: qsTr("Importar medios")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Medios (*.mp4 *.mov *.m4v *.mkv *.webm *.avi *.mp3 *.wav *.m4a *.aac *.flac *.ogg *.aif *.aiff *.png *.jpg *.jpeg *.webp *.heic *.tif *.tiff)"),
                      qsTr("Video (*.mp4 *.mov *.m4v *.mkv *.webm *.avi)"), qsTr("Audio (*.mp3 *.wav *.m4a *.aac *.flac *.ogg *.aif *.aiff)"),
                      qsTr("Imagen (*.png *.jpg *.jpeg *.webp *.heic *.tif *.tiff)"), qsTr("Todos los archivos (*)")]
        onAccepted: { for (const f of selectedFiles) Studio.importMedia(f) }
    }

    // Las flechas (como en After Effects). Van con Keys y no con Shortcut:
    // así la tecla llega aunque el foco esté en otro control, y un campo de
    // texto se queda con ella (la consume y no sube).
    // Sin un elemento con el foco, las teclas no llegan a ninguna parte: se
    // le da al contentItem, que es el que las recoge (y las deja pasar a los
    // campos de texto, que las consumen).
    // Las flechas (como en After Effects): mueven las claves elegidas o, si no
    // hay ninguna, la posición del clip. Se apaga mientras se escribe en un
    // campo de texto, para no impedir escribir.
    Shortcut {
        enabled: !win.isTextEditing()
        sequences: ["Left", "Right", "Up", "Down"]
        onActivated: win.arrowKey(sequence.indexOf("Right") >= 0 ? 1 : sequence.indexOf("Left") >= 0 ? -1 : 0,
                                  sequence.indexOf("Down") >= 0 ? 1 : sequence.indexOf("Up") >= 0 ? -1 : 0)
    }

    Connections {
        target: Studio
        function onReqSelectClip(id) { win.select(id) }
        function onProjectSaved(ok, path, message) {
            if (!ok) { win.notify(qsTr("No se pudo guardar: %1").arg(message)); win.afterSave = null; return }
            win.notify(qsTr("Guardado en %1").arg(path))
            const then = win.afterSave
            win.afterSave = null
            if (then) win.perform(then)
        }
        function onProjectOpened(ok, path, message) { if (ok) { win.select(0); win.selectedTrack = -1 } }
        function onRecoveryAvailable(path, ms) { recovery.path = path; recovery.when = ms; recovery.open() }
        function onClipCreated(id) {
            win.select(id)
            // subtítulo recién creado desde su propia página: el editor
            // espera el texto; el foco va directo a él
            if (inspector.current === "subs") inspector.focusSubtitles()
        }
        function onNotice(text, isError) { win.notify(text, isError) }
        // otra pestaña de composición: los ids de clip son de otra línea de tiempo
        function onCompChanged() { win.select(0); win.selectedTrack = -1; timeline.selection = [] }
        function onProjectChanged() {
            // Tras deshacer o borrar, la selección puede apuntar a un clip que ya no existe.
            if (win.selectedClipId > 0 && !Project.find(win.selectedClipId)) win.selectedClipId = 0
            // …o a una pista que ya no existe.
            if (win.selectedTrack >= 0 && !Studio.tracks.some(t => t.index === win.selectedTrack && !!t.isAudio === win.selectedTrackAudio))
                win.selectedTrack = -1
        }
    }

    // ── atajos (convenciones de Premiere y Final Cut; ⌘ = Ctrl en Windows) ──
    Shortcut { sequences: ["Space"]; onActivated: Studio.togglePlay() }
    Shortcut { sequence: "Ctrl+Alt+C"; onActivated: Studio.captureWindow() }   // ⌥⌘C: captura de la ventana
    Shortcut { sequence: "K"; enabled: !Studio.layerMode; onActivated: Studio.togglePlay() }   // en modo capas K = clave siguiente (AE)
    Shortcut { sequence: "L"; onActivated: Studio.setPlaying(true) }
    Shortcut { sequence: "J"; enabled: !Studio.layerMode; onActivated: Studio.setPlaying(false) }
    Shortcut { sequence: "Left"; onActivated: Studio.stepFrames(-1) }
    Shortcut { sequence: "Right"; onActivated: Studio.stepFrames(1) }
    Shortcut { sequence: "Shift+Left"; onActivated: Studio.seek(Studio.position - 1e6) }
    Shortcut { sequence: "Shift+Right"; onActivated: Studio.seek(Studio.position + 1e6) }
    Shortcut { sequence: "Home"; onActivated: Studio.seek(0) }
    Shortcut { sequence: "End"; onActivated: Studio.seek(Studio.duration - 1) }
    Shortcut { sequence: "Ctrl+I"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: fileDialog.open() }
    Shortcut { sequences: [StandardKey.Undo]; onActivated: Studio.undo() }
    Shortcut { sequences: [StandardKey.Redo]; onActivated: Studio.redo() }   // Redo ya incluye ⇧⌘Z: repetirla la volvía ambigua y no saltaba
    Shortcut { sequence: "Ctrl+K"; onActivated: Studio.split(win.selectedClipId) }
    Shortcut { sequence: "Ctrl+D"; enabled: win.selectedClipId > 0; onActivated: Studio.duplicateClip(win.selectedClipId) }
    // copiar/pegar clips (en un campo de texto, ⌘C/⌘V siguen siendo los del texto)
    Shortcut { sequences: [StandardKey.Copy]; enabled: win.selectedClipId > 0 || timeline.selection.length > 0; onActivated: Studio.copyClips(timeline.selection.length > 1 ? timeline.selection : [win.selectedClipId]) }
    Shortcut { sequences: [StandardKey.Paste]; enabled: Studio.clipboardCount > 0; onActivated: Studio.pasteClips() }
    Shortcut { sequence: "Ctrl+Alt+V"; enabled: Studio.clipboardCount > 0 && win.selectedClipId > 0; onActivated: Studio.pasteAttributes(win.selectedClipId) }
    Shortcut { sequences: ["Backspace", "Delete"]; enabled: win.selectedClipId > 0 && !Studio.layerMode; onActivated: Studio.removeClip(win.selectedClipId, false) }
    Shortcut { sequences: ["Shift+Backspace", "Shift+Delete"]; enabled: win.selectedClipId > 0; onActivated: Studio.removeClip(win.selectedClipId, true) }
    Shortcut { sequence: "V"; onActivated: timeline.tool = "select" }
    Shortcut { sequence: "C"; onActivated: timeline.tool = "cut" }
    Shortcut { sequence: "N"; enabled: !Studio.layerMode; onActivated: timeline.snapping = !timeline.snapping }
    Shortcut { sequences: ["Ctrl+=", "Ctrl++"]; onActivated: timeline.zoomBy(1.5) }
    Shortcut { sequence: "Ctrl+-"; onActivated: timeline.zoomBy(1 / 1.5) }
    Shortcut { sequence: "Shift+Z"; onActivated: timeline.zoom = 1 }
    Shortcut { sequence: "Escape"; enabled: !Studio.layerMode; onActivated: { if (timeline.selection.length > 0) timeline.selection = []; else if (win.selectedClipId === 0 && Studio.compPath.length > 1) Studio.closeComp(1); else win.select(0) } }
    Shortcut { sequence: "T"; enabled: !Studio.layerMode; onActivated: Studio.addText() }
    Shortcut { sequence: "Ctrl+Shift+C"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: timeline.precomposeSelection() }
    Shortcut { sequence: "F9"; enabled: Qt.platform.pluginName !== "cocoa" && (win.selectedClipId > 0 || Studio.layerMode); onActivated: win.easyEase() }
    Shortcut { sequence: "?"; onActivated: help.open() }
    Shortcut { sequence: "Ctrl+E"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: exportDialog.openSetup() }
    Shortcut { sequence: "Ctrl+S"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.save(null) }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.saveAs(null) }
    Shortcut { sequence: "Ctrl+O"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.guard("open") }
    Shortcut { sequence: "Ctrl+N"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.guard("new") }
    Shortcut { sequence: "Ctrl+Alt+L"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.showLog() }

    Toast { id: toast }

    // ── asistente flotante: se arrastra por su cabecera y se estira por el
    // borde izquierdo y el inferior; recuerda su sitio entre sesiones ──
    Item {
        id: assistFloat
        parent: Overlay.overlay
        z: -1                      // por debajo de diálogos y avisos
        visible: win.assistantOpen
        property real fx: -1
        property real fy: -1
        width: Math.min(Math.max(320, fw), win.width - 32)
        height: Math.min(Math.max(360, fh), win.height - Theme.topBarHeight - 24)
        property real fw: 380
        property real fh: 620
        x: Math.max(8, Math.min(fx < 0 ? win.width - width - 16 : fx, win.width - width - 8))
        y: Math.max(Theme.topBarHeight + 4, Math.min(fy < 0 ? Theme.topBarHeight + 12 : fy, win.height - height - 8))
        Settings { category: "assistantFloat"; property alias fx: assistFloat.fx; property alias fy: assistFloat.fy; property alias fw: assistFloat.fw; property alias fh: assistFloat.fh }
        opacity: visible ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.medium; easing.type: Easing.OutCubic } }
        // sombra
        Repeater {
            model: 4
            Rectangle { required property int index; anchors.fill: parent; anchors.margins: -(index + 1) * 3; anchors.topMargin: -(index + 1) * 2; radius: 14 + index * 3; color: "transparent"; border { width: 3; color: Qt.rgba(0, 0, 0, 0.16 - index * 0.035) } }
        }
        AssistantPanel {
            id: assistant
            anchors.fill: parent
            floating: true
            onCloseRequested: win.assistantOpen = false
            onDragged: (dx, dy) => { assistFloat.fx = assistFloat.x + dx; assistFloat.fy = assistFloat.y + dy }
        }
        // estirar: borde izquierdo, borde inferior y esquina
        MouseArea {
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; leftMargin: -4 }
            width: 8; cursorShape: Qt.SizeHorCursor
            property real px: 0
            onPressed: (m) => px = mapToItem(null, m.x, 0).x
            onPositionChanged: (m) => { const gx = mapToItem(null, m.x, 0).x; const d = gx - px; px = gx; const right = assistFloat.x + assistFloat.width; assistFloat.fw = Math.max(320, assistFloat.width - d); assistFloat.fx = right - assistFloat.fw }
        }
        MouseArea {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: -4 }
            height: 8; cursorShape: Qt.SizeVerCursor
            property real py: 0
            onPressed: (m) => py = mapToItem(null, 0, m.y).y
            onPositionChanged: (m) => { const gy = mapToItem(null, 0, m.y).y; assistFloat.fh = Math.max(360, assistFloat.height + gy - py); py = gy }
        }
    }
    CommandPalette { id: palette; onAskAssistant: (t) => win.openAssistant(t) }
    Shortcut { sequence: "Ctrl+P"; onActivated: palette.open() }   // ⌘K sigue siendo Dividir (como Premiere)
    Shortcut { sequence: "Ctrl+J"; enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.assistantOpen = !win.assistantOpen }
    ShortcutsDialog { id: help }
    TransitionDialog { id: transitions }
    LogWindow { id: logWindow }
    ExportDialog { id: exportDialog; objectName: "exportDialog" }
    SettingsDialog { id: settings; objectName: "settingsDialog" }
    ManualDialog { id: manual; objectName: "manualDialog" }
    Shortcut { sequence: "F1"; onActivated: manual.open() }
    WelcomeDialog {
        id: welcome
        objectName: "welcomeDialog"
        onOpenProjectRequested: win.guard("open")
        onShortcutsRequested: help.open()
        onPreferencesRequested: settings.open()
        onTourRequested: tour.abrir()
    }
    TourDialog {
        id: tour
        objectName: "tourDialog"
        onManualRequested: manual.open()
        onAssistantRequested: win.assistantOpen = true
    }

    // Importación de Lottie: una animación hecha en otro sitio (After Effects
    // con plugins, LottieFiles, Figma…) entra como capas del proyecto.
    FileDialog {
        id: lottieImportDialog
        title: qsTr("Importar Lottie")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Lottie (*.json)")]
        onAccepted: Studio.startLottieImport(selectedFile.toString().replace("file://", ""))
    }

    // Exportación a Lottie (JSON para web y apps). After Effects no puede
    // exportarlo: es una de las razones por las que está aquí.
    FileDialog {
        id: lottieDialog
        title: qsTr("Exportar a Lottie")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Lottie (*.json)")]
        defaultSuffix: "json"
        currentFolder: Studio.defaultExportFolder()
        onAccepted: {
            // Se garantiza la extensión .json (Lottie es JSON).
            let p = selectedFile.toString().replace("file://", "")
            if (!p.toLowerCase().endsWith(".json")) p += ".json"
            Studio.startLottieExport(p)
        }
    }
    CompositionDialog { id: compDialog; objectName: "compDialog" }
    Shortcut { sequence: "Ctrl+Alt+K"; onActivated: compDialog.openSetup() }

    // ¿Guardar los cambios? (antes de nuevo, abrir o salir)
    ConfirmDialog {
        id: unsaved
        objectName: "unsavedDialog"
        property string action
        title: qsTr("¿Guardar los cambios de «%1»?").arg(Studio.projectName)
        message: qsTr("Si no los guarda, se perderán.")
        acceptText: qsTr("Guardar")
        discardText: qsTr("No guardar")
        onAccepted: win.save(action)
        onDiscarded: win.perform(action)
    }
    // Recuperar el trabajo de una sesión que terminó mal
    ConfirmDialog {
        id: recovery
        objectName: "recoveryDialog"
        property string path
        property double when: 0
        title: qsTr("Recuperar el proyecto anterior")
        message: qsTr("Deathcore Studio se cerró sin guardar. Hay una copia automática del %1.")
                     .arg(new Date(when).toLocaleString(Qt.locale(), Locale.ShortFormat))
        acceptText: qsTr("Recuperar")
        discardText: qsTr("Descartar")
        onAccepted: Studio.openRecovered(path)
    }
}
