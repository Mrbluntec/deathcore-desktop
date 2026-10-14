import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Comportamientos del clip (como los "behaviors" de Apple Motion): movimiento
// sin keyframes, apilable y no destructivo. Cada fila: qué hace, sobre qué
// propiedad, Intensidad y Velocidad. Se ve en vivo en el visor y se exporta igual.
ColumnLayout {
    id: bp
    property int clipId: 0
    property var list: []            // [{type, target, amount, speed, enabled, …}]
    spacing: Theme.s2

    readonly property var types: Studio.behaviorTypes()
    readonly property var targets: [
        { id: "pos_x", name: qsTr("Posición X") }, { id: "pos_y", name: qsTr("Posición Y") },
        { id: "scale", name: qsTr("Escala") }, { id: "rotation", name: qsTr("Giro") }, { id: "opacity", name: qsTr("Opacidad") }
    ]
    function typeName(id) { for (const t of types) if (t.id === id) return t.name; return id }
    function copyList() { return (list || []).map(b => Object.assign({}, b)) }
    function commit(l) { Studio.setBehaviors(bp.clipId, l) }
    function change(i, k, v) { const l = copyList(); l[i][k] = v; commit(l) }

    component Knob: RowLayout {
        id: kn
        property string label
        property string key
        property int rowIndex: 0
        property real value
        property real from: 0
        property real to: 3
        property string suffix: ""
        Layout.fillWidth: true
        Text { Layout.preferredWidth: 64; text: kn.label; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
        Slider {
            id: sl
            Layout.fillWidth: true
            from: kn.from; to: kn.to; stepSize: 0.05
            value: kn.value
            onPressedChanged: if (!pressed) bp.change(kn.rowIndex, kn.key, value)
            Keys.onReleased: (e) => { if (e.key === Qt.Key_Left || e.key === Qt.Key_Right) bp.change(kn.rowIndex, kn.key, value) }
            Accessible.name: kn.label
            background: Rectangle {
                x: sl.leftPadding; y: sl.topPadding + sl.availableHeight / 2 - 2
                width: sl.availableWidth; height: 4; radius: 2; color: Theme.surface3
                Rectangle { width: sl.visualPosition * parent.width; height: 4; radius: 2; color: "#b9a0ff" }
            }
            handle: Rectangle {
                x: sl.leftPadding + sl.visualPosition * (sl.availableWidth - width)
                y: sl.topPadding + sl.availableHeight / 2 - 6
                width: 12; height: 12; radius: 6; color: Theme.text1
                border { width: sl.visualFocus ? 2 : 0; color: Theme.interactive }
            }
        }
        Text { Layout.preferredWidth: 40; horizontalAlignment: Text.AlignRight; text: sl.value.toFixed(2) + kn.suffix; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
    }

    RowLayout {
        Layout.fillWidth: true
        Text {
            Layout.fillWidth: true
            text: (bp.list || []).length ? qsTr("%n activo(s)", "", (bp.list || []).filter(b => b.enabled).length) : qsTr("Movimiento sin keyframes")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        AbstractButton {
            id: addBtn
            implicitHeight: 26
            implicitWidth: addTxt.implicitWidth + 22
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Añadir comportamiento")
            onClicked: addMenu.open()
            contentItem: Text { id: addTxt; text: qsTr("＋ Añadir"); color: Theme.ink; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold } }
            background: Rectangle { radius: 13; color: addBtn.hovered ? "#4ff0b2" : Theme.interactive; border { width: addBtn.visualFocus ? 2 : 0; color: Theme.text1 } }
            Menu {
                id: addMenu
                y: addBtn.height + 4
                Repeater {
                    model: bp.types
                    MenuItem {
                        required property var modelData
                        text: modelData.name
                        ToolTip.visible: hovered
                        ToolTip.text: modelData.hint
                        onTriggered: {
                            const l = bp.copyList()
                            const b = { type: modelData.id, target: modelData.target, amount: 1, speed: modelData.speed, enabled: true }
                            if (modelData.id === "expression") b.expr = "wiggle(2, 20)"
                            l.push(b); bp.commit(l)
                        }
                    }
                }
            }
        }
    }

    Repeater {
        model: bp.list || []
        Rectangle {
            id: row
            required property var modelData
            required property int index
            Layout.fillWidth: true
            implicitHeight: col.implicitHeight + 16
            radius: Theme.radiusControl + 2
            color: Theme.surface1
            border { width: 1; color: Theme.line }
            opacity: modelData.enabled ? 1 : 0.55
            ColumnLayout {
                id: col
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Rectangle { Layout.preferredWidth: 6; Layout.preferredHeight: 6; radius: 3; color: row.modelData.enabled ? "#b9a0ff" : Theme.text4 }
                    Text { text: bp.typeName(row.modelData.type); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                    Text { text: qsTr("en"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    ComboBox {
                        id: tgt
                        Layout.fillWidth: true
                        implicitHeight: 24
                        model: bp.targets
                        textRole: "name"
                        currentIndex: Math.max(0, bp.targets.findIndex(t => t.id === row.modelData.target))
                        onActivated: (i) => bp.change(row.index, "target", bp.targets[i].id)
                        Accessible.name: qsTr("Propiedad que mueve")
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                        background: Rectangle { radius: 5; color: Theme.surface2; border { width: tgt.visualFocus ? 2 : 1; color: tgt.visualFocus ? Theme.interactive : Theme.line } }
                        contentItem: Text { leftPadding: 6; text: tgt.displayText; color: Theme.text1; verticalAlignment: Text.AlignVCenter; font: tgt.font; elide: Text.ElideRight }
                    }
                    AbstractButton {
                        implicitWidth: 22; implicitHeight: 22
                        Accessible.name: row.modelData.enabled ? qsTr("Apagar") : qsTr("Encender")
                        onClicked: bp.change(row.index, "enabled", !row.modelData.enabled)
                        contentItem: Text { text: row.modelData.enabled ? "◉" : "○"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: parent.hovered ? Theme.text1 : Theme.text3; font.pixelSize: 13 }
                        background: null
                        ToolTip.visible: hovered; ToolTip.text: Accessible.name
                    }
                    AbstractButton {
                        implicitWidth: 22; implicitHeight: 22
                        Accessible.name: qsTr("Quitar comportamiento")
                        onClicked: { const l = bp.copyList(); l.splice(row.index, 1); bp.commit(l) }
                        contentItem: Text { text: "✕"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: parent.hovered ? Theme.danger : Theme.text3; font.pixelSize: 12 }
                        background: null
                    }
                }
                // expresión: el código, con su error si no compila
                ColumnLayout {
                    visible: row.modelData.type === "expression"
                    Layout.fillWidth: true
                    spacing: 4
                    property string error: ""
                    id: exprBox
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(48, code.implicitHeight + 10)
                        radius: 5
                        color: Theme.ink
                        border { width: code.activeFocus ? 2 : 1; color: exprBox.error ? Theme.danger : (code.activeFocus ? Theme.interactive : Theme.line) }
                        TextEdit {
                            id: code
                            anchors { fill: parent; margins: 5 }
                            text: row.modelData.expr || ""
                            color: Theme.text1
                            wrapMode: TextEdit.Wrap
                            selectByMouse: true
                            font { family: Theme.mono; pixelSize: 11 }
                            Accessible.name: qsTr("Código de la expresión")
                            function apply() {
                                if (text === (row.modelData.expr || "")) return
                                exprBox.error = Studio.checkExpression(text)
                                if (!exprBox.error) bp.change(row.index, "expr", text)
                            }
                            onActiveFocusChanged: if (!activeFocus) apply()
                            Keys.onPressed: (e) => { if ((e.key === Qt.Key_Return || e.key === Qt.Key_Enter) && (e.modifiers & Qt.ControlModifier)) { apply(); e.accepted = true } }
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: exprBox.error ? exprBox.error : qsTr("value · time · wiggle(f, a) · linear() · ease() · Math.sin() — ⌘↩ aplica. Posición en px, giro en °, escala y opacidad en %.")
                        color: exprBox.error ? Theme.danger : Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                }
                Knob { visible: row.modelData.type !== "expression"; rowIndex: row.index; label: qsTr("Intensidad"); key: "amount"; value: row.modelData.amount; from: 0; to: 4 }
                Knob {
                    visible: row.modelData.type !== "ramp" && row.modelData.type !== "expression"
                    rowIndex: row.index
                    label: qsTr("Velocidad"); key: "speed"; value: row.modelData.speed; from: 0.1; to: 8; suffix: "/s"
                }
            }
        }
    }
}
