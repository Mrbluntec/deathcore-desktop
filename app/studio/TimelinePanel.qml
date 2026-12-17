import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQml.Models
import Qt.labs.platform as Platform
import DeathcoreStudio

// Línea de tiempo: herramientas, cabeceras, regla, clips y cabezal.
//
// Los clips se redibujan cada vez que el motor publica el proyecto, así que
// NO llevan sus propios MouseArea: un único área encima de las pistas hace la
// prueba de impacto y conduce el gesto (mover, recortar, cambiar de pista,
// cortar). Así un arrastre sobrevive a que el modelo se renueve debajo.
Rectangle {
    id: tl
    objectName: "timelinePanel"
    color: Theme.glassBg
    radius: Theme.radiusPanel
    border.width: 0
    clip: true
    property int workspace: 0
    property string viewMode: "timeline"      // "timeline" | "graph" | "index" | "markers" | "subs"
    onWorkspaceChanged: viewMode = "timeline"
    property int selectedClipId: 0
    property var selection: []               // ids con ⇧clic (para precomponer)
    readonly property bool hasAudioTracks: Studio.tracks.some(t => t.isAudio)
    function selectedIds() { return selection.length > 0 ? selection : (selectedClipId > 0 ? [selectedClipId] : []) }
    function precomposeSelection() {
        const ids = selectedIds()
        if (ids.length > 0) { Studio.precompose(ids, ""); selection = [] }
    }
    property string tool: "select"           // "select" | "cut"
    property bool zoomTool: false            // la lupa (tecla Z): clic acerca, ⌥clic aleja
    signal zoomToolToggled()
    property bool snapping: true
    readonly property alias layerView: layerTl
    property real zoom: 1.0                  // 1 = todo el proyecto cabe en la vista

    // Durante un arrastre la escala queda fija: si la duración del proyecto
    // cambia bajo el ratón, píxeles y segundos dejarían de corresponderse.
    property real lockedDurationSec: 0
    readonly property real durationSec: lockedDurationSec > 0 ? lockedDurationSec : Math.max(0.001, Studio.duration / 1e6)
    readonly property real activeLaneWidth: Math.max(160,
        Studio.layerMode ? (layerTl.width - layerTl.leftW) : (tlCanvas ? tlCanvas.width : width - Theme.trackHeaderWidth))
    readonly property real pps: Math.max(1, (activeLaneWidth - 44) / durationSec * zoom)   // píxeles por segundo
    property real scrollX: 0
    property real scrollY: 0
    readonly property real totalContentWidth: Math.max(activeLaneWidth, durationSec * pps + 120)
    readonly property real maxScrollX: Math.max(0, totalContentWidth - activeLaneWidth)
    readonly property real maxScrollY: tlCanvas ? Math.max(0, tlCanvas.contentHeight - Math.max(1, tlCanvas.height - tlCanvas.rulerHeight)) : 0
    function clampScroll() {
        scrollX = Math.max(0, Math.min(scrollX, maxScrollX))
        scrollY = Math.max(0, Math.min(scrollY, maxScrollY))
    }
    function fitZoom() {
        zoom = 1.0
        scrollX = 0
        if (layerTl) layerTl.resetScroll()
    }
    onZoomChanged: {
        if (zoom <= 1.01) {
            scrollX = 0
            if (layerTl) layerTl.resetScroll()
        } else {
            Qt.callLater(() => {
                clampScroll()
                if (layerTl) layerTl.clampScroll()
            })
        }
    }
    property real rowHeight: 64   // escalable desde RowScaleBar (36–112 px)
    readonly property int rulerHeight: 28
    readonly property var rows: hasAudioTracks ? Studio.tracks
        : Studio.tracks.concat([{ index: -1, label: "A1", name: qsTr("Música y voz"), kind: "audio", isAudio: true, clips: [], placeholder: true }])

    signal selectClip(int clipId)
    signal selectTrack(int index, bool isAudio)
    // La pista elegida por su cabecera (la marca el inspector de pista).
    property int selectedTrack: -1
    property bool selectedTrackAudio: false
    signal transitionRequested(int aId, int bId)
    signal editTextRequested(int clipId)

    // ── atajos estilo Adobe Premiere (modo Pistas) ───────────────────
    // Q = recorta borde izquierdo del clip seleccionado hasta el cabezal
    // W = recorta borde derecho del clip seleccionado hasta el cabezal
    //
    // Los atajos de la línea de tiempo sólo viven cuando la vista de pistas
    // está a la vista (las pestañas «Marcadores» o «Subtítulos» la tapan) y
    // cuando no se está escribiendo en un campo de texto: si no, I / O
    // marcaban el área de trabajo y Ctrl+Shift+I la limpiaba en silencio
    // mientras la persona escribía en el Inspector o en un renombrado.
    readonly property bool tracksView: tl.viewMode === "timeline" && !Studio.layerMode
    readonly property bool shortcutsLive: tl.tracksView && !Studio.textEditing
    function _sel() { const c = Project.find(tl.selectedClipId); return c ? c.clip : null }
    Shortcut { enabled: tl.shortcutsLive && tl.selectedClipId > 0; sequences: ShortcutRegistry.sequences("timeline.trimIn"); onActivated: { Studio.beginGesture(); if (tl._sel()) Studio.trimClip(tl.selectedClipId, true, Studio.position); Studio.endGesture(true) } }
    Shortcut { enabled: tl.shortcutsLive && tl.selectedClipId > 0; sequences: ShortcutRegistry.sequences("timeline.trimOut"); onActivated: { Studio.beginGesture(); if (tl._sel()) Studio.trimClip(tl.selectedClipId, false, Studio.position); Studio.endGesture(true) } }
    // Ctrl+B = cortar (split) en la posición del cabezal
    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.split"); onActivated: Studio.split(tl.selectedClipId) }

    // ── el área de trabajo (In/Out), como en Premiere ────────────────
    // I / O = marcar el punto en el cabezal · Shift+I / Shift+O = moverlo
    // sin tocar el otro · Ctrl+Shift+I / Ctrl+Shift+O = limpiarlo.
    readonly property real frameUs: 1e6 / Math.max(1, Studio.fps)
    readonly property bool hasWorkArea: Studio.workEnd > 0
    // Los bordes que hay ahora mismo (sin área de trabajo: la composición
    // entera).
    readonly property real workStartNow: hasWorkArea ? Studio.workStart : 0
    readonly property real workEndNow: hasWorkArea ? Studio.workEnd : Studio.duration

    // Aplica un rango. La regla (acotado a la composición, mínimo de un
    // fotograma DEL PROYECTO y vacío si el rango cubre la composición) está
    // en work_area.h, en el puente: el lienzo, este panel y el motor comparten
    // la MISMA regla (aquí no se duplica).
    function setWorkRange(a, b) {
        Studio.setWorkArea(a, b)
    }
    // Marcar: el punto va al cabezal; si rebasa al otro, lo empuja (los dos
    // nunca se cruzan).
    function markWorkIn() {
        const p = Studio.position
        let a = p, b = tl.workEndNow
        if (a >= b) b = Math.min(Studio.duration, a + tl.frameUs)
        tl.setWorkRange(a, b)
    }
    function markWorkOut() {
        const p = Studio.position
        let a = tl.workStartNow, b = p
        if (b <= a) a = Math.max(0, b - tl.frameUs)
        tl.setWorkRange(a, b)
    }
    // Mover: el punto va al cabezal SIN tocar el otro (si no cabe, se queda
    // en el borde del otro, pero el otro no se mueve).
    function moveWorkIn() {
        const b = tl.workEndNow
        tl.setWorkRange(Math.min(Studio.position, b - tl.frameUs), b)
    }
    function moveWorkOut() {
        const a = tl.workStartNow
        tl.setWorkRange(a, Math.max(Studio.position, a + tl.frameUs))
    }
    // Limpiar: ese punto se abre (el In al principio, el Out al final de la
    // composición); el otro se queda como estaba.
    function clearWorkIn() { tl.setWorkRange(0, tl.workEndNow) }
    function clearWorkOut() { tl.setWorkRange(tl.workStartNow, Studio.duration) }

    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.workMarkIn"); onActivated: tl.markWorkIn() }
    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.workMarkOut"); onActivated: tl.markWorkOut() }
    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.workMoveIn"); onActivated: tl.moveWorkIn() }
    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.workMoveOut"); onActivated: tl.moveWorkOut() }
    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.workClearIn"); onActivated: tl.clearWorkIn() }
    Shortcut { enabled: tl.shortcutsLive; sequences: ShortcutRegistry.sequences("timeline.workClearOut"); onActivated: tl.clearWorkOut() }

    // ── pestañas de composición (como After Effects) ─────────────────
    // Cada composición abierta (doble clic en un clip de precomposición) es una
    // pestaña sobre la línea de tiempo; la del proyecto siempre está. Cada
    // pestaña recuerda su ruta desde el proyecto y su cabezal (en el motor).
    property var tabs: [{ key: "", name: qsTr("Proyecto"), path: [], full: qsTr("Proyecto") }]
    readonly property string activeKey: Studio.compPath.slice(1).map(c => c.id).join("/")
    function syncTabs() {
        const path = Studio.compPath.slice(1)
        const key = path.map(c => c.id).join("/")
        if (key !== "" && !tabs.some(t => t.key === key)) {
            const t = tabs.slice()
            t.push({ key: key, name: path[path.length - 1].name, path: path.map(c => c.id),
                     full: [qsTr("Proyecto")].concat(path.map(c => c.name)).join(" › ") })
            tabs = t
        }
    }
    function pruneTabs() {
        const comps = Studio.media.filter(m => m.kind === "comp").map(m => m.id)
        const t = tabs.filter(x => x.key === "" || x.path.every(id => comps.indexOf(id) >= 0))
        if (t.length !== tabs.length) tabs = t
    }
    function activateTab(tab) { if (tab.key !== activeKey) Studio.activateComp(tab.path) }
    function closeTab(tab) {
        if (tab.key === "") return
        const i = tabs.findIndex(x => x.key === tab.key)
        const t = tabs.slice(); t.splice(i, 1); tabs = t
        if (tab.key === activeKey) activateTab(t[Math.max(0, i - 1)])
    }
    Connections {
        target: Studio
        function onCompChanged() { tl.syncTabs() }
        function onMediaChanged() { tl.pruneTabs() }
    }

    function clipColor(kind, trackKind) {
        if (kind === "text") return "#43247a"
        if (kind === "comp") return "#3a216b"
        if (kind === "audio") return "#0b2c25"
        if (kind === "shape") return "#311e61"
        return Theme.clipFill(trackKind)
    }
    // diamante de keyframe bajo el puntero (x de contenido), o -1
    function keyAt(clip, row, x, y) {
        if (!clip || !clip.keyframes || clip.keyframes.length === 0) return -1
        const ky = rulerHeight + row * rowHeight + 6 + (rowHeight - 12) - 9
        if (Math.abs(y - ky) > 7) return -1
        let best = -1, bd = 7
        for (const k of clip.keyframes) { const d = Math.abs(xOf(k) - x); if (d <= bd) { bd = d; best = k } }
        return best
    }

    // Cortes donde cabe una transición: dos clips seguidos y pegados en la misma pista.
    function junctions(clips) {
        const out = []
        for (let i = 0; i + 1 < clips.length; ++i) {
            const a = clips[i], b = clips[i + 1]
            if (Math.abs(b.start - (a.start + a.duration)) <= 1) out.push({ a: a, b: b, at: b.start })
        }
        return out
    }

    // Los vecinos pegados de un clip en su pista (como en Premiere): el que
    // termina justo donde este empieza y el que empieza donde este acaba.
    // Con los dos, el clip se puede deslizar (slide) y sus bordes se pueden
    // enrollar (roll) sobre la unión.
    function neighbours(clip, row) {
        const clips = rows[row] ? rows[row].clips : []
        let prev = null, next = null
        for (const c of clips) {
            if (c.id === clip.id) continue
            if (Math.abs(c.start + c.duration - clip.start) <= 1) prev = c
            else if (Math.abs(c.start - (clip.start + clip.duration)) <= 1) next = c
        }
        return { prev: prev, next: next }
    }

    // Un clip por su id (el modelo se rehace en cada publicación, así que se
    // busca siempre en el estado actual).
    function findClip(id) {
        if (!id) return null
        for (const r of rows) for (const c of r.clips) if (c.id === id) return c
        return null
    }

    // ── el gesto (una sola fuente de verdad) ─────────────────────────
    // Estas tres funciones son lo que hace el ratón. Están aparte para que
    // se puedan llamar también sin ratón (las pruebas de arrastre): la
    // lógica del gesto no cambia, solo quién la llama.
    function beginDrag(x, y, button, modifiers) {
        const h = hit(x, y + rulerHeight)
        if (button === Qt.RightButton) {                    // menú contextual
            if (h && h.clip) {
                if (selection.indexOf(h.clip.id) < 0) selection = []
                selectClip(h.clip.id)
                clipMenu.openFor(h.clip, h.row, usOf(x))
            } else {
                emptyMenu.at = usOf(x)
                emptyMenu.open()
            }
            return
        }
        if (h && h.junction) { transitionRequested(h.junction.a.id, h.junction.b.id); return }
        if (!h || !h.clip) {                                // fondo: mover el cabezal y quitar la selección
            selectClip(0)
            selection = []
            Studio.seek(usOf(x))
            return
        }
        if (modifiers & Qt.ShiftModifier) {                 // ⇧clic: selección múltiple
            const s = selection.slice()
            if (s.length === 0 && selectedClipId > 0 && selectedClipId !== h.clip.id) s.push(selectedClipId)
            const i = s.indexOf(h.clip.id)
            if (i >= 0) s.splice(i, 1); else s.push(h.clip.id)
            selection = s
            selectClip(h.clip.id)
            return
        }
        if (selection.indexOf(h.clip.id) < 0) selection = []
        selectClip(h.clip.id)
        const key = tool === "select" ? keyAt(h.clip, h.row, x, y + rulerHeight) : -1
        if (key >= 0) {
            Studio.seek(key)
            Studio.beginGesture()
            lockedDurationSec = durationSec
            drag = { mode: "key", clipId: h.clip.id, keyAt: key, clipStart: h.clip.start, clipEnd: h.clip.start + h.clip.duration,
                     fromRow: h.row, row: h.row, pressX: x, pressY: y, moved: false }
            return
        }
        if (tool === "cut") {
            Studio.seek(usOf(x))
            Studio.split(h.clip.id)
            return
        }
        Studio.beginGesture()
        lockedDurationSec = durationSec
        // Roll y slide (como Premiere): si el clip tiene vecino pegado, el
        // borde enrolla sobre la unión y el clip se desliza con los vecinos.
        const nb = neighbours(h.clip, h.row)
        let mode = h.edge === "left" ? "left" : (h.edge === "right" ? "right" : "move")
        let otherId = 0
        if (mode === "right" && nb.next) { mode = "roll"; otherId = nb.next.id }
        else if (mode === "left" && nb.prev) { mode = "roll"; otherId = nb.prev.id }
        else if (mode === "move" && nb.prev && nb.next) { mode = "slide" }
        drag = { mode: mode,
                 clipId: h.clip.id, otherId: otherId,
                 prevId: nb.prev ? nb.prev.id : 0, nextId: nb.next ? nb.next.id : 0,
                 grab: usOf(x) - h.clip.start, len: h.clip.duration,
                 clipStart: h.clip.start, clipEnd: h.clip.start + h.clip.duration,
                 fromRow: h.row, row: h.row, pressX: x, pressY: y, moved: false }
    }

    function dragMoveTo(x, y) {
        const d = drag
        if (!d) return
        const t = usOf(x)
        if (!d.moved && Math.abs(x - d.pressX) < 3 && Math.abs(y - d.pressY) < 3) return
        d.moved = true
        if (d.mode === "key") {
            const to = Math.max(d.clipStart, Math.min(d.clipEnd, snap(t, -1)))
            if (Math.abs(to - d.keyAt) >= 1000) {
                Studio.moveKeyframes(d.clipId, d.keyAt, to)
                drag = Object.assign({}, d, { keyAt: to })
            }
            return
        }
        if (d.mode === "roll") {
            // Roll (Premiere): el borde compartido se mueve y los DOS clips
            // cambian de longitud (uno se alarga y el otro se acorta). La
            // unión no se separa nunca. Es UNA operación del núcleo (el
            // recorte normal propaga, así que no podría expresarlo).
            const other = findClip(d.otherId)
            if (!other) return
            // El clip de la izquierda y el de la derecha de la unión (el
            // que se arrastra puede ser cualquiera).
            const left = d.otherId === d.nextId ? d.clipId : d.otherId
            const right = d.otherId === d.nextId ? d.otherId : d.clipId
            const leftClip = left === d.clipId ? { start: d.clipStart, duration: d.len } : other
            const rightClip = right === d.clipId ? { start: d.clipStart, duration: d.len } : other
            // La unión no puede pasar del principio del clip izquierdo ni del
            // final del derecho: ninguno puede quedarse sin longitud.
            const lo = leftClip.start + 1000
            const hi = rightClip.start + rightClip.duration - 1000
            const boundary = Math.max(lo, Math.min(hi, snap(t, -1)))
            if (Math.abs(boundary - rightClip.start) < 1000) return
            Studio.rollClips(left, right, boundary)
            drag = Object.assign({}, d, {
                clipStart: d.clipId === right ? boundary : d.clipStart,
                clipEnd: d.clipId === left ? boundary : d.clipEnd })
            return
        }
        if (d.mode === "slide") {
            // Slide (Premiere): el clip se desliza y sus vecinos se estiran
            // para tapar el hueco (la duración total de la pista no cambia).
            const prev = findClip(d.prevId), next = findClip(d.nextId)
            if (!prev || !next) return
            let ns = t - d.grab
            ns = Math.max(prev.start + 1000, Math.min(next.start + next.duration - d.len - 1000, ns))
            if (Math.abs(ns - d.clipStart) < 1000) return
            Studio.slideClip(d.clipId, ns)
            drag = Object.assign({}, d, { clipStart: ns, clipEnd: ns + d.len })
            return
        }
        if (d.mode === "move") {
            let ns = t - d.grab
            const snappedStart = snap(ns, d.clipId)
            if (snapTime >= 0) ns = snappedStart
            else {
                const snappedEnd = snap(ns + d.len, d.clipId)
                if (snapTime >= 0) ns = snappedEnd - d.len
            }
            ns = Math.max(0, ns)
            Studio.moveClip(d.clipId, ns)
            const r = Math.floor(y / rowHeight)
            const ok = r >= 0 && r < rows.length && !rows[r].placeholder && !!rows[r].isAudio === !!rows[d.fromRow].isAudio
            const target = ok ? r : d.fromRow
            if (target !== d.row) drag = Object.assign({}, d, { row: target })
        } else {
            Studio.trimClip(d.clipId, d.mode === "left", snap(t, d.clipId))
        }
    }

    function endDrag() {
        const d = drag
        if (!d) return
        if (d.mode === "move" && d.row !== d.fromRow && rows[d.row].index >= 0 && !rows[d.row].isAudio)
            Studio.moveClipToTrack(d.clipId, rows[d.row].index)
        Studio.endGesture(true)
        drag = null
        snapTime = -1
        lockedDurationSec = 0
    }

    function xOf(us) { return us / 1e6 * pps }
    function usOf(x) { return x / pps * 1e6 }
    function zoomBy(f) {
        const next = Math.max(1.0, Math.min(64.0, zoom * f))
        zoom = next <= 1.02 ? 1.0 : next
    }

    // ── prueba de impacto y gesto (en coordenadas del contenido) ─────────
    readonly property int edgePx: 7
    property var drag: null                  // {mode, clipId, grab, fromRow, row, start, end, moved}
    property real snapTime: -1

    function hit(x, y) {
        const r = Math.floor((y - rulerHeight) / rowHeight)
        if (r < 0 || r >= rows.length) return null
        const clips = rows[r].clips
        // el cuadrito de transición tiene prioridad sobre los bordes de recorte
        const cy = rulerHeight + r * rowHeight + rowHeight / 2
        if (Math.abs(y - cy) <= 10)
            for (const j of junctions(clips))
                if (Math.abs(x - xOf(j.at)) <= 9) return { row: r, clip: null, edge: "", junction: j }
        for (let i = 0; i < clips.length; ++i) {
            const c = clips[i], x0 = xOf(c.start), x1 = xOf(c.start + c.duration)
            if (x >= x0 && x < x1) {
                const w = x1 - x0
                const edge = w > 3 * edgePx ? (x - x0 < edgePx ? "left" : (x1 - x < edgePx ? "right" : "")) : ""
                return { row: r, clip: c, edge: edge }
            }
        }
        return { row: r, clip: null, edge: "" }
    }

    function snap(t, exceptId) {
        snapTime = -1
        if (!snapping) return t
        const limit = usOf(8)
        let best = t, bestD = limit
        const consider = v => { const d = Math.abs(v - t); if (d < bestD) { bestD = d; best = v } }
        consider(0); consider(Studio.position)
        for (const row of rows) for (const c of row.clips) {
            if (c.id === exceptId) continue
            consider(c.start); consider(c.start + c.duration)
        }
        if (best !== t) snapTime = best
        return best
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── pestañas ───────────────────────────────────────────
        Rectangle {
            id: tlTabBar
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            color: Theme.ink
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
            Row {
                anchors { left: parent.left; leftMargin: Theme.s2; bottom: parent.bottom }
                spacing: 4
                Repeater {
                    model: tl.tabs
                    delegate: Rectangle {
                        id: tab
                        required property var modelData
                        readonly property bool active: modelData.key === tl.activeKey
                        readonly property bool isComp: modelData.key !== ""
                        height: 30
                        width: tabRow.implicitWidth + 28
                        radius: 6
                        color: active ? Theme.surface0 : (tabMa.containsMouse ? Theme.surface1 : "transparent")
                        border { width: active ? 1 : 0; color: Theme.line }
                        Rectangle { visible: tab.active; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 6; color: Theme.surface0 }   // se funde con la barra de abajo
                        Rectangle { visible: tab.active; anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 6; rightMargin: 6 } height: 2; radius: 1
                                    color: tab.isComp ? "#8b5cf6" : Theme.interactive }
                        MouseArea {
                            id: tabMa
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                            onClicked: (m) => m.button === Qt.MiddleButton ? tl.closeTab(tab.modelData) : tl.activateTab(tab.modelData)
                        }
                        Row {
                            id: tabRow
                            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter; verticalCenterOffset: 1 }
                            spacing: 6
                            Text { anchors.verticalCenter: parent.verticalCenter; text: tab.isComp ? "▣" : "◼︎"; color: tab.isComp ? "#c9b2ff" : Theme.interactive; font.pixelSize: 11 }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: tab.modelData.name
                                color: tab.active ? Theme.text1 : Theme.text2
                                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: tab.active ? Font.Bold : Font.DemiBold }
                            }
                            AbstractButton {
                                visible: tab.isComp
                                anchors.verticalCenter: parent.verticalCenter
                                width: 16; height: 16
                                onClicked: tl.closeTab(tab.modelData)
                                Accessible.name: qsTr("Cerrar la pestaña %1").arg(tab.modelData.name)
                                contentItem: Text { text: "✕"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: parent.hovered ? Theme.text1 : Theme.text4; font.pixelSize: 9 }
                                background: Rectangle { radius: 8; color: parent.hovered ? Theme.surface3 : "transparent" }
                            }
                        }
                        ToolTip.visible: tabMa.containsMouse
                        ToolTip.delay: 600
                        ToolTip.text: tab.isComp ? qsTr("%1 · clic medio para cerrar").arg(tab.modelData.full) : qsTr("Línea de tiempo del proyecto")
                        Accessible.role: Accessible.PageTab
                        Accessible.name: tab.modelData.full
                    }
                }
            }
            Text {
                visible: tl.tabs.length === 1 && tlTabBar.viewModes.length <= 2 && Studio.tracks.some(t => t.clips.some(c => c.kind === "comp"))
                anchors { right: viewPills.left; rightMargin: Theme.s3; verticalCenter: parent.verticalCenter }
                text: qsTr("Doble clic en una precomposición para abrirla en su pestaña")
                color: Theme.text4
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            // Vistas contextuales de la línea de tiempo por espacio de trabajo
            readonly property var viewModes: {
                switch (tl.workspace) {
                case 0: return [
                    { k: "timeline", t: qsTr("Línea de tiempo") },
                    { k: "index", t: qsTr("Índice de clips") },
                    { k: "markers", t: qsTr("Marcadores") }
                ]
                case 1: return [
                    { k: "timeline", t: qsTr("Línea de tiempo") },
                    { k: "graph", t: qsTr("Gráfico de curvas") },
                    { k: "layers", t: qsTr("Composición (Capas)") }
                ]
                case 2: return [
                    { k: "timeline", t: qsTr("Línea de tiempo") },
                    { k: "index", t: qsTr("Índice de clips") }
                ]
                case 3: return [
                    { k: "timeline", t: qsTr("Línea de tiempo") },
                    { k: "index", t: qsTr("Mezcla y pistas") }
                ]
                case 4: return [
                    { k: "timeline", t: qsTr("Línea de tiempo") },
                    { k: "subs", t: qsTr("Lista de subtítulos") }
                ]
                }
                return [{ k: "timeline", t: qsTr("Línea de tiempo") }]
            }
            Row {
                id: viewPills
                anchors { right: parent.right; rightMargin: Theme.s3; verticalCenter: parent.verticalCenter }
                spacing: 6
                Repeater {
                    model: tlTabBar.viewModes
                    delegate: AbstractButton {
                        id: vpBtn
                        required property var modelData
                        readonly property bool cur: modelData.k === "layers"
                            ? (tl.viewMode === "timeline" && Studio.layerMode)
                            : (tl.viewMode === modelData.k && !(modelData.k === "timeline" && tl.workspace === 1 && Studio.layerMode))
                        implicitHeight: 28; leftPadding: 12; rightPadding: 12
                        hoverEnabled: true
                        onClicked: {
                            if (modelData.k === "layers") {
                                tl.viewMode = "timeline"
                                Studio.setLayerMode(!Studio.layerMode)
                            } else {
                                tl.viewMode = modelData.k
                                if (modelData.k === "timeline" && tl.workspace === 1 && Studio.layerMode)
                                    Studio.setLayerMode(false)
                            }
                        }
                        contentItem: Text {
                            text: modelData.t
                            color: vpBtn.cur ? Theme.text1 : Theme.text3
                            font { family: Theme.sans; pixelSize: 11; weight: vpBtn.cur ? Font.Bold : Font.Normal }
                        }
                        background: Rectangle {
                            radius: 5
                            color: vpBtn.cur ? "#241c3d" : (vpBtn.hovered ? Theme.surface2 : "transparent")
                            border.color: vpBtn.cur ? Theme.accent : "transparent"
                        }
                    }
                }
            }
        }

        // ── herramientas ───────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 46
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
            RowLayout {
                anchors { fill: parent; leftMargin: Theme.s3; rightMargin: Theme.s3 }
                spacing: Theme.s2
                IconButton { name: "select"; tip: qsTr("Seleccionar y mover (V)"); checked: tl.tool === "select"; onClicked: tl.tool = "select" }
                IconButton { visible: tl.workspace === 0 || tl.workspace === 3; name: "cut"; tip: qsTr("Cortar con clic (C)"); checked: tl.tool === "cut"; onClicked: tl.tool = "cut" }
                IconButton { name: "zoom-in"; tip: qsTr("Lupa: clic acerca, ⌥clic aleja (Z)"); checked: tl.zoomTool; onClicked: tl.zoomToolToggled() }
                Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.lineStrong; Layout.leftMargin: 6; Layout.rightMargin: 6 }
                IconButton { visible: tl.workspace !== 1; name: "split"; tip: qsTr("Dividir en el cabezal (⌘K)"); onClicked: Studio.split(tl.selectedClipId) }
                IconButton { visible: tl.workspace !== 2; name: "trash"; tip: qsTr("Eliminar · cerrar hueco (⌫)"); enabled: tl.selectedClipId > 0; onClicked: Studio.removeClip(tl.selectedClipId, true) }
                IconButton { visible: tl.workspace === 0; name: "close-gap"; tip: qsTr("Eliminar SIN cerrar hueco (⇧⌫)"); enabled: tl.selectedClipId > 0; onClicked: Studio.removeClip(tl.selectedClipId, false) }
                Rectangle { visible: tl.workspace !== 2; Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.lineStrong; Layout.leftMargin: 6; Layout.rightMargin: 6 }
                IconButton { name: "magnet"; tip: qsTr("Imán (N)"); checked: tl.snapping; onClicked: tl.snapping = !tl.snapping }
                ChoiceChip {
                    visible: tl.workspace === 0
                    Layout.fillWidth: false
                    text: qsTr("+ Marcador")
                    current: false
                    onClicked: {
                        const list = (Studio.markers || []).slice()
                        list.push({ t: Studio.position, name: qsTr("Marcador %1").arg(list.length + 1) })
                        Studio.setMarkers(list)
                    }
                    ToolTip.text: qsTr("Añadir marcador de tiempo en el cabezal")
                }
                Rectangle { visible: tl.workspace === 0 || tl.workspace === 1 || tl.workspace === 4; Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.lineStrong; Layout.leftMargin: 6; Layout.rightMargin: 6 }
                IconButton { visible: tl.workspace === 0 || tl.workspace === 1 || tl.workspace === 4; name: "text"; tip: qsTr("Añadir título en el cabezal (T)"); onClicked: Studio.addText() }
                // Herramientas exclusivas de Animación (Cámara 3D, Formas vectoriales, Precomponer)
                IconButton { visible: tl.workspace === 1; name: "camera"; tip: qsTr("Añadir capa de cámara (la cámara se anima y se emparenta como las demás capas)"); onClicked: Studio.addCamera({}) }
                AbstractButton {
                    id: shapeBtn
                    visible: tl.workspace === 1
                    implicitWidth: 32; implicitHeight: 32
                    focusPolicy: Qt.StrongFocus
                    Accessible.name: qsTr("Añadir forma")
                    ToolTip.visible: hovered; ToolTip.delay: 400; ToolTip.text: qsTr("Añadir forma en el cabezal (rectángulo, elipse, línea, estrella, flecha)")
                    onClicked: shapeMenu.open()
                    contentItem: Text { text: "◆"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: shapeBtn.hovered ? Theme.text1 : Theme.text2; font.pixelSize: 14 }
                    background: Rectangle { radius: 6; color: shapeBtn.hovered ? Theme.surface3 : "transparent"; border { width: shapeBtn.visualFocus ? 2 : 0; color: Theme.accent } }
                    Menu {
                        id: shapeMenu
                        y: shapeBtn.height + 4
                        Repeater {
                            model: [["rect", qsTr("Rectángulo (fondo de rótulo)")], ["ellipse", qsTr("Elipse")], ["line", qsTr("Línea (subrayado)")],
                                    ["star", qsTr("Estrella")], ["polygon", qsTr("Polígono")], ["arrow", qsTr("Flecha")],
                                    ["path", qsTr("Camino (editable)")]]
                            MenuItem {
                                required property var modelData
                                text: modelData[1]
                                onTriggered: {
                                    const t = modelData[0];
                                    const opts = {
                                        type: t,
                                        style: t === "line" || t === "arrow" ? { w: 0.5, h: 0.12, draw: "in" } : (t === "rect" || t === "path" ? {} : { w: 0.35, h: 0.35 })
                                    };
                                    if (t === "line" || t === "arrow" || t === "path") opts.anim = { "in": "none", "out": "none" };
                                    Studio.addShape(opts)
                                }
                            }
                        }
                    }
                }
                IconButton {
                    visible: tl.workspace === 1
                    name: "film"
                    tip: tl.selection.length > 1 ? qsTr("Precomponer %1 clips (⇧⌘C)").arg(tl.selection.length) : qsTr("Precomponer la selección (⇧⌘C) · ⇧clic para elegir varios")
                    enabled: tl.selectedIds().length > 0
                    onClicked: tl.precomposeSelection()
                }
                Item { Layout.fillWidth: true }
                Text {
                    readonly property var info: { Studio.tracks; return Project.find(tl.selectedClipId) }
                    text: info && info.clip ? qsTr("%1 · %2").arg(info.clip.name).arg(Studio.timecode(info.clip.duration)) : qsTr("Sin selección")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
                Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.lineStrong; Layout.leftMargin: 6; Layout.rightMargin: 6 }
                IconButton { name: "zoom-out"; tip: qsTr("Alejar (⌘−)"); onClicked: tl.zoomBy(1 / 1.5) }
                Slider {
                    id: zoomSlider
                    Layout.preferredWidth: 110
                    from: 0; to: Math.log(64)
                    value: Math.log(Math.max(1, tl.zoom))
                    onMoved: { const z = Math.exp(value); tl.zoom = z <= 1.02 ? 1.0 : z }
                    Accessible.name: qsTr("Zoom de la línea de tiempo")
                    background: Rectangle {
                        x: zoomSlider.leftPadding; y: zoomSlider.topPadding + zoomSlider.availableHeight / 2 - 2
                        width: zoomSlider.availableWidth; height: 4; radius: 2; color: Theme.surface3
                        Rectangle { width: zoomSlider.visualPosition * parent.width; height: 4; radius: 2; color: Theme.accent }
                    }
                    handle: Rectangle {
                        x: zoomSlider.leftPadding + zoomSlider.visualPosition * (zoomSlider.availableWidth - width)
                        y: zoomSlider.topPadding + zoomSlider.availableHeight / 2 - 7
                        width: 14; height: 14; radius: 7; color: Theme.text1
                        border { width: zoomSlider.visualFocus ? 2 : 0; color: Theme.accent }
                    }
                }
                IconButton { name: "zoom-in"; tip: qsTr("Acercar (⌘+)"); onClicked: tl.zoomBy(1.5) }
                ChoiceChip {
                    text: qsTr("Ajustar")
                    current: tl.zoom <= 1.01
                    Layout.fillWidth: false
                    onClicked: tl.fitZoom()
                    ToolTip.text: qsTr("Ver toda la duración (⇧Z)")
                }
            }
        }

        // ── modo capas (After Effects) ──────────────────────────
        LayerTimeline {
            id: layerTl
            visible: tl.viewMode === "timeline" && Studio.layerMode
            snapping: tl.snapping
            selection: tl.selection
            onSetSelection: (ids) => tl.selection = ids
            Layout.fillWidth: true
            Layout.fillHeight: true
            pps: tl.pps
            zoom: tl.zoom
            durationSec: tl.durationSec
            onZoomRequested: (z) => tl.zoom = Math.max(1.0, Math.min(64.0, z <= 1.02 ? 1.0 : z))
            selectedClipId: tl.selectedClipId
            onSelectClip: (id) => tl.selectClip(id)
            onOpenMenu: (c, x, y) => {
                const f = Project.find(c.id)
                const row = f ? tl.rows.findIndex(r => r.index === f.track.index && !!r.isAudio === !!f.track.isAudio) : -1
                clipMenu.openFor(c, row, Studio.position)
            }
        }

        // ── vistas contextuales alternativas (Gráfico de curvas / Índice / Marcadores / Subtítulos) ──
        Rectangle {
            visible: tl.viewMode !== "timeline"
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.ink
            RowLayout {
                anchors { fill: parent; margins: Theme.s3 }
                spacing: Theme.s3

                // Gráfico de curvas integrado (workspace Animar -> Gráfico de curvas)
                Loader {
                    active: tl.viewMode === "graph"
                    visible: active
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    sourceComponent: Item {
                        GraphEditor {
                            anchors.fill: parent
                            visible: !!tl._sel()
                            clip: tl._sel()
                        }
                        Text {
                            visible: !tl._sel()
                            anchors.centerIn: parent
                            text: qsTr("Seleccione un clip en la línea de tiempo para ver y editar su gráfica de curvas.")
                            color: Theme.text3
                            font { family: Theme.sans; pixelSize: Theme.fontSmall }
                        }
                    }
                }

                // Tabla contextual: Índice de clips / Marcadores / Lista de subtítulos
                ListView {
                    visible: tl.viewMode !== "graph"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    ScrollBar.vertical: ScrollBar {}
                    model: {
                        Studio.tracks
                        if (tl.viewMode === "markers") return Studio.markers || []
                        const out = []
                        for (const tr of Studio.tracks) {
                            for (const c of (tr.clips || [])) {
                                if (tl.viewMode === "subs" && c.kind !== "text") continue
                                if (tl.viewMode === "index" && tl.workspace === 3 && !tr.isAudio && c.kind !== "video" && c.kind !== "comp") continue
                                out.push({ id: c.id, trackLabel: tr.label, name: c.name, kind: c.kind, start: c.start, duration: c.duration })
                            }
                        }
                        out.sort((a, b) => a.start - b.start)
                        return out
                    }
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 32
                        radius: 4
                        readonly property bool sel: tl.viewMode !== "markers" && modelData.id === tl.selectedClipId
                        color: sel ? "#241c3d" : (tma.containsMouse ? Theme.surface2 : Theme.surface1)
                        border.color: sel ? Theme.accent : Theme.line
                        RowLayout {
                            anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                            spacing: 10
                            Text {
                                text: tl.viewMode === "markers" ? "◆" : modelData.trackLabel
                                color: tl.viewMode === "markers" ? Theme.snap : "#b9a0ff"
                                font { family: Theme.mono; pixelSize: 11; weight: Font.Bold }
                            }
                            Text {
                                Layout.preferredWidth: 110
                                text: tl.viewMode === "markers" ? Studio.timecode(modelData.t || 0) : Studio.timecode(modelData.start || 0)
                                color: Theme.text3
                                font { family: Theme.mono; pixelSize: 11 }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.name || qsTr("(sin título)")
                                elide: Text.ElideRight
                                color: Theme.text1
                                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: sel ? Font.Bold : Font.Normal }
                            }
                            Text {
                                visible: tl.viewMode !== "markers"
                                text: Studio.timecode(modelData.duration || 0)
                                color: Theme.text3
                                font { family: Theme.mono; pixelSize: 11 }
                            }
                        }
                        MouseArea {
                            id: tma
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                if (tl.viewMode === "markers") Studio.seek(modelData.t || 0)
                                else { Studio.seek(modelData.start || 0); tl.selectClip(modelData.id) }
                            }
                        }
                    }
                }
            }
        }

        ColumnLayout {
            visible: tl.tracksView
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Seguimiento automático del cabezal cuando se reproduce con zoom
            Connections {
                target: Studio
                function onPositionChanged() {
                    if (Studio.layerMode || tl.viewMode !== "timeline" || tl.zoom <= 1.01 || tlCanvas.dragging) return
                    const x = 14 + (Studio.position / 1e6) * tl.pps
                    const margin = Math.min(36, tlCanvas.width * 0.08)
                    if (x > tl.scrollX + tlCanvas.width - margin) {
                        tl.scrollX = Math.max(0, Math.min(tl.maxScrollX, x - (tlCanvas.width - margin)))
                    } else if (x < tl.scrollX) {
                        tl.scrollX = Math.max(0, Math.min(tl.maxScrollX, x - margin))
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                TimelineTrackHeaders {
                    id: trackHeaders
                    Layout.preferredWidth: Theme.trackHeaderWidth
                    Layout.fillHeight: true
                    rows: tl.rows
                    canvas: tlCanvas
                    rulerHeight: tlCanvas.rulerHeight
                    rowHeight: tl.rowHeight
                    scrollY: tl.scrollY
                    selectedTrack: tl.selectedTrack
                    selectedTrackAudio: tl.selectedTrackAudio
                    dropTargetRow: tlCanvas.dropTargetRow
                    onSelectTrack: (idx, isAudio) => tl.selectTrack(idx, isAudio)
                }

                TimelineCanvas {
                    id: tlCanvas
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    rows: tl.rows
                    selectedClipId: tl.selectedClipId
                    selection: tl.selection
                    tool: tl.tool
                    zoomTool: tl.zoomTool
                    snapping: tl.snapping
                    pps: tl.pps
                    scrollX: tl.scrollX
                    scrollY: tl.scrollY
                    rowHeight: tl.rowHeight
                    durationUs: Studio.duration
                    playheadUs: Studio.position
                    workStartUs: Studio.workStart
                    workEndUs: Studio.workEnd
                    fps: Studio.fps
                    markers: Studio.markers

                    onClipSelected: (clipId) => tl.selectClip(clipId)
                    // El tirador del área de trabajo (In/Out): una sola señal
                    // al soltar. El área de trabajo no entra en el historial de
                    // deshacer (se guarda en el .dcproj).
                    onWorkAreaChanged: (s, e) => Studio.setWorkArea(s, e)
                    onSelectionUpdated: (ids) => { tl.selection = ids }
                    onEditTextRequested: (clipId) => tl.editTextRequested(clipId)
                    onTransitionRequested: (aId, bId) => tl.transitionRequested(aId, bId)
                    onMarkerClicked: (idx, mx, my) => markerPopup.openFor(idx, mx, my)
                    onClipContextMenuRequested: (clipId, mx, my) => {
                        for (let r = 0; r < tl.rows.length; ++r) {
                            const row = tl.rows[r]
                            if (!row || !row.clips) continue
                            for (const c of row.clips) {
                                if (c.id === clipId) {
                                    clipMenu.openFor(c, r, Math.max(0, ((mx + tl.scrollX - 14) / Math.max(1, tl.pps)) * 1e6))
                                    return
                                }
                            }
                        }
                    }
                    onZoomRequested: (factor, anchorX) => {
                        const oldPps = tl.pps
                        const anchorSec = (anchorX + tl.scrollX - 14) / Math.max(1, oldPps)
                        const nextZoom = Math.max(1.0, Math.min(24.0, tl.zoom * factor))
                        tl.zoom = nextZoom
                        Qt.callLater(() => {
                            const newX = 14 + anchorSec * tl.pps - anchorX
                            tl.scrollX = Math.max(0, Math.min(tl.maxScrollX, newX))
                        })
                    }
                    onScrollDeltaRequested: (dx, dy) => {
                        tl.scrollX = Math.max(0, Math.min(tl.maxScrollX, tl.scrollX + dx))
                        tl.scrollY = Math.max(0, Math.min(tl.maxScrollY, tl.scrollY + dy))
                    }
                }
            }

            TimelineRangeBars {
                Layout.fillWidth: true
                headerWidth: Theme.trackHeaderWidth
                rowHeight: tl.rowHeight
                viewStart: tl.totalContentWidth > 0 ? tl.scrollX / tl.totalContentWidth : 0
                viewSpan: tl.totalContentWidth > 0 ? Math.min(1.0, tlCanvas.width / tl.totalContentWidth) : 1.0
                onRowHeightEdited: (h) => { tl.rowHeight = h; tl.clampScroll() }
                onRangeEdited: (st, sp) => {
                    const nextZoom = Math.max(1.0, Math.min(24.0, 1.0 / Math.max(0.04, sp)))
                    tl.zoom = nextZoom
                    Qt.callLater(() => {
                        tl.scrollX = Math.max(0, Math.min(tl.maxScrollX, st * tl.totalContentWidth))
                    })
                }
                onFitRequested: tl.fitZoom()
            }
        }
    }

    // ── panel flotante de marcador (estilo Moga Video Edit) ──────────
    Popup {
        id: markerPopup
        property int markerIndex: -1
        property real markerTimeUs: 0
        width: 248
        padding: 10
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        function openFor(idx, mx, my) {
            const list = Studio.markers || []
            if (idx < 0 || idx >= list.length) return
            markerIndex = idx
            markerTimeUs = list[idx].t || 0
            markerNameField.text = list[idx].name || ""
            x = Math.max(8, Math.min(tl.width - width - 8, Theme.trackHeaderWidth + mx - width / 2))
            y = Math.max(40, Math.min(tl.height - 120, 74))
            open()
            markerNameField.forceActiveFocus()
            markerNameField.selectAll()
        }
        function commitName() {
            const list = (Studio.markers || []).slice()
            if (markerIndex < 0 || markerIndex >= list.length) return
            list[markerIndex] = { t: list[markerIndex].t, name: markerNameField.text.trim() }
            Studio.setMarkers(list)
            close()
        }
        function removeMarker() {
            const list = (Studio.markers || []).slice()
            if (markerIndex < 0 || markerIndex >= list.length) return
            list.splice(markerIndex, 1)
            Studio.setMarkers(list)
            close()
        }

        background: Rectangle {
            radius: Theme.radiusCard
            color: Theme.surface2
            border { width: 1; color: Theme.lineStrong }
        }
        contentItem: ColumnLayout {
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("Marcador · %1").arg(Studio.timecode(markerPopup.markerTimeUs))
                    color: Theme.snap
                    font { family: Theme.mono; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                    Layout.fillWidth: true
                }
            }
            TextField {
                id: markerNameField
                Layout.fillWidth: true
                placeholderText: qsTr("Nombre del marcador…")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
                background: Rectangle { radius: Theme.radiusControl; color: Theme.surface0; border { width: 1; color: markerNameField.activeFocus ? Theme.interactive : Theme.line } }
                onAccepted: markerPopup.commitName()
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                TextButton { text: qsTr("Ir"); onClicked: { Studio.seek(markerPopup.markerTimeUs); markerPopup.close() } }
                TextButton { text: qsTr("Eliminar"); kind: "danger"; onClicked: markerPopup.removeMarker() }
                Item { Layout.fillWidth: true }
                TextButton { text: qsTr("Guardar"); kind: "primary"; onClicked: markerPopup.commitName() }
            }
        }
    }

    // ── clic derecho en un clip (menú nativo del sistema) ─────────────
    // Todo lo que se hace con un clip, a mano: cada opción es la misma orden
    // del editor que usan el inspector, ⌘P y el servidor MCP.
    Platform.Menu {
        id: clipMenu
        property var c: null
        property int row: -1
        property real at: 0
        readonly property var ids: tl.selection.length > 1 ? tl.selection : (c ? [c.id] : [])
        readonly property bool visual: !!c && c.kind !== "audio" && !(tl.rows[row] && tl.rows[row].isAudio)
        readonly property bool timed: !!c && (c.kind === "video" || c.kind === "audio" || c.kind === "comp")
        readonly property bool underPlayhead: !!c && Studio.position > c.start && Studio.position < c.start + c.duration
        readonly property var nextClip: {
            if (!c || !tl.rows[row]) return null
            for (const o of tl.rows[row].clips) if (Math.abs(o.start - (c.start + c.duration)) < 2) return o
            return null
        }
        function openFor(clip, r, t) { c = clip; row = r; at = t; open() }
        function run(name, args) { const r = Commands.run(name, Object.assign({ clip: c.id }, args || {})); if (r && r.ok === false) console.warn(r.error) }

        Platform.MenuItem { text: qsTr("Cortar en el cabezal"); shortcut: "Ctrl+B"; enabled: clipMenu.underPlayhead; onTriggered: if (clipMenu.c) Studio.split(clipMenu.c.id) }
        Platform.MenuItem { text: clipMenu.ids.length > 1 ? qsTr("Copiar %1 clips").arg(clipMenu.ids.length) : qsTr("Copiar"); shortcut: StandardKey.Copy; onTriggered: if (clipMenu.c) Studio.copyClips(clipMenu.ids) }
        Platform.MenuItem { text: qsTr("Pegar en el cabezal"); shortcut: StandardKey.Paste; enabled: Studio.clipboardCount > 0; onTriggered: if (clipMenu.c) Studio.pasteClips() }
        Platform.MenuItem { text: qsTr("Pegar atributos (efectos, animación, fusión)"); enabled: Studio.clipboardCount > 0; onTriggered: if (clipMenu.c) Studio.pasteAttributes(clipMenu.c.id) }
        Platform.MenuItem { text: qsTr("Duplicar"); shortcut: "Ctrl+D"; onTriggered: if (clipMenu.c) Studio.duplicateClip(clipMenu.c.id) }
        Platform.MenuSeparator {}
        Platform.MenuItem { visible: !!clipMenu.c && clipMenu.c.kind === "text"; text: qsTr("Editar texto"); onTriggered: if (clipMenu.c) tl.editTextRequested(clipMenu.c.id) }
        Platform.MenuItem { visible: !!clipMenu.c && clipMenu.c.kind === "comp"; text: qsTr("Abrir la precomposición"); onTriggered: if (clipMenu.c) Studio.openComp(clipMenu.c.source) }
        Platform.MenuItem { visible: clipMenu.visual; text: clipMenu.ids.length > 1 ? qsTr("Precomponer %1 clips").arg(clipMenu.ids.length) : qsTr("Precomponer"); shortcut: "Ctrl+Shift+C"; onTriggered: if (clipMenu.c) tl.precomposeSelection() }
        Platform.MenuItem { visible: !!clipMenu.nextClip; text: qsTr("Transición con el siguiente…"); onTriggered: if (clipMenu.c) tl.transitionRequested(clipMenu.c.id, clipMenu.nextClip.id) }
        Platform.MenuSeparator {}
        Platform.MenuItem { text: clipMenu.c && clipMenu.c.hidden ? qsTr("Mostrar") : qsTr("Ocultar"); onTriggered: if (clipMenu.c) Studio.setClipHidden(clipMenu.c.id, !clipMenu.c.hidden) }
        Platform.MenuItem {
            visible: !!clipMenu.c && (clipMenu.c.kind === "video" || clipMenu.c.kind === "audio")
            text: qsTr("Quitar silencios (cortes al ritmo de la voz)")
            onTriggered: if (clipMenu.c) Studio.removeSilences(clipMenu.c.id)
        }
        Platform.MenuItem {
            visible: !!clipMenu.c && (clipMenu.c.kind === "video" || clipMenu.c.kind === "audio" || clipMenu.c.kind === "comp")
            text: qsTr("Silenciar el audio"); checkable: true; checked: !!clipMenu.c && !!clipMenu.c.muted
            onTriggered: if (clipMenu.c) Studio.setClipMuted(clipMenu.c.id, !clipMenu.c.muted)
        }
        Platform.Menu {
            id: speedSub
            title: qsTr("Velocidad")
            enabled: !!clipMenu.c && clipMenu.c.kind === "video"
            Instantiator {
                onObjectAdded: (i, o) => speedSub.insertItem(i + 0, o)
                onObjectRemoved: (i, o) => speedSub.removeItem(o)
                model: [0.25, 0.5, 0.75, 1, 1.5, 2, 4]
                delegate: Platform.MenuItem {
                    required property real modelData
                    text: modelData + "×"
                    checkable: true
                    checked: !!clipMenu.c && Math.abs((clipMenu.c.speed || 1) - modelData) < 0.01
                    onTriggered: if (clipMenu.c) Studio.setClipSpeed(clipMenu.c.id, modelData)
                }
            }
        }
        Platform.MenuSeparator { visible: clipMenu.visual }
        Platform.Menu {
            title: qsTr("Encuadre")
            enabled: clipMenu.visual && !!clipMenu.c && clipMenu.c.kind !== "text" && clipMenu.c.kind !== "shape"
            Platform.MenuItem { text: qsTr("Ajustar (todo visible)"); onTriggered: if (clipMenu.c) Studio.setFitMode(clipMenu.c.id, 0) }
            Platform.MenuItem { text: qsTr("Rellenar (sin bandas)"); onTriggered: if (clipMenu.c) Studio.setFitMode(clipMenu.c.id, 1) }
        }
        Platform.MenuItem { visible: clipMenu.visual; text: qsTr("Restablecer posición, escala y giro"); onTriggered: if (clipMenu.c) Studio.resetTransform(clipMenu.c.id) }
        Platform.Menu {
            id: animSub
            title: qsTr("Animación")
            enabled: clipMenu.visual
            Instantiator {
                onObjectAdded: (i, o) => animSub.insertItem(i + 0, o)
                onObjectRemoved: (i, o) => animSub.removeItem(o)
                model: [["comercial", qsTr("Comercial")], ["impacto", qsTr("Impacto")], ["elegante", qsTr("Elegante")],
                        ["precio", qsTr("Precio")], ["historia", qsTr("Historia")], ["maquina", qsTr("Máquina de escribir")]]
                delegate: Platform.MenuItem { required property var modelData; text: modelData[1]; onTriggered: if (clipMenu.c) clipMenu.run("apply_animation_style", { clips: clipMenu.ids, style: modelData[0] }) }
            }
        }
        Platform.Menu {
            id: behSub
            title: qsTr("Añadir comportamiento")
            enabled: clipMenu.visual
            Instantiator {
                onObjectAdded: (i, o) => behSub.insertItem(i + 0, o)
                onObjectRemoved: (i, o) => behSub.removeItem(o)
                model: Studio.behaviorTypes()
                delegate: Platform.MenuItem { required property var modelData; text: modelData.name; onTriggered: if (clipMenu.c) clipMenu.run("add_behavior", { type: modelData.id }) }
            }
        }
        Platform.MenuItem {
            visible: clipMenu.visual
            text: qsTr("Desenfoque de movimiento"); checkable: true; checked: !!clipMenu.c && !!clipMenu.c.motionBlur
            onTriggered: if (clipMenu.c) Studio.setMotionBlur(clipMenu.c.id, !clipMenu.c.motionBlur)
        }
        Platform.Menu {
            id: blendSub
            title: qsTr("Fusión")
            enabled: clipMenu.visual
            Instantiator {
                onObjectAdded: (i, o) => blendSub.insertItem(i + 0, o)
                onObjectRemoved: (i, o) => blendSub.removeItem(o)
                // Orden de After Effects.
                model: [[0, qsTr("Normal")], [26, qsTr("Disolver")], [27, qsTr("Disolver bailando")],
                        [4, qsTr("Oscurecer")], [2, qsTr("Multiplicar")], [10, qsTr("Subexponer color")],
                        [16, qsTr("Subexponer color (clásico)")], [15, qsTr("Subexponer lineal")], [13, qsTr("Color más oscuro")],
                        [1, qsTr("Sumar")], [5, qsTr("Aclarar")], [3, qsTr("Pantalla")], [9, qsTr("Sobreexponer color")],
                        [17, qsTr("Sobreexponer color (clásico)")], [18, qsTr("Sumar (lineal)")], [14, qsTr("Color más claro")],
                        [6, qsTr("Superponer")], [8, qsTr("Luz suave")], [7, qsTr("Luz fuerte")], [19, qsTr("Luz lineal")],
                        [20, qsTr("Luz intensa")], [21, qsTr("Luz fija")], [22, qsTr("Mezcla fuerte")],
                        [11, qsTr("Diferencia")], [23, qsTr("Diferencia (clásica)")], [12, qsTr("Exclusión")],
                        [24, qsTr("Restar")], [25, qsTr("Dividir")],
                        [28, qsTr("Tono")], [29, qsTr("Saturación")], [30, qsTr("Color")], [31, qsTr("Luminancia")]]
                delegate: Platform.MenuItem {
                    required property var modelData
                    text: modelData[1]; checkable: true
                    checked: !!clipMenu.c && (clipMenu.c.blend || 0) === modelData[0]
                    onTriggered: if (clipMenu.c) Studio.setBlendMode(clipMenu.c.id, modelData[0])
                }
            }
        }
        Platform.Menu {
            id: matteSub
            title: qsTr("Máscara con la capa de arriba")
            enabled: clipMenu.visual && (Project.layerAbove(clipMenu.c ? clipMenu.c.id : 0) > 0 || (!!clipMenu.c && !!clipMenu.c.matte))
            Instantiator {
                onObjectAdded: (i, o) => matteSub.insertItem(i + 0, o)
                onObjectRemoved: (i, o) => matteSub.removeItem(o)
                model: [[0, qsTr("Sin máscara")], [1, qsTr("Dentro de la forma (alfa)")], [2, qsTr("Fuera de la forma")], [3, qsTr("Donde es clara (luminancia)")], [4, qsTr("Donde es oscura")]]
                delegate: Platform.MenuItem {
                    required property var modelData
                    text: modelData[1]; checkable: true
                    checked: !!clipMenu.c && (clipMenu.c.matte ? clipMenu.c.matte.mode : 0) === modelData[0]
                    onTriggered: if (clipMenu.c) Studio.setTrackMatte(clipMenu.c.id, modelData[0], 0)
                }
            }
        }
        Platform.Menu {
            id: parentSub
            title: qsTr("Seguir a")
            enabled: clipMenu.visual
            Platform.MenuItem { text: qsTr("Ninguna (movimiento propio)"); checkable: true; checked: !!clipMenu.c && !clipMenu.c.parent; onTriggered: if (clipMenu.c) Studio.setParentClip(clipMenu.c.id, 0) }
            Platform.MenuSeparator {}
            Instantiator {
                onObjectAdded: (i, o) => parentSub.insertItem(i + 2, o)
                onObjectRemoved: (i, o) => parentSub.removeItem(o)
                model: {
                    const out = []
                    if (!clipMenu.c) return out
                    for (const r of tl.rows) { if (r.isAudio || r.placeholder) continue
                        for (const o of r.clips) if (o.id !== clipMenu.c.id) out.push({ id: o.id, name: (o.kind === "text" && o.text ? "“" + o.text.text.split("\n")[0] + "”" : o.name) + "  ·  " + r.label }) }
                    return out
                }
                delegate: Platform.MenuItem {
                    required property var modelData
                    text: modelData.name; checkable: true
                    checked: !!clipMenu.c && clipMenu.c.parent === modelData.id
                    onTriggered: if (clipMenu.c) Studio.setParentClip(clipMenu.c.id, modelData.id)
                }
            }
        }
        Platform.MenuSeparator {}
        Platform.MenuItem { text: qsTr("Eliminar · cerrar el hueco"); shortcut: "Backspace"; onTriggered: if (clipMenu.c) Studio.removeClip(clipMenu.c.id, true) }
        Platform.MenuItem { text: qsTr("Eliminar sin cerrar hueco"); shortcut: "Shift+Backspace"; onTriggered: if (clipMenu.c) Studio.removeClip(clipMenu.c.id, false) }
    }

    // ── clic derecho en una zona vacía de la línea de tiempo ─────────
    Platform.Menu {
        id: emptyMenu
        property real at: 0
        Platform.MenuItem { text: qsTr("Pegar aquí"); enabled: Studio.clipboardCount > 0; onTriggered: { Studio.seek(emptyMenu.at); Qt.callLater(Studio.pasteClips) } }
        Platform.MenuSeparator {}
        Platform.MenuItem { text: qsTr("Añadir título aquí"); onTriggered: { Studio.seek(emptyMenu.at); Qt.callLater(Studio.addText) } }
        Platform.MenuItem { text: qsTr("Añadir forma aquí"); onTriggered: { Studio.seek(emptyMenu.at); Qt.callLater(() => Studio.addShape({})) } }
    }
}
