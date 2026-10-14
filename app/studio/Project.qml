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
        const f = ease(a[2], (t - a[0]) / (b[0] - a[0]))
        return a[1] + (b[1] - a[1]) * f
    }
    // Las mismas curvas que easeCurve() en core/timeline/property.h.
    function ease(m, f) {
        switch (m) {
        case 2: return f * f * (3 - 2 * f)
        case 3: return f * f * f
        case 4: { const g = 1 - f; return 1 - g * g * g }
        case 5: { const c1 = 1.70158, c3 = c1 + 1, g = f - 1; return 1 + c3 * g * g * g + c1 * g * g }
        case 6: return f <= 0 ? 0 : f >= 1 ? 1 : Math.pow(2, -10 * f) * Math.sin((f * 10 - 0.75) * 2.0943951) + 1
        case 7: {
            const n1 = 7.5625, d1 = 2.75
            if (f < 1 / d1) return n1 * f * f
            if (f < 2 / d1) { f -= 1.5 / d1; return n1 * f * f + 0.75 }
            if (f < 2.5 / d1) { f -= 2.25 / d1; return n1 * f * f + 0.9375 }
            f -= 2.625 / d1; return n1 * f * f + 0.984375
        }
        default: return f
        }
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
