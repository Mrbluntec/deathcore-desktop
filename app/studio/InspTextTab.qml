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

    ChoiceChip {
        visible: pane.insp.clipId > 0 && (pane.insp.isText || (!!pane.insp.clipData && pane.insp.clipData.kind === "shape"))
        Layout.fillWidth: true
        Layout.bottomMargin: Theme.s2
        iconName: "cube"
        current: true
        text: pane.insp.isText ? qsTr("Convertir texto a Letras 3D extruidas") : qsTr("Extrudir esta figura a Objeto 3D")
        ToolTip.text: qsTr("Genera una versión 3D real con volumen, luz de estudio y rotación animable")
        onClicked: Studio.extrudeClipTo3D(pane.insp.clipId, 0.28)
    }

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
            insp: pane.insp
            clipId: pane.insp.clipId
            shape: pane.insp.clipData && pane.insp.clipData.shape ? pane.insp.clipData.shape : null
        }
    }
}
