pragma Singleton
import QtQuick
import QtCore

// Gestor de espacios de trabajo y Docks acoplables estilo After Effects / Premiere.
// Controla qué pestañas viven en el Dock Izquierdo y Derecho, su orden, sus
// tamaños redimensionables (SplitView) y el medio activo en el Monitor de Origen.
QtObject {
    id: layout

    // Catálogo maestro de paneles acoplables de Deathcore Studio
    readonly property var catalog: [
        { id: "library",   label: qsTr("Biblioteca"),     cat: qsTr("Medios y Monitores"),  icon: "film",     desc: qsTr("Medios del proyecto, efectos, transiciones y elementos 3D/Shaders") },
        { id: "source",    label: qsTr("Origen"),         cat: qsTr("Medios y Monitores"),  icon: "play",     desc: qsTr("Previsualizador de medios estilo Premiere con puntos In/Out") },
        { id: "inspector", label: qsTr("Inspector"),      cat: qsTr("Propiedades"),         icon: "move",     desc: qsTr("Todas las propiedades del clip o pista seleccionada") },
        { id: "effects",   label: qsTr("Efectos"),        cat: qsTr("Propiedades"),         icon: "sparkle",  desc: qsTr("Pila de efectos del clip y catálogo rápido") },
        { id: "color",     label: qsTr("Color"),          cat: qsTr("Propiedades"),         icon: "color",    desc: qsTr("Ruedas de color, curvas RGB y LUTs") },
        { id: "audio",     label: qsTr("Audio"),          cat: qsTr("Propiedades"),         icon: "volume",   desc: qsTr("Mezclador de canales, EQ y sonoridad") },
        { id: "3d",        label: qsTr("3D y Cámara"),    cat: qsTr("Propiedades"),         icon: "cube",     desc: qsTr("Modelos 3D (.obj/.glb), capa 3D, cámara y luz") },
        { id: "masks",     label: qsTr("Máscaras"),       cat: qsTr("Propiedades"),         icon: "mask",     desc: qsTr("Máscaras vectoriales Bézier y propiedades animables") },
        { id: "subs",      label: qsTr("Subtítulos"),     cat: qsTr("Propiedades"),         icon: "captions", desc: qsTr("Edición de títulos, estilos y SRT") },
        { id: "motion",    label: qsTr("Motion Tools"),   cat: qsTr("Animación y Análisis"),icon: "anim",     desc: qsTr("Curvas, keyframes, secuencia, anclaje y 3D sobre la selección") },
        { id: "graph",     label: qsTr("Curvas"),         cat: qsTr("Animación y Análisis"),icon: "anim",     desc: qsTr("Editor de gráficas de animación con herramienta Pluma") },
        { id: "scopes",    label: qsTr("Scopes"),         cat: qsTr("Animación y Análisis"),icon: "target",   desc: qsTr("Forma de onda, RGB, vectorscopio e histograma") }
    ]

    function infoOf(id) {
        for (const p of catalog) if (p.id === id) return p
        return { id: id, label: id, cat: "", icon: "film", desc: "" }
    }

    // Estado vivo de los Docks
    property var leftTabs: ["library", "effects", "source"]
    property string leftActive: "library"
    property var rightTabs: ["inspector"]
    property string rightActive: "inspector"

    // Tamaños persistentes del SplitView
    property int leftWidth: 300
    property int rightWidth: 376
    property int timelineHeight: 330

    // Medio activo en el Monitor de Origen (Premiere-style)
    property var sourceMedia: null
    property int sourceMediaId: 0

    // Los puntos In/Out del Monitor de Origen, POR MEDIO: Premiere los
    // recuerda por cada medio de la biblioteca (al volver a él, el rango
    // sigue donde se dejó). Clave: id del medio → { "in": ms, "out": ms }.
    property var sourceRanges: ({})
    function rangeOf(id) {
        if (!id) return null
        const r = sourceRanges[id]
        return r ? r : null
    }
    function setRange(id, inMs, outMs) {
        if (!id) return
        const o = Object.assign({}, sourceRanges)
        if (inMs < 0 && outMs < 0) delete o[id]
        else o[id] = { "in": inMs, "out": outMs }
        sourceRanges = o
    }
    // El rango de un medio en µs (listo para insertar), o null si no tiene.
    function rangeUs(id) {
        const r = rangeOf(id)
        if (!r) return null
        const inUs = Math.max(0, Math.round(r["in"] * 1000))
        const outUs = Math.round(r["out"] * 1000)
        if (outUs <= inUs) return null
        return { "in": inUs, "out": outUs }
    }

    // Persistencia en QSettings
    property Settings store: Settings {
        category: "workspaceLayoutV3"
        property string leftTabsJson: '["library","effects","source"]'
        property string leftActive: "library"
        property string rightTabsJson: '["inspector"]'
        property string rightActive: "inspector"
        property int leftWidth: 310
        property int rightWidth: 376
        property int timelineHeight: 310
    }

    property bool loaded: false
    Component.onCompleted: {
        try {
            const lt = JSON.parse(store.leftTabsJson)
            if (Array.isArray(lt)) leftTabs = lt
        } catch (e) {}
        try {
            const rt = JSON.parse(store.rightTabsJson)
            if (Array.isArray(rt)) rightTabs = rt
        } catch (e) {}
        if (leftTabs.indexOf(store.leftActive) >= 0) leftActive = store.leftActive
        else leftActive = leftTabs.length ? leftTabs[0] : ""
        if (rightTabs.indexOf(store.rightActive) >= 0) rightActive = store.rightActive
        else rightActive = rightTabs.length ? rightTabs[0] : ""
        leftWidth = Math.max(220, Math.min(620, store.leftWidth))
        rightWidth = Math.max(260, Math.min(680, store.rightWidth))
        timelineHeight = Math.max(160, Math.min(540, store.timelineHeight))
        loaded = true
    }

    function persist() {
        if (!loaded) return
        store.leftTabsJson = JSON.stringify(leftTabs)
        store.leftActive = leftActive
        store.rightTabsJson = JSON.stringify(rightTabs)
        store.rightActive = rightActive
        store.leftWidth = leftWidth
        store.rightWidth = rightWidth
        store.timelineHeight = timelineHeight
    }

    function addTab(dock, panelId) {
        // Quitar del otro dock si ya existe allí (un panel vive en un solo dock a la vez)
        if (dock === "left") {
            if (rightTabs.indexOf(panelId) >= 0) closeTab("right", panelId)
            if (leftTabs.indexOf(panelId) < 0) leftTabs = leftTabs.concat([panelId])
            leftActive = panelId
        } else {
            if (leftTabs.indexOf(panelId) >= 0) closeTab("left", panelId)
            if (rightTabs.indexOf(panelId) < 0) rightTabs = rightTabs.concat([panelId])
            rightActive = panelId
        }
        persist()
    }

    function closeTab(dock, panelId) {
        if (dock === "left") {
            const next = leftTabs.filter(id => id !== panelId)
            leftTabs = next
            if (leftActive === panelId) leftActive = next.length ? next[0] : ""
        } else {
            const next = rightTabs.filter(id => id !== panelId)
            rightTabs = next
            if (rightActive === panelId) rightActive = next.length ? next[0] : ""
        }
        persist()
    }

    function moveTab(panelId, fromDock, toDock) {
        if (fromDock === toDock) return
        closeTab(fromDock, panelId)
        addTab(toDock, panelId)
    }

    function shiftTab(dock, panelId, delta) {
        const list = (dock === "left" ? leftTabs : rightTabs).slice(0)
        const idx = list.indexOf(panelId)
        const dst = idx + delta
        if (idx < 0 || dst < 0 || dst >= list.length) return
        const item = list.splice(idx, 1)[0]
        list.splice(dst, 0, item)
        if (dock === "left") leftTabs = list
        else rightTabs = list
        persist()
    }

    function focusPanel(panelId, preferredDock) {
        if (leftTabs.indexOf(panelId) >= 0) {
            leftActive = panelId
            persist()
            return
        }
        if (rightTabs.indexOf(panelId) >= 0) {
            rightActive = panelId
            persist()
            return
        }
        addTab(preferredDock || "right", panelId)
    }

    function openSourceMedia(mediaObj) {
        if (!mediaObj) return
        sourceMedia = mediaObj
        sourceMediaId = mediaObj.id || 0
        focusPanel("source", "left")
    }

    function applyWorkspacePreset(ws) {
        if (ws === 0) {
            // Editar (Premiere): Biblioteca + Origen a la izquierda, Inspector a la derecha
            leftTabs = ["library", "source"]
            leftActive = "library"
            rightTabs = ["inspector"]
            rightActive = "inspector"
        } else if (ws === 1) {
            // Animar (After Effects): Biblioteca + Curvas a la izq, Inspector + Efectos + 3D a la der
            leftTabs = ["library", "graph"]
            leftActive = "library"
            rightTabs = ["inspector", "effects", "3d"]
            rightActive = "inspector"
        } else if (ws === 2) {
            // Color (DaVinci): Biblioteca + Scopes a la izq, Color + Efectos a la der
            leftTabs = ["library", "scopes"]
            leftActive = "scopes"
            rightTabs = ["color", "inspector"]
            rightActive = "color"
        } else if (ws === 3) {
            // Audio: Biblioteca a la izq, Audio + Inspector a la der
            leftTabs = ["library", "source"]
            leftActive = "library"
            rightTabs = ["audio", "inspector"]
            rightActive = "audio"
        } else if (ws === 4) {
            // Subtítulos: Biblioteca a la izq, Subtítulos + Inspector a la der
            leftTabs = ["library"]
            leftActive = "library"
            rightTabs = ["subs", "inspector"]
            rightActive = "subs"
        }
        persist()
    }

    function resetLayout(ws) {
        leftWidth = 300
        rightWidth = 376
        timelineHeight = 330
        applyWorkspacePreset(ws || 0)
    }
}
