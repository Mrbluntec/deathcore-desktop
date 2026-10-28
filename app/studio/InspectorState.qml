pragma Singleton
import QtQuick
import QtCore

// Estado del inspector que sobrevive a la sesión: qué grupos plegó la persona
// (InspSection) y la última pestaña de cada clase de selección. Un singleton
// para que cualquier pestaña lo lea sin cablear propiedades a mano.
QtObject {
    id: st
    // {clave: abierto}: solo guarda lo que la persona cambió; el resto usa el
    // valor por defecto de cada grupo.
    property var openMap: ({})
    property string lastTab: "transform"

    function sectionOpen(key, def) {
        const m = st.openMap                      // dependencia: re-evalúa al cambiar
        return Object.prototype.hasOwnProperty.call(m, key) ? !!m[key] : def
    }
    function setSectionOpen(key, open) {
        const m = Object.assign({}, st.openMap)
        m[key] = open
        st.openMap = m
        store.sections = JSON.stringify(m)
    }

    property Settings store: Settings {
        category: "inspector"
        property string sections: "{}"
        property alias lastTab: st.lastTab
    }
    Component.onCompleted: {
        try { st.openMap = JSON.parse(store.sections) || ({}) } catch (e) { st.openMap = ({}) }
    }
}
