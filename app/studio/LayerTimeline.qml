import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Línea de tiempo en modo CAPAS (After Effects): una fila por capa, la de
// arriba tapa a las de abajo. A la izquierda los interruptores de cada capa
// (ojo, solo, candado), su número y nombre, y las columnas Fusión, Padre y
// Máscara; el triángulo despliega Transformar con sus claves. A la derecha la
// barra de la capa (mover, recortar los extremos) y sus claves.
// Atajos AE: [ ] llevan el inicio/fin al cabezal, Alt+[ Alt+] recortan,
// Ctrl+Mayús+D divide, P S R T A muestran una propiedad, U las animadas,
// J/K elemento anterior/siguiente (claves, marcadores, extremos), I/O entrada
// y salida de la capa, B/N inicio y fin del área de trabajo, ⇧8 marcador,
// ⌘] ⌘[ ⇧⌘] ⇧⌘[ orden de apilado, ⌘A todas, Esc ninguna, ⌫ borra la
// selección (claves si hay claves elegidas), RePág/AvPág fotograma.
// Gestión como en AE: selección múltiple (⇧ rango, ⌘ alterna) que se mueve
// junta, imán a cabezal/área/marcadores/bordes/claves (⇧ lo invierte),
// área de trabajo y marcadores en la regla, claves seleccionables (F9).
Rectangle {
    id: lt
    objectName: "layerTimeline"
    property int selectedClipId: 0
    property real pps: 50                     // píxeles por segundo (zoom de la línea de tiempo)
    property real zoom: 1.0
    property real durationSec: Math.max(0.001, Studio.duration / 1e6)
    property bool snapping: true
    property var selection: []                // selección múltiple compartida con la vista de pistas
    signal selectClip(int clipId)
    signal openMenu(var clip, real x, real y)
    signal setSelection(var ids)
    signal zoomRequested(real z)
    color: Theme.surface0
    function resetScroll() { flick.contentX = 0 }
    function clampScroll() { flick.contentX = Math.max(0, Math.min(flick.contentX, Math.max(0, flick.contentWidth - flick.width))) }

    component Switch: AbstractButton {
        id: swBtn
        property string glyph
        property bool on: false
        property color onColor: Theme.text1
        implicitWidth: 20; implicitHeight: 20
        contentItem: Text { text: swBtn.glyph; color: swBtn.on ? swBtn.onColor : Theme.text4; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: 13 }
        background: Rectangle { radius: 3; color: swBtn.hovered ? Theme.surface3 : "transparent" }
        ToolTip.visible: hovered; ToolTip.delay: 500
    }
    component Col: ComboBox {
        id: colBox
        implicitWidth: 72; implicitHeight: 24
        indicator: null
        font { family: Theme.sans; pixelSize: 12 }
        background: Rectangle { radius: 4; color: Theme.surface2; border.color: colBox.hovered ? Theme.accent : Theme.line }
        contentItem: Text { leftPadding: 6; text: colBox.displayText; color: Theme.text2; verticalAlignment: Text.AlignVCenter; font: colBox.font; elide: Text.ElideRight }
    }

    readonly property int leftW: 468
    readonly property int rowH: 38
    readonly property int propH: 30
    readonly property int navH: 20
    readonly property int rulerH: 40
    readonly property int headerH: navH + rulerH
    readonly property real fullHeight: headerH + col.implicitHeight + 8
    property var expanded: ({})               // clipId → "all" | nombre de propiedad | "anim"
    property var solo: []                     // ids en solo
    function setExpanded(id, v) { const e = Object.assign({}, expanded); if (v) e[id] = v; else delete e[id]; expanded = e }
    function toggleSolo(id) {
        const s = solo.slice(); const i = s.indexOf(id)
        if (i >= 0) s.splice(i, 1); else s.push(id)
        solo = s; Studio.setSolo(s)
    }

    // capas: pistas de video de arriba (frente) a abajo; luego el audio
    // En la vista de CAPAS, la capa es la PISTA: sus clips son segmentos de la
    // misma fila y se mueven juntos (mover la capa = mover la pista entera).
    // Es lo que hace falta para animar una pista como una sola unidad.
    readonly property var layers: {
        const out = []
        const v = Studio.tracks.filter(t => !t.isAudio).sort((a, b) => b.index - a.index)
        let n = 1
        for (const t of v) out.push({ track: t, num: n++, audio: false, clips: t.clips })
        for (const t of Studio.tracks.filter(t => t.isAudio)) out.push({ track: t, num: n++, audio: true, clips: t.clips })
        return out
    }
    // El clip "de referencia" de una capa: el elegido si lo hay, si no el
    // primero (para los interruptores y las propiedades de la fila).
    function refClip(layer) {
        if (!layer) return null
        const sel = layer.clips.find(c => lt.isSel(c.id))
        return sel || layer.clips[0] || null
    }
    // La pista de un clip (para saber a qué capa pertenece).
    function trackOf(clipId) {
        for (const t of Studio.tracks) for (const c of t.clips) if (c.id === clipId) return t
        return null
    }
    readonly property var allProps: [
        { p: "anchor_x", key: "A", t: qsTr("Anclaje X") }, { p: "anchor_y", key: "A", t: qsTr("Anclaje Y") },
        { p: "pos_x", key: "P", t: qsTr("Posición X") }, { p: "pos_y", key: "P", t: qsTr("Posición Y") },
        { p: "scale_x", key: "S", t: qsTr("Escala") }, { p: "rotation", key: "R", t: qsTr("Giro") },
        { p: "opacity", key: "T", t: qsTr("Opacidad") }
    ]
    readonly property var trimProps: [
        { p: "trim_start", key: "M", t: qsTr("Rec. inicio") },
        { p: "trim_end", key: "M", t: qsTr("Rec. fin") },
        { p: "trim_offset", key: "M", t: qsTr("Rec. giro") }
    ]
    function propsFor(clip, trackData) {
        const e = expanded[clip.id]
        if (!e) return []
        const isUnified = trackData && !trackData.isAudio && (trackData.index === 0 || (trackData.clips || []).length > 1)
        const map = { pos_x: "tpx", pos_y: "tpy", scale_x: "tsx", scale_y: "tsy", rotation: "trot", anchor_x: "tax", anchor_y: "tay", opacity: "topacity" }
        const list = (clip && clip.kind === "shape") ? allProps.concat(trimProps) : allProps
        return list.filter(x => {
            if (e === "all" || x.key === e) return true
            if (e === "anim") {
                const pd = isUnified && map[x.p] ? trackData[map[x.p]] : (clip.props ? clip.props[x.p] : null)
                return pd && pd.keys && pd.keys.length > 0
            }
            return false
        })
    }
    function layerPropData(trackData, clip, p) {
        if (trackData && !trackData.isAudio && (trackData.index === 0 || (trackData.clips || []).length > 1)) {
            const map = { pos_x: "tpx", pos_y: "tpy", scale_x: "tsx", scale_y: "tsy", rotation: "trot", anchor_x: "tax", anchor_y: "tay", opacity: "topacity" }
            if (map[p] && trackData[map[p]]) return trackData[map[p]]
        }
        return clip && clip.props ? clip.props[p] : null
    }
    function uiValue(p, v) {
        if (p === "pos_x" || p === "anchor_x") return (v * Studio.frameWidth / 2).toFixed(0)
        if (p === "pos_y" || p === "anchor_y") return (v * Studio.frameHeight / 2).toFixed(0)
        if (p === "rotation") return (v * 180 / Math.PI).toFixed(1) + "°"
        if (p === "trim_offset" || (p.indexOf("trim_") === 0 && p.endsWith("_offset"))) return v.toFixed(0) + "°"
        return (v * 100).toFixed(0) + "%"
    }
    function stepFor(p) {          // cuánto cambia el valor por píxel arrastrado
        if (p === "pos_x" || p === "anchor_x") return 2 / Studio.frameWidth
        if (p === "pos_y" || p === "anchor_y") return 2 / Studio.frameHeight
        if (p === "rotation") return Math.PI / 180
        if (p === "trim_offset" || (p.indexOf("trim_") === 0 && p.endsWith("_offset"))) return 1
        return 0.005
    }
    function xOf(us) { return us / 1e6 * pps }
    function usOf(x) { return Math.max(0, x / pps * 1e6) }
    readonly property var selected: { Studio.tracks; return Project.find(selectedClipId) }
    readonly property real frameUs: 1e6 / Math.max(1, Studio.fps)

    // ── selección múltiple ───────────────────────────────────────────
    property int anchorId: 0
    readonly property var selIds: selection.length > 0 ? selection : (selectedClipId > 0 ? [selectedClipId] : [])
    // Todos los clips, en orden de capa (para el teclado y las selecciones).
    readonly property var allClipIds: {
        const out = []
        for (const l of layers) for (const c of l.clips) out.push(c.id)
        return out
    }
    function isSel(id) { return selIds.indexOf(id) >= 0 }
    // Recorrido con el teclado por las capas: las flechas izquierda/derecha
    // mueven el foco a la capa anterior/siguiente (el modo capas era
    // inalcanzable sin ratón).
    function focusPrevLayer(id) {
        const ids = allClipIds
        const i = ids.indexOf(id)
        if (i > 0) focusLayer(ids[i - 1])
    }
    function focusNextLayer(id) {
        const ids = allClipIds
        const i = ids.indexOf(id)
        if (i >= 0 && i + 1 < ids.length) focusLayer(ids[i + 1])
    }
    function focusLayer(id) {
        // Se pone a -1 antes para que el cambio se note aunque se repita la
        // misma capa (si no, la propiedad no cambia y no se emite la señal).
        focusRequest = -1
        focusRequest = id
    }
    // El foco real lo pide el delegado: cada fila vigila esta propiedad.
    property var focusRequest: -1
    // Estado del gesto (compartido por todos los segmentos de la vista).
    property string mode: ""
    property bool moved: false
    property var group: []
    property int dragClipId: 0
    property real dragDt: 0
    function dragOffsetFor(id) {
        if (!moved || mode !== "move") return 0
        for (let i = 0; i < group.length; ++i)
            if (group[i].id === id) return group[i].s
        return -1
    }
    property real gx: 0
    property real s0: 0
    property real e0: 0
    property real ns: 0
    property real nd: 0

    function clickLayer(id, mods) {
        keySel = []
        const ids = allClipIds
        if ((mods & Qt.ShiftModifier) && (anchorId > 0 || selectedClipId > 0)) {
            const a = ids.indexOf(anchorId > 0 ? anchorId : selectedClipId), b = ids.indexOf(id)
            if (a >= 0 && b >= 0) { setSelection(ids.slice(Math.min(a, b), Math.max(a, b) + 1)); selectClip(id); return }
        }
        if (mods & (Qt.ControlModifier | Qt.MetaModifier)) {
            const s = selIds.slice(); const i = s.indexOf(id)
            if (i >= 0) s.splice(i, 1); else s.push(id)
            setSelection(s.length > 1 ? s : [])
            selectClip(i >= 0 ? (s.length ? s[s.length - 1] : 0) : id)
            anchorId = id
            return
        }
        anchorId = id
        setSelection([])
        selectClip(id)
    }
    function clearSelection() { keySel = []; setSelection([]); selectClip(0); anchorId = 0 }
    // Lo que se mueve al arrastrar una capa: TODOS los clips de su pista
    // (la capa es la pista). Si la selección abarca varias pistas, manda la
    // selección (movimientos de varias capas a la vez).
    function groupFor(id) {
        const sel = selIds
        let ids = [id]
        if (sel.length > 1) {
            const pistas = new Set(sel.map(i => { const t = trackOf(i); return t ? t.index : -1 }))
            ids = pistas.size > 1 ? sel : (isSel(id) ? sel : [id])
        } else {
            const t = trackOf(id)
            if (t) ids = t.clips.map(c => c.id)
        }
        const fuera = []
        for (const i of ids) {
            const t = trackOf(i)
            if (t && t.locked) continue
            const c = findClipIn(i)
            if (c) fuera.push({ id: i, s: c.start, d: c.duration })
        }
        return fuera
    }
    function findClipIn(id) {
        for (const t of Studio.tracks) for (const c of t.clips) if (c.id === id) return c
        return null
    }
    function deleteSelection() {
        if (keySel.length) { removeSelectedKeys(); return }
        const ids = selIds.slice()
        if (!ids.length) return
        Studio.beginGesture()
        for (const id of ids) Studio.removeClip(id, false)
        Studio.endGesture(true)
        clearSelection()
    }
    // orden de apilado de la capa principal (como ⌘] ⌘[ en AE)
    function restack(delta, toEnd) {
        const vids = layers.filter(x => !x.audio)
        const i = vids.findIndex(x => x.track.index === (trackOf(selectedClipId) ? trackOf(selectedClipId).index : -2))
        if (i < 0) return
        const j = toEnd ? (delta < 0 ? 0 : vids.length - 1) : Math.max(0, Math.min(vids.length - 1, i + delta))
        if (j !== i) Studio.moveLayer(vids[i].track.index, vids[j].track.index)
    }

    // ── área de trabajo y marcadores ────────────────────────────────
    readonly property bool hasWork: Studio.workEnd > 0
    readonly property real wS: hasWork ? Studio.workStart : 0
    readonly property real wE: hasWork ? Studio.workEnd : Studio.duration
    function setWork(a, b) {
        a = Math.max(0, Math.min(a, Studio.duration)); b = Math.max(0, Math.min(b, Studio.duration))
        if (b - a < frameUs) return
        if (a <= 0 && b >= Studio.duration - 1) Studio.setWorkArea(0, 0); else Studio.setWorkArea(a, b)
    }
    function addMarker(t, name) {
        const m = (Studio.markers || []).slice()
        if (m.some(x => Math.abs(x.t - t) < frameUs / 2)) return
        m.push({ t: t, name: name || "" })
        Studio.setMarkers(m)
    }
    function editMarker(i, t, name) {
        const m = (Studio.markers || []).map(x => ({ t: x.t, name: x.name }))
        if (i < 0 || i >= m.length) return
        if (t === null) m.splice(i, 1); else { m[i].t = Math.max(0, t); if (name !== undefined) m[i].name = name }
        Studio.setMarkers(m)
    }

    // ── imán ─────────────────────────────────────────────────────────
    property real snapLine: -1                // µs del último ajuste (línea guía), -1 = ninguno
    // skip: tiempos a ignorar (la posición de partida de lo que se arrastra, para
    // que no se quede «pegado» a sí mismo); "playhead" en skip quita el cabezal
    function snapTargets(excl, skip) {
        skip = skip || []
        const t = [0, Studio.duration]
        if (skip.indexOf("playhead") < 0) t.push(Studio.position)
        if (hasWork) t.push(Studio.workStart, Studio.workEnd)
        for (const m of (Studio.markers || [])) t.push(m.t)
        for (const l of layers) for (const c of l.clips) {
            if (excl.indexOf(c.id) >= 0) continue
            t.push(c.start, c.start + c.duration)
        }
        if (selected && selected.clip && excl.indexOf(selected.clip.id) < 0) for (const k of (selected.clip.keyframes || [])) t.push(k)
        return t.filter(c => !skip.some(s => typeof s === "number" && Math.abs(s - c) < 1))
    }
    function snapOn(invert) { return snapping !== !!invert }
    function snapTime(t, excl, invert, skip) {
        snapLine = -1
        if (!snapOn(invert)) return t
        const thr = 8 / pps * 1e6
        let best = t, bd = thr
        for (const c of snapTargets(excl, skip)) { const d = Math.abs(c - t); if (d < bd) { bd = d; best = c } }
        if (best !== t) snapLine = best
        return best
    }
    function snapDelta(edges, dt, excl, invert, skip) {
        snapLine = -1
        if (!snapOn(invert)) return dt
        const thr = 8 / pps * 1e6
        const tg = snapTargets(excl, skip)
        let bestAdj = 0, bd = thr, line = -1
        for (const e of edges) for (const c of tg) {
            const d = c - (e + dt)
            if (Math.abs(d) < bd) { bd = Math.abs(d); bestAdj = d; line = c }
        }
        snapLine = line
        return dt + bestAdj
    }

    // ── claves seleccionadas (para moverlas juntas, F9, borrar) ──────
    property var keySel: []                   // [{ cid, p, t }]
    property real keyDragDx: 0                // desplazamiento (px) mientras se arrastran
    function kprop(p) { return p === "scale_x" ? "scale" : p }
    function isKeySel(cid, p, t) { return keySel.some(k => k.cid === cid && k.p === p && Math.abs(k.t - t) < 1) }
    function clickKey(cid, p, t, mods) {
        const k = { cid: cid, p: p, t: t }
        if (mods & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier)) {
            const s = keySel.filter(x => !(x.cid === cid && x.p === p && Math.abs(x.t - t) < 1))
            if (s.length === keySel.length) s.push(k)
            keySel = s
        } else if (!isKeySel(cid, p, t)) keySel = [k]
    }
    // El paso de las flechas: un fotograma (como en After Effects) y con ⇧,
    // diez. Las claves se mueven en el tiempo, con la misma regla.
    readonly property real keyStepUs: (Qt.application.keyboardModifiers & Qt.ShiftModifier) ? frameUs * 10 : frameUs
    // Mover la posición del clip elegido con las flechas. Un píxel de la
    // composición por pulsación (con ⇧, diez).
    function nudgeSelected(dx, dy) {
        if (!selIds.length || (dx === 0 && dy === 0)) return
        const px = (Qt.application.keyboardModifiers & Qt.ShiftModifier) ? 10 : 1
        const stepX = px / Math.max(1, Studio.frameWidth)
        const stepY = px / Math.max(1, Studio.frameHeight)
        const t = Studio.position / 1e6
        for (const l of layers) for (const c of l.clips) {
            if (selIds.indexOf(c.id) < 0) continue
            const pr = c.props || {}
            if (dx !== 0) Studio.setProperty(c.id, -1, "pos_x", Project.evaluate(pr.pos_x, t) + dx * stepX)
            if (dy !== 0) Studio.setProperty(c.id, -1, "pos_y", Project.evaluate(pr.pos_y, t) + dy * stepY)
        }
    }
    function moveSelectedKeys(dt) {
        if (!keySel.length || Math.abs(dt) < 1) return
        const ks = keySel.slice().sort((a, b) => dt > 0 ? b.t - a.t : a.t - b.t)   // sin pisarse entre ellas
        Studio.beginGesture()
        for (const k of ks) Studio.editKey(k.cid, kprop(k.p), k.t, Math.max(0, k.t + dt), NaN, false)
        Studio.endGesture(true)
        keySel = keySel.map(k => ({ cid: k.cid, p: k.p, t: Math.max(0, k.t + dt) }))
    }
    function removeSelectedKeys() {
        Studio.beginGesture()
        for (const k of keySel) Studio.editKey(k.cid, kprop(k.p), k.t, k.t, NaN, true)
        Studio.endGesture(true)
        keySel = []
    }
    function interpKeys(list, mode) {
        Studio.beginGesture()
        for (const k of list) Studio.setKeyInterpAt(k.cid, kprop(k.p), mode, k.t)
        Studio.endGesture(true)
    }
    function easeSelectedKeys() { if (!keySel.length) return false; interpKeys(keySel, 2); return true }

    // ── el gesto (una sola fuente de verdad) ─────────────────────────
    // Estas funciones son lo que hace el ratón. Están aparte para poder
    // llamarlas también sin ratón (las pruebas de arrastre).
    function beginDrag(clipId, x, y, edge) {
        const lyr = layerOf(clipId)
        if (!lyr) return
        const c = lyr.clips.find(k => k.id === clipId)
        if (!c) return
        if (!isSel(c.id)) clickLayer(c.id, 0)
        gx = x
        mode = edge
        moved = false
        dragClipId = c.id
        dragDt = 0
        s0 = c.start; e0 = c.start + c.duration
        ns = s0; nd = e0 - s0
        group = mode === "move" ? groupFor(c.id) : []
    }
    function moveDrag(x, inv) {
        if (mode === "") return
        const dx = x - gx
        if (!moved) { if (Math.abs(dx) < 3) return; moved = true; Studio.beginGesture() }
        let dt = dx / pps * 1e6
        if (mode === "move") {
            const edges = []
            for (const g of group) edges.push(g.s, g.s + g.d)
            dt = snapDelta(edges, dt, group.map(g => g.id), inv)
            dt = Math.max(-Math.min(...group.map(g => g.s)), dt)
            dragDt = dt
            // De atrás hacia delante: si no, al mover uno a uno el motor
            // recorta el que aún no se ha movido (por solape) y la capa se
            // acorta. Moviendo el último primero, cada uno entra en el hueco
            // que deja el anterior.
            for (let i = group.length - 1; i >= 0; --i) Studio.moveClip(group[i].id, group[i].s + dt)
            ns = s0 + dt; nd = e0 - s0
        }
    }
    // El gesto por punto (sin ratón): busca el clip que hay bajo el cursor y
    // lo arrastra. Lo usan las pruebas.
    function beginDragByPoint(x, y, button, modifiers) {
        // El x es del contenido de la vista (columna de la izquierda + tiempo).
        const t = x - leftW
        if (t < 0) return
        const us = t / pps * 1e6
        // El clip de la capa cuyo segmento cae en ese instante.
        let elegido = null
        for (const l of layers) for (const c of l.clips)
            if (us >= c.start && us < c.start + c.duration) { elegido = c; break }
        if (!elegido) return
        const edge = "move"   // el cuerpo del segmento: mover la capa
        beginDrag(elegido.id, x, y, edge)
    }
    function endDrag() {
        if (moved) Studio.endGesture(true)
        mode = ""; moved = false; dragClipId = 0; dragDt = 0; group = []; snapLine = -1
    }
    // La capa (pista) a la que pertenece un clip.
    function layerOf(clipId) {
        for (const l of layers) for (const c of l.clips) if (c.id === clipId) return l
        return null
    }
    // ── navegación (J/K): claves, marcadores, área y extremos de capa ─
    function navTargets() {
        const t = []
        const sel = layers.filter(x => x.clips.some(c => isSel(c.id)))
        for (const x of (sel.length ? sel : layers)) {
            for (const c of x.clips) t.push(c.start, c.start + c.duration)
            for (const k of (x.clip.keyframes || [])) t.push(k)
        }
        for (const m of (Studio.markers || [])) t.push(m.t)
        if (hasWork) t.push(Studio.workStart, Studio.workEnd)
        return t.sort((a, b) => a - b)
    }

    // ── atajos de After Effects ──────────────────────────────────────
    function withSel(f) { if (selected && selected.clip) f(selected.clip) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.moveHead"); onActivated: lt.withSel(c => { Studio.beginGesture(); Studio.moveClip(c.id, Studio.position); Studio.endGesture(true) }) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.moveTail"); onActivated: lt.withSel(c => { Studio.beginGesture(); Studio.moveClip(c.id, Math.max(0, Studio.position - c.duration)); Studio.endGesture(true) }) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.trimIn"); onActivated: lt.withSel(c => { Studio.beginGesture(); Studio.trimClip(c.id, true, Studio.position); Studio.endGesture(true) }) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.trimOut"); onActivated: lt.withSel(c => { Studio.beginGesture(); Studio.trimClip(c.id, false, Studio.position); Studio.endGesture(true) }) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.split"); onActivated: lt.withSel(c => Studio.split(c.id)) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.expandPos"); onActivated: lt.withSel(c => lt.setExpanded(c.id, lt.expanded[c.id] === "P" ? "" : "P")) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.expandScale"); onActivated: lt.withSel(c => lt.setExpanded(c.id, lt.expanded[c.id] === "S" ? "" : "S")) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.expandRot"); onActivated: lt.withSel(c => lt.setExpanded(c.id, lt.expanded[c.id] === "R" ? "" : "R")) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.expandOpac"); onActivated: lt.withSel(c => lt.setExpanded(c.id, lt.expanded[c.id] === "T" ? "" : "T")) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.expandAnch"); onActivated: lt.withSel(c => lt.setExpanded(c.id, lt.expanded[c.id] === "A" ? "" : "A")) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.expandAnim"); onActivated: lt.withSel(c => lt.setExpanded(c.id, lt.expanded[c.id] === "anim" ? "" : "anim")) }
    // Atajos Premiere: Q/W recortan al cabezal — registrados solo en TimelinePanel
    // (modo Pistas) porque aquí layerMode siempre es true y los atajos nunca activarían.
    Shortcut {
        enabled: lt.visible
        sequences: ShortcutRegistry.sequences("layer.prevKey")
        onActivated: { const k = lt.navTargets().filter(t => t < Studio.position - 1000); if (k.length) Studio.seek(k[k.length - 1]) }
    }
    Shortcut {
        enabled: lt.visible
        sequences: ShortcutRegistry.sequences("layer.nextKey")
        onActivated: { const k = lt.navTargets().filter(t => t > Studio.position + 1000 && t < Studio.duration); if (k.length) Studio.seek(k[0]) }
    }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.goIn"); onActivated: lt.withSel(c => Studio.seek(c.start)) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.goOut"); onActivated: lt.withSel(c => Studio.seek(Math.max(c.start, c.start + c.duration - lt.frameUs))) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.prevFrame"); onActivated: Studio.stepFrames(-1) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.nextFrame"); onActivated: Studio.stepFrames(1) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.prevTen"); onActivated: Studio.stepFrames(-10) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.nextTen"); onActivated: Studio.stepFrames(10) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.workStart"); onActivated: lt.setWork(Studio.position, lt.wE) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.workEnd"); onActivated: lt.setWork(lt.wS, Studio.position) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.addMarker"); onActivated: lt.addMarker(Studio.position, "") }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.selectAll"); onActivated: { lt.keySel = []; const ids = lt.allClipIds; lt.setSelection(ids.length > 1 ? ids : []); if (ids.length) lt.selectClip(ids[0]) } }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.deselect"); onActivated: { if (lt.keySel.length) lt.keySel = []; else if (lt.selIds.length === 0 && Studio.compPath.length > 1) Studio.closeComp(1); else lt.clearSelection() } }
    // Las flechas las lleva Main.qml (para que funcionen en las dos vistas y
    // no seilicen con un campo de texto).
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.forward"); onActivated: lt.restack(-1, false) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.backward"); onActivated: lt.restack(1, false) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.toFront"); onActivated: lt.restack(-1, true) }
    Shortcut { enabled: lt.visible; sequences: ShortcutRegistry.sequences("layer.toBack"); onActivated: lt.restack(1, true) }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: lt.zoom <= 1.01 ? flick.width : (lt.leftW + Math.max(flick.width - lt.leftW, lt.xOf(Studio.duration) + 120))
        contentHeight: lt.headerH + col.implicitHeight + 40
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {
            contentItem: Rectangle { implicitWidth: 6; radius: 3; color: Theme.surface3 }
        }
        ScrollBar.horizontal: ScrollBar {
            policy: flick.contentWidth > flick.width + 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            contentItem: Rectangle { implicitHeight: 6; radius: 3; color: Theme.surface3 }
        }

        // Alt+Rueda o Ctrl+Rueda: zoom horizontal centrado en la posición del ratón
        WheelHandler {
            acceptedModifiers: Qt.AltModifier | Qt.ControlModifier | Qt.MetaModifier
            onWheel: (ev) => {
                const factor = ev.angleDelta.y > 0 ? 1.18 : 1 / 1.18
                const cursorInLane = Math.max(0, ev.point.position.x - lt.leftW)
                const tUs = lt.usOf(Math.max(0, cursorInLane + flick.contentX))
                const nextZ = Math.max(1.0, Math.min(64.0, lt.zoom * factor))
                lt.zoomRequested(nextZ <= 1.02 ? 1.0 : nextZ)
                if (nextZ > 1.02) {
                    Qt.callLater(() => {
                        const maxX = Math.max(0, flick.contentWidth - flick.width)
                        flick.contentX = Math.max(0, Math.min(maxX, lt.xOf(tUs) - cursorInLane))
                    })
                }
            }
        }

        // Al llegar el cabezal al final del carril visible con zoom, desplaza
        // suavemente el timeline oculto hacia adelante (y sigue al volver al inicio).
        Connections {
            target: Studio
            function onPositionChanged() {
                if (!lt.visible || lt.zoom <= 1.01) return
                const laneW = Math.max(40, flick.width - lt.leftW)
                const maxX = Math.max(0, flick.contentWidth - flick.width)
                if (maxX <= 0) return
                const x = lt.xOf(Studio.position)
                const margin = Math.min(36, laneW * 0.08)
                if (x > flick.contentX + laneW - margin) {
                    flick.contentX = Math.max(0, Math.min(maxX, x - (laneW - margin)))
                } else if (x < flick.contentX) {
                    flick.contentX = Math.max(0, Math.min(maxX, x - margin))
                }
            }
        }

        // filas
        Column {
            id: col
            y: lt.headerH
            width: flick.contentWidth
            // Modelo por CUENTA, no por la lista: el motor publica en cada paso de un
            // arrastre y una lista nueva destruiría el delegado (y su MouseArea) a
            // mitad del gesto → onCanceled → el gesto se deshacía. Con la cuenta
            // estable los delegados viven y leen sus datos al día.
            Repeater {
                model: lt.layers.length
                delegate: Column {
                    id: lyr
                    required property int index
                    readonly property var modelData: lt.layers[index] || ({ track: ({ index: 0, locked: false, isAudio: false }), num: 0, audio: false, clips: [] })
                    readonly property var clipsList: modelData && modelData.clips ? modelData.clips : []
                    // En Animar, la pista de edición principal (V1) o pistas multi-clip
                    // se presentan como UNA sola capa unificada que abarca todos los cortes.
                    readonly property bool unified: !modelData.audio && (modelData.track.index === 0 || clipsList.length > 1) && clipsList.length > 0
                    readonly property real uStart: {
                        let s = Infinity
                        for (const x of clipsList) s = Math.min(s, x.start)
                        return isFinite(s) ? s : 0
                    }
                    readonly property real uEnd: {
                        let e = 0
                        for (const x of clipsList) e = Math.max(e, x.start + x.duration)
                        return e
                    }
                    // El clip de referencia de la fila (el elegido, si no el primero).
                    readonly property var c: lt.refClip(modelData) || ({ id: -1, start: 0, duration: 0, props: ({}), keyframes: [], name: "" })
                    readonly property bool sel: lt.isSel(c.id)
                    readonly property bool primary: c.id === lt.selectedClipId
                    readonly property bool locked: !!modelData && !!modelData.track && !!modelData.track.locked
                    width: col.width

                    // ── fila de la capa ──
                    Item {
                        width: parent.width
                        height: lt.rowH
                        Rectangle { anchors.fill: parent; color: lyr.sel ? Qt.rgba(0.2, 0.9, 0.63, 0.07) : (lyr.index % 2 ? Theme.surface0 : Theme.surface1) }
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.line }
                        // clic en el hueco: en la columna = elegir la capa; en el tiempo = quitar la selección
                        MouseArea {
                            anchors.fill: parent
                            onPressed: (m) => {
                                if (m.x < flick.contentX + lt.leftW) lt.clickLayer(lyr.c.id, m.modifiers)
                                else if (!(m.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier))) lt.clearSelection()
                            }
                        }
                        // Barra única unificada para la edición de vídeo en Animar
                        Rectangle {
                            id: unifiedBar
                            visible: lyr.unified && lyr.clipsList.length > 1
                            x: lt.leftW + lt.xOf(lyr.uStart)
                            width: Math.max(12, lt.xOf(lyr.uEnd - lyr.uStart))
                            y: 5; height: lt.rowH - 10
                            radius: 5
                            color: "#0e2236"
                            opacity: lyr.c.hidden ? 0.4 : 1
                            border { width: lyr.sel ? 2 : 1; color: lyr.sel ? Theme.accent : Qt.rgba(155/255, 190/255, 245/255, 0.25) }
                            clip: true
                            // Cortes internos visibles dentro de la misma capa única
                            Repeater {
                                model: lyr.clipsList
                                delegate: Item {
                                    required property var modelData
                                    required property int index
                                    x: lt.xOf(modelData.start - lyr.uStart)
                                    width: Math.max(4, lt.xOf(modelData.duration))
                                    height: parent.height
                                    Rectangle { visible: index > 0; width: 1; height: parent.height; color: Qt.rgba(185/255, 160/255, 1, 0.45) }
                                    Text {
                                        visible: parent.width > 46
                                        anchors { left: parent.left; leftMargin: 6; right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                                        text: modelData.name
                                        elide: Text.ElideRight
                                        color: Theme.text1
                                        font { family: Theme.sans; pixelSize: 12; weight: Font.DemiBold }
                                    }
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !lyr.locked
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                hoverEnabled: true
                                cursorShape: lt.mode === "" ? Qt.OpenHandCursor : Qt.ClosedHandCursor
                                onPressed: (m) => {
                                    if (m.button === Qt.RightButton) {
                                        if (!lyr.sel) lt.clickLayer(lyr.c.id, 0)
                                        const p = mapToItem(lt, m.x, m.y); lt.openMenu(lyr.c, p.x, p.y); return
                                    }
                                    lt.clickLayer(lyr.c.id, m.modifiers)
                                    const gxLocal = mapToItem(flick.contentItem, m.x, 0).x
                                    lt.beginDrag(lyr.c.id, gxLocal, 0, "move")
                                }
                                onPositionChanged: (m) => {
                                    if (lt.mode === "move") lt.moveDrag(mapToItem(flick.contentItem, m.x, 0).x, !!(m.modifiers & Qt.ShiftModifier))
                                }
                                onReleased: { if (lt.moved) Studio.endGesture(true); lt.endDrag() }
                                onCanceled: { if (lt.moved) Studio.endGesture(false); lt.endDrag() }
                            }
                        }
                        // Los clips individuales de otras capas
                        Repeater {
                            model: (lyr.unified && lyr.clipsList.length > 1) ? [] : lyr.clipsList
                            delegate: Rectangle {
                            id: bar
                            required property var modelData
                            readonly property real moveOrigS: lt.dragOffsetFor(bar.modelData.id)
                            readonly property bool isMovingThis: lt.moved && lt.mode === "move" && moveOrigS >= 0
                            readonly property bool isTrimmingThis: lt.moved && lt.mode !== "move" && lt.dragClipId === bar.modelData.id
                            x: lt.leftW + lt.xOf(isTrimmingThis ? lt.ns : (isMovingThis ? (moveOrigS + lt.dragDt) : bar.modelData.start))
                            width: Math.max(4, lt.xOf(isTrimmingThis ? lt.nd : bar.modelData.duration))
                            y: 5; height: lt.rowH - 10
                            radius: 5
                            color: bar.modelData.kind === "text" ? "#43247a" : bar.modelData.kind === "shape" ? "#311e61" : bar.modelData.kind === "comp" ? "#3a216b"
                                 : bar.modelData.kind === "audio" ? "#0b2c25" : "#0e2236"
                            opacity: bar.modelData.hidden ? 0.4 : 1
                            border { width: lt.isSel(bar.modelData.id) ? 2 : 1; color: lt.isSel(bar.modelData.id) ? Theme.accent : Qt.rgba(165/255, 195/255, 248/255, 0.16) }
                            Text {
                                anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter; right: parent.right; rightMargin: 4 }
                                text: bar.modelData.kind === "text" && bar.modelData.text ? bar.modelData.text.text.split("\n")[0] : bar.modelData.name
                                elide: Text.ElideRight
                                color: Theme.text1
                                font { family: Theme.sans; pixelSize: 12; weight: Font.DemiBold }
                            }
                            Repeater {
                                model: (bar.modelData.keyframes || []).map(k => k - bar.modelData.start)   // relativas al inicio de la capa
                                delegate: Rectangle {
                                    required property real modelData
                                    x: lt.xOf(modelData) - 3; y: (lt.rowH - 10) / 2 - 3
                                    width: 6; height: 6; rotation: 45; color: Theme.snap
                                }
                            }
                            MouseArea {
                                id: dragMa
                                anchors.fill: parent
                                enabled: !lyr.locked
                                preventStealing: true          // si el Flickable roba el arrastre, el gesto se cancela y el movimiento se pierde
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                hoverEnabled: true
                                cursorShape: lt.mode === "" ? (mouseX < 7 || mouseX > width - 7 ? Qt.SizeHorCursor : Qt.OpenHandCursor) : Qt.ClosedHandCursor
                                property bool collapse: false
                                onPressed: (m) => {
                                    if (m.button === Qt.RightButton) {
                                        if (!lt.isSel(bar.modelData.id)) lt.clickLayer(bar.modelData.id, 0)
                                        const p = mapToItem(lt, m.x, m.y); lt.openMenu(lyr.c, p.x, p.y); return
                                    }
                                    collapse = false
                                    if (m.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier)) lt.clickLayer(bar.modelData.id, m.modifiers)
                                    else if (!lt.isSel(bar.modelData.id)) lt.clickLayer(bar.modelData.id, 0)
                                    else { collapse = lt.selIds.length > 1; lt.keySel = []; lt.selectClip(bar.modelData.id) }
                                    const gxLocal = mapToItem(flick.contentItem, m.x, 0).x
                                    const edge = m.x < 7 ? "left" : (m.x > width - 7 ? "right" : "move")
                                    lt.beginDrag(bar.modelData.id, gxLocal, 0, edge)
                                }
                                onPositionChanged: (m) => {
                                    if (lt.mode === "") return
                                    const inv = !!(m.modifiers & Qt.ShiftModifier)
                                    if (lt.mode === "move") {
                                        lt.moveDrag(mapToItem(flick.contentItem, m.x, 0).x, inv)
                                    } else {
                                        // Los extremos se recortan del segmento.
                                        const dx = mapToItem(flick.contentItem, m.x, 0).x - lt.gx
                                        let dt = dx / lt.pps * 1e6
                                        if (!lt.moved) { if (Math.abs(dx) < 3) return; lt.moved = true; Studio.beginGesture() }
                                        if (lt.mode === "left") {
                                            const b = Math.min(lt.e0 - 40000, Math.max(0, lt.snapTime(lt.s0 + dt, [bar.modelData.id], inv)))
                                            lt.ns = b; lt.nd = lt.e0 - b; Studio.trimClip(bar.modelData.id, true, b)
                                        } else {
                                            const b = Math.max(lt.s0 + 40000, lt.snapTime(lt.e0 + dt, [bar.modelData.id], inv))
                                            lt.ns = lt.s0; lt.nd = b - lt.s0; Studio.trimClip(bar.modelData.id, false, b)
                                        }
                                    }
                                }
                                onReleased: {
                                    if (lt.moved) Studio.endGesture(true)
                                    else if (collapse) lt.clickLayer(bar.modelData.id, 0)
                                    lt.endDrag()
                                }
                                onCanceled: { if (lt.moved) Studio.endGesture(false); lt.endDrag() }
                            }
                        }
                        }

                        // columna izquierda fija (sigue al desplazamiento horizontal, siempre encima de pistas/cabezal)
                        Rectangle {
                            x: flick.contentX
                            z: 8
                            width: lt.leftW; height: parent.height
                            color: lyr.sel ? "#1c1633" : Theme.surface0
                            Rectangle { visible: lyr.sel; width: 3; height: parent.height; color: Theme.accent }
                            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.lineStrong }
                            RowLayout {
                                anchors { fill: parent; leftMargin: 4; rightMargin: 6 }
                                spacing: 2
                                Switch {
                                    visible: !lyr.modelData.audio
                                    glyph: "◉"; on: !lyr.c.hidden
                                    ToolTip.text: qsTr("Ver u ocultar la capa")
                                    onClicked: Studio.setClipHidden(lyr.c.id, !lyr.c.hidden)
                                }
                                Switch {
                                    visible: !lyr.modelData.audio
                                    glyph: "●"; on: lt.solo.indexOf(lyr.c.id) >= 0; onColor: Theme.snap
                                    ToolTip.text: qsTr("Solo: ver solo esta capa (y las demás en solo)")
                                    onClicked: lt.toggleSolo(lyr.c.id)
                                }
                                Switch {
                                    glyph: lyr.locked ? "🔒" : "🔓"; on: lyr.locked
                                    ToolTip.text: qsTr("Bloquear la capa")
                                    onClicked: Studio.setTrackLocked(lyr.modelData.track.index, !!lyr.modelData.track.isAudio, !lyr.locked)
                                }
                                // triángulo: desplegar Transformar
                                Switch {
                                    visible: !lyr.modelData.audio
                                    glyph: lt.expanded[lyr.c.id] ? "▾" : "▸"; on: true
                                    ToolTip.text: qsTr("Propiedades (P S R T A · U = animadas)")
                                    onClicked: lt.setExpanded(lyr.c.id, lt.expanded[lyr.c.id] ? "" : "all")
                                }
                                // número (arrastrar = cambiar el orden de apilado)
                                Rectangle {
                                    implicitWidth: 24; implicitHeight: 18; radius: 3
                                    color: reorder.pressed ? Theme.interactiveTint : Theme.surface2
                                    Text { anchors.centerIn: parent; text: lyr.modelData.num; color: Theme.text2; font { family: Theme.mono; pixelSize: 12 } }
                                    MouseArea {
                                        id: reorder
                                        anchors.fill: parent
                                        enabled: !lyr.modelData.audio
                                        cursorShape: Qt.SizeVerCursor
                                        preventStealing: true
                                        property real y0: 0
                                        onPressed: (m) => { y0 = mapToItem(col, 0, m.y).y }
                                        onReleased: (m) => {
                                            const y = mapToItem(col, 0, m.y).y
                                            const steps = Math.round((y - y0) / lt.rowH)
                                            if (steps === 0) return
                                            // bajar en la lista = bajar en el apilado (índice de pista menor)
                                            const vids = lt.layers.filter(x => !x.audio)
                                            const i = vids.findIndex(x => x.track.index === lyr.modelData.track.index)
                                            const j = Math.max(0, Math.min(vids.length - 1, i + steps))
                                            if (i >= 0 && j !== i) Studio.moveLayer(lyr.modelData.track.index, vids[j].track.index)
                                        }
                                    }
                                    ToolTip.visible: reorder.containsMouse; ToolTip.text: qsTr("Arrastre arriba o abajo para cambiar el orden")
                                }
                                Text {
                                    id: layerName
                                    Layout.fillWidth: true
                                    text: !lyr.modelData.audio && lyr.modelData.track.index === 0 && lyr.clipsList.length > 1
                                          ? qsTr("Edición de video (%1 clips)").arg(lyr.clipsList.length)
                                          : (lyr.c.kind === "text" && lyr.c.text ? lyr.c.text.text.split("\n")[0] : lyr.c.name)
                                    elide: Text.ElideRight
                                    color: lyr.sel ? Theme.interactive : Theme.text1
                                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                                    // Modo capas: se puede llegar con el tabulador y
                                    // seleccionar con Intro/Espacio (antes solo con el ratón).
                                    activeFocusOnTab: true
                                    focusPolicy: Qt.StrongFocus
                                    Accessible.role: Accessible.ListItem
                                    Accessible.name: qsTr("Capa %1: %2").arg(lyr.modelData.num).arg(text)
                                    Accessible.selected: lyr.sel
                                    Keys.onReturnPressed: lt.clickLayer(lyr.c.id, Qt.NoModifier)
                                    Keys.onSpacePressed: lt.clickLayer(lyr.c.id, Qt.NoModifier)
                                    Keys.onLeftPressed: lt.focusPrevLayer(lyr.c.id)
                                    Keys.onRightPressed: lt.focusNextLayer(lyr.c.id)
                                    Rectangle {
                                        anchors.fill: parent
                                        visible: layerName.activeFocus
                                        color: "transparent"
                                        border { width: 2; color: Theme.interactive }
                                    }
                                    // El recorrido con flechas pide el foco de esta fila.
                                    Connections {
                                        target: lt
                                        function onFocusRequestChanged() {
                                            if (lt.focusRequest === lyr.c.id) layerName.forceActiveFocus()
                                        }
                                    }
                                    MouseArea { anchors.fill: parent; onPressed: (m) => lt.clickLayer(lyr.c.id, m.modifiers) }
                                }
                                Col {
                                    visible: !lyr.modelData.audio
                                    // Indexado por el NÚMERO del modo (currentIndex = blend),
                                    // no por el orden del menú: son los 32 de After Effects.
                                    model: [qsTr("Normal"), qsTr("Sumar"), qsTr("Multiplicar"), qsTr("Pantalla"), qsTr("Oscurecer"), qsTr("Aclarar"), qsTr("Superponer"),
                                            qsTr("Luz fuerte"), qsTr("Luz suave"), qsTr("Sobreexp."), qsTr("Subexp."), qsTr("Diferencia"), qsTr("Exclusión"),
                                            qsTr("Color oscuro"), qsTr("Color claro"), qsTr("Subexp. lin."),
                                            qsTr("Subexp. clásico"), qsTr("Sobreexp. clásico"), qsTr("Sumar lin."),
                                            qsTr("Luz lineal"), qsTr("Luz intensa"), qsTr("Luz fija"),
                                            qsTr("Mezcla fuerte"), qsTr("Dif. clásica"), qsTr("Restar"),
                                            qsTr("Dividir"), qsTr("Disolver"), qsTr("Disolver bailando"),
                                            qsTr("Tono"), qsTr("Saturación"), qsTr("Color"), qsTr("Luminancia")]
                                    currentIndex: lyr.c.blend || 0
                                    onActivated: (i) => Studio.setBlendMode(lyr.c.id, i)
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Modo de fusión")
                                }
                                Col {
                                    id: parentCol
                                    visible: !lyr.modelData.audio
                                    readonly property var others: [{ id: 0, n: qsTr("Ninguno") }].concat(lt.layers.filter(x => !x.audio).map(x => lt.refClip(x)).filter(c => c && c.id !== lyr.c.id).map(c => ({ id: c.id, n: c.kind === "text" && c.text ? c.text.text.split("\n")[0] : c.name })))
                                    model: others.map(o => o.n)
                                    currentIndex: Math.max(0, others.findIndex(o => o.id === (lyr.c.parent || 0)))
                                    onActivated: (i) => Studio.setParentClip(lyr.c.id, others[i].id)
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Padre («Seguir a»)")
                                }
                                Col {
                                    visible: !lyr.modelData.audio
                                    enabled: Project.layerAbove(lyr.c.id) > 0 || !!lyr.c.matte
                                    model: [qsTr("Sin mate"), qsTr("Alfa"), qsTr("Alfa inv."), qsTr("Luma"), qsTr("Luma inv.")]
                                    currentIndex: lyr.c.matte ? lyr.c.matte.mode : 0
                                    onActivated: (i) => Studio.setTrackMatte(lyr.c.id, i, 0)
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Mate con la capa de arriba")
                                }
                            }
                        }
                    }

                    // ── propiedades desplegadas ──
                    Repeater {
                        id: propRep
                        readonly property var list: !lyr.modelData || lyr.modelData.audio ? [] : lt.propsFor(lyr.c, lyr.modelData.track).map(x => Object.assign({ pd: lt.layerPropData(lyr.modelData.track, lyr.c, x.p), cid: lyr.c.id, locked: lyr.locked, isLayer: lyr.unified }, x))
                        model: list.length
                        delegate: Item {
                            id: prow
                            required property int index
                            readonly property var modelData: propRep.list[index] || ({ p: "", t: "", pd: null, cid: 0, locked: true, isLayer: false })
                            readonly property var pd: modelData ? modelData.pd : null
                            readonly property real value: Project.evaluate(pd, Studio.position)
                            readonly property bool keyHere: Project.keyAt(pd, Studio.position)
                            width: col.width
                            height: lt.propH
                            Rectangle { anchors.fill: parent; color: Theme.ink }
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.line }
                            // claves de esta propiedad (arrastrar = mover en el tiempo)
                            Repeater {
                                model: prow.pd ? prow.pd.keys : []
                                delegate: Rectangle {
                                    id: kd
                                    required property var modelData
                                    readonly property bool ksel: lt.isKeySel(prow.modelData.cid, prow.modelData.p, modelData[0])
                                    x: lt.leftW + lt.xOf(modelData[0]) + (ksel ? lt.keyDragDx : 0) - 5
                                    y: (lt.propH - 10) / 2
                                    width: 10; height: 10; rotation: 45
                                    color: ksel ? Theme.interactive : km.containsMouse ? Theme.text1 : (modelData[2] === 1 ? Theme.text3 : Theme.snap)
                                    border { width: ksel ? 2 : 1; color: ksel ? "white" : Theme.ink }
                                    MouseArea {
                                        id: km
                                        anchors.fill: parent; anchors.margins: -4
                                        hoverEnabled: true
                                        enabled: !prow.modelData.locked
                                        preventStealing: true
                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                        property real x0: 0
                                        property bool moved: false
                                        onPressed: (m) => {
                                            const t = kd.modelData[0]
                                            if (m.button === Qt.RightButton) {
                                                if (!kd.ksel) lt.keySel = [{ cid: prow.modelData.cid, p: prow.modelData.p, t: t }]
                                                keyMenu.mode = kd.modelData[2]; keyMenu.popup(); return
                                            }
                                            lt.clickKey(prow.modelData.cid, prow.modelData.p, t, m.modifiers)
                                            x0 = mapToItem(col, m.x, 0).x; moved = false; lt.keyDragDx = 0
                                            Studio.seek(t)
                                        }
                                        onPositionChanged: (m) => {
                                            if (!pressed || !kd.ksel) return
                                            let dx = mapToItem(col, m.x, 0).x - x0
                                            if (!moved && Math.abs(dx) < 3) return
                                            moved = true
                                            const t = kd.modelData[0]
                                            const st = lt.snapTime(t + dx / lt.pps * 1e6, [], !!(m.modifiers & Qt.ShiftModifier), [t, "playhead"])
                                            lt.keyDragDx = lt.xOf(st - t)
                                        }
                                        onReleased: (m) => {
                                            if (m.button !== Qt.LeftButton) return
                                            if (moved) lt.moveSelectedKeys(lt.keyDragDx / lt.pps * 1e6)
                                            lt.keyDragDx = 0; moved = false; lt.snapLine = -1
                                        }
                                        onCanceled: { lt.keyDragDx = 0; moved = false; lt.snapLine = -1 }
                                        onDoubleClicked: { lt.keySel = []; Studio.editKey(prow.modelData.cid, lt.kprop(prow.modelData.p), kd.modelData[0], kd.modelData[0], NaN, true) }
                                    }
                                    ToolTip.visible: km.containsMouse && !km.pressed; ToolTip.text: qsTr("Clic = elegir (⇧/⌘ varias) · arrastrar = mover · doble clic = quitar · clic derecho = curva · F9 Easy Ease")
                                }
                            }
                            // izquierda: cronómetro, nombre y valor (arrastrable como en AE)
                            Rectangle {
                                x: flick.contentX
                                z: 8
                                width: lt.leftW; height: parent.height
                                color: Theme.surface0
                                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.lineStrong }
                                RowLayout {
                                    anchors { fill: parent; leftMargin: 70; rightMargin: 10 }
                                    spacing: 6
                                    AbstractButton {
                                        implicitWidth: 18; implicitHeight: 18
                                        enabled: !prow.modelData.locked
                                        contentItem: Text { text: prow.keyHere ? "◆" : "◇"; color: prow.pd && prow.pd.keys.length ? Theme.snap : Theme.text4; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: 13 }
                                        background: null
                                        onClicked: prow.modelData.isLayer
                                            ? Studio.toggleLayerKeyframe(prow.modelData.cid, lt.kprop(prow.modelData.p))
                                            : Studio.toggleKeyframe(prow.modelData.cid, -1, lt.kprop(prow.modelData.p))
                                        ToolTip.visible: hovered; ToolTip.text: prow.keyHere ? qsTr("Quitar clave aquí") : qsTr("Poner clave en el cabezal")
                                    }
                                    Text { Layout.preferredWidth: 90; text: prow.modelData.t; color: Theme.text2; font { family: Theme.sans; pixelSize: 13 } }
                                    Text {
                                        id: valTxt
                                        Layout.fillWidth: true
                                        text: lt.uiValue(prow.modelData.p, prow.value)
                                        color: "#5fb4ff"
                                        font { family: Theme.mono; pixelSize: 13; underline: scrub.containsMouse }
                                        MouseArea {
                                            id: scrub
                                            anchors.fill: parent
                                            enabled: !prow.modelData.locked
                                            hoverEnabled: true
                                            cursorShape: Qt.SizeHorCursor
                                            preventStealing: true
                                            property real x0: 0
                                            property real v0: 0
                                            onPressed: (m) => { x0 = m.x; v0 = prow.value; Studio.beginGesture() }
                                            onPositionChanged: (m) => {
                                                if (!pressed) return
                                                const k = (m.modifiers & Qt.ShiftModifier) ? 10 : ((m.modifiers & Qt.ControlModifier) ? 0.1 : 1)
                                                const nextV = v0 + (m.x - x0) * lt.stepFor(prow.modelData.p) * k
                                                if (prow.modelData.isLayer) Studio.setLayerTransform(prow.modelData.cid, lt.kprop(prow.modelData.p), nextV)
                                                else Studio.setProperty(prow.modelData.cid, -1, lt.kprop(prow.modelData.p), nextV)
                                            }
                                            onReleased: Studio.endGesture(true)
                                            onCanceled: Studio.endGesture(true)
                                        }
                                        ToolTip.visible: scrub.containsMouse && !scrub.pressed; ToolTip.text: qsTr("Arrastrar para cambiar (⇧ ×10 · Ctrl fino)")
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // fuera del área de trabajo: atenuado
        Rectangle {
            readonly property real x0: Math.max(lt.leftW, flick.contentX + lt.leftW)
            visible: lt.hasWork && width > 0
            x: x0; y: flick.contentY + lt.headerH
            width: Math.max(0, lt.leftW + lt.xOf(lt.wS) - x0); height: flick.height - lt.headerH
            color: "black"; opacity: 0.28; z: 4
        }
        Rectangle {
            readonly property real x0: Math.max(lt.leftW + lt.xOf(lt.wE), flick.contentX + lt.leftW)
            visible: lt.hasWork && width > 0
            x: x0; y: flick.contentY + lt.headerH
            width: Math.max(0, flick.contentWidth - x0); height: flick.height - lt.headerH
            color: "black"; opacity: 0.28; z: 4
        }
        // líneas de los marcadores
        Repeater {
            model: Studio.markers || []
            delegate: Rectangle {
                required property var modelData
                visible: lt.leftW + lt.xOf(modelData.t) >= flick.contentX + lt.leftW
                x: lt.leftW + lt.xOf(modelData.t); y: flick.contentY + lt.headerH
                width: 1; height: flick.height - lt.headerH
                color: "#7fb2ff"; opacity: 0.35; z: 4
            }
        }
        // guía del imán
        Rectangle {
            visible: lt.snapLine >= 0 && (lt.leftW + lt.xOf(lt.snapLine) >= flick.contentX + lt.leftW)
            x: lt.leftW + lt.xOf(lt.snapLine); y: flick.contentY + lt.navH
            width: 1; height: flick.height - lt.navH
            color: "#ffd34d"; z: 7
        }
        // cabezal (nunca sangra dentro de la columna izquierda)
        Rectangle {
            visible: lt.leftW + lt.xOf(Studio.position) >= flick.contentX + lt.leftW
            x: lt.leftW + lt.xOf(Studio.position)
            y: flick.contentY + lt.navH
            width: 1.5; height: flick.height - lt.navH
            color: Theme.interactive
            z: 6
        }
        // tirador superior del cabezal (CTI estilo After Effects)
        Rectangle {
            id: ctiHead
            readonly property real ctiX: lt.leftW + lt.xOf(Studio.position)
            visible: ctiX >= flick.contentX + lt.leftW - 5
            x: ctiX - 6
            y: flick.contentY + lt.navH + 1
            width: 13; height: 11; radius: 2
            color: Theme.interactive
            border { width: 1; color: Theme.ink }
            z: 11
            MouseArea {
                anchors { fill: parent; margins: -3 }
                cursorShape: Qt.SplitHCursor
                preventStealing: true
                onPressed: (m) => Studio.seek(lt.usOf(mapToItem(flick.contentItem, m.x, 0).x - lt.leftW))
                onPositionChanged: (m) => {
                    if (!pressed) return
                    const rawT = lt.usOf(mapToItem(flick.contentItem, m.x, 0).x - lt.leftW)
                    Studio.seek((m.modifiers & Qt.ShiftModifier) ? lt.snapTime(rawT, [], !lt.snapping, ["playhead"]) : rawT)
                }
                onReleased: lt.snapLine = -1
            }
        }

        // Navegador de tiempo estilo After Effects (fila superior sobre el carril derecho)
        Rectangle {
            id: timeNav
            x: flick.contentX + lt.leftW
            y: flick.contentY
            z: 10
            width: Math.max(40, flick.width - lt.leftW)
            height: lt.navH
            color: Theme.ink
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.lineStrong }

            readonly property real durUs: Math.max(1000, Studio.duration)
            readonly property real visStart: Math.max(0, Math.min(0.98, lt.usOf(flick.contentX) / durUs))
            readonly property real visEnd: lt.zoom <= 1.01 ? 1.0 : Math.max(visStart + 0.02, Math.min(1.0, lt.usOf(flick.contentX + width) / durUs))

            // Franja sutil de área de trabajo en el navegador
            Rectangle {
                visible: lt.hasWork
                x: (lt.wS / timeNav.durUs) * parent.width
                width: Math.max(3, ((lt.wE - lt.wS) / timeNav.durUs) * parent.width)
                y: 2; height: 3; radius: 1.5
                color: Theme.interactive; opacity: 0.5
            }
            // Píldora del rango visible (arrastrar centro = pan, bordes = zoom, doble clic = Ajustar)
            Rectangle {
                id: navPill
                x: navMa.dragMode !== "" ? navMa.dX0 : timeNav.visStart * parent.width
                width: Math.max(16, (navMa.dragMode !== "" ? (navMa.dX1 - navMa.dX0) : (timeNav.visEnd - timeNav.visStart) * parent.width))
                y: 3; height: parent.height - 6; radius: 3
                color: navMa.containsMouse || navMa.pressed ? "#382964" : "#241b40"
                border { width: 1; color: lt.zoom > 1.01 ? Theme.accent : Theme.lineStrong }
                Rectangle { x: 2; anchors.verticalCenter: parent.verticalCenter; width: 3; height: 8; radius: 1; color: Theme.accentLight }
                Rectangle { anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter } width: 3; height: 8; radius: 1; color: Theme.accentLight }
            }
            // Tick del cabezal dentro del navegador global
            Rectangle {
                x: Math.max(0, Math.min(parent.width - 2, (Studio.position / timeNav.durUs) * parent.width))
                y: 1; width: 2; height: parent.height - 2
                color: Theme.interactive
            }
            MouseArea {
                id: navMa
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                property string dragMode: ""
                property real gx: 0
                property real s0: 0
                property real s1: 1
                property real dX0: 0
                property real dX1: 100
                cursorShape: {
                    const px = timeNav.visStart * width, pw = Math.max(16, (timeNav.visEnd - timeNav.visStart) * width)
                    if (Math.abs(mouseX - px) <= 6 || Math.abs(mouseX - (px + pw)) <= 6) return Qt.SizeHorCursor
                    return Qt.OpenHandCursor
                }
                onPressed: (m) => {
                    gx = m.x
                    s0 = timeNav.visStart * width
                    s1 = Math.max(s0 + 16, timeNav.visEnd * width)
                    dX0 = s0; dX1 = s1
                    if (Math.abs(m.x - s0) <= 7) dragMode = "left"
                    else if (Math.abs(m.x - s1) <= 7) dragMode = "right"
                    else if (m.x >= s0 && m.x <= s1) dragMode = "pan"
                    else {
                        const span = s1 - s0
                        dX0 = Math.max(0, Math.min(width - span, m.x - span / 2))
                        dX1 = dX0 + span
                        dragMode = "pan"
                        flick.contentX = Math.max(0, Math.min(Math.max(0, flick.contentWidth - flick.width), lt.xOf((dX0 / width) * timeNav.durUs)))
                    }
                }
                onPositionChanged: (m) => {
                    if (!pressed || dragMode === "") return
                    const dx = m.x - gx
                    if (dragMode === "pan") {
                        const span = s1 - s0
                        dX0 = Math.max(0, Math.min(width - span, s0 + dx))
                        dX1 = dX0 + span
                        flick.contentX = Math.max(0, Math.min(Math.max(0, flick.contentWidth - flick.width), lt.xOf((dX0 / width) * timeNav.durUs)))
                    } else if (dragMode === "left") {
                        dX0 = Math.max(0, Math.min(s1 - 16, s0 + dx))
                        dX1 = s1
                        const newZoom = Math.max(1.0, Math.min(64.0, width / Math.max(16, dX1 - dX0)))
                        lt.zoomRequested(newZoom <= 1.02 ? 1.0 : newZoom)
                        Qt.callLater(() => {
                            flick.contentX = Math.max(0, Math.min(Math.max(0, flick.contentWidth - flick.width), lt.xOf((dX0 / width) * timeNav.durUs)))
                        })
                    } else if (dragMode === "right") {
                        dX0 = s0
                        dX1 = Math.min(width, Math.max(s0 + 16, s1 + dx))
                        const newZoom = Math.max(1.0, Math.min(64.0, width / Math.max(16, dX1 - dX0)))
                        lt.zoomRequested(newZoom <= 1.02 ? 1.0 : newZoom)
                        Qt.callLater(() => {
                            flick.contentX = Math.max(0, Math.min(Math.max(0, flick.contentWidth - flick.width), lt.xOf((dX0 / width) * timeNav.durUs)))
                        })
                    }
                }
                onReleased: dragMode = ""
                onCanceled: dragMode = ""
                onDoubleClicked: { lt.zoomRequested(1.0); lt.resetScroll() }
                ToolTip.visible: containsMouse && !pressed
                ToolTip.text: qsTr("Navegador de tiempo · Arrastra los bordes para zoom · Doble clic = Ajustar")
            }
        }

        // regla (fija debajo del navegador)
        TimelineRuler {
            id: ruler
            y: flick.contentY + lt.navH
            z: 6
            width: flick.contentWidth; height: lt.rulerH
            color: Theme.surface1
            lineColor: Theme.lineStrong
            pps: lt.pps
            leftW: lt.leftW
            rulerH: lt.rulerH
            timeFormat: "tc"
            MouseArea {
                x: lt.leftW; width: parent.width - lt.leftW; height: parent.height
                preventStealing: true
                onPressed: (m) => Studio.seek(lt.usOf(m.x))
                onPositionChanged: (m) => { if (pressed) Studio.seek((m.modifiers & Qt.ShiftModifier) ? lt.snapTime(lt.usOf(m.x), [], !lt.snapping, ["playhead"]) : lt.usOf(m.x)) }   // ⇧ = ajustar, como en AE
                onReleased: lt.snapLine = -1
            }
            // área de trabajo: arrastrar los extremos o el centro; doble clic = toda la composición
            Rectangle {
                id: workBar
                property real dS: lt.wS
                property real dE: lt.wE
                x: lt.leftW + lt.xOf(wa.pressed ? dS : lt.wS)
                width: Math.max(6, lt.xOf((wa.pressed ? dE : lt.wE) - (wa.pressed ? dS : lt.wS)))
                y: lt.rulerH - 10; height: 7; radius: 3
                color: lt.hasWork ? Theme.interactive : Theme.text4
                opacity: lt.hasWork ? 0.7 : 0.35
                Rectangle { width: 3; height: parent.height + 4; y: -2; radius: 1; color: Theme.text1 }
                Rectangle { anchors.right: parent.right; width: 3; height: parent.height + 4; y: -2; radius: 1; color: Theme.text1 }
                MouseArea {
                    id: wa
                    anchors { fill: parent; topMargin: -4; bottomMargin: -3; leftMargin: -4; rightMargin: -4 }
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: mode === "" ? (mouseX < 8 || mouseX > width - 8 ? Qt.SizeHorCursor : Qt.OpenHandCursor) : Qt.ClosedHandCursor
                    property string mode: ""
                    property real gx: 0
                    onPressed: (m) => {
                        gx = mapToItem(ruler, m.x, 0).x
                        workBar.dS = lt.wS; workBar.dE = lt.wE
                        mode = m.x < 8 ? "left" : (m.x > width - 8 ? "right" : "move")
                    }
                    onPositionChanged: (m) => {
                        if (!pressed) return
                        const dt = (mapToItem(ruler, m.x, 0).x - gx) / lt.pps * 1e6
                        const inv = !!(m.modifiers & Qt.ShiftModifier)
                        if (mode === "left") workBar.dS = Math.max(0, Math.min(lt.wE - lt.frameUs, lt.snapTime(lt.wS + dt, [], inv, [lt.wS])))
                        else if (mode === "right") workBar.dE = Math.min(Studio.duration, Math.max(lt.wS + lt.frameUs, lt.snapTime(lt.wE + dt, [], inv, [lt.wE])))
                        else {
                            const len = lt.wE - lt.wS
                            let d = lt.snapDelta([lt.wS, lt.wE], dt, [], inv, [lt.wS, lt.wE])
                            d = Math.max(-lt.wS, Math.min(Studio.duration - lt.wE, d))
                            workBar.dS = lt.wS + d; workBar.dE = workBar.dS + len
                        }
                    }
                    onReleased: { if (mode !== "") lt.setWork(workBar.dS, workBar.dE); mode = ""; lt.snapLine = -1 }
                    onDoubleClicked: Studio.setWorkArea(0, 0)
                }
                ToolTip.visible: wa.containsMouse && !wa.pressed
                ToolTip.text: qsTr("Área de trabajo %1 – %2 · B/N en el cabezal · doble clic = toda").arg(Studio.timecode(lt.wS)).arg(Studio.timecode(lt.wE))
            }
            // marcadores de la composición
            Repeater {
                model: Studio.markers || []
                delegate: Item {
                    id: mk
                    required property var modelData
                    required property int index
                    property real dragT: modelData.t
                    x: lt.leftW + lt.xOf(mma.pressed ? dragT : modelData.t)
                    y: 14
                    Rectangle {
                        x: -5; width: 10; height: 9; radius: 2
                        color: mma.containsMouse || mma.pressed ? Theme.text1 : "#7fb2ff"
                        Rectangle { anchors.horizontalCenter: parent.horizontalCenter; y: 6; width: 6; height: 6; rotation: 45; color: parent.color }
                    }
                    Text {
                        x: 8; y: -2
                        text: mk.modelData.name || ""
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: 12 }
                    }
                    MouseArea {
                        id: mma
                        x: -7; y: -2; width: 14; height: 16
                        hoverEnabled: true
                        preventStealing: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        property real gx: 0
                        property bool moved: false
                        onPressed: (m) => {
                            if (m.button === Qt.RightButton) { markerMenu.idx = mk.index; markerMenu.popup(); return }
                            gx = mapToItem(ruler, m.x, 0).x; moved = false; mk.dragT = mk.modelData.t
                        }
                        onPositionChanged: (m) => {
                            if (!pressed) return
                            const dx = mapToItem(ruler, m.x, 0).x - gx
                            if (!moved && Math.abs(dx) < 3) return
                            moved = true
                            mk.dragT = Math.max(0, lt.snapTime(mk.modelData.t + dx / lt.pps * 1e6, [], !!(m.modifiers & Qt.ShiftModifier), [mk.modelData.t]))
                        }
                        onReleased: (m) => {
                            if (m.button !== Qt.LeftButton) return
                            if (moved) lt.editMarker(mk.index, mk.dragT); else Studio.seek(mk.modelData.t)
                            moved = false; lt.snapLine = -1
                        }
                        onDoubleClicked: markerName.openFor(mk.index)
                    }
                    ToolTip.visible: mma.containsMouse && !mma.pressed
                    ToolTip.text: (mk.modelData.name ? mk.modelData.name + " · " : "") + Studio.timecode(mk.modelData.t) + qsTr(" · doble clic = nombre · clic derecho = quitar")
                }
            }
            // esquina superior izquierda (siempre fija encima de la regla y el navegador, z: 12)
        }
        Rectangle {
            x: flick.contentX
            y: flick.contentY
            z: 12
            width: lt.leftW; height: lt.headerH
            color: Theme.surface1
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.lineStrong }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.lineStrong }
            ColumnLayout {
                anchors { fill: parent; leftMargin: 8; rightMargin: 6; topMargin: 4; bottomMargin: 3 }
                spacing: 2
                // Fila superior: código de tiempo en vivo + duración de la composición
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: Studio.timecode(Studio.position)
                        color: Theme.interactive
                        font { family: Theme.mono; pixelSize: 13; weight: Font.Bold }
                    }
                    Text {
                        text: "/ " + Studio.timecode(Studio.duration)
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: 12 }
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        visible: lt.selIds.length > 1
                        text: qsTr("%1 elegidas").arg(lt.selIds.length)
                        color: Theme.accentLight
                        font { family: Theme.sans; pixelSize: 12; weight: Font.Bold }
                    }
                }
                // Fila inferior: cabeceras alineadas con los controles de cada capa
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text { Layout.preferredWidth: 86; text: "◉  ●  🔒  ▸"; color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                    Text { Layout.preferredWidth: 24; horizontalAlignment: Text.AlignHCenter; text: "#"; color: Theme.text3; font { family: Theme.mono; pixelSize: 12 } }
                    Text { Layout.fillWidth: true; text: qsTr("Nombre de capa"); elide: Text.ElideRight; color: Theme.text2; font { family: Theme.sans; pixelSize: 12; weight: Font.DemiBold } }
                    Text { Layout.preferredWidth: 72; horizontalAlignment: Text.AlignHCenter; text: qsTr("Fusión"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                    Text { Layout.preferredWidth: 72; horizontalAlignment: Text.AlignHCenter; text: qsTr("Padre"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                    Text { Layout.preferredWidth: 72; horizontalAlignment: Text.AlignHCenter; text: qsTr("Mate"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } }
                }
            }
        }
    }

    // menú de una clave: curva de interpolación (para todas las elegidas)
    Menu {
        id: keyMenu
        property int mode: 0
        Repeater {
            model: [qsTr("Lineal"), qsTr("Mantener"), qsTr("Easy Ease (F9)"), qsTr("Acelerar"), qsTr("Frenar"), qsTr("Pasarse"), qsTr("Muelle"), qsTr("Rebote")]
            MenuItem {
                required property string modelData
                required property int index
                text: modelData
                checkable: true
                checked: keyMenu.mode === index
                onTriggered: { checked = Qt.binding(() => keyMenu.mode === index); lt.interpKeys(lt.keySel, index) }
            }
        }
        MenuSeparator {}
        MenuItem { text: lt.keySel.length > 1 ? qsTr("Quitar %1 claves").arg(lt.keySel.length) : qsTr("Quitar clave"); onTriggered: lt.removeSelectedKeys() }
    }
    Menu {
        id: markerMenu
        property int idx: -1
        MenuItem { text: qsTr("Ir al marcador"); onTriggered: { const m = Studio.markers[markerMenu.idx]; if (m) Studio.seek(m.t) } }
        MenuItem { text: qsTr("Nombre…"); onTriggered: markerName.openFor(markerMenu.idx) }
        MenuItem { text: qsTr("Área de trabajo hasta el siguiente"); onTriggered: {
            const ms = (Studio.markers || []).map(x => x.t).sort((a, b) => a - b); const m = Studio.markers[markerMenu.idx]
            if (!m) return
            const nx = ms.find(t => t > m.t + 1)
            lt.setWork(m.t, nx !== undefined ? nx : Studio.duration)
        } }
        MenuSeparator {}
        MenuItem { text: qsTr("Quitar"); onTriggered: lt.editMarker(markerMenu.idx, null) }
        MenuItem { text: qsTr("Quitar todos"); onTriggered: Studio.setMarkers([]) }
    }
    Popup {
        id: markerName
        property int idx: -1
        function openFor(i) {
            const m = Studio.markers[i]; if (!m) return
            idx = i; nameField.text = m.name || ""
            x = Math.min(lt.width - 240, Math.max(8, lt.leftW + lt.xOf(m.t) - flick.contentX - 110)); y = lt.headerH + 4
            open(); nameField.forceActiveFocus(); nameField.selectAll()
        }
        width: 220; padding: 8
        background: Rectangle { radius: 6; color: Theme.surface2; border.color: Theme.lineStrong }
        contentItem: TextField {
            id: nameField
            placeholderText: qsTr("Nombre del marcador")
            color: Theme.text1
            font { family: Theme.sans; pixelSize: 13 }
            background: Rectangle { radius: 4; color: Theme.ink; border.color: Theme.interactive }
            onAccepted: { const m = Studio.markers[markerName.idx]; if (m) lt.editMarker(markerName.idx, m.t, text.trim()); markerName.close() }
            Keys.onEscapePressed: markerName.close()
        }
    }
}
