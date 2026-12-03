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
    property bool snapping: true
    readonly property alias layerView: layerTl
    property real zoom: 1.0                  // 1 = todo el proyecto cabe en la vista

    // Durante un arrastre la escala queda fija: si la duración del proyecto
    // cambia bajo el ratón, píxeles y segundos dejarían de corresponderse.
    property real lockedDurationSec: 0
    readonly property real durationSec: lockedDurationSec > 0 ? lockedDurationSec : Math.max(0.001, Studio.duration / 1e6)
    readonly property real activeLaneWidth: Math.max(160,
        Studio.layerMode ? (layerTl.width - layerTl.leftW) : scroller.width)
    readonly property real pps: Math.max(1, (activeLaneWidth - 44) / durationSec * zoom)   // píxeles por segundo
    function fitZoom() {
        zoom = 1.0
        scroller.contentX = 0
        if (layerTl) layerTl.resetScroll()
    }
    onZoomChanged: {
        if (zoom <= 1.01) {
            scroller.contentX = 0
            if (layerTl) layerTl.resetScroll()
        } else {
            Qt.callLater(() => {
                scroller.contentX = Math.max(0, Math.min(scroller.contentX, Math.max(0, scroller.contentWidth - scroller.width)))
                if (layerTl) layerTl.clampScroll()
            })
        }
    }
    readonly property int rowHeight: 76   // alto para ver miniaturas y onda dentro del clip
    readonly property int rulerHeight: 32
    readonly property var rows: hasAudioTracks ? Studio.tracks
        : Studio.tracks.concat([{ index: -1, label: "A1", name: qsTr("Música y voz"), kind: "audio", isAudio: true, clips: [], placeholder: true }])

    signal selectClip(int clipId)
    signal selectTrack(int index, bool isAudio)
    // La pista elegida por su cabecera (la marca el inspector de pista).
    property int selectedTrack: -1
    property bool selectedTrackAudio: false
    signal transitionRequested(int aId, int bId)
    signal editTextRequested(int clipId)
    signal assistantRequested(string text)

    // ── atajos estilo Adobe Premiere (modo Pistas) ───────────────────
    // Q = recorta borde izquierdo del clip seleccionado hasta el cabezal
    // W = recorta borde derecho del clip seleccionado hasta el cabezal
    function _sel() { const c = Project.find(tl.selectedClipId); return c ? c.clip : null }
    Shortcut { enabled: !Studio.layerMode && tl.selectedClipId > 0; sequences: ShortcutRegistry.sequences("timeline.trimIn"); onActivated: { Studio.beginGesture(); if (tl._sel()) Studio.trimClip(tl.selectedClipId, true, Studio.position); Studio.endGesture(true) } }
    Shortcut { enabled: !Studio.layerMode && tl.selectedClipId > 0; sequences: ShortcutRegistry.sequences("timeline.trimOut"); onActivated: { Studio.beginGesture(); if (tl._sel()) Studio.trimClip(tl.selectedClipId, false, Studio.position); Studio.endGesture(true) } }
    // Ctrl+B = cortar (split) en la posición del cabezal
    Shortcut { enabled: !Studio.layerMode; sequences: ShortcutRegistry.sequences("timeline.split"); onActivated: Studio.split(tl.selectedClipId) }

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

    color: Theme.surface0
    Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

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
                                onTriggered: Studio.addShape({ type: modelData[0], style: modelData[0] === "line" || modelData[0] === "arrow"
                                                               ? { w: 0.5, h: 0.12, draw: "in" } : (modelData[0] === "rect" || modelData[0] === "path" ? {} : { w: 0.35, h: 0.35 }) })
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

        RowLayout {
            visible: tl.viewMode === "timeline" && !Studio.layerMode
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // ── cabeceras de pista ──────────────────────────────
            Rectangle {
                Layout.preferredWidth: Theme.trackHeaderWidth
                Layout.fillHeight: true
                color: Theme.surface0
                clip: true
                Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }
                Column {
                    anchors { left: parent.left; right: parent.right; rightMargin: 1 }
                    y: -scroller.contentY                  // sigue al desplazamiento vertical de las pistas
                    Item { width: parent.width; height: tl.rulerHeight }
                    Repeater {
                        model: tl.rows
                        delegate: Rectangle {
                            id: head
                            required property var modelData
                            required property int index
                            width: parent.width
                            height: tl.rowHeight
                            readonly property bool chosen: !head.modelData.placeholder && tl.selectedTrack === head.modelData.index
                                                           && tl.selectedTrackAudio === !!head.modelData.isAudio
                            color: tl.drag && tl.drag.row === index && tl.drag.row !== tl.drag.fromRow ? Theme.surface2
                                 : chosen ? Theme.surface3 : (headMa.containsMouse && !head.modelData.placeholder ? Theme.surface1 : "transparent")
                            // Clic en la cabecera: el inspector muestra la PISTA
                            // (va debajo de los botones: estos ganan el clic).
                            MouseArea {
                                id: headMa
                                anchors.fill: parent
                                hoverEnabled: true
                                enabled: !head.modelData.placeholder
                                cursorShape: Qt.PointingHandCursor
                                onClicked: tl.selectTrack(head.modelData.index, !!head.modelData.isAudio)
                            }
                            Rectangle {
                                visible: head.chosen
                                anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                                width: 2; color: Theme.interactive
                            }
                            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Qt.rgba(1, 1, 1, 0.04) }
                            Rectangle { width: 3; height: parent.height; color: Theme.trackColor(head.modelData.kind); opacity: head.modelData.placeholder ? 0.35 : 1 }
                            Column {
                                anchors { left: parent.left; leftMargin: 14; verticalCenter: parent.verticalCenter }
                                spacing: 2
                                Text {
                                    text: head.modelData.label + " · " + head.modelData.name
                                    color: head.modelData.placeholder ? Theme.text3 : Theme.text1
                                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                                }
                                Text {
                                    text: head.modelData.placeholder ? qsTr("Música y voz") : (head.modelData.locked ? qsTr("Bloqueada · %n clip(s)", "", head.modelData.clips.length) : qsTr("%n clip(s)", "", head.modelData.clips.length))
                                    color: head.modelData.locked ? Theme.snap : Theme.text3
                                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                                }
                            }
                            // candado: una pista bloqueada no se corre cuando otra cierra un hueco
                            AbstractButton {
                                id: lockBtn
                                visible: !head.modelData.placeholder
                                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                width: 24; height: 24
                                focusPolicy: Qt.StrongFocus
                                hoverEnabled: true
                                readonly property bool on: !!head.modelData.locked
                                Accessible.role: Accessible.CheckBox
                                Accessible.checked: on
                                Accessible.name: on ? qsTr("Desbloquear la pista %1").arg(head.modelData.label) : qsTr("Bloquear la pista %1").arg(head.modelData.label)
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: on ? qsTr("Pista bloqueada: no se mueve al cerrar huecos en otras pistas") : qsTr("Bloquear: que no se mueva al cerrar huecos en otras pistas")
                                onClicked: Studio.setTrackLocked(head.modelData.index, !!head.modelData.isAudio, !on)
                                background: Rectangle { radius: 5; color: lockBtn.hovered || lockBtn.visualFocus ? Theme.surface2 : "transparent"; border { width: lockBtn.visualFocus ? 2 : 0; color: Theme.interactive } }
                                contentItem: Item {
                                    readonly property color ink: lockBtn.on ? Theme.snap : (lockBtn.hovered ? Theme.text2 : Theme.text4)
                                    // arco
                                    Rectangle {
                                        x: lockBtn.on ? 7 : 10; y: lockBtn.on ? 4 : 0; width: 10; height: 10; radius: 5
                                        color: "transparent"; border { width: 2; color: parent.ink }
                                        Behavior on y { NumberAnimation { duration: Theme.quick } }
                                        Behavior on x { NumberAnimation { duration: Theme.quick } }
                                    }
                                    // cuerpo
                                    Rectangle { x: 5; y: 10; width: 14; height: 10; radius: 2; color: parent.ink }
                                }
                            }
                            // «cede»: esta pista es la música que baja cuando hay
                            // voz (sidechain). Lo usa el mezclador del núcleo.
                            AbstractButton {
                                id: duckBtn
                                visible: !head.modelData.placeholder
                                anchors { right: parent.right; rightMargin: 36; verticalCenter: parent.verticalCenter }
                                width: 24; height: 24
                                focusPolicy: Qt.StrongFocus
                                hoverEnabled: true
                                readonly property bool on: !!head.modelData.ducked
                                Accessible.role: Accessible.CheckBox
                                Accessible.checked: on
                                Accessible.name: on ? qsTr("La pista %1 deja de ceder ante la voz").arg(head.modelData.label)
                                                   : qsTr("Hacer que la pista %1 ceda ante la voz").arg(head.modelData.label)
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: on ? qsTr("Esta pista es música: baja cuando hay voz (con el ducking activado)")
                                                : qsTr("Marcar como música: baja cuando hay voz (con el ducking activado)")
                                onClicked: Studio.setTrackDucked(head.modelData.index, !!head.modelData.isAudio, !on)
                                background: Rectangle { radius: 5; color: duckBtn.hovered || duckBtn.visualFocus ? Theme.surface2 : "transparent"; border { width: duckBtn.visualFocus ? 2 : 0; color: Theme.interactive } }
                                contentItem: Text {
                                    text: "▼"
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    font { family: Theme.sans; pixelSize: 11 }
                                    color: duckBtn.on ? Theme.snap : (duckBtn.hovered ? Theme.text2 : Theme.text4)
                                }
                            }
                            // track target (Premiere): botón numérico que marca la pista
                            // destino para operaciones como "pegar aquí" o precomponer.
                            // Solo pistas de vídeo reales (no placeholders).
                            AbstractButton {
                                id: tgt
                                visible: !head.modelData.placeholder && (head.modelData.kind === "main" || head.modelData.kind === "layer")
                                anchors { right: parent.right; rightMargin: 66; verticalCenter: parent.verticalCenter }
                                width: 22; height: 22
                                focusPolicy: Qt.StrongFocus
                                hoverEnabled: true
                                property bool active: head.modelData.index == Studio.activeTrackTarget
                                Accessible.role: Accessible.RadioButton
                                Accessible.checked: active
                                Accessible.name: active ? qsTr("Pista %1 activa como objetivo").arg(head.modelData.label) : qsTr("Hacer pista %1 objetivo").arg(head.modelData.label)
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: active ? qsTr("Objetivo activo: nueva operación va aquí") : qsTr("Clic para seleccionar esta pista como objetivo")
                                onClicked: Studio.setActiveTrackTarget(head.modelData.index)
                                background: Rectangle { radius: 4; color: tgt.hovered || tgt.visualFocus ? Theme.surface2 : "transparent"; border { width: tgt.visualFocus ? 2 : 0; color: Theme.interactive } }
                                contentItem: Text {
                                    text: head.modelData.index + 1
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    font { family: Theme.mono; pixelSize: 11; weight: tgt.active ? Font.Bold : Font.Normal }
                                    color: tgt.active ? Theme.snap : (tgt.hovered ? Theme.text2 : Theme.text4)
                                }
                            }
                        }
                    }
                }
            }

            // ── área de pistas ──────────────────────────────────
            Flickable {
                id: scroller
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: tl.zoom <= 1.01 ? scroller.width : Math.max(scroller.width, tl.xOf(Studio.duration) + 120)
                contentHeight: Math.max(height, tl.rulerHeight + tl.rows.length * tl.rowHeight + 12)
                boundsBehavior: Flickable.StopAtBounds
                interactive: false                       // el desplazamiento va por rueda y barra
                ScrollBar.horizontal: ScrollBar {
                    policy: scroller.contentWidth > scroller.width + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                    contentItem: Rectangle { implicitHeight: 6; radius: 3; color: Theme.surface3 }
                }
                ScrollBar.vertical: ScrollBar {
                    policy: scroller.contentHeight > scroller.height + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                    contentItem: Rectangle { implicitWidth: 6; radius: 3; color: Theme.surface3 }
                }
                function scrollBy(dx, dy) {
                    contentX = Math.max(0, Math.min(contentWidth - width, contentX + dx))
                    contentY = Math.max(0, Math.min(contentHeight - height, contentY + dy))
                }

                WheelHandler {
                    acceptedModifiers: Qt.ControlModifier | Qt.MetaModifier
                    onWheel: (ev) => tl.zoomBy(ev.angleDelta.y > 0 ? 1.15 : 1 / 1.15)
                }
                // Trackpad: los dos ejes tal cual. Rueda: horizontal, salvo que
                // las pistas no quepan a lo alto; con ⇧ siempre horizontal.
                WheelHandler {
                    acceptedModifiers: Qt.NoModifier
                    onWheel: (ev) => {
                        const tall = scroller.contentHeight > scroller.height + 1
                        if (ev.pixelDelta.x !== 0 || ev.pixelDelta.y !== 0) {
                            const vertical = tall && Math.abs(ev.pixelDelta.y) > Math.abs(ev.pixelDelta.x)
                            scroller.scrollBy(vertical ? 0 : -(ev.pixelDelta.x || ev.pixelDelta.y), vertical ? -ev.pixelDelta.y : 0)
                        } else if (tall) scroller.scrollBy(-ev.angleDelta.x / 2, -ev.angleDelta.y / 2)
                        else scroller.scrollBy(-ev.angleDelta.y / 2, 0)
                    }
                }
                WheelHandler {
                    acceptedModifiers: Qt.ShiftModifier
                    onWheel: (ev) => scroller.scrollBy(-(ev.angleDelta.y || ev.angleDelta.x) / 2 - ev.pixelDelta.y, 0)
                }

                // Al llegar el cabezal al borde derecho (con zoom activo), desplaza de forma
                // continua la parte oculta hacia adelante; si vuelve atrás/buclea, lo sigue.
                Connections {
                    target: Studio
                    function onPositionChanged() {
                        if (Studio.layerMode || tl.zoom <= 1.01) return
                        const maxX = Math.max(0, scroller.contentWidth - scroller.width)
                        if (maxX <= 0) return
                        const x = tl.xOf(Studio.position)
                        const margin = Math.min(36, scroller.width * 0.08)
                        if (x > scroller.contentX + scroller.width - margin) {
                            scroller.contentX = Math.max(0, Math.min(maxX, x - (scroller.width - margin)))
                        } else if (x < scroller.contentX) {
                            scroller.contentX = Math.max(0, Math.min(maxX, x - margin))
                        }
                    }
                }

                // regla
                TimelineRuler {
                    id: ruler
                    y: scroller.contentY                   // fija arriba al desplazar a lo alto
                    z: 3
                    width: scroller.contentWidth
                    height: tl.rulerHeight
                    pps: tl.pps
                    timeFormat: "mmss"
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.IBeamCursor
                        onPressed: (m) => Studio.seek(tl.usOf(m.x))
                        onPositionChanged: (m) => { if (pressed) Studio.seek(tl.usOf(m.x)) }
                    }
                }

                // pistas (solo dibujo)
                Column {
                    id: rowsColumn
                    y: tl.rulerHeight
                    width: scroller.contentWidth
                    Repeater {
                        model: tl.rows
                        delegate: Item {
                            id: row
                            required property var modelData
                            required property int index
                            width: scroller.contentWidth
                            height: tl.rowHeight
                            Rectangle {
                                anchors.fill: parent
                                color: Theme.surface1
                                visible: tl.drag !== null && tl.drag.row === row.index && tl.drag.row !== tl.drag.fromRow && !row.modelData.placeholder
                                border { width: 1; color: Theme.interactive }
                            }
                            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Qt.rgba(1, 1, 1, 0.04) }
                            Repeater {
                                model: row.modelData.clips
                                delegate: Rectangle {
                                    id: clipItem
                                    required property var modelData
                                    readonly property bool selected: tl.selectedClipId === modelData.id
                                    x: tl.xOf(modelData.start)
                                    y: 6
                                    width: Math.max(4, tl.xOf(modelData.duration))
                                    height: row.height - 12
                                    radius: Theme.radiusClip
                                    readonly property bool inSelection: tl.selection.indexOf(modelData.id) >= 0
                                    color: tl.clipColor(modelData.kind, row.modelData.kind)
                                    opacity: modelData.hidden || modelData.muted ? 0.45 : 1
                                    border.width: selected || inSelection ? 2 : 1
                                    border.color: selected ? Theme.text1 : (inSelection ? Theme.interactive : Qt.rgba(1, 1, 1, 0.12))
                                    activeFocusOnTab: true
                                    Accessible.role: Accessible.Button
                                    Accessible.name: qsTr("Clip %1 en %2, desde %3").arg(modelData.name).arg(row.modelData.name).arg(Studio.timecode(modelData.start))
                                    Keys.onSpacePressed: tl.selectClip(modelData.id)
                                    Rectangle { anchors.fill: parent; radius: parent.radius; color: "transparent"; border { width: 2; color: Theme.interactive } visible: clipItem.activeFocus && !clipItem.selected }
                                    Rectangle {
                                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
                                        height: 18
                                        radius: Theme.radiusClip
                                        color: Qt.rgba(10 / 255, 11 / 255, 15 / 255, 0.55)
                                        clip: true
                                        Row {
                                            anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
                                            spacing: 6
                                            Text {
                                                visible: clipItem.modelData.kind === "text" || clipItem.modelData.kind === "comp" || clipItem.modelData.kind === "image" || clipItem.modelData.kind === "shape"
                                                text: clipItem.modelData.kind === "text" ? "T" : (clipItem.modelData.kind === "comp" ? "▣" : (clipItem.modelData.kind === "shape" ? "◆" : "◩"))
                                                color: clipItem.modelData.kind === "text" ? "#ffcf6e" : (clipItem.modelData.kind === "comp" ? "#c9b2ff" : Theme.text2)
                                                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Black }
                                            }
                                            Text {
                                                text: (clipItem.modelData.kind === "text" && clipItem.modelData.text ? "“" + clipItem.modelData.text.text.split("\n")[0] + "”" : clipItem.modelData.name) + (clipItem.modelData.speed && Math.abs(clipItem.modelData.speed - 1) > 0.01 ? "  " + clipItem.modelData.speed.toFixed(2) + "×" : "")
                                                color: Theme.text1
                                                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                                            }
                                            Repeater {
                                                model: clipItem.modelData.effects
                                                delegate: Rectangle {
                                                    required property string modelData
                                                    height: 14; width: fxT.implicitWidth + 10; radius: 3
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    color: "#5c1f3e"
                                                    Text { id: fxT; anchors.centerIn: parent; text: Theme.effectLabel(parent.modelData); color: "#ffd0e6"; font { family: Theme.sans; pixelSize: 9; weight: Font.Bold } }
                                                }
                                            }
                                        }
                                    }
                                    // miniaturas del video y onda de su audio (tramo de fuente que usa el clip)
                                    ClipStrip {
                                        visible: (clipItem.modelData.kind === "video" || clipItem.modelData.kind === "audio") && clipItem.width > 8
                                        thumbs: clipItem.modelData.kind !== "audio"
                                        x: 1; y: 19
                                        width: parent.width - 2
                                        height: parent.height - 20
                                        sourceId: clipItem.modelData.source || 0
                                        inUs: clipItem.modelData["in"]
                                        spanUs: clipItem.modelData.duration * (clipItem.modelData.speed || 1)
                                        waveColor: Theme.trackColor("audio")
                                    }
                                    // tramo del cruce: al final de este clip, o centrado en el corte
                                    // (mitad sobre el siguiente: este clip se dibuja encima)
                                    z: modelData.transitionOut > 0 && modelData.transitionAlign ? 1 : 0
                                    Rectangle {
                                        visible: clipItem.modelData.transitionOut > 0
                                        x: parent.width - (clipItem.modelData.transitionAlign ? width / 2 : width)
                                        y: 19
                                        width: Math.min(parent.width, tl.xOf(clipItem.modelData.transitionDur))
                                        height: parent.height - 20
                                        radius: Theme.radiusClip
                                        color: Qt.rgba(1, 1, 1, 0.14)
                                        border { width: 1; color: Qt.rgba(1, 1, 1, 0.35) }
                                    }
                                    // keyframes reales de posición, escala, giro y opacidad
                                    Repeater {
                                        model: clipItem.modelData.keyframes
                                        delegate: Rectangle {
                                            required property real modelData
                                            readonly property bool dragging: !!tl.drag && tl.drag.mode === "key" && tl.drag.clipId === clipItem.modelData.id && Math.abs(tl.drag.keyAt - modelData) < 1500
                                            width: dragging ? 10 : 8; height: width; rotation: 45
                                            border { width: dragging ? 1 : 0; color: Theme.interactive }
                                            x: Math.min(clipItem.width - 10, Math.max(2, tl.xOf(modelData - clipItem.modelData.start) - 4))
                                            y: clipItem.height - 13
                                            color: Theme.text1
                                        }
                                    }
                                    // asas de recorte visibles en el seleccionado
                                    Rectangle { visible: clipItem.selected && clipItem.width > 30; x: 0; width: 6; height: parent.height; radius: 2; color: Theme.text1 }
                                    Rectangle { visible: clipItem.selected && clipItem.width > 30; x: parent.width - 6; width: 6; height: parent.height; radius: 2; color: Theme.text1 }
                                }
                            }
                            // cuadrito de transición en cada corte entre clips pegados
                            Repeater {
                                model: tl.junctions(row.modelData.clips)
                                delegate: Rectangle {
                                    id: jq
                                    required property var modelData
                                    readonly property bool has: modelData.a.transitionOut > 0
                                    readonly property bool hovered: !!gesture.hover && !!gesture.hover.junction && gesture.hover.junction.a.id === modelData.a.id
                                    x: tl.xOf(modelData.at) - width / 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: hovered ? 20 : 16
                                    height: width
                                    radius: 4
                                    color: has ? Theme.interactive : (hovered ? Theme.text1 : Theme.surface3)
                                    border { width: 1; color: has ? Theme.ink : Theme.lineStrong }
                                    Accessible.role: Accessible.Button
                                    Accessible.name: has ? qsTr("Transición %1: editar").arg(Theme.transitionLabel(modelData.a.transitionOut))
                                                         : qsTr("Añadir transición entre %1 y %2").arg(modelData.a.name).arg(modelData.b.name)
                                    Text {
                                        anchors.centerIn: parent
                                        visible: !jq.has
                                        text: "+"
                                        color: jq.hovered ? Theme.ink : Theme.text2
                                        font { family: Theme.sans; pixelSize: 13; weight: Font.Bold }
                                    }
                                    // con transición: dos triángulos que se cruzan
                                    Canvas {
                                        anchors.fill: parent
                                        anchors.margins: 4
                                        visible: jq.has
                                        onPaint: {
                                            const c = getContext("2d"); c.reset()
                                            c.fillStyle = "#0a0b0f"
                                            c.beginPath(); c.moveTo(0, 0); c.lineTo(width, height); c.lineTo(0, height); c.closePath(); c.fill()
                                            c.globalAlpha = 0.45
                                            c.beginPath(); c.moveTo(0, 0); c.lineTo(width, 0); c.lineTo(width, height); c.closePath(); c.fill()
                                        }
                                    }
                                    ToolTip.visible: hovered
                                    ToolTip.text: has ? qsTr("%1 · %2 s · clic para cambiar").arg(Theme.transitionLabel(modelData.a.transitionOut)).arg((modelData.a.transitionDur / 1e6).toFixed(2))
                                                      : qsTr("Añadir transición")
                                }
                            }
                            Text {
                                visible: !!row.modelData.placeholder
                                x: scroller.contentX + 12
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("Arrastra aquí música o locución (mp3, wav, m4a…) desde la biblioteca. El audio de cada video ya va dentro de su clip.")
                                color: Theme.text4
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                        }
                    }
                }

                // gesto único sobre todas las pistas
                MouseArea {
                    id: gesture
                    objectName: "timelineGesture"
                    y: tl.rulerHeight
                    width: scroller.contentWidth
                    height: tl.rows.length * tl.rowHeight
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: {
                        if (tl.drag) return tl.drag.mode === "move" || tl.drag.mode === "key" ? Qt.ClosedHandCursor : Qt.SizeHorCursor
                        const h = hover
                        if (h && h.junction) return Qt.PointingHandCursor
                        if (h && h.key >= 0) return Qt.PointingHandCursor
                        if (!h || !h.clip) return Qt.ArrowCursor
                        if (tl.tool === "cut") return Qt.IBeamCursor
                        return h.edge ? Qt.SizeHorCursor : Qt.OpenHandCursor
                    }
                    property var hover: null
                    property real cutX: -1

                    onPositionChanged: (m) => {
                        if (!tl.drag) {
                            const cy = m.y + tl.rulerHeight
                            hover = tl.hit(m.x, cy)
                            if (hover && hover.clip) hover.key = tl.keyAt(hover.clip, hover.row, m.x, cy)
                            cutX = tl.tool === "cut" && hover && hover.clip ? m.x : -1
                            return
                        }
                        tl.dragMoveTo(m.x, m.y)
                    }
                    onExited: { if (!tl.drag) { hover = null; cutX = -1 } }
                    onDoubleClicked: (m) => {
                        const h = tl.hit(m.x, m.y + tl.rulerHeight)
                        if (!h || !h.clip) return
                        if (h.clip.kind === "comp") Studio.openComp(h.clip.source)
                        else if (h.clip.kind === "text") tl.editTextRequested(h.clip.id)
                    }
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPressed: (m) => { tl.beginDrag(m.x, m.y, m.button, m.modifiers) }
                    onReleased: { tl.endDrag() }
                    onCanceled: {
                        if (tl.drag) Studio.endGesture(false)
                        tl.drag = null
                        tl.snapTime = -1
                        tl.lockedDurationSec = 0
                    }
                }

                // guía del imán
                Rectangle {
                    visible: tl.snapTime >= 0 && tl.drag !== null
                    x: tl.xOf(tl.snapTime)
                    y: tl.rulerHeight
                    width: 1
                    height: tl.rows.length * tl.rowHeight
                    color: Theme.snap
                }
                // vista previa del corte
                Rectangle {
                    visible: gesture.cutX >= 0
                    x: gesture.cutX
                    y: tl.rulerHeight
                    width: 2
                    height: tl.rows.length * tl.rowHeight
                    color: Theme.interactive
                }

                // cabezal
                Item {
                    x: tl.xOf(Studio.position)
                    y: scroller.contentY
                    z: 4
                    height: scroller.height
                    width: 1
                    Rectangle { x: -1; width: 2; height: parent.height; color: Theme.text1 }
                    Canvas {
                        x: -6; width: 12; height: 14
                        onPaint: {
                            const c = getContext("2d")
                            c.fillStyle = "#f3f4f8"
                            c.beginPath(); c.moveTo(0, 0); c.lineTo(12, 0); c.lineTo(12, 8); c.lineTo(6, 14); c.lineTo(0, 8); c.closePath(); c.fill()
                        }
                    }
                }
            }
        }
    }

    // ── clic derecho en un clip (menú nativo del sistema) ─────────────
    // Todo lo que se hace con un clip, a mano: cada opción es la misma orden
    // del editor que usan el inspector, ⌘P y el asistente.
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
        Platform.MenuItem { text: qsTr("Pedir al asistente sobre este clip…"); onTriggered: if (clipMenu.c) tl.assistantRequested(qsTr("Sobre «%1»: ").arg(clipMenu.c.kind === "text" && clipMenu.c.text ? clipMenu.c.text.text.split("\n")[0] : clipMenu.c.name)) }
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
        Platform.MenuSeparator {}
        Platform.MenuItem { text: qsTr("Pedir al asistente…"); onTriggered: tl.assistantRequested("") }
    }
}
