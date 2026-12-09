import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Panel MOTION TOOLS: secuencia, claves, anclaje y profundidad sobre la
// selección, en una sola pestaña acoplable. Llama a las mismas órdenes que
// un agente por MCP.
Flickable {
    id: pane
    clip: true
    contentWidth: width
    contentHeight: body.implicitHeight + 2 * Theme.s3
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    property int offset: 5
    property int step: 1
    property int easeIn: 70
    property int easeOut: 70
    readonly property bool ready: Commands.currentClip > 0 || Commands.selection.length > 0

    // Sin "clips", el registro usa la selección de la línea de tiempo.
    function run(command, args) { Commands.run(command, args) }

    component Heading: Text {
        Layout.topMargin: Theme.s2
        color: Theme.text3
        font { family: Theme.mono; pixelSize: Theme.fontMeta; weight: Font.Medium; capitalization: Font.AllUppercase }
    }

    component Tile: Button {
        id: tile
        property string glyph
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        implicitHeight: 54
        padding: 4
        enabled: pane.ready
        focusPolicy: Qt.StrongFocus
        Accessible.name: text
        contentItem: Column {
            spacing: 5
            IconImage {
                anchors.horizontalCenter: parent.horizontalCenter
                source: "icons/mt-" + tile.glyph + ".svg"
                sourceSize: Qt.size(20, 20)
                color: !tile.enabled ? Theme.text4 : (tile.hovered ? Theme.interactive : Theme.text1)
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: tile.text
                color: tile.enabled ? Theme.text2 : Theme.text4
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }
        background: Rectangle {
            radius: Theme.radiusButton
            color: tile.down ? Theme.surface3 : (tile.hovered ? Theme.surface2 : Theme.surface1)
            border { width: tile.visualFocus ? 2 : 1; color: tile.visualFocus ? Theme.interactive : Theme.line }
        }
    }

    component Row4: GridLayout {
        id: grid
        property string command
        property var items
        property var extra: ({})
        Layout.fillWidth: true
        columns: 4
        columnSpacing: 4
        rowSpacing: 4
        Repeater {
            model: grid.items
            delegate: Tile {
                required property var modelData
                glyph: modelData.id
                text: modelData.label
                onClicked: pane.run(grid.command, Object.assign({ action: modelData.id }, grid.extra))
            }
        }
    }

    component Stepper: RowLayout {
        id: st
        property string label
        property int value
        property int by: 1
        property int to: 999
        signal picked(int v)
        Layout.fillWidth: true
        spacing: 2
        Text { Layout.fillWidth: true; elide: Text.ElideRight; text: st.label; color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
        IconButton { name: "chevron-down"; tip: qsTr("Menos") + " · " + st.label; size: 26; onClicked: st.picked(Math.max(1, st.value - st.by)) }
        Text { Layout.preferredWidth: 24; horizontalAlignment: Text.AlignHCenter; text: st.value; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontSmall } }
        IconButton { name: "chevron-up"; tip: qsTr("Más") + " · " + st.label; size: 26; onClicked: st.picked(Math.min(st.to, st.value + st.by)) }
    }

    ColumnLayout {
        id: body
        x: Theme.s3
        y: Theme.s3
        width: pane.width - 2 * Theme.s3
        spacing: 6

        Text {
            visible: !pane.ready
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Seleccione una o varias capas en la línea de tiempo.")
            color: Theme.snap
            font { family: Theme.sans; pixelSize: Theme.fontSmall }
        }

        Heading { text: qsTr("Curva") }
        Row4 {
            command: "motion_keys"
            items: [
                { id: "linear", label: qsTr("Lineal") }, { id: "hold", label: qsTr("Mantener") },
                { id: "ease", label: qsTr("Suave") }, { id: "ease_in", label: qsTr("Acelerar") },
                { id: "ease_out", label: qsTr("Frenar") }, { id: "back", label: qsTr("Pasarse") },
                { id: "elastic", label: qsTr("Elástico") }, { id: "bounce", label: qsTr("Rebote") }
            ]
        }

        Stepper { label: qsTr("Influencia de entrada %"); value: pane.easeIn; by: 5; to: 100; onPicked: (v) => pane.easeIn = v }
        Stepper { label: qsTr("Influencia de salida %"); value: pane.easeOut; by: 5; to: 100; onPicked: (v) => pane.easeOut = v }
        Row4 {
            command: "motion_keys"
            extra: ({ "in": pane.easeIn, "out": pane.easeOut })
            items: [ { id: "bezier", label: qsTr("Aplicar ease") } ]
        }

        Heading { text: qsTr("Loop") }
        Row4 {
            command: "motion_keys"
            items: [
                { id: "cycle", label: qsTr("Ciclo") }, { id: "pingpong", label: qsTr("Ida y vuelta") },
                { id: "offset", label: qsTr("Acumular") }, { id: "continue", label: qsTr("Continuar") }
            ]
        }

        Heading { text: qsTr("Keyframes") }
        Row4 {
            command: "motion_keys"
            items: [
                { id: "clone", label: qsTr("Clonar") }, { id: "clone_reverse", label: qsTr("Invertido") },
                { id: "snap", label: qsTr("Al cuadro") }
            ]
        }

        Heading { text: qsTr("Secuencia") }
        Row4 {
            command: "motion_sequence"
            extra: ({ offset: pane.offset, step: pane.step })
            items: [
                { id: "down", label: qsTr("Abajo") }, { id: "up", label: qsTr("Arriba") },
                { id: "random", label: qsTr("Azar") }, { id: "chain", label: qsTr("Encadenar") }
            ]
        }
        Stepper { label: qsTr("Desfase (cuadros)"); value: pane.offset; onPicked: (v) => pane.offset = v }
        Stepper { label: qsTr("Capas por grupo"); value: pane.step; onPicked: (v) => pane.step = v }

        Heading { text: qsTr("Anclaje · 3D") }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.s2
            Grid {
                columns: 3
                spacing: 2
                Repeater {
                    model: 9
                    delegate: Button {
                        id: dot
                        required property int index
                        width: 26
                        height: 26
                        enabled: pane.ready
                        Accessible.name: qsTr("Anclaje") + " " + (index + 1)
                        onClicked: pane.run("motion_anchor", { x: index % 3 - 1, y: Math.floor(index / 3) - 1 })
                        background: Rectangle {
                            radius: Theme.radiusClip
                            color: dot.hovered ? Theme.surface3 : Theme.surface1
                            border { width: dot.visualFocus ? 2 : 1; color: dot.visualFocus ? Theme.interactive : Theme.line }
                            Rectangle {
                                anchors.centerIn: parent
                                width: 6; height: 6; radius: 3
                                color: !dot.enabled ? Theme.text4 : (dot.hovered ? Theme.interactive : Theme.text2)
                            }
                        }
                    }
                }
            }
            Row4 {
                columns: 3
                command: "motion_depth"
                items: [
                    { id: "toggle_3d", label: qsTr("3D") }, { id: "distribute", label: qsTr("Repartir Z") },
                    { id: "reset_rotation", label: qsTr("Giro 0") }
                ]
            }
        }
    }
}
