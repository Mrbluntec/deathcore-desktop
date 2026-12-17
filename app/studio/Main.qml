import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Qt.labs.platform as Platform
import QtCore
import DeathcoreStudio

ApplicationWindow {
    id: win
    // La lupa (tecla Z): una sola herramienta para el visor y la línea de tiempo.
    // Dónde se hace clic decide qué se acerca.
    property bool zoomTool: false
    width: Studio.testMode ? 1440 : 1708
    height: Studio.testMode ? 900 : 1208
    minimumWidth: 1280
    minimumHeight: 720
    visible: true
    title: qsTr("Deathcore Studio — %1%2").arg(Studio.projectName).arg(Studio.modified ? " •" : "")
    color: Theme.ink
    font.family: Theme.sans
    font.pixelSize: Theme.fontBase

    // Persistencia de tamaño y posición de la ventana (por defecto 1708×1208 en (167, 39)).
    Settings {
        id: winSettings
        category: "window"
        property int x: 167
        property int y: 39
        property int width: 1708
        property int height: 1208
    }
    property bool winGeoReady: false
    function saveWindowGeometry() {
        if (Studio.testMode || !winGeoReady || win.visibility !== Window.Windowed) return
        if (win.width >= win.minimumWidth && win.height >= win.minimumHeight) {
            winSettings.x = Math.round(win.x)
            winSettings.y = Math.round(win.y)
            winSettings.width = Math.round(win.width)
            winSettings.height = Math.round(win.height)
        }
    }
    function restoreWindowGeometry() {
        if (!Studio.testMode) {
            const maxW = Math.max(minimumWidth, Screen.desktopAvailableWidth)
            const maxH = Math.max(minimumHeight, Screen.desktopAvailableHeight)
            win.width = Math.max(minimumWidth, Math.min(maxW, winSettings.width))
            win.height = Math.max(minimumHeight, Math.min(maxH, winSettings.height))
            win.x = Math.max(0, Math.min(maxW - 120, winSettings.x))
            win.y = Math.max(0, Math.min(maxH - 80, winSettings.y))
        }
        winGeoReady = true
    }
    onXChanged: saveWindowGeometry()
    onYChanged: saveWindowGeometry()
    onWidthChanged: saveWindowGeometry()
    onHeightChanged: saveWindowGeometry()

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
    property bool showHome: !Studio.testMode
    // El registro de atajos, para que las pruebas y los agentes puedan leerlo y
    // cambiarlo desde la línea de órdenes (--action shortcuts:…).
    readonly property var shortcutRegistry: ShortcutRegistry
    // espacio de trabajo de la barra superior: 0 Editar · 1 Animar · 2 Color ·
    // 3 Audio · 4 Subtítulos (TopBar es el dueño del estado; Main lo refleja)
    property int workspace: 0
    // la selección también la ve ⌘K (registro de órdenes)
    Binding { target: Commands; property: "currentClip"; value: win.selectedClipId }
    Binding { target: Commands; property: "selection"; value: timeline.selection }
    // un aviso nuevo con el anterior aún visible lo sustituye y reinicia la
    // cuenta (antes se cerraba al poco porque open() no volvía a disparar)
    function notify(text, isError) { toast.show(text, !!isError) }
    function select(id) { selectedClipId = id }
    // Las flechas mueven lo que esté elegido, como en After Effects: si hay
    // claves elegidas (en la vista de capas), las mueven en el tiempo; si no,
    // mueven la posición del clip. Un píxel de la composición por pulsación y
    // con ⇧, diez.
    function isTextEditing() {
        // OJO: el objeto con el foco es `win.activeFocusItem` (la ventana),
        // NO `win.contentItem.activeFocusItem`: el contentItem no es la raíz
        // del ámbito de foco (los paneles tienen el suyo), así que su
        // activeFocusItem era SIEMPRE null y esta comprobación no protegía
        // de nada (Ctrl+Z, Z, Supr… se disparaban mientras se escribía).
        const it = win.activeFocusItem
        return it ? Studio.isTextEditingObject(it) : false
    }
    // El estado de edición de texto, publicado para toda la app: los atajos
    // de la línea de tiempo lo consultan (Studio.textEditing) para no
    // dispararse mientras se escribe (Ctrl+Shift+I limpia el área de trabajo:
    // no puede pasar mientras la persona escribe en el Inspector o en un
    // renombrado).
    readonly property bool textEditingNow: win.isTextEditing()
    onTextEditingNowChanged: Studio.setTextEditing(win.textEditingNow)
    function isModalOpen() {
        return palette.visible || welcome.visible || help.visible || transitions.visible
            || exportDialog.visible || settings.visible || manual.visible || compDialog.visible
            || unsaved.visible || tour.visible || logWindow.visible || recovery.visible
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
                Platform.MenuItem { text: qsTr("Pantalla de inicio…"); onTriggered: win.showHome = true }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Nuevo proyecto"); shortcut: "Ctrl+N"; onTriggered: win.guard("new") }
                Platform.MenuItem { text: qsTr("Abrir…"); shortcut: "Ctrl+O"; onTriggered: win.guard("open") }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Guardar"); shortcut: "Ctrl+S"; onTriggered: win.save(null) }
                Platform.MenuItem { text: qsTr("Guardar como…"); shortcut: "Ctrl+Shift+S"; onTriggered: win.saveAs(null) }
                Platform.MenuItem { text: qsTr("Empaquetar proyecto (Collect Files)…"); onTriggered: packageDialog.open() }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Importar medios…"); shortcut: "Ctrl+I"; onTriggered: fileDialog.open() }
                Platform.MenuItem { text: qsTr("Exportar…"); shortcut: "Ctrl+E"; onTriggered: exportDialog.openSetup() }
                Platform.MenuItem { text: qsTr("Exportar a Lottie…"); onTriggered: lottieDialog.open() }
                Platform.MenuItem { text: qsTr("Importar Lottie…"); onTriggered: lottieImportDialog.open() }
            }
            Platform.Menu {
                title: qsTr("Clip")
                Platform.MenuItem { text: qsTr("Añadir título  (T)"); onTriggered: Studio.addText() }
                Platform.MenuItem { text: qsTr("Añadir Letras 3D"); onTriggered: Studio.addText3D("DEATHCORE") }
                Platform.MenuItem { text: qsTr("Añadir Sólido"); onTriggered: Studio.addSolid("#1e1b4b", 5.0) }
                Platform.MenuItem { text: qsTr("Añadir Objeto Nulo (3D)"); onTriggered: Studio.addNullLayer(5.0) }
                Platform.MenuItem { text: qsTr("Añadir Capa de Ajuste"); onTriggered: Studio.addAdjustmentLayer(5.0) }
                Platform.MenuItem { text: qsTr("Añadir Cámara 3D"); onTriggered: { Studio.addCamera({}); WorkspaceLayout.focusPanel("3d", "right") } }
                Platform.MenuItem { text: qsTr("Añadir Luz 3D (Capa AE)"); onTriggered: { Studio.addLightLayer({ light_type: 1, pos_x: 380, pos_y: -320, pos_z: -550, intensity: 1.5, casts_shadows: 1 }); WorkspaceLayout.focusPanel("3d", "right") } }
                Platform.MenuItem { text: qsTr("Añadir Plano / Suelo 3D (Sombras)"); onTriggered: Studio.addModel3D("primitive:plane") }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Congelar fotograma (2 s)"); enabled: win.selectedClipId > 0; onTriggered: Studio.freezeFrame(win.selectedClipId, 2.0) }
                Platform.MenuItem { text: qsTr("Invertir clip (reversa)"); enabled: win.selectedClipId > 0; onTriggered: Studio.reverseClip(win.selectedClipId) }
                Platform.MenuItem { text: qsTr("Separar audio a pista A"); enabled: win.selectedClipId > 0; onTriggered: Studio.detachAudio(win.selectedClipId) }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Precomponer"); shortcut: "Ctrl+Shift+C"; enabled: win.selectedClipId > 0 || timeline.selection.length > 0; onTriggered: timeline.precomposeSelection() }
                Platform.MenuItem { text: qsTr("Salir de la precomposición"); enabled: Studio.compPath.length > 1; onTriggered: Studio.closeComp(1) }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Encuadre: rellenar el lienzo"); enabled: win.selectedClipId > 0; onTriggered: Studio.setFitMode(win.selectedClipId, 1) }
                Platform.MenuItem { text: qsTr("Encuadre: ajustar dentro"); enabled: win.selectedClipId > 0; onTriggered: Studio.setFitMode(win.selectedClipId, 0) }
                Platform.MenuItem { text: qsTr("Suavizar todos los keyframes"); shortcut: "F9"; enabled: win.selectedClipId > 0 || Studio.layerMode; onTriggered: win.easyEase() }
            }
            Platform.Menu {
                title: qsTr("Editar")
                // El historial CON NOMBRE: el motor sabe QUÉ se va a deshacer
                // (el registro de órdenes le pone nombre a cada paso) y aquí
                // se dice, como en After Effects.
                // El atajo lo lleva el menú nativo en macOS: por eso el
                // Shortcut de QML se apaga allí (como el de «Importar
                // medios»), para que ⌘Z no se dispare dos veces.
                Platform.MenuItem {
                    text: Commands.undoLabel !== "" ? qsTr("Deshacer «%1»").arg(Commands.undoLabel) : qsTr("Deshacer")
                    shortcut: "Ctrl+Z"
                    enabled: Studio.canUndo
                    onTriggered: Studio.undo()
                }
                Platform.MenuItem {
                    text: Commands.redoLabel !== "" ? qsTr("Rehacer «%1»").arg(Commands.redoLabel) : qsTr("Rehacer")
                    shortcut: "Ctrl+Shift+Z"
                    enabled: Studio.canRedo
                    onTriggered: Studio.redo()
                }
            }
            Platform.Menu {
                title: qsTr("Ventana")
                Platform.MenuItem { text: qsTr("Biblioteca"); onTriggered: WorkspaceLayout.focusPanel("library", "left") }
                Platform.MenuItem { text: qsTr("Monitor de Origen (Premiere)"); onTriggered: WorkspaceLayout.focusPanel("source", "left") }
                Platform.MenuItem { text: qsTr("Inspector"); onTriggered: WorkspaceLayout.focusPanel("inspector", "right") }
                Platform.MenuItem { text: qsTr("Motion Tools"); onTriggered: WorkspaceLayout.focusPanel("motion", "right") }
                Platform.MenuItem { text: qsTr("Efectos"); onTriggered: WorkspaceLayout.focusPanel("effects", "right") }
                Platform.MenuItem { text: qsTr("Color y Etalonaje"); onTriggered: WorkspaceLayout.focusPanel("color", "right") }
                Platform.MenuItem { text: qsTr("Audio y Mezclador"); onTriggered: WorkspaceLayout.focusPanel("audio", "right") }
                Platform.MenuItem { text: qsTr("3D y Cámara"); onTriggered: WorkspaceLayout.focusPanel("3d", "right") }
                Platform.MenuItem { text: qsTr("Máscaras"); onTriggered: WorkspaceLayout.focusPanel("masks", "right") }
                Platform.MenuItem { text: qsTr("Editor de Curvas"); onTriggered: WorkspaceLayout.focusPanel("graph", "left") }
                Platform.MenuItem { text: qsTr("Scopes de Video"); onTriggered: WorkspaceLayout.focusPanel("scopes", "left") }
                Platform.MenuItem { text: qsTr("Subtítulos"); onTriggered: WorkspaceLayout.focusPanel("subs", "right") }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Restablecer diseño del espacio"); onTriggered: WorkspaceLayout.resetLayout(win.workspace) }
                Platform.MenuSeparator {}
                Platform.MenuItem { text: qsTr("Log"); shortcut: "Ctrl+Alt+L"; onTriggered: win.showLog() }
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
        restoreWindowGeometry()
        Studio.setTextEditing(win.textEditingNow)
        Qt.callLater(ensureNativeMenu)
        // La guardia de la línea de tiempo (abajo): espera a que el SplitView
        // haya repartido la altura antes de comprobar nada.
        win.runTimelineGuard()
        // La bienvenida, solo la PRIMERA vez (se recuerda en los ajustes).
        // Hay que esperar a que la ventana esté visible: si no, el diálogo
        // modal abriría detrás.
        Qt.callLater(function() {
            if (win.showHome || !Studio.firstRun) return
            Studio.markWelcomeSeen()
            welcome.open()
        })
    }

    // ── Guardia de arranque: la línea de tiempo SIEMPRE se ve ────────────
    // La regla del producto: al abrir la app, la línea de tiempo está a la
    // vista y con su altura. La altura la recortan WorkspaceLayout (160–540
    // px al cargar) y el SplitView (mínimo 160 px); que nadie la oculte, eso
    // no lo impedía nada. Esta guardia lo hace EXPLÍCITO y, si alguna vez
    // tiene que arreglar algo, lo deja escrito en el registro: no se
    // autorepara en silencio (si ocurre, hay que saberlo).
    readonly property int timelineMinHeight: 160
    readonly property int timelineMaxHeight: 540
    readonly property int timelineSafeHeight: 330
    // La guardia ya miró el panel (la prueba lo comprueba: si la guardia
    // desaparece, esto se queda en false y la acción asserttimeline falla).
    property bool timelineGuardChecked: false
    property bool timelineGuardRepaired: false

    // Rearma la guardia. La usa el arranque (Component.onCompleted) y las
    // pruebas (--action hidetimeline): el MISMO camino las dos veces, para
    // que la prueba mida la guardia de verdad y no una llamada suelta.
    function runTimelineGuard() {
        win.timelineGuardChecked = false
        win.timelineGuardRepaired = false
        timelineGuard.tries = 0
        timelineGuard.start()
    }

    // Devuelve true si la línea de tiempo está (o queda) a la vista.
    function ensureTimelineVisible() {
        const hidden = !timeline.visible
        const tooShort = timeline.height < win.timelineMinHeight
        if (!hidden && !tooShort) return true
        const why = hidden ? qsTr("estaba oculta")
                           : qsTr("medía %1 px").arg(Math.round(timeline.height))
        timeline.visible = true
        // Se toca WorkspaceLayout (NO el alto del item): así el valor queda
        // guardado y el arreglo sobrevive al siguiente arranque.
        WorkspaceLayout.timelineHeight = win.timelineSafeHeight
        WorkspaceLayout.persist()
        win.timelineGuardRepaired = true
        AppLog.note(2, "Ventana", qsTr("La línea de tiempo se restauró al arrancar (%1): ahora son %2 px.")
                    .arg(why).arg(win.timelineSafeHeight))
        return false
    }

    // La guardia espera a que el SplitView haya repartido la altura: antes
    // de eso el panel mide 0 y la comprobación no significaría nada.
    Timer {
        id: timelineGuard
        interval: 150
        repeat: true
        property int tries: 0
        onTriggered: {
            tries++
            // Todavía no: la ventana puede no estar visible, o el SplitView no
            // haber maquetado el panel. Se reintenta un rato.
            if (!win.visible || timeline.height <= 0) {
                if (tries > 40) stop()      // 6 s: la ventana no llegó a maquetarse
                return
            }
            if (!win.timelineGuardChecked) {
                win.timelineGuardChecked = true
                win.ensureTimelineVisible()
                return                       // el tic siguiente verifica el arreglo
            }
            if (win.timelineGuardRepaired) {
                if (tries % 3 === 0) {      // margen para que el SplitView reparta
                    if (!timeline.visible || timeline.height < win.timelineMinHeight)
                        AppLog.note(3, "Ventana", qsTr("La línea de tiempo sigue sin verse tras restaurarla al arrancar."))
                    stop()
                }
                return
            }
            stop()
        }
    }

    // ── Fondo ambiental Glassmorphism (auras suaves de profundidad óptica) ──
    Canvas {
        id: ambientBackdrop
        anchors.fill: parent
        z: -10
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            // Base obsidiana profunda con gradiente diagonal sutil
            const base = ctx.createLinearGradient(0, 0, width, height)
            base.addColorStop(0.0, "#070a14")
            base.addColorStop(0.5, "#05070e")
            base.addColorStop(1.0, "#080c18")
            ctx.fillStyle = base
            ctx.fillRect(0, 0, width, height)

            // Aura 1: Violeta estudio (arriba izquierda)
            const g1 = ctx.createRadialGradient(width * 0.14, height * 0.16, 20, width * 0.14, height * 0.16, width * 0.42)
            g1.addColorStop(0.0, "rgba(139, 92, 246, 0.22)")
            g1.addColorStop(0.5, "rgba(99, 102, 241, 0.08)")
            g1.addColorStop(1.0, "rgba(0, 0, 0, 0.0)")
            ctx.fillStyle = g1
            ctx.fillRect(0, 0, width, height)

            // Aura 2: Cian/Índigo (arriba derecha)
            const g2 = ctx.createRadialGradient(width * 0.86, height * 0.14, 20, width * 0.86, height * 0.14, width * 0.38)
            g2.addColorStop(0.0, "rgba(56, 189, 248, 0.16)")
            g2.addColorStop(0.5, "rgba(99, 102, 241, 0.06)")
            g2.addColorStop(1.0, "rgba(0, 0, 0, 0.0)")
            ctx.fillStyle = g2
            ctx.fillRect(0, 0, width, height)

            // Aura 3: Esmeralda sutil (abajo centro-derecha detrás del timeline)
            const g3 = ctx.createRadialGradient(width * 0.65, height * 0.90, 20, width * 0.65, height * 0.90, width * 0.40)
            g3.addColorStop(0.0, "rgba(6, 214, 160, 0.14)")
            g3.addColorStop(0.5, "rgba(16, 185, 129, 0.04)")
            g3.addColorStop(1.0, "rgba(0, 0, 0, 0.0)")
            ctx.fillStyle = g3
            ctx.fillRect(0, 0, width, height)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        TopBar {
            id: topBar
            objectName: "topBar"
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.topBarHeight
            onExportRequested: exportDialog.openSetup()
            onCompositionRequested: compDialog.openSetup()
            onHelpRequested: help.open()
            onHomeRequested: win.showHome = true
            onWorkspaceChanged: {
                win.workspace = topBar.workspace
                // Al entrar en Animar (1), la línea de tiempo pasa a Capas automáticamente
                // (mostrando la pista de edición V1 como una sola capa unificada).
                if (win.workspace === 1 && !Studio.layerMode) Studio.setLayerMode(true)
                else if (win.workspace !== 1 && win.workspace !== 2 && Studio.layerMode) Studio.setLayerMode(false)
                // Cada espacio abre su pestaña del inspector (Editar/Animar: la de
                // trabajo general si se estaba en Color/Audio/Subtítulos).
                const want = ["", "", "color", "audio", "subs"][win.workspace]
                if (want && inspector.current !== want) inspector.showTab(want)
                else if (!want && ["color", "audio", "subs"].indexOf(inspector.current) >= 0) inspector.showTab("transform")
                // la página Color abre con los scopes a la vista (convención de
                // Resolve); el visor recuerda el resto
                if (win.workspace === 2) viewer.scopesOpen = true
            }
        }

        // ── Escenario redimensionable con Docks flotantes Glassmorphism ──
        SplitView {
            id: mainVSplit
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Vertical
            handle: Item {
                implicitHeight: 8
                Rectangle {
                    anchors.centerIn: parent
                    width: SplitHandle.hovered || SplitHandle.pressed ? 56 : 32
                    height: 3; radius: 1.5
                    color: SplitHandle.pressed ? Theme.accentLight : (SplitHandle.hovered ? Theme.glassBorderStrong : Theme.line)
                    Behavior on width { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
                }
            }

            SplitView {
                id: mainHSplit
                SplitView.fillWidth: true
                SplitView.fillHeight: true
                SplitView.minimumHeight: 280
                orientation: Qt.Horizontal
                handle: Item {
                    implicitWidth: 8
                    Rectangle {
                        anchors.centerIn: parent
                        width: 3
                        height: SplitHandle.hovered || SplitHandle.pressed ? 56 : 32
                        radius: 1.5
                        color: SplitHandle.pressed ? Theme.accentLight : (SplitHandle.hovered ? Theme.glassBorderStrong : Theme.line)
                        Behavior on height { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
                    }
                }

                // ── DOCK IZQUIERDO (Biblioteca, Monitor de Origen, Curvas, Scopes…) ──
                DockArea {
                    id: leftDock
                    side: "left"
                    visible: WorkspaceLayout.leftTabs.length > 0
                    SplitView.preferredWidth: WorkspaceLayout.leftWidth
                    SplitView.minimumWidth: 230
                    SplitView.maximumWidth: 620
                    tabs: WorkspaceLayout.leftTabs
                    activeTab: WorkspaceLayout.leftActive
                    onWidthChanged: if (visible && width >= 220 && WorkspaceLayout.loaded) { WorkspaceLayout.leftWidth = Math.round(width); WorkspaceLayout.persist() }
                    onTabActivated: (id) => { WorkspaceLayout.leftActive = id; WorkspaceLayout.persist() }
                    onTabClosed: (id) => WorkspaceLayout.closeTab("left", id)
                    onTabAdded: (id) => WorkspaceLayout.addTab("left", id)
                    onTabMovedToOtherSide: (id) => WorkspaceLayout.moveTab(id, "left", "right")
                    onTabShifted: (id, delta) => WorkspaceLayout.shiftTab("left", id, delta)

                    Loader {
                        id: leftSecondaryLoader
                        anchors.fill: parent
                        visible: leftDock.activeTab !== "library" && leftDock.activeTab !== "inspector" && leftDock.activeTab !== ""
                        sourceComponent: win.panelComponentFor(leftDock.activeTab)
                    }
                }

                // ── VISOR CENTRAL (Programa) ─────────────────────────────────────────
                ViewerPanel {
                    id: viewer
                    zoomTool: win.zoomTool
                    objectName: "viewerPanel"
                    SplitView.fillWidth: true
                    SplitView.fillHeight: true
                    SplitView.minimumWidth: 380
                    workspace: win.workspace
                    selectedClipId: win.selectedClipId
                    activeMask: win.activeMask
                    onSelectClip: (id) => win.select(id)
                    onEditTextRequested: (id) => win.editTextOf(id)
                    onImportRequested: fileDialog.open()
                    onOpenGraphRequested: {
                        if (WorkspaceLayout.leftTabs.indexOf("graph") >= 0 || WorkspaceLayout.rightTabs.indexOf("graph") >= 0)
                            WorkspaceLayout.focusPanel("graph", "left")
                        else
                            timeline.viewMode = "graph"
                    }
                }

                // ── DOCK DERECHO (Inspector, Efectos, Color, Audio, 3D, Máscaras…) ──
                DockArea {
                    id: rightDock
                    side: "right"
                    visible: WorkspaceLayout.rightTabs.length > 0
                    SplitView.preferredWidth: WorkspaceLayout.rightWidth
                    SplitView.minimumWidth: 330
                    SplitView.maximumWidth: 700
                    tabs: WorkspaceLayout.rightTabs
                    activeTab: WorkspaceLayout.rightActive
                    onWidthChanged: if (visible && width >= 260 && WorkspaceLayout.loaded) { WorkspaceLayout.rightWidth = Math.round(width); WorkspaceLayout.persist() }
                    onTabActivated: (id) => { WorkspaceLayout.rightActive = id; WorkspaceLayout.persist() }
                    onTabClosed: (id) => WorkspaceLayout.closeTab("right", id)
                    onTabAdded: (id) => WorkspaceLayout.addTab("right", id)
                    onTabMovedToOtherSide: (id) => WorkspaceLayout.moveTab(id, "right", "left")
                    onTabShifted: (id, delta) => WorkspaceLayout.shiftTab("right", id, delta)

                    Loader {
                        id: rightSecondaryLoader
                        anchors.fill: parent
                        visible: rightDock.activeTab !== "library" && rightDock.activeTab !== "inspector" && rightDock.activeTab !== ""
                        sourceComponent: win.panelComponentFor(rightDock.activeTab)
                    }
                }
            }

            TimelinePanel {
                id: timeline
                zoomTool: win.zoomTool
                onZoomToolToggled: win.zoomTool = !win.zoomTool
                SplitView.fillWidth: true
                SplitView.preferredHeight: WorkspaceLayout.timelineHeight
                SplitView.minimumHeight: 160
                SplitView.maximumHeight: 560
                onHeightChanged: if (height >= 160 && WorkspaceLayout.loaded) { WorkspaceLayout.timelineHeight = Math.round(height); WorkspaceLayout.persist() }
                workspace: win.workspace
                selectedClipId: win.selectedClipId
                selectedTrack: win.selectedTrack
                selectedTrackAudio: win.selectedTrackAudio
                onSelectClip: (id) => win.select(id)
                onSelectTrack: (index, isAudio) => win.selectTrack(index, isAudio)
                onTransitionRequested: (aId, bId) => transitions.openFor(aId, bId)
                onEditTextRequested: (id) => win.editTextOf(id)
            }
        }

        // Paneles persistentes (LibraryPanel e InspectorPanel) reubicados dinámicamente al Dock que los aloja
        LibraryPanel {
            id: libraryPanel
            parent: WorkspaceLayout.rightTabs.indexOf("library") >= 0 ? rightDock.hostItem : leftDock.hostItem
            anchors.fill: parent
            visible: WorkspaceLayout.rightTabs.indexOf("library") >= 0
                     ? WorkspaceLayout.rightActive === "library"
                     : (WorkspaceLayout.leftTabs.indexOf("library") >= 0 && WorkspaceLayout.leftActive === "library")
            workspace: win.workspace
            selectedClipId: win.selectedClipId
            onSelectClip: (id) => win.select(id)
            onImportRequested: fileDialog.open()
            onPenToolRequested: viewer.activeMotionTool = "pen"
        }

        InspectorPanel {
            id: inspector
            parent: WorkspaceLayout.leftTabs.indexOf("inspector") >= 0 ? leftDock.hostItem : rightDock.hostItem
            anchors.fill: parent
            visible: WorkspaceLayout.leftTabs.indexOf("inspector") >= 0
                     ? WorkspaceLayout.leftActive === "inspector"
                     : (WorkspaceLayout.rightTabs.indexOf("inspector") >= 0 && WorkspaceLayout.rightActive === "inspector")
            workspace: win.workspace
            clipId: win.selectedClipId
            trackIndex: win.selectedTrack
            trackIsAudio: win.selectedTrackAudio
            activeMask: win.activeMask
            onMaskActivated: (index) => win.activeMask = index
            onSelectClip: (id) => win.select(id)
            onCurrentChanged: {
                let ws = topBar.workspace
                if (current === "color") ws = 2
                else if (current === "audio") ws = 3
                else if (current === "subs") ws = 4
                else if (current === "animation") ws = 1
                else if (topBar.workspace >= 2) ws = 0
                if (topBar.workspace !== ws) topBar.workspace = ws
            }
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
        nameFilters: [qsTr("Medios (*.mp4 *.mov *.m4v *.mkv *.webm *.avi *.mp3 *.wav *.m4a *.aac *.flac *.ogg *.aif *.aiff *.png *.jpg *.jpeg *.webp *.heic *.tif *.tiff *.obj *.glb)"),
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
        sequences: ShortcutRegistry.sequences("nav.arrow")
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
        function onProjectOpened(ok, path, message) { if (ok) { win.select(0); win.selectedTrack = -1; win.showHome = false } }
        function onRecoveryAvailable(path, ms) { recovery.path = path; recovery.when = ms; recovery.open() }
        function onClipCreated(id) {
            timeline.selection = []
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
    Shortcut {
        sequences: ShortcutRegistry.sequences("play.toggle")
        enabled: !win.showHome && !win.isTextEditing() && !win.isModalOpen() && !ShortcutRegistry.capturing
        onActivated: Studio.togglePlay()
    }
    Shortcut { sequences: ShortcutRegistry.sequences("capture.window"); onActivated: Studio.captureWindow() }   // ⌥⌘C: captura de la ventana
    Shortcut { sequences: ShortcutRegistry.sequences("play.toggleKey"); enabled: !Studio.layerMode; onActivated: Studio.togglePlay() }   // en modo capas K = clave siguiente (AE)
    Shortcut { sequences: ShortcutRegistry.sequences("play.start"); onActivated: Studio.setPlaying(true) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.stop"); enabled: !Studio.layerMode; onActivated: Studio.setPlaying(false) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.prevFrame"); onActivated: Studio.stepFrames(-1) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.nextFrame"); onActivated: Studio.stepFrames(1) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.prevSecond"); onActivated: Studio.seek(Studio.position - 1e6) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.nextSecond"); onActivated: Studio.seek(Studio.position + 1e6) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.goStart"); onActivated: Studio.seek(0) }
    Shortcut { sequences: ShortcutRegistry.sequences("play.goEnd"); onActivated: Studio.seek(Studio.duration - 1) }
    Shortcut { sequences: ShortcutRegistry.sequences("media.import"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: fileDialog.open() }
    // ⌘Z / ⇧⌘Z los lleva el menú nativo «Editar» en macOS (aquí se apagan
    // para no disparar la acción dos veces).
    Shortcut { sequences: ShortcutRegistry.sequences("edit.undo"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: Studio.undo() }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.redo"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: Studio.redo() }   // Redo ya incluye ⇧⌘Z: repetirla la volvía ambigua y no saltaba
    Shortcut { sequences: ShortcutRegistry.sequences("edit.split"); onActivated: Studio.split(win.selectedClipId) }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.duplicate"); enabled: win.selectedClipId > 0; onActivated: Studio.duplicateClip(win.selectedClipId) }
    // copiar/pegar clips (en un campo de texto, ⌘C/⌘V siguen siendo los del texto)
    Shortcut { sequences: ShortcutRegistry.sequences("edit.copy"); enabled: win.selectedClipId > 0 || timeline.selection.length > 0; onActivated: Studio.copyClips(timeline.selection.length > 1 ? timeline.selection : [win.selectedClipId]) }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.paste"); enabled: Studio.clipboardCount > 0; onActivated: Studio.pasteClips() }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.pasteAttrs"); enabled: Studio.clipboardCount > 0 && win.selectedClipId > 0; onActivated: Studio.pasteAttributes(win.selectedClipId) }
    Shortcut {
        sequences: ShortcutRegistry.sequences("edit.delete")
        enabled: !win.showHome && !win.isTextEditing() && (
                     (libraryPanel.mediaFocused && libraryPanel.selectedMediaId > 0)
                     || win.selectedClipId > 0 || timeline.selection.length > 0 || win.selectedTrack >= 0
                     || (Studio.layerMode && timeline.layerView && (timeline.layerView.selIds.length > 0 || timeline.layerView.keySel.length > 0)))
        onActivated: {
            if (libraryPanel.mediaFocused && libraryPanel.selectedMediaId > 0) {
                libraryPanel.quitarElegido()
            } else if (Studio.layerMode && timeline.layerView && timeline.layerView.visible) {
                if (timeline.layerView.keySel.length > 0 || timeline.layerView.selIds.length > 0)
                    timeline.layerView.deleteSelection()
                else if (win.selectedClipId > 0)
                    Studio.removeClip(win.selectedClipId, false)
            } else if (timeline.selection.length > 1) {
                Studio.beginGesture()
                for (const id of timeline.selection) Studio.removeClip(id, false)
                Studio.endGesture(true)
                timeline.selection = []
            } else if (win.selectedClipId > 0) {
                Studio.removeClip(win.selectedClipId, false)
            } else if (win.selectedTrack >= 0) {
                for (const t of Studio.tracks) {
                    if (t.index === win.selectedTrack && !!t.isAudio === win.selectedTrackAudio && (t.clips || []).length > 0) {
                        Studio.beginGesture()
                        for (const c of t.clips) Studio.removeClip(c.id, false)
                        Studio.endGesture(true)
                        break
                    }
                }
                win.selectedTrack = -1
            }
        }
    }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.deleteRipple"); enabled: !win.showHome && !win.isTextEditing() && win.selectedClipId > 0; onActivated: Studio.removeClip(win.selectedClipId, true) }
    Shortcut { sequences: ShortcutRegistry.sequences("tool.select"); onActivated: { win.zoomTool = false; timeline.tool = "select" } }
    Shortcut { sequences: ShortcutRegistry.sequences("tool.cut"); onActivated: { win.zoomTool = false; timeline.tool = "cut" } }
    Shortcut { sequences: ShortcutRegistry.sequences("tool.zoom"); enabled: !win.showHome && !win.isTextEditing(); onActivated: win.zoomTool = !win.zoomTool }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.snapping"); enabled: !Studio.layerMode; onActivated: timeline.snapping = !timeline.snapping }
    Shortcut { sequences: ShortcutRegistry.sequences("view.zoomIn"); onActivated: timeline.zoomBy(1.5) }
    Shortcut { sequences: ShortcutRegistry.sequences("view.zoomOut"); onActivated: timeline.zoomBy(1 / 1.5) }
    Shortcut { sequences: ShortcutRegistry.sequences("view.zoomFit"); onActivated: timeline.zoom = 1 }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.deselect"); enabled: !Studio.layerMode; onActivated: { if (timeline.selection.length > 0) timeline.selection = []; else if (win.selectedClipId === 0 && Studio.compPath.length > 1) Studio.closeComp(1); else win.select(0) } }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.addText"); enabled: !Studio.layerMode; onActivated: Studio.addText() }
    Shortcut { sequences: ShortcutRegistry.sequences("edit.precompose"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: timeline.precomposeSelection() }
    Shortcut { sequences: ShortcutRegistry.sequences("anim.easyEase"); enabled: Qt.platform.pluginName !== "cocoa" && (win.selectedClipId > 0 || Studio.layerMode); onActivated: win.easyEase() }
    Shortcut { sequences: ShortcutRegistry.sequences("help.shortcuts"); onActivated: help.open() }
    Shortcut { sequences: ShortcutRegistry.sequences("file.export"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: exportDialog.openSetup() }
    Shortcut { sequences: ShortcutRegistry.sequences("file.save"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.save(null) }
    Shortcut { sequences: ShortcutRegistry.sequences("file.saveAs"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.saveAs(null) }
    Shortcut { sequences: ShortcutRegistry.sequences("file.open"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.guard("open") }
    Shortcut { sequences: ShortcutRegistry.sequences("file.new"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.guard("new") }
    Shortcut { sequences: ShortcutRegistry.sequences("view.log"); enabled: Qt.platform.pluginName !== "cocoa"; onActivated: win.showLog() }

    Toast { id: toast }
    ProjectHub {
        id: projectHub
        objectName: "projectHub"
        anchors.fill: parent
        visible: win.showHome
        z: 50
        onNewProjectRequested: (w, h) => {
            Studio.createNewProject(w, h)
            win.showHome = false
        }
        onOpenProjectDialogRequested: win.guard("open")
        onOpenRecentRequested: (path) => Studio.openRecentProject(path)
        onDismissed: win.showHome = false
        onPreferencesRequested: settings.open()
        onTourRequested: { win.showHome = false; tour.abrir() }
    }

    CommandPalette { id: palette }
    Shortcut { sequences: ShortcutRegistry.sequences("cmd.palette"); onActivated: palette.open() }   // ⌘K sigue siendo Dividir (como Premiere)
    ShortcutsDialog { id: help }
    TransitionDialog { id: transitions }
    LogWindow { id: logWindow }
    ExportDialog { id: exportDialog; objectName: "exportDialog" }
    SettingsDialog { id: settings; objectName: "settingsDialog" }
    ManualDialog { id: manual; objectName: "manualDialog" }
    Shortcut { sequences: ShortcutRegistry.sequences("help.manual"); onActivated: manual.open() }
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
    FolderDialog {
        id: packageDialog
        title: qsTr("Elegir carpeta para empaquetar el proyecto")
        onAccepted: Studio.packageProject(selectedFolder)
    }
    CompositionDialog { id: compDialog; objectName: "compDialog" }
    Shortcut { sequences: ShortcutRegistry.sequences("comp.new"); onActivated: compDialog.openSetup() }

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
    // Capa Magic: cursor animado del asistente y estado en tiempo real
    MagicOverlay {
        id: magicOverlay
        objectName: "magicOverlay"
    }

    // ── Fábrica de paneles acoplables para los Docks estilo After Effects ──
    function panelComponentFor(id) {
        switch (id) {
        case "source":  return compSourceMonitor
        case "effects": return compDockEffects
        case "color":   return compDockColor
        case "audio":   return compDockAudio
        case "3d":      return compDock3D
        case "masks":   return compDockMasks
        case "subs":    return compDockSubs
        case "graph":   return compDockGraph
        case "motion":  return compDockMotion
        case "scopes":  return compDockScopes
        }
        return null
    }
    Component { id: compSourceMonitor; SourceMonitorPanel {} }
    Component { id: compDockMotion; MotionToolsPanel {} }
    Component {
        id: compDockEffects
        Flickable {
            clip: true; contentWidth: width; contentHeight: fxInner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            InspEffectsTab { id: fxInner; x: 12; y: 12; width: Math.max(100, parent.width - 24); insp: inspector }
        }
    }
    Component {
        id: compDockColor
        Flickable {
            clip: true; contentWidth: width; contentHeight: clrInner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            ColorPanel { id: clrInner; x: 12; y: 12; width: Math.max(100, parent.width - 24); clipId: win.selectedClipId; showHeader: true }
        }
    }
    Component {
        id: compDockAudio
        Flickable {
            clip: true; contentWidth: width; contentHeight: audInner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            AudioPanel { id: audInner; x: 12; y: 12; width: Math.max(100, parent.width - 24); clipId: win.selectedClipId; showHeader: true }
        }
    }
    Component {
        id: compDock3D
        Flickable {
            clip: true; contentWidth: width; contentHeight: d3Inner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            Insp3DTab { id: d3Inner; x: 12; y: 12; width: Math.max(100, parent.width - 24); insp: inspector }
        }
    }
    Component {
        id: compDockMasks
        Flickable {
            clip: true; contentWidth: width; contentHeight: mskInner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            InspMasksTab { id: mskInner; x: 12; y: 12; width: Math.max(100, parent.width - 24); insp: inspector }
        }
    }
    Component {
        id: compDockSubs
        Flickable {
            clip: true; contentWidth: width; contentHeight: subInner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            SubtitlesPanel { id: subInner; x: 12; y: 12; width: Math.max(100, parent.width - 24); clipId: win.selectedClipId; onSelectClip: (id) => win.select(id) }
        }
    }
    Component {
        id: compDockGraph
        Flickable {
            clip: true; contentWidth: width; contentHeight: grInner.implicitHeight + 24; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
            ColumnLayout {
                id: grInner; x: 12; y: 12; width: Math.max(100, parent.width - 24); spacing: 8
                Text {
                    text: inspector.clipData ? qsTr("Curvas · %1").arg(inspector.clipData.name) : qsTr("Editor de Curvas — selecciona un clip")
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: 11; weight: Font.Bold }
                }
                GraphEditor { Layout.fillWidth: true; clip: inspector.clipData }
            }
        }
    }
    Component {
        id: compDockScopes
        Rectangle {
            color: Theme.surface0
            ScopesPanel { anchors.fill: parent; anchors.margins: 8 }
        }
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
