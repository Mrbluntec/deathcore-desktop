pragma Singleton
import QtQuick
import DeathcoreStudio

// Consultas sobre el proyecto publicado por el motor (Studio.tracks), hechas
// en QML para trabajar con los mismos objetos que pinta la línea de tiempo.
QtObject {
    readonly property real keyTolerance: 1000        // µs; igual que EditSession::kKeyTolerance

    // Id de la capa visual inmediatamente ENCIMA del clip (pista de video más
    // alta que se solape en el tiempo), o 0. Es la que usa la máscara.
    function layerAbove(id) {
        const f = find(id)
        if (!f || f.track.isAudio) return 0
        let best = 0, bestIdx = 1e9
        for (const t of Studio.tracks) {
            if (t.isAudio || t.index <= f.track.index || t.index >= bestIdx) continue
            for (const c of t.clips)
                if (c.start < f.clip.start + f.clip.duration && f.clip.start < c.start + c.duration) { best = c.id; bestIdx = t.index; break }
        }
        return best
    }

    // {clip, track} del clip con ese id, o null.
    function find(id) {
        if (!(id > 0)) return null
        for (const t of Studio.tracks)
            for (const c of t.clips)
                if (c.id === id) return { clip: c, track: t }
        return null
    }

    // El clip de una pista en un instante (el que se ve en el cabezal). En la
    // vista de capas, la capa es la pista: el overlay muestra ESTE clip.
    function clipAt(trackIndex, t) {
        for (const tr of Studio.tracks)
            if (tr.index === trackIndex && !tr.isAudio)
                for (const c of tr.clips)
                    if (t >= c.start && t < c.start + c.duration) return c
        return null
    }

    // Propiedad animable {def, keys: [[t, valor, modo]]} evaluada en t. Misma
    // fórmula que Property<float>::evaluate (0 lineal, 1 mantener, 2 suave).
    function evaluate(p, t) {
        if (!p) return 0
        const k = p.keys
        if (!k || k.length === 0) return p.def
        if (t <= k[0][0]) return k[0][1]
        if (t >= k[k.length - 1][0]) return k[k.length - 1][1]
        let i = 1
        while (i < k.length && k[i][0] <= t) ++i
        const a = k[i - 1], b = k[i]
        if (a[2] === 1 || b[0] === a[0]) return a[1]
        const f = ease(a[2], (t - a[0]) / (b[0] - a[0]), a[3], a[4])
        return a[1] + (b[1] - a[1]) * f
    }
    // La curva la PIDE al motor (Studio.easeCurve), no la recalcula aquí:
    // antes estaba copiada en QML y, si el motor cambiaba una curva, la
    // vista previa seguía mostrando la antigua sin avisar.
    function ease(m, f, outInf, inInf) {
        return outInf === undefined ? Studio.easeCurve(m, f) : Studio.easeCurve(m, f, outInf, inInf)
    }
    // Curva de las claves en t (la de la primera propiedad que tenga una ahí), o -1.
    function curveAt(clip, t) {
        if (!clip) return -1
        for (const n of ["pos_x", "pos_y", "scale_x", "rotation", "opacity"]) {
            const p = clip.props[n]
            if (animated(p)) for (const k of p.keys) if (Math.abs(k[0] - t) <= keyTolerance) return k[2]
        }
        return -1
    }
    // Animada = claves que varían en el tiempo (una sola en t = 0 es valor fijo).
    function animated(p) { return !!p && (p.keys.length >= 2 || (p.keys.length === 1 && p.keys[0][0] !== 0)) }
    function keyAt(p, t) {
        if (!animated(p)) return false
        for (const k of p.keys) if (Math.abs(k[0] - t) <= keyTolerance) return true
        return false
    }
    // Clave anterior / siguiente al instante t (o -1).
    function prevKey(p, t) {
        let r = -1
        if (animated(p)) for (const k of p.keys) if (k[0] < t - keyTolerance) r = k[0]
        return r
    }
    function nextKey(p, t) {
        if (animated(p)) for (const k of p.keys) if (k[0] > t + keyTolerance) return k[0]
        return -1
    }
}
