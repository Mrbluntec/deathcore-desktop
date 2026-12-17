pragma Singleton
import QtQuick
import QtCore

// El registro único de atajos.
//
// Una sola lista dice qué atajos existen, cómo se llaman en español y con qué
// secuencia salen de fábrica. Los `Shortcut {}` de la interfaz NO escriben
// secuencias: las piden aquí (`ShortcutRegistry.sequences("edit.split")`), así
// que el teclado y el diálogo no pueden separarse. tools/check_shortcuts.py lo
// vigila: si alguien escribe una secuencia a mano o añade un atajo sin
// registrarlo, la comprobación falla.
//
// Las secuencias se guardan en texto portable: «Ctrl» es ⌘ en macOS, porque es
// lo que Qt entiende al traducir una QKeySequence.
QtObject {
    id: reg

    // ── La lista ──────────────────────────────────────────────────────────
    // scope: dónde vive el atajo. Sirve para saber si dos pueden chocar: los
    // de «linea» y los de «capas» nunca están activos a la vez.
    readonly property var entries: [
        { id: "nav.arrow",        scope: "general", description: qsTr("Mover con las flechas"),            defaultSequences: ["Left", "Right", "Up", "Down"] },
        { id: "play.toggle",      scope: "general", description: qsTr("Reproducir o pausar"),             defaultSequences: ["Space", "Return", "Enter"] },
        { id: "capture.window",   scope: "general", description: qsTr("Capturar la ventana"),             defaultSequences: ["Ctrl+Alt+C"] },
        { id: "play.toggleKey",   scope: "linea",   description: qsTr("Reproducir o pausar"),             defaultSequences: ["K"] },
        { id: "play.start",       scope: "general", description: qsTr("Reproducir"),                      defaultSequences: ["L"] },
        { id: "play.stop",        scope: "linea",   description: qsTr("Detener"),                          defaultSequences: ["J"] },
        { id: "play.prevFrame",   scope: "general", description: qsTr("Fotograma anterior"),              defaultSequences: ["Left"] },
        { id: "play.nextFrame",   scope: "general", description: qsTr("Fotograma siguiente"),              defaultSequences: ["Right"] },
        { id: "play.prevSecond",  scope: "general", description: qsTr("Un segundo atrás"),                defaultSequences: ["Shift+Left"] },
        { id: "play.nextSecond",  scope: "general", description: qsTr("Un segundo adelante"),              defaultSequences: ["Shift+Right"] },
        { id: "play.goStart",     scope: "general", description: qsTr("Ir al principio"),                  defaultSequences: ["Home"] },
        { id: "play.goEnd",       scope: "general", description: qsTr("Ir al final"),                      defaultSequences: ["End"] },
        { id: "media.import",     scope: "general", description: qsTr("Importar medios"),                 defaultSequences: ["Ctrl+I"] },
        { id: "edit.undo",        scope: "general", description: qsTr("Deshacer"),                         defaultSequences: ["Ctrl+Z"] },
        { id: "edit.redo",        scope: "general", description: qsTr("Rehacer"),                         defaultSequences: ["Ctrl+Shift+Z"] },
        { id: "edit.split",       scope: "general", description: qsTr("Dividir en el cabezal"),           defaultSequences: ["Ctrl+K"] },
        { id: "edit.duplicate",   scope: "general", description: qsTr("Duplicar el clip"),                defaultSequences: ["Ctrl+D"] },
        { id: "edit.copy",        scope: "general", description: qsTr("Copiar"),                          defaultSequences: ["Ctrl+C"] },
        { id: "edit.paste",       scope: "general", description: qsTr("Pegar"),                           defaultSequences: ["Ctrl+V"] },
        { id: "edit.pasteAttrs",  scope: "general", description: qsTr("Pegar atributos"),                 defaultSequences: ["Ctrl+Alt+V"] },
        { id: "edit.delete",      scope: "general", description: qsTr("Eliminar"),                        defaultSequences: ["Backspace", "Delete"] },
        { id: "edit.deleteRipple",scope: "general", description: qsTr("Eliminar y cerrar el hueco"),      defaultSequences: ["Shift+Backspace", "Shift+Delete"] },
        { id: "tool.select",      scope: "general", description: qsTr("Herramienta de selección"),         defaultSequences: ["V"] },
        { id: "tool.cut",         scope: "general", description: qsTr("Herramienta de corte"),            defaultSequences: ["C"] },
        { id: "tool.zoom",        scope: "general", description: qsTr("Lupa: zoom en el visor o la línea de tiempo"), defaultSequences: ["Z"] },
        { id: "edit.snapping",    scope: "linea",   description: qsTr("Imán (ajuste)"),                   defaultSequences: ["N"] },
        { id: "view.zoomIn",      scope: "general", description: qsTr("Acercar la línea de tiempo"),      defaultSequences: ["Ctrl+=", "Ctrl++"] },
        { id: "view.zoomOut",     scope: "general", description: qsTr("Alejar la línea de tiempo"),       defaultSequences: ["Ctrl+-"] },
        { id: "view.zoomFit",     scope: "general", description: qsTr("Ajustar la línea de tiempo"),      defaultSequences: ["Shift+Z"] },
        { id: "edit.deselect",    scope: "linea",   description: qsTr("Quitar la selección"),             defaultSequences: ["Escape"] },
        { id: "edit.addText",     scope: "linea",   description: qsTr("Añadir un título"),                defaultSequences: ["T"] },
        { id: "edit.precompose",  scope: "general", description: qsTr("Precomponer"),                     defaultSequences: ["Ctrl+Shift+C"] },
        { id: "anim.easyEase",    scope: "general", description: qsTr("Suavizar los keyframes"),           defaultSequences: ["F9"] },
        { id: "help.shortcuts",   scope: "general", description: qsTr("Esta ayuda"),                      defaultSequences: ["?"] },
        { id: "file.export",      scope: "general", description: qsTr("Exportar"),                        defaultSequences: ["Ctrl+E"] },
        { id: "file.save",        scope: "general", description: qsTr("Guardar"),                         defaultSequences: ["Ctrl+S"] },
        { id: "file.saveAs",      scope: "general", description: qsTr("Guardar como"),                    defaultSequences: ["Ctrl+Shift+S"] },
        { id: "file.open",        scope: "general", description: qsTr("Abrir"),                           defaultSequences: ["Ctrl+O"] },
        { id: "file.new",         scope: "general", description: qsTr("Nuevo proyecto"),                  defaultSequences: ["Ctrl+N"] },
        { id: "view.log",         scope: "general", description: qsTr("Ver el registro"),                 defaultSequences: ["Ctrl+Alt+L"] },
        { id: "cmd.palette",      scope: "general", description: qsTr("Buscar y hacer cualquier orden"),  defaultSequences: ["Ctrl+P"] },
        { id: "help.manual",      scope: "general", description: qsTr("Manual"),                         defaultSequences: ["F1"] },
        { id: "comp.new",         scope: "general", description: qsTr("Nueva composición"),               defaultSequences: ["Ctrl+Alt+K"] },

        { id: "layer.moveHead",   scope: "capas",   description: qsTr("Llevar el clip al cabezal"),       defaultSequences: ["["] },
        { id: "layer.moveTail",   scope: "capas",   description: qsTr("Retraer el clip hasta el cabezal"),defaultSequences: ["]"] },
        { id: "layer.trimIn",     scope: "capas",   description: qsTr("Recortar el borde izquierdo"),      defaultSequences: ["Alt+["] },
        { id: "layer.trimOut",    scope: "capas",   description: qsTr("Recortar el borde derecho"),       defaultSequences: ["Alt+]"] },
        { id: "layer.split",      scope: "capas",   description: qsTr("Dividir en el cabezal"),           defaultSequences: ["Ctrl+Shift+D"] },
        { id: "layer.expandPos",  scope: "capas",   description: qsTr("Desplegar la posición"),           defaultSequences: ["P"] },
        { id: "layer.expandScale",scope: "capas",   description: qsTr("Desplegar la escala"),             defaultSequences: ["S"] },
        { id: "layer.expandRot",  scope: "capas",   description: qsTr("Desplegar el giro"),               defaultSequences: ["R"] },
        { id: "layer.expandOpac", scope: "capas",   description: qsTr("Desplegar la opacidad"),           defaultSequences: ["T"] },
        { id: "layer.expandAnch", scope: "capas",   description: qsTr("Desplegar el anclaje"),            defaultSequences: ["A"] },
        { id: "layer.expandAnim", scope: "capas",   description: qsTr("Desplegar la animación"),          defaultSequences: ["U"] },
        { id: "layer.prevKey",    scope: "capas",   description: qsTr("Elemento anterior"),               defaultSequences: ["J"] },
        { id: "layer.nextKey",    scope: "capas",   description: qsTr("Elemento siguiente"),               defaultSequences: ["K"] },
        { id: "layer.goIn",       scope: "capas",   description: qsTr("Ir al inicio de la capa"),          defaultSequences: ["I"] },
        { id: "layer.goOut",      scope: "capas",   description: qsTr("Ir al final de la capa"),           defaultSequences: ["O"] },
        { id: "layer.prevFrame",  scope: "capas",   description: qsTr("Fotograma anterior"),              defaultSequences: ["PgUp"] },
        { id: "layer.nextFrame",  scope: "capas",   description: qsTr("Fotograma siguiente"),              defaultSequences: ["PgDown"] },
        { id: "layer.prevTen",    scope: "capas",   description: qsTr("Diez fotogramas atrás"),            defaultSequences: ["Shift+PgUp"] },
        { id: "layer.nextTen",    scope: "capas",   description: qsTr("Diez fotogramas adelante"),         defaultSequences: ["Shift+PgDown"] },
        { id: "layer.workStart",  scope: "capas",   description: qsTr("Área de trabajo: principio"),       defaultSequences: ["B"] },
        { id: "layer.workEnd",    scope: "capas",   description: qsTr("Área de trabajo: final"),           defaultSequences: ["N"] },
        { id: "layer.addMarker",  scope: "capas",   description: qsTr("Marcador en el cabezal"),          defaultSequences: ["*"] },
        { id: "layer.selectAll",  scope: "capas",   description: qsTr("Elegir todos los clips"),           defaultSequences: ["Ctrl+A"] },
        { id: "layer.deselect",   scope: "capas",   description: qsTr("Quitar la selección"),             defaultSequences: ["Escape"] },
        { id: "layer.forward",    scope: "capas",   description: qsTr("Traer adelante"),                   defaultSequences: ["Ctrl+]"] },
        { id: "layer.backward",   scope: "capas",   description: qsTr("Enviar atrás"),                    defaultSequences: ["Ctrl+["] },
        { id: "layer.toFront",    scope: "capas",   description: qsTr("Traer al frente"),                 defaultSequences: ["Ctrl+}"] },
        { id: "layer.toBack",     scope: "capas",   description: qsTr("Enviar al fondo"),                 defaultSequences: ["Ctrl+{"] },

        { id: "timeline.trimIn",  scope: "linea",   description: qsTr("Recortar el borde izquierdo"),      defaultSequences: ["Q"] },
        { id: "timeline.trimOut", scope: "linea",   description: qsTr("Recortar el borde derecho"),       defaultSequences: ["W"] },
        { id: "timeline.split",   scope: "linea",   description: qsTr("Dividir en el cabezal"),           defaultSequences: ["Ctrl+B"] },
        // El área de trabajo (In/Out) de la vista de pistas. Como en Premiere:
        // I y O marcan el punto en el cabezal, Shift+ los mueve sin tocar el
        // otro, y Ctrl+Shift+ los limpia (Ctrl+I ya es «importar medios»).
        { id: "timeline.workMarkIn",  scope: "linea", description: qsTr("Área de trabajo: marcar In"),            defaultSequences: ["I"] },
        { id: "timeline.workMarkOut", scope: "linea", description: qsTr("Área de trabajo: marcar Out"),           defaultSequences: ["O"] },
        { id: "timeline.workMoveIn",  scope: "linea", description: qsTr("Área de trabajo: mover In al cabezal"),  defaultSequences: ["Shift+I"] },
        { id: "timeline.workMoveOut", scope: "linea", description: qsTr("Área de trabajo: mover Out al cabezal"), defaultSequences: ["Shift+O"] },
        { id: "timeline.workClearIn", scope: "linea", description: qsTr("Área de trabajo: limpiar In"),           defaultSequences: ["Ctrl+Shift+I"] },
        { id: "timeline.workClearOut",scope: "linea", description: qsTr("Área de trabajo: limpiar Out"),          defaultSequences: ["Ctrl+Shift+O"] },

        { id: "log.copy",         scope: "log",     description: qsTr("Copiar la línea"),                 defaultSequences: ["Ctrl+C"] },
        { id: "log.find",         scope: "log",     description: qsTr("Buscar en el registro"),           defaultSequences: ["Ctrl+F"] },
        { id: "log.close",        scope: "log",     description: qsTr("Cerrar el registro"),               defaultSequences: ["Ctrl+F4"] }
    ]

    // {id: "Ctrl+Shift+K"} — sólo lo que la persona ha reasignado.
    property var overrides: ({})

    // Mientras se captura una pulsación los atajos se apartan: si no, la
    // combinación nueva dispararía el atajo viejo mientras se teclea.
    property bool capturing: false

    // La persistencia: una clave por atajo, bajo «shortcuts/». El valor vacío
    // significa «el de fábrica», así que restablecer no deja nada puesto.
    property Settings store: Settings { category: "shortcuts" }

    Component.onCompleted: reg.load()

    // ── Consulta ──────────────────────────────────────────────────────────

    function entry(id) {
        const list = reg.entries
        for (let i = 0; i < list.length; ++i)
            if (list[i].id === id) return list[i]
        return null
    }

    // Las secuencias que el teclado debe escuchar ahora mismo. Es lo que
    // consumen los `Shortcut {}`: si la persona reasignó, gana su secuencia.
    function sequences(id) {
        if (reg.capturing) return []       // nadie dispara nada mientras se captura
        return reg.allSequences(id)
    }

    // Las secuencias del atajo, capturing o no (para mostrarlas).
    function allSequences(id) {
        const e = reg.entry(id)
        if (!e) return []
        const o = reg.overrides
        if (Object.prototype.hasOwnProperty.call(o, id)) return [o[id]]
        return e.defaultSequences
    }

    function effective(id) {
        const s = reg.sequences(id)
        return s.length ? s[0] : ""
    }

    function isCustom(id) {
        return Object.prototype.hasOwnProperty.call(reg.overrides, id)
    }

    // ── Cambios ───────────────────────────────────────────────────────────

    // Reasigna un atajo y devuelve los que quedan con la misma secuencia (para
    // avisar): el conflicto se aplica y se avisa — si no, no se podrían cambiar
    // dos atajos el uno por el otro.
    function assign(id, sequence) {
        const e = reg.entry(id)
        const s = (sequence || "").trim()
        if (!e || !s) return []
        const o = Object.assign({}, reg.overrides)
        if (s === e.defaultSequences[0]) delete o[id]   // el de fábrica no necesita guardarse
        else o[id] = s
        reg.overrides = o
        reg.store.setValue(id, Object.prototype.hasOwnProperty.call(o, id) ? o[id] : "")
        return reg.conflictsFor(id, s)
    }

    function reset(id) {
        const o = Object.assign({}, reg.overrides)
        if (!Object.prototype.hasOwnProperty.call(o, id)) return
        delete o[id]
        reg.overrides = o
        reg.store.setValue(id, "")
    }

    function resetAll() {
        const o = {}
        reg.overrides = o
        for (const e of reg.entries) reg.store.setValue(e.id, "")
    }

    function load() {
        const o = {}
        for (const e of reg.entries) {
            const v = reg.store.value(e.id, "")
            if (v && v !== e.defaultSequences[0]) o[e.id] = v
        }
        reg.overrides = o
    }

    // ── Conflictos ────────────────────────────────────────────────────────

    // Dos ámbitos pueden chocar salvo que sean mutuamente excluyentes: la
    // línea de tiempo y las capas no están activas a la vez, y la ventana del
    // registro es su propio mundo.
    function scopesOverlap(a, b) {
        if (a === b) return true
        if (a === "log" || b === "log") return false
        if (a === "linea" && b === "capas") return false
        if (a === "capas" && b === "linea") return false
        return true
    }

    // Los atajos que comparten la secuencia (y pueden estar activos a la vez).
    function conflictsFor(id, sequence) {
        const e = reg.entry(id)
        if (!e || !sequence) return []
        const out = []
        for (const other of reg.entries) {
            if (other.id === id) continue
            if (!reg.scopesOverlap(e.scope, other.scope)) continue
            if (reg.sequences(other.id).indexOf(sequence) >= 0) out.push(other.id)
        }
        return out
    }

    // ── Texto ─────────────────────────────────────────────────────────────

    // La secuencia como se ve: en macOS «Ctrl» es ⌘ (así lo tradujo Qt) y las
    // teclas que tienen signo se muestran con él.
    function display(sequence) {
        if (!sequence) return ""
        const glyphs = {
            Left: "←", Right: "→", Up: "↑", Down: "↓",
            Escape: "⎋", Return: "↩", Enter: "↩", Space: "␣",
            Backspace: "⌫", Delete: "⌦", Tab: "⇥", PgUp: "⇞", PgDown: "⇟"
        }
        // La secuencia son modificadores («Ctrl+Shift+») y una tecla, que
        // puede ser el propio «+» («Ctrl++»).
        let head = ""
        let key = sequence
        const m = /^((?:Ctrl|Alt|Shift|Meta)\+)+(.+)$/.exec(sequence)
        if (m) { head = m[1]; key = m[2] }
        if (Qt.platform.os === "osx")
            head = head.replace(/Ctrl/g, "⌘").replace(/Shift/g, "⇧").replace(/Alt/g, "⌥").replace(/Meta/g, "⌘")
        return head + (glyphs[key] || key)
    }

    // El nombre de una tecla para escribirla en una secuencia de Qt.
    function keyName(key) {
        if (key >= 0x20 && key <= 0x7e) return String.fromCharCode(key)
        switch (key) {
        case 0x01000000: return "Escape"
        case 0x01000001: return "Tab"
        case 0x01000003: return "Backspace"
        case 0x01000004: return "Return"
        case 0x01000005: return "Enter"
        case 0x01000006: return "Insert"
        case 0x01000007: return "Delete"
        case 0x01000010: return "Home"
        case 0x01000011: return "End"
        case 0x01000012: return "Left"
        case 0x01000013: return "Up"
        case 0x01000014: return "Right"
        case 0x01000015: return "Down"
        case 0x01000016: return "PgUp"
        case 0x01000017: return "PgDown"
        }
        if (key >= 0x01000030 && key <= 0x0100003b) return "F" + (key - 0x01000030 + 1)
        return ""
    }

    // La secuencia de una pulsación. En macOS, ⌘ se escribe «Ctrl» (es lo que
    // Qt entiende) y el ⌃ físico se ignora: Qt lo traducía a ⌘ y el atajo
    // acabaría en una tecla que la persona no ha pulsado.
    function sequenceFromEvent(event) {
        const name = reg.keyName(event.key)
        if (!name) return ""
        const mods = event.modifiers
        let s = ""
        if (Qt.platform.os === "osx") {
            if (mods & Qt.ControlModifier) return ""   // el ⌃ físico no se puede asignar
            if (mods & Qt.MetaModifier) s += "Ctrl+"
        } else {
            if (mods & Qt.ControlModifier) s += "Ctrl+"
            if (mods & Qt.MetaModifier) s += "Meta+"
        }
        if (mods & Qt.AltModifier) s += "Alt+"
        if (mods & Qt.ShiftModifier) s += "Shift+"
        return s + name
    }

    // Sin acentos y en minúsculas: para que «dividir» encuentre «Dividir».
    function fold(text) {
        const t = (text || "").toString().toLowerCase()
        try { return t.normalize("NFD").replace(/[\u0300-\u036f]/g, "") }   // sin acentos
        catch (e) { return t }
    }

    // El registro entero en JSON: lo leen las pruebas y los agentes.
    function toJson() {
        const rows = []
        for (const e of reg.entries) {
            rows.push({
                id: e.id,
                scope: e.scope,
                description: e.description,
                "default": e.defaultSequences,
                effective: reg.allSequences(e.id),
                custom: reg.isCustom(e.id)
            })
        }
        return JSON.stringify({ shortcuts: rows })
    }
}
