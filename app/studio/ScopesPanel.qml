import QtQuick
import QtQuick.Layouts
import DeathcoreStudio

// Scopes del visor: forma de onda, desfile RGB, vectorscopio e histograma del
// fotograma que se ve (con efectos y etalonaje), más cifras rápidas. El motor
// solo los calcula mientras este panel está abierto.
Rectangle {
    id: sp
    property string mode: "wave"          // wave · parade · vector · hist
    readonly property var stats: Studio.scopeStats
    width: 312
    height: col.implicitHeight + 16
    radius: Theme.radiusCard
    color: Qt.rgba(0.05, 0.06, 0.08, 0.94)
    border.color: Theme.lineStrong
    Component.onCompleted: Studio.setScopesEnabled(visible)
    onVisibleChanged: Studio.setScopesEnabled(visible)
    Component.onDestruction: Studio.setScopesEnabled(false)

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        onPressed: (m) => m.accepted = true
        onWheel: (w) => w.accepted = true
    }

    ColumnLayout {
        id: col
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 2
            ChoiceChip { text: qsTr("Onda"); current: sp.mode === "wave"; onClicked: sp.mode = "wave" }
            ChoiceChip { text: qsTr("RGB"); current: sp.mode === "parade"; onClicked: sp.mode = "parade" }
            ChoiceChip { text: qsTr("Vector"); current: sp.mode === "vector"; onClicked: sp.mode = "vector" }
            ChoiceChip { text: qsTr("Histograma"); current: sp.mode === "hist"; onClicked: sp.mode = "hist" }
        }
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: sp.mode === "vector" ? 200 : 150
            Image {
                anchors.fill: parent
                fillMode: Image.PreserveAspectFit
                smooth: true
                cache: false
                source: "image://fx/scope_" + sp.mode + "?" + Studio.scopeRev
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Scope del fotograma actual")
            }
            // guías 0 · 50 · 100 % en onda y RGB
            Repeater {
                model: sp.mode === "wave" || sp.mode === "parade" ? [0, 0.5, 1] : []
                delegate: Item {
                    required property real modelData
                    width: parent.width
                    y: (1 - modelData) * (parent.height - 1)
                    Rectangle { width: parent.width; height: 1; color: Qt.rgba(1, 1, 1, 0.10) }
                    Text {
                        x: 2; y: modelData > 0.9 ? 1 : -12
                        text: Math.round(modelData * 100)
                        color: Theme.text4
                        font { family: Theme.mono; pixelSize: 12 }
                    }
                }
            }
        }
        // cifras: lo que más se mira al corregir
        GridLayout {
            Layout.fillWidth: true
            // en un dock estrecho las cifras van una debajo de otra
            columns: width >= 380 ? 2 : 1
            columnSpacing: 8
            rowSpacing: 1
            visible: !!sp.stats && sp.stats.mean_luma !== undefined
            component Stat: Text {
                color: Theme.text2
                font { family: Theme.mono; pixelSize: 12 }
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Stat { text: qsTr("Negro %1 · Blanco %2").arg(Math.round((sp.stats.black_point || 0) * 100)).arg(Math.round((sp.stats.white_point || 0) * 100)) }
            Stat { text: qsTr("Luz media %1").arg(Math.round((sp.stats.mean_luma || 0) * 100)) }
            Stat {
                text: qsTr("Recorte %1 % / %2 %").arg(sp.stats.clipped_blacks_pct || 0).arg(sp.stats.clipped_whites_pct || 0)
                color: (sp.stats.clipped_whites_pct || 0) > 2 || (sp.stats.clipped_blacks_pct || 0) > 5 ? Theme.snap : Theme.text2
            }
            Stat { text: qsTr("Dominante: %1").arg(sp.stats.color_cast || "—") }
        }
    }
}
