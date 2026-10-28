import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Entrada y salida de la CAPA entera (la pista): entra al empezar su primer
// clip y sale al terminar el último, por encima de los cortes entre clips.
// Lo usan la pestaña Transformar (vista de capas) y el inspector de pista.
ColumnLayout {
    id: lio
    property var layerData: null          // la pista publicada (Studio.tracks)
    Layout.fillWidth: true
    spacing: Theme.s2

    Repeater {
        model: lio.layerData ? [{ which: true, label: qsTr("Entrada") }, { which: false, label: qsTr("Salida") }] : []
        delegate: ColumnLayout {
            id: lt
            required property var modelData
            Layout.fillWidth: true
            spacing: 4
            readonly property int kind: modelData.which ? (lio.layerData.layerIn || 0) : (lio.layerData.layerOut || 0)
            readonly property real secs: modelData.which ? (lio.layerData.layerInS || 0.5) : (lio.layerData.layerOutS || 0.5)
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text {
                    Layout.preferredWidth: 70
                    text: lt.modelData.label
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
                ComboBox {
                    Layout.fillWidth: true
                    model: [qsTr("Ninguna"), qsTr("Fundido"), qsTr("Desde la izquierda"), qsTr("Desde la derecha"),
                            qsTr("Desde arriba"), qsTr("Desde abajo"), qsTr("Zoom")]
                    currentIndex: lt.kind
                    onActivated: (i) => Studio.setLayerTransition(lio.layerData.index, lt.modelData.which, i, lt.secs)
                    Accessible.name: qsTr("%1 de la capa").arg(lt.modelData.label)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: lt.kind !== 0
                spacing: 6
                Text {
                    Layout.preferredWidth: 70
                    text: qsTr("Duración")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                SpinBox {
                    Layout.fillWidth: true
                    from: 5; to: 1000; stepSize: 5
                    value: Math.round(lt.secs * 100)
                    editable: true
                    textFromValue: (v) => (v / 100).toFixed(2) + " s"
                    valueFromText: (t) => Math.round(parseFloat(t.replace(",", ".")) * 100)
                    onValueModified: Studio.setLayerTransition(lio.layerData.index, lt.modelData.which, lt.kind, value / 100)
                    Accessible.name: qsTr("Duración de la %1 de la capa").arg(lt.modelData.label.toLowerCase())
                }
            }
        }
    }
}
