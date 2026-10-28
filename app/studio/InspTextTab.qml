import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Pestaña TEXTO o FORMA: el contenido propio del clip (lo que se escribe o se
// dibuja). La animación por letra vive en la pestaña Animación.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: 0
    function focusText() { if (textPanel.visible) textPanel.focusText() }

    InspSection {
        key: "text.content"
        visible: pane.insp.isText
        title: qsTr("Texto y estilo")
        TextPanel {
            id: textPanel
            visible: pane.insp.isText
            Layout.fillWidth: true
            clipId: pane.insp.clipId
            style: pane.insp.clipData && pane.insp.clipData.text ? pane.insp.clipData.text : null
        }
    }
    InspSection {
        key: "shape.content"
        visible: !!pane.insp.clipData && pane.insp.clipData.kind === "shape"
        title: qsTr("Forma")
        ShapePanel {
            Layout.fillWidth: true
            clipId: pane.insp.clipId
            shape: pane.insp.clipData && pane.insp.clipData.shape ? pane.insp.clipData.shape : null
        }
    }
}
