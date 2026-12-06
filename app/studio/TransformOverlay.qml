import QtQuick
import DeathcoreStudio

// Manijas en el visor (After Effects): caja de la capa seleccionada, punto de
// anclaje (cruz), giro (círculo sobre el borde), escala por las esquinas y la
// trayectoria de movimiento con sus claves arrastrables. Todo se calcula con
// la misma matemática que el motor (Clip::buildTransform + transform_world.h):
//   local = [L | t + a − L·a],  L = A⁻¹·R·A·S (giro en píxeles reales)      mundo = mundo(padre) · parentInv · local
// Clic sobre una capa = seleccionarla. Cada arrastre = un paso de deshacer.
Item {
    id: ov
    property int clipId: 0
    property rect frame: Qt.rect(0, 0, 0, 0)          // lienzo dentro del visor (px)
    signal selectRequested(int id)
    signal editTextRequested(int id)
    signal emptyClicked()

    readonly property real cw: Math.max(1, Studio.frameWidth)
    readonly property real ch: Math.max(1, Studio.frameHeight)
    readonly property real t: Studio.position
    readonly property var info: { Studio.tracks; return ov.clipId > 0 ? Project.find(ov.clipId) : null }
    readonly property var clip: info ? info.clip : null
    readonly property bool active: !!clip && clip.kind !== "audio" && !info.track.isAudio
                                   && t >= clip.start && t < clip.start + clip.duration && frame.width > 0

    // En la vista de CAPAS, la capa es la pista: si la pista del clip tiene
    // más de un clip, el transform se aplica a TODOS (la capa se anima como
    // una unidad). En la vista de pistas, cada clip se mueve por su cuenta.
    readonly property bool layerEdit: Studio.layerMode && !!info && !info.track.isAudio
                                      && (info.track.clips || []).length > 1
    // Poner una propiedad: en el clip o en la capa entera.
    function setProp(prop, value) {
        if (layerEdit) Studio.setLayerTransform(ov.clipId, prop, value)
        else Studio.setProperty(ov.clipId, -1, prop, value)
    }

    // ── matemática (idéntica al motor) ─────────────────────────────────
    function ev(p, at) { return Project.evaluate(p, at) }
    function local(c, at) {
        const sx = ev(c.props.scale_x, at), sy = ev(c.props.scale_y, at), r = ev(c.props.rotation, at)
        const co = Math.cos(r), si = Math.sin(r)
        const k = ch / cw                    // giro en píxeles reales (como el motor)
        const m = { a: sx * co, b: sx * si / k, c: -sy * si * k, d: sy * co, tx: ev(c.props.pos_x, at), ty: ev(c.props.pos_y, at) }
        const ax = c.props.anchor_x ? ev(c.props.anchor_x, at) : 0, ay = c.props.anchor_y ? ev(c.props.anchor_y, at) : 0
        m.tx += ax - (m.a * ax + m.c * ay)
        m.ty += ay - (m.b * ax + m.d * ay)
        return m
    }
    function mul(x, y) {
        return { a: x.a * y.a + x.c * y.b, b: x.b * y.a + x.d * y.b,
                 c: x.a * y.c + x.c * y.d, d: x.b * y.c + x.d * y.d,
                 tx: x.a * y.tx + x.c * y.ty + x.tx, ty: x.b * y.tx + x.d * y.ty + x.ty }
    }
    function inv(x) {
        const det = x.a * x.d - x.c * x.b
        if (Math.abs(det) < 1e-9) return { a: 1, b: 0, c: 0, d: 1, tx: 0, ty: 0 }
        const r = { a: x.d / det, b: -x.b / det, c: -x.c / det, d: x.a / det, tx: 0, ty: 0 }
        r.tx = -(r.a * x.tx + r.c * x.ty); r.ty = -(r.b * x.tx + r.d * x.ty)
        return r
    }
    // lo que el padre (y su cadena) le aplica a esta capa
    function parentPart(c, at, depth) {
        if (!c.parent || (depth || 0) >= 8) return { a: 1, b: 0, c: 0, d: 1, tx: 0, ty: 0 }
        const p = Project.find(c.parent)
        if (!p) return { a: 1, b: 0, c: 0, d: 1, tx: 0, ty: 0 }
        const pi = c.parentInv || [1, 0, 0, 1, 0, 0]
        return mul(world(p.clip, at, (depth || 0) + 1), { a: pi[0], b: pi[1], c: pi[2], d: pi[3], tx: pi[4], ty: pi[5] })
    }
    function world(c, at, depth) { return mul(parentPart(c, at, depth), local(c, at)) }
    function apply(m, x, y) { return { x: m.a * x + m.c * y + m.tx, y: m.b * x + m.d * y + m.ty } }
    // contenido encajado (contain) en NDC
    function fit(c) {
        const sw = c.srcW > 0 ? c.srcW : cw, sh = c.srcH > 0 ? c.srcH : ch
        const s = Math.min(cw / sw, ch / sh)
        return { x: s * sw / cw, y: s * sh / ch }
    }
    function toPx(p) { return Qt.point(frame.x + (p.x + 1) / 2 * frame.width, frame.y + (p.y + 1) / 2 * frame.height) }
    function toNdc(px, py) { return { x: (px - frame.x) / frame.width * 2 - 1, y: (py - frame.y) / frame.height * 2 - 1 } }

    // caja del contenido: la del texto o la forma si se conoce; si no, el cuadro encajado
    // En la vista de CAPAS, la capa es la pista: su caja es la UNIÓN de las
    // cajas de todos sus clips (así se ve y se maneja como una sola cosa).
    readonly property bool layerView: Studio.layerMode && !!info && !info.track.isAudio
                                       && (info.track.clips || []).length > 1
    function layerBox() {
        let x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9
        for (const c of (info.track.clips || [])) {
            const b = clipBox(c)
            x0 = Math.min(x0, b[0]); y0 = Math.min(y0, b[1])
            x1 = Math.max(x1, b[2]); y1 = Math.max(y1, b[3])
        }
        return (x1 < x0) ? [0, 0, 0, 0] : [x0, y0, x1, y1]
    }
    // La caja de un clip (la del texto o la forma si se conoce; si no, el
    // cuadro encajado).
    function clipBox(c) {
        if (c.contentRect && c.contentRect.length === 4) return c.contentRect
        const f = fit(c)
        return [-f.x, -f.y, f.x, f.y]
    }
    function box4(c) {
        if (layerView) return layerBox()
        return clipBox(c)
    }
    function corners(c, at) {
        const b = box4(c), m = world(c, at)
        return [apply(m, b[0], b[1]), apply(m, b[2], b[1]), apply(m, b[2], b[3]), apply(m, b[0], b[3])].map(toPx)
    }
    function anchorPx(c, at) {
        const ax = c.props.anchor_x ? ev(c.props.anchor_x, at) : 0, ay = c.props.anchor_y ? ev(c.props.anchor_y, at) : 0
        return toPx(apply(world(c, at), ax, ay))
    }
    function inside(pts, x, y) {
        let s = 0
        for (let i = 0; i < 4; ++i) {
            const a = pts[i], b = pts[(i + 1) % 4]
            const cr = (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x)
            if (cr !== 0) { if (s === 0) s = Math.sign(cr); else if (Math.sign(cr) !== s) return false }
        }
        return true
    }
    // capa visible más arriba bajo el puntero (Studio.tracks va de abajo V1 hacia arriba)
    function hit(x, y) {
        const tracks = Studio.tracks || []
        for (let ti = tracks.length - 1; ti >= 0; --ti) {
            const tr = tracks[ti]
            if (tr.isAudio) continue
            const clips = tr.clips || []
            for (let ci = clips.length - 1; ci >= 0; --ci) {
                const c = clips[ci]
                if (c.hidden || t < c.start || t >= c.start + c.duration) continue
                if (inside(corners(c, t), x, y)) return c.id
            }
        }
        return 0
    }
    // ── Máscaras vectoriales: su camino, editable en el lienzo ──────
    property int maskIndex: 0                     // cuál se está editando ✓
    readonly property var mask: clip && clip.masks && clip.masks.length > maskIndex ? clip.masks[maskIndex] : null
    readonly property bool maskActive: active && mask !== null
    // Un punto de la máscara, en el visor: el camino está en el espacio de
    // la capa (píxeles del lienzo, con el origen en el centro ✓) y la
    // transformación de la capa lo lleva al sitio ✓.
    function maskPointPx(i) {
        const p = mask.path[i]
        if (!p) return Qt.point(0, 0)
        const m = world(clip, t)
        const ndc = apply(m, p.x / (cw / 2), p.y / (ch / 2))
        return toPx(ndc)
    }
    // Del visor al espacio de la capa (para arrastrar ✓).
    function pxToMask(x, y) {
        const ndc = toNdc(x, y)
        const m = inv(world(clip, t))
        const p = apply(m, ndc.x, ndc.y)
        return { x: p.x * (cw / 2), y: p.y * (ch / 2) }
    }
    // El punto de la máscara que se está editando (con sus tangentes ✓).
    property int maskPointSel: -1
    // La punta de una tangente, en el visor ✓ (las tangentes son relativas
    // al punto ✓).
    function maskTangentPx(i, which) {
        const p = mask && mask.path ? mask.path[i] : null
        if (!p) return Qt.point(0, 0)
        const m = world(clip, t)
        const dx = which === "in" ? p.inX : p.outX
        const dy = which === "in" ? p.inY : p.outY
        const ndc = apply(m, (p.x + dx) / (cw / 2), (p.y + dy) / (ch / 2))
        return toPx(ndc)
    }
    // ── Camino de una forma o de un título: sus puntos, en el lienzo ──
    // Las coordenadas viven en fracciones del lado corto del lienzo, con el
    // origen en el centro (el mismo espacio para las dos ✓).
    // La forma que se EDITA: la PARTE elegida del grupo (o la principal ✓).
    // La elección vive en el propio estilo (partIndex ✓), así que el lienzo, el
    // panel y la IA van por la misma referencia ✓ — y el camino que se edita
    // aquí es el de esa parte ✓.
    readonly property var shapeParts: (!!clip && !!clip.shape && clip.shape.parts) ? clip.shape.parts : []
    readonly property int shapePartIndex: (!!clip && !!clip.shape && clip.shape.partIndex !== undefined) ? clip.shape.partIndex : -1
    readonly property var shapeEdited: (shapePartIndex >= 0 && shapePartIndex < shapeParts.length)
                                      ? shapeParts[shapePartIndex]
                                      : (!!clip ? clip.shape : null)
    readonly property bool shapePathActive: active && !!clip && clip.kind === "shape" && !!shapeEdited
                                            && shapeEdited.type === "path" && !!shapeEdited.path && shapeEdited.path.length >= 2
    readonly property bool textPathActive: active && !!clip && clip.kind === "text" && !!clip.text
                                           && !!clip.text.onPath && !!clip.text.path && clip.text.path.length >= 2
    readonly property bool freePathActive: shapePathActive || textPathActive
    readonly property var freePath: textPathActive ? clip.text.path : shapePathActive ? shapeEdited.path : null
    readonly property real shapeUnit: Math.max(1, Math.min(cw, ch))
    function freePointPx(i) {
        const p = freePath ? freePath[i] : null
        if (!p) return Qt.point(0, 0)
        const m = world(clip, t), u = shapeUnit
        const ndc = apply(m, p.x * u / (cw / 2), p.y * u / (ch / 2))
        return toPx(ndc)
    }
    function pxToFreePath(x, y) {
        const ndc = toNdc(x, y)
        const m = inv(world(clip, t))
        const p = apply(m, ndc.x, ndc.y)
        const u = shapeUnit
        return { x: p.x * (cw / 2) / u, y: p.y * (ch / 2) / u }
    }
    property int freePointSel: -1
    function freeTangentPx(i, which) {
        const p = freePath ? freePath[i] : null
        if (!p) return Qt.point(0, 0)
        const m = world(clip, t)
        const dx = which === "in" ? p.inX : p.outX
        const dy = which === "in" ? p.inY : p.outY
        const u = shapeUnit
        const ndc = apply(m, (p.x + dx) * u / (cw / 2), (p.y + dy) * u / (ch / 2))
        return toPx(ndc)
    }
    // Los gestos van al camino que toque (forma o título): el lienzo es el mismo.
    function freePathAdd(x, y) { if (textPathActive) Studio.addTextPathPoint(ov.clipId, x, y); else Studio.addShapePoint(ov.clipId, x, y) }
    function freePathMove(i, x, y) { if (textPathActive) Studio.editTextPathPoint(ov.clipId, i, x, y); else Studio.editShapePoint(ov.clipId, i, x, y) }
    function freePathTangent(i, isIn, x, y, sym) {
        if (textPathActive) Studio.editTextPathTangent(ov.clipId, i, isIn, x, y, sym)
        else Studio.editShapeTangent(ov.clipId, i, isIn, x, y, sym)
    }
    function freePathRemove(i) { if (textPathActive) Studio.removeTextPathPoint(ov.clipId, i); else Studio.removeShapePoint(ov.clipId, i) }
    readonly property bool posAnimated: !!clip && (Project.animated(clip.props.pos_x) || Project.animated(clip.props.pos_y))
    // trayectoria del punto de anclaje entre la primera y la última clave
    function pathPoints() {
        if (!active || !posAnimated) return []
        const ks = clip.props.pos_x.keys.concat(clip.props.pos_y.keys).map(k => k[0]).filter(k => k > 0)
        if (ks.length < 2) return []
        const a = Math.max(clip.start, Math.min(...ks)), b = Math.min(clip.start + clip.duration, Math.max(...ks))
        const n = Math.min(240, Math.max(8, Math.round((b - a) / 33333)))
        const pts = []
        for (let i = 0; i <= n; ++i) pts.push(anchorPx(clip, a + (b - a) * i / n))
        return pts
    }
    function pathKeys() {
        if (!active || !posAnimated) return []
        const set = {}
        for (const k of clip.props.pos_x.keys.concat(clip.props.pos_y.keys)) if (k[0] > 0) set[k[0]] = true
        return Object.keys(set).map(Number).sort((x, y) => x - y)
    }

    // ── dibujo ─────────────────────────────────────────────────────────
    readonly property var box: active ? corners(clip, t) : []
    readonly property point anc: active ? anchorPx(clip, t) : Qt.point(0, 0)
    readonly property var path: { Studio.tracks; return pathPoints() }
    readonly property var keyTimes: { Studio.tracks; return pathKeys() }
    // posición del círculo de giro: sobre el centro del borde superior, hacia fuera
    readonly property point rotPt: {
        if (box.length < 4) return Qt.point(0, 0)
        const mx = (box[0].x + box[1].x) / 2, my = (box[0].y + box[1].y) / 2
        const cx = (box[0].x + box[2].x) / 2, cy = (box[0].y + box[2].y) / 2
        const dx = mx - cx, dy = my - cy, len = Math.max(1, Math.hypot(dx, dy))
        return Qt.point(mx + dx / len * 26, my + dy / len * 26)
    }

    Canvas {
        id: cv
        anchors.fill: parent
        visible: ov.active
        onPaint: {
            const g = getContext("2d")
            g.reset()
            if (!ov.active || ov.box.length < 4) return
            // trayectoria
            if (ov.path.length > 1) {
                g.strokeStyle = "rgba(185,160,255,0.85)"
                g.lineWidth = 1.5
                g.setLineDash([4, 3])
                g.beginPath()
                g.moveTo(ov.path[0].x, ov.path[0].y)
                for (let i = 1; i < ov.path.length; ++i) g.lineTo(ov.path[i].x, ov.path[i].y)
                g.stroke()
                g.setLineDash([])
                // marcas de fotograma (densidad = velocidad)
                g.fillStyle = "rgba(185,160,255,0.55)"
                for (let i = 0; i < ov.path.length; i += 2) { g.beginPath(); g.arc(ov.path[i].x, ov.path[i].y, 1.2, 0, 2 * Math.PI); g.fill() }
            }
            // caja
            g.strokeStyle = "#34e5a0"
            g.lineWidth = 1.5
            g.beginPath()
            g.moveTo(ov.box[0].x, ov.box[0].y)
            for (let i = 1; i < 4; ++i) g.lineTo(ov.box[i].x, ov.box[i].y)
            g.closePath()
            g.stroke()
            // brazo hacia el círculo de giro
            const mx = (ov.box[0].x + ov.box[1].x) / 2, my = (ov.box[0].y + ov.box[1].y) / 2
            g.beginPath(); g.moveTo(mx, my); g.lineTo(ov.rotPt.x, ov.rotPt.y); g.stroke()
        }
        Connections {
            target: ov
            function onBoxChanged() { cv.requestPaint() }
            function onPathChanged() { cv.requestPaint() }
            function onRotPtChanged() { cv.requestPaint() }
            function onActiveChanged() { cv.requestPaint() }
        }
    }

    // ── interacción ────────────────────────────────────────────────────
    property var drag: null
    property bool maskDragging: false
    function startDrag(mode, x, y) {
        Studio.beginGesture()
        const c = clip
        drag = { mode: mode, x0: x, y0: y,
                 px: ev(c.props.pos_x, t), py: ev(c.props.pos_y, t),
                 scale: ev(c.props.scale_x, t), rot: ev(c.props.rotation, t),
                 anc: Qt.point(anc.x, anc.y),
                 parentInv: inv(parentPart(c, t)), worldInv: inv(world(c, t)) }
    }
    function moveDrag(x, y) {
        if (!drag) return
        const d = drag
        if (d.mode === "move") {
            // desplazamiento en el lienzo → en el espacio del padre
            const a = toNdc(d.x0, d.y0), b = toNdc(x, y)
            const dx = b.x - a.x, dy = b.y - a.y
            const lx = d.parentInv.a * dx + d.parentInv.c * dy, ly = d.parentInv.b * dx + d.parentInv.d * dy
            ov.setProp("pos_x", d.px + lx)
            ov.setProp("pos_y", d.py + ly)
        } else if (d.mode === "anchor") {
            // el punto del contenido bajo el puntero pasa a ser el pivote (la capa no se mueve)
            const p = apply(d.worldInv, toNdc(x, y).x, toNdc(x, y).y)
            ov.setProp("anchor_x", Math.max(-1.5, Math.min(1.5, p.x)))
            ov.setProp("anchor_y", Math.max(-1.5, Math.min(1.5, p.y)))
        } else if (d.mode === "rotate") {
            const a0 = Math.atan2(d.y0 - d.anc.y, d.x0 - d.anc.x), a1 = Math.atan2(y - d.anc.y, x - d.anc.x)
            let deg = (d.rot + (a1 - a0)) * 180 / Math.PI
            if (shiftHeld) deg = Math.round(deg / 15) * 15
            ov.setProp("rotation", deg * Math.PI / 180)
        } else if (d.mode === "scale") {
            const r0 = Math.max(1, Math.hypot(d.x0 - d.anc.x, d.y0 - d.anc.y)), r1 = Math.hypot(x - d.anc.x, y - d.anc.y)
            ov.setProp("scale", Math.max(0.01, d.scale * r1 / r0))
        } else if (d.mode === "key") {
            // mover una clave de la trayectoria: misma conversión que mover la capa
            const a = toNdc(d.x0, d.y0), b = toNdc(x, y)
            const dx = b.x - a.x, dy = b.y - a.y
            const lx = d.parentInv.a * dx + d.parentInv.c * dy, ly = d.parentInv.b * dx + d.parentInv.d * dy
            Studio.setKeyAt(clipId, -1, "pos_x", d.keyT, d.kx + lx, d.kmode)
            Studio.setKeyAt(clipId, -1, "pos_y", d.keyT, d.ky + ly, d.kmode)
        }
    }
    function endDrag() { if (drag) { Studio.endGesture(true); drag = null } }
    property bool shiftHeld: false

    // claves de la trayectoria
    Repeater {
        model: ov.active ? ov.keyTimes.length : 0      // por cuenta: mover la clave republica sin matar el arrastre
        Rectangle {
            required property int index
            readonly property real modelData: ov.keyTimes[index] !== undefined ? ov.keyTimes[index] : 0
            readonly property point p: ov.anchorPx(ov.clip, modelData)
            readonly property bool here: Math.abs(modelData - ov.t) < 1500
            x: p.x - 5; y: p.y - 5; width: 10; height: 10; rotation: 45
            color: here ? "#b9a0ff" : Theme.ink
            border { width: 1.5; color: "#b9a0ff" }
            MouseArea {
                anchors.fill: parent; anchors.margins: -4
                cursorShape: Qt.SizeAllCursor
                onPressed: (m) => {
                    const g = mapToItem(ov, m.x, m.y)
                    ov.startDrag("key", g.x, g.y)
                    const k = parent.modelData
                    ov.drag.keyT = k
                    ov.drag.kx = Project.evaluate(ov.clip.props.pos_x, k)
                    ov.drag.ky = Project.evaluate(ov.clip.props.pos_y, k)
                    // keyAt solo dice si HAY clave (bool): la curva se lee de la clave misma
                    const kk = ov.clip.props.pos_x.keys.find(q => Math.abs(q[0] - k) <= 1000)
                    ov.drag.kmode = kk ? kk[2] : 2
                }
                onPositionChanged: (m) => { const g = mapToItem(ov, m.x, m.y); ov.moveDrag(g.x, g.y) }
                onReleased: ov.endDrag()
                onCanceled: ov.endDrag()
                onDoubleClicked: Studio.seek(parent.modelData)
            }
        }
    }

    // fondo: clic para seleccionar, arrastre dentro de la caja = mover
    MouseArea {
        id: bg
        anchors.fill: parent
        z: -1
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        cursorShape: ov.active && ov.box.length === 4 && ov.inside(ov.box, mouseX, mouseY) ? Qt.SizeAllCursor : Qt.ArrowCursor
        property bool moved: false
        onPressed: (m) => {
            ov.shiftHeld = !!(m.modifiers & Qt.ShiftModifier)
            moved = false
            const id = ov.hit(m.x, m.y)
            if (ov.active && ov.inside(ov.box, m.x, m.y)) { ov.startDrag("move", m.x, m.y); return }
            if (id > 0 && id !== ov.clipId) {
                ov.selectRequested(id)
                Qt.callLater(() => { if (ov.active && bg.pressed) ov.startDrag("move", m.x, m.y) })
            }
        }
        onPositionChanged: (m) => { ov.shiftHeld = !!(m.modifiers & Qt.ShiftModifier); if (pressed && ov.drag) { moved = true; ov.moveDrag(m.x, m.y) } }
        onReleased: (m) => {
            const wasDrag = !!ov.drag
            ov.endDrag()
            if (!moved && !wasDrag && ov.hit(m.x, m.y) === 0) ov.emptyClicked()
        }
        onDoubleClicked: (m) => {
            const id = ov.hit(m.x, m.y)
            const f = id > 0 ? Project.find(id) : null
            if (f && f.clip.kind === "text") ov.editTextRequested(id)
        }
    }

    // esquinas: escala uniforme alrededor del anclaje
    Repeater {
        model: ov.active && ov.box.length === 4 ? 4 : 0
        Rectangle {
            required property int index
            readonly property point p: ov.box[index]
            x: p.x - 5; y: p.y - 5; width: 10; height: 10; radius: 2
            color: Theme.text1
            border { width: 1; color: Theme.ink }
            MouseArea {
                anchors.fill: parent; anchors.margins: -4
                cursorShape: index % 2 === 0 ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                onPressed: (m) => { const g = mapToItem(ov, m.x, m.y); ov.startDrag("scale", g.x, g.y) }
                onPositionChanged: (m) => { const g = mapToItem(ov, m.x, m.y); ov.moveDrag(g.x, g.y) }
                onReleased: ov.endDrag()
            }
        }
    }
    // ── La máscara: su camino y sus puntos (arrastrables ✓) ─────────
    Canvas {
        id: maskCanvas
        visible: ov.maskActive
        anchors.fill: parent
        z: 3
        MouseArea {
            anchors.fill: parent
            z: 3
            acceptedButtons: Qt.LeftButton
            // El plumín: con ⌥ se añade un punto a la máscara ✓ (como el
            // plumín de After Effects ✓).
            property bool penActive: false
            property real penX: 0
            property real penY: 0
            onPressed: (m) => {
                if (!ov.maskActive) return
                if (!(m.modifiers & Qt.AltModifier)) return
                const g = mapToItem(ov, m.x, m.y)
                const q = ov.pxToMask(g.x, g.y)
                // El punto nuevo nace donde se ha hecho clic ✓; si después se
                // arrastra, el arrastre pone las tangentes ✓ (simétricas ✓,
                // como en After Effects ✓).
                Studio.beginGesture()
                Studio.addMaskPoint(ov.clipId, ov.maskIndex, q.x, q.y)
                ov.penActive = true
                ov.penX = q.x
                ov.penY = q.y
            }
            onPositionChanged: (m) => {
                if (!penActive || !ov.maskActive) return
                const g = mapToItem(ov, m.x, m.y)
                const q = ov.pxToMask(g.x, g.y)
                const n = ov.mask && ov.mask.path ? ov.mask.path.length : 0
                if (n === 0) return
                const i = n - 1
                // La tangente de salida: el vector del arrastre ✓; la de
                // entrada, el contrario ✓ (simétricas ✓).
                const dx = q.x - ov.penX, dy = q.y - ov.penY
                Studio.editMaskPoint(ov.clipId, ov.maskIndex, i, q.x, q.y)
                Studio.editMaskTangent(ov.clipId, ov.maskIndex, i, false, q.x + dx, q.y + dy)
                Studio.editMaskTangent(ov.clipId, ov.maskIndex, i, true, q.x - dx, q.y - dy)
            }
            onReleased: {
                if (!penActive) return
                penActive = false
                Studio.endGesture(true)
            }
        }
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            if (!ov.maskActive) return
            const n = ov.mask.path ? ov.mask.path.length : 0
            if (n < 2) return
            ctx.strokeStyle = "#2dd4bf"
            ctx.lineWidth = 1.5
            ctx.beginPath()
            // El camino con sus curvas: cada tramo es una Bézier (el punto
            // con su tangente de salida y el siguiente con la de entrada ✓).
            for (let i = 0; i < n; ++i) {
                const cur = ov.mask.path[i]
                const nxt = ov.mask.path[(i + 1) % n]
                const a = ov.maskPointPx(i)
                const b = ov.maskPointPx((i + 1) % n)
                if (i === 0) ctx.moveTo(a.x, a.y)
                // Las tangentes son relativas al punto ✓: en el visor, la
                // tangente de salida va desde el punto hacia su final ✓.
                const c1 = ov.maskTangentPx(i, "out")
                const c2 = ov.maskTangentPx((i + 1) % n, "in")
                ctx.bezierCurveTo(c1.x, c1.y, c2.x, c2.y, b.x, b.y)
            }
            if (ov.mask.path[0] && ov.mask.path[0].closed) ctx.closePath()
            ctx.stroke()
        }
    }
    // Los puntos de la máscara: se arrastran (o se quitan con ⌥ ✓).
    Repeater {
        model: ov.maskActive && ov.mask.path ? ov.mask.path.length : 0
        delegate: Rectangle {
            id: maskPoint
            required property int index
            readonly property var p: ov.mask && ov.mask.path ? ov.mask.path[index] : null
            visible: ov.maskActive && p !== null
            x: ov.maskPointPx(index).x - 5
            y: ov.maskPointPx(index).y - 5
            width: 10; height: 10
            radius: 2
            color: Theme.surface0
            border.color: Theme.interactive
            border.width: 1.5
            z: 4
            MouseArea {
                anchors.fill: parent
                anchors.margins: -3
                cursorShape: Qt.SizeAllCursor
                onPressed: (m) => {
                    ov.maskDragging = true
                    if (m.modifiers & Qt.AltModifier) {
                        Studio.removeMaskPoint(ov.clipId, ov.maskIndex, maskPoint.index)
                        return
                    }
                    ov.maskPointSel = maskPoint.index
                    Studio.beginGesture()
                }
                onPositionChanged: (m) => {
                    if (!ov.maskDragging) return
                    const g = mapToItem(ov, m.x, m.y)
                    const q = ov.pxToMask(g.x, g.y)
                    Studio.editMaskPoint(ov.clipId, ov.maskIndex, maskPoint.index, q.x, q.y)
                }
                onReleased: { if (ov.maskDragging) { ov.maskDragging = false; Studio.endGesture(true) } }
            }
        }
    }

    // ── Las tangentes del punto elegido (curvas Bézier ✓) ────────────
    Canvas {
        id: tangentCanvas
        visible: ov.maskActive && ov.maskPointSel >= 0
        anchors.fill: parent
        z: 3
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const i = ov.maskPointSel
            const p = ov.mask && ov.mask.path ? ov.mask.path[i] : null
            if (!p) return
            const base = ov.maskPointPx(i)
            ctx.strokeStyle = "#f59e0b"
            ctx.lineWidth = 1
            for (const which of ["in", "out"]) {
                const tip = ov.maskTangentPx(i, which)
                if (Math.abs(tip.x - base.x) < 0.5 && Math.abs(tip.y - base.y) < 0.5) continue
                ctx.beginPath()
                ctx.moveTo(base.x, base.y)
                ctx.lineTo(tip.x, tip.y)
                ctx.stroke()
            }
        }
    }
    // Los tiradores de las tangentes ✓.
    Repeater {
        model: {
            if (!ov.maskActive || ov.maskPointSel < 0) return []
            const p = ov.mask && ov.mask.path ? ov.mask.path[ov.maskPointSel] : null
            if (!p) return []
            const out = []
            if (Math.abs(p.outX) > 0.5 || Math.abs(p.outY) > 0.5) out.push({ which: "out" })
            if (Math.abs(p.inX) > 0.5 || Math.abs(p.inY) > 0.5) out.push({ which: "in" })
            return out
        }
        delegate: Rectangle {
            id: tangentHandle
            required property var modelData
            readonly property bool isIn: modelData.which === "in"
            visible: ov.maskActive && ov.maskPointSel >= 0
            x: ov.maskTangentPx(ov.maskPointSel, modelData.which).x - 4
            y: ov.maskTangentPx(ov.maskPointSel, modelData.which).y - 4
            width: 8; height: 8
            radius: 4
            color: "#f59e0b"
            z: 5
            MouseArea {
                anchors.fill: parent
                anchors.margins: -4
                cursorShape: Qt.SizeAllCursor
                onPressed: { Studio.beginGesture() }
                onPositionChanged: (m) => {
                    const g = mapToItem(ov, m.x, m.y)
                    const q = ov.pxToMask(g.x, g.y)
                    // Simétrica: al mover una tangente, la otra va en sentido
                    // contrario ✓ (el nodo de curva de After Effects ✓).
                    Studio.editMaskTangent(ov.clipId, ov.maskIndex, ov.maskPointSel, tangentHandle.isIn, q.x, q.y, true)
                }
                onReleased: Studio.endGesture(true)
            }
        }
    }

    // ── El camino libre de una forma: su contorno y sus puntos ──────
    Canvas {
        id: shapePathCanvas
        visible: ov.freePathActive
        anchors.fill: parent
        z: 3
        // El camino llega y cambia con el proyecto: hay que repintar.
        property var pts: ov.freePath
        onPtsChanged: requestPaint()
        onVisibleChanged: requestPaint()
        MouseArea {
            anchors.fill: parent
            z: 3
            acceptedButtons: Qt.LeftButton
            // El plumín: con ⌥ se añade un punto; al arrastrar, el arrastre
            // pone las dos tangentes (simétricas, como en After Effects).
            property bool penActive: false
            property real penX: 0
            property real penY: 0
            onPressed: (m) => {
                if (!ov.freePathActive) return
                if (!(m.modifiers & Qt.AltModifier)) return
                const g = mapToItem(ov, m.x, m.y)
                const q = ov.pxToFreePath(g.x, g.y)
                Studio.beginGesture()
                ov.freePathAdd(q.x, q.y)
                ov.penActive = true
                ov.penX = q.x
                ov.penY = q.y
            }
            onPositionChanged: (m) => {
                if (!penActive || !ov.freePathActive) return
                const g = mapToItem(ov, m.x, m.y)
                const q = ov.pxToFreePath(g.x, g.y)
                const n = ov.freePath ? ov.freePath.length : 0
                if (n === 0) return
                const i = n - 1
                const dx = q.x - ov.penX, dy = q.y - ov.penY
                ov.freePathMove(i, q.x, q.y)
                ov.freePathTangent(i, false, q.x + dx, q.y + dy, false)
                ov.freePathTangent(i, true, q.x - dx, q.y - dy, false)
            }
            onReleased: {
                if (!penActive) return
                penActive = false
                Studio.endGesture(true)
            }
        }
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            if (!ov.freePathActive || !ov.freePath) return
            const n = ov.freePath.length
            if (n < 2) return
            const closed = n > 2 && ov.freePath[0] && ov.freePath[0].closed
            ctx.strokeStyle = "#34e5a0"
            ctx.lineWidth = 1.5
            ctx.beginPath()
            for (let i = 0; i < n; ++i) {
                if (i === n - 1 && !closed) break;
                const a = ov.freePointPx(i)
                const b = ov.freePointPx((i + 1) % n)
                if (i === 0) ctx.moveTo(a.x, a.y)
                const c1 = ov.freeTangentPx(i, "out")
                const c2 = ov.freeTangentPx((i + 1) % n, "in")
                ctx.bezierCurveTo(c1.x, c1.y, c2.x, c2.y, b.x, b.y)
            }
            if (closed) ctx.closePath()
            ctx.stroke()
        }
    }
    Repeater {
        model: ov.freePath ? ov.freePath.length : 0
        delegate: Rectangle {
            id: shapePoint
            required property int index
            readonly property var p: ov.freePath ? ov.freePath[index] : null
            visible: ov.freePathActive && p !== null
            x: ov.freePointPx(index).x - 5
            y: ov.freePointPx(index).y - 5
            width: 10; height: 10
            radius: 2
            color: Theme.surface0
            border.color: "#34e5a0"
            border.width: 1.5
            z: 4
            MouseArea {
                anchors.fill: parent
                anchors.margins: -3
                cursorShape: Qt.SizeAllCursor
                onPressed: (m) => {
                    if (m.modifiers & Qt.AltModifier) {
                        Studio.beginGesture()
                        ov.freePathRemove(shapePoint.index)
                        Studio.endGesture(true)
                        return
                    }
                    ov.freePointSel = shapePoint.index
                    Studio.beginGesture()
                }
                onPositionChanged: (m) => {
                    if (!pressed) return
                    const g = mapToItem(ov, m.x, m.y)
                    const q = ov.pxToFreePath(g.x, g.y)
                    ov.freePathMove(shapePoint.index, q.x, q.y)
                }
                onReleased: Studio.endGesture(true)
            }
        }
    }
    Canvas {
        id: shapeTangentCanvas
        visible: ov.freePathActive && ov.freePointSel >= 0
        anchors.fill: parent
        z: 3
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const i = ov.freePointSel
            const p = ov.freePath ? ov.freePath[i] : null
            if (!p) return
            const base = ov.freePointPx(i)
            ctx.strokeStyle = "#f59e0b"
            ctx.lineWidth = 1
            for (const which of ["in", "out"]) {
                const tip = ov.freeTangentPx(i, which)
                if (Math.abs(tip.x - base.x) < 0.5 && Math.abs(tip.y - base.y) < 0.5) continue
                ctx.beginPath()
                ctx.moveTo(base.x, base.y)
                ctx.lineTo(tip.x, tip.y)
                ctx.stroke()
            }
        }
    }
    Repeater {
        model: {
            if (!ov.freePathActive || ov.freePointSel < 0) return []
            const p = ov.freePath ? ov.freePath[ov.freePointSel] : null
            if (!p) return []
            const out = []
            if (Math.abs(p.outX) > 0.5 || Math.abs(p.outY) > 0.5) out.push({ which: "out" })
            if (Math.abs(p.inX) > 0.5 || Math.abs(p.inY) > 0.5) out.push({ which: "in" })
            return out
        }
        delegate: Rectangle {
            id: shapeTangentHandle
            required property var modelData
            readonly property bool isIn: modelData.which === "in"
            visible: ov.freePathActive && ov.freePointSel >= 0
            x: ov.freeTangentPx(ov.freePointSel, modelData.which).x - 4
            y: ov.freeTangentPx(ov.freePointSel, modelData.which).y - 4
            width: 8; height: 8
            radius: 4
            color: "#f59e0b"
            z: 5
            MouseArea {
                anchors.fill: parent
                anchors.margins: -4
                cursorShape: Qt.SizeAllCursor
                onPressed: Studio.beginGesture()
                onPositionChanged: (m) => {
                    const g = mapToItem(ov, m.x, m.y)
                    const q = ov.pxToFreePath(g.x, g.y)
                    ov.freePathTangent(ov.freePointSel, shapeTangentHandle.isIn, q.x, q.y, true)
                }
                onReleased: Studio.endGesture(true)
            }
        }
    }

    // giro
    Rectangle {
        visible: ov.active
        x: ov.rotPt.x - 6; y: ov.rotPt.y - 6; width: 12; height: 12; radius: 6
        color: Theme.ink
        border { width: 2; color: "#34e5a0" }
        MouseArea {
            anchors.fill: parent; anchors.margins: -5
            cursorShape: Qt.CrossCursor
            onPressed: (m) => { ov.shiftHeld = !!(m.modifiers & Qt.ShiftModifier); const g = mapToItem(ov, m.x, m.y); ov.startDrag("rotate", g.x, g.y) }
            onPositionChanged: (m) => { ov.shiftHeld = !!(m.modifiers & Qt.ShiftModifier); const g = mapToItem(ov, m.x, m.y); ov.moveDrag(g.x, g.y) }
            onReleased: ov.endDrag()
        }
    }
    // punto de anclaje
    Item {
        visible: ov.active
        x: ov.anc.x - 9; y: ov.anc.y - 9; width: 18; height: 18
        Rectangle { anchors.centerIn: parent; width: 18; height: 2; color: Theme.ink }
        Rectangle { anchors.centerIn: parent; width: 2; height: 18; color: Theme.ink }
        Rectangle { anchors.centerIn: parent; width: 16; height: 1; color: "#ffb547" }
        Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: "#ffb547" }
        Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: "transparent"; border { width: 1.5; color: "#ffb547" } }
        MouseArea {
            anchors.fill: parent; anchors.margins: -3
            cursorShape: Qt.CrossCursor
            onPressed: (m) => { const g = mapToItem(ov, m.x, m.y); ov.startDrag("anchor", g.x, g.y) }
            onPositionChanged: (m) => { const g = mapToItem(ov, m.x, m.y); ov.moveDrag(g.x, g.y) }
            onReleased: ov.endDrag()
            onDoubleClicked: { Studio.beginGesture(); ov.setProp("anchor_x", 0); ov.setProp("anchor_y", 0); Studio.endGesture(true) }
        }
    }
}
