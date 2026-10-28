import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio
import QtQuick.Dialogs

// Pestaña EFECTOS: la pila de efectos del clip en orden de aplicación, con sus
// parámetros. Los efectos se añaden desde la biblioteca (pestaña Efectos).
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: Theme.s2

    FileDialog {
        id: lutDialog
        property int fxIndex: 0
        title: qsTr("Cargar LUT")
        nameFilters: [qsTr("LUT (*.cube *.png *.tif *.tiff)"), qsTr("Todos (*)")]
        onAccepted: Studio.loadLut(pane.insp.clipId, fxIndex, selectedFile)
    }
    Text {
        visible: !!pane.insp.clipData && pane.insp.clipData.fx.length === 0
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Sin efectos. Abra la pestaña Efectos de la biblioteca (a la izquierda) y haga doble clic en uno: se añade al clip elegido.")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
    // modelo por CUENTA (no la lista): cada paso de un arrastre publica
    // una lista nueva y recrearía las tarjetas a mitad del gesto
    Repeater {
        model: pane.insp.clipData ? pane.insp.clipData.fx.length : 0
        delegate: Rectangle {
            id: fxCard
            required property int index
            readonly property var modelData: pane.insp.clipData && pane.insp.clipData.fx[index] ? pane.insp.clipData.fx[index] : ({ name: "", params: [] })
            Layout.fillWidth: true
            Layout.preferredHeight: fxCol.implicitHeight + 16
            radius: Theme.radiusButton
            color: Theme.surface1
            border.color: Theme.line
            ColumnLayout {
                id: fxCol
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
                spacing: 2
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    Text { text: (fxCard.index + 1) + "."; color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                    Text {
                        Layout.fillWidth: true
                        text: Theme.effectLabel(fxCard.modelData.name)
                        elide: Text.ElideRight
                        color: Theme.text1
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                    }
                    IconButton { name: "trash"; tip: qsTr("Quitar efecto"); size: 26; onClicked: Studio.removeEffect(pane.insp.clipId, fxCard.index) }
                }
                Text {
                    visible: fxCard.modelData.params.length === 0
                    text: qsTr("Sin parámetros ajustables.")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                // editores propios de etalonaje
                CurvesEditor {
                    visible: fxCard.modelData.name === "curves"
                    Layout.fillWidth: true
                    clipId: pane.insp.clipId
                    fxIndex: fxCard.index
                    curves: fxCard.modelData.curves || []
                }
                ColorWheels {
                    visible: fxCard.modelData.name === "color_wheels"
                    Layout.fillWidth: true
                    clipId: pane.insp.clipId
                    fxIndex: fxCard.index
                    params: fxCard.modelData.params
                }
                RowLayout {
                    visible: fxCard.modelData.name === "lut"
                    Layout.fillWidth: true
                    Text {
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                        text: fxCard.modelData.asset ? fxCard.modelData.asset.split("/").pop() : qsTr("Sin LUT cargada")
                        color: fxCard.modelData.asset ? Theme.text1 : Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                    TextButton { text: qsTr("Cargar LUT…"); onClicked: { lutDialog.fxIndex = fxCard.index; lutDialog.open() } }
                }
                Repeater {
                    id: paramRep
                    // en las ruedas, solo la saturación y el desplazamiento quedan como deslizadores
                    readonly property var list: fxCard.modelData.name === "color_wheels"
                           ? fxCard.modelData.params.filter(p => p.name === "saturation" || p.name.indexOf("offset_") === 0)
                           : fxCard.modelData.params
                    model: list.length
                    delegate: PropertyRow {
                        required property int index
                        readonly property var modelData: paramRep.list[index] || ({ name: "", min: 0, max: 1, step: 0.01, keys: [], def: 0 })
                        label: Theme.paramLabel(modelData.name)
                        clipId: pane.insp.clipId
                        fxIndex: fxCard.index
                        prop: modelData.name
                        pdata: modelData
                        min: modelData.min
                        max: modelData.max
                        factor: modelData.max <= 1 && modelData.min >= -1 && modelData.step < 1 ? 100 : 1
                        unit: factor === 100 ? " %" : ""
                    }
                }
            }
        }
    }
}
