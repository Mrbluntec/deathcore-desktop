import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Título: contenido, tipografía, color, contorno, sombra y caja. Cada cambio
// redibuja la imagen del título en el motor; escribir o arrastrar un
// deslizador cuenta como UN paso de deshacer.
ColumnLayout {
    id: tp
    property int clipId: 0
    property var style: null
    spacing: Theme.s2

    readonly property var swatches: ["#ffffffff", "#ff0a0b0f", "#ff34e5a0", "#ff8b5cf6", "#ffffb547", "#ffff5a6e", "#ff5ab4ff", "#ffda291c"]
    function focusText() { area.forceActiveFocus(); area.selectAll() }
    function set(k, v) { const m = {}; m[k] = v; Studio.setTextStyle(tp.clipId, m) }

    component Label2: Text { color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }
    component Swatches: Row {
        id: sw
        property string current
        signal picked(string c)
        spacing: 4
        Repeater {
            model: tp.swatches
            AbstractButton {
                required property string modelData
                width: 22; height: 22
                focusPolicy: Qt.StrongFocus
                Accessible.name: qsTr("Color %1").arg(modelData)
                onClicked: sw.picked(modelData)
                background: Rectangle {
                    radius: 11
                    color: "#" + parent.modelData.slice(3)
                    border.width: sw.current.toLowerCase().slice(-6) === parent.modelData.toLowerCase().slice(-6) || parent.visualFocus ? 2 : 1
                    border.color: sw.current.toLowerCase().slice(-6) === parent.modelData.toLowerCase().slice(-6) || parent.visualFocus ? Theme.interactive : Theme.lineStrong
                }
            }
        }
    }
    component Toggle: Switch {
        id: tg
        indicator: Rectangle {
            implicitWidth: 30; implicitHeight: 18; radius: 9
            x: tg.leftPadding; y: (tg.height - height) / 2
            color: tg.checked ? Theme.interactive : Theme.surface3
            border { width: tg.visualFocus ? 2 : 0; color: Theme.text1 }
            Rectangle {
                width: 14; height: 14; radius: 7; y: 2
                x: tg.checked ? parent.width - width - 2 : 2
                color: tg.checked ? Theme.ink : Theme.text3
            }
        }
    }
    component SlimSlider: Slider {
        id: ss
        signal committed(real v)
        onPressedChanged: { if (pressed) Studio.beginGesture(); else Studio.endGesture(true) }
        onMoved: committed(value)
        background: Rectangle {
            x: ss.leftPadding; y: ss.topPadding + ss.availableHeight / 2 - 2
            width: ss.availableWidth; height: 4; radius: 2; color: Theme.surface3
            Rectangle { width: ss.visualPosition * parent.width; height: 4; radius: 2; color: Theme.interactive }
        }
        handle: Rectangle {
            x: ss.leftPadding + ss.visualPosition * (ss.availableWidth - width)
            y: ss.topPadding + ss.availableHeight / 2 - 6
            width: 12; height: 12; radius: 6; color: Theme.text1
            border { width: ss.visualFocus ? 2 : 0; color: Theme.interactive }
        }
    }

    // ── contenido ──
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(120, Math.max(56, area.implicitHeight + 12))
        radius: Theme.radiusControl
        color: Theme.surface2
        border.width: area.activeFocus ? 2 : 1
        border.color: area.activeFocus ? Theme.interactive : Theme.line
        ScrollView {
            anchors.fill: parent
            anchors.margins: 6
            TextArea {
                id: area
                Binding on text { value: tp.style ? tp.style.text : ""; when: !area.activeFocus; restoreMode: Binding.RestoreNone }
                wrapMode: TextArea.Wrap
                color: Theme.text1
                selectionColor: Theme.interactiveTint
                font { family: Theme.sans; pixelSize: Theme.fontBase }
                background: null
                Accessible.name: qsTr("Texto del título")
                // Escribir = un solo paso de deshacer; el motor redibuja a los 120 ms de la última tecla.
                // una ráfaga de tecleo = un paso de deshacer (abre con la primera
                // tecla, cierra a 1,2 s de la última o al salir del campo)
                property bool burst: false
                onActiveFocusChanged: if (!activeFocus) finish()
                onTextChanged: if (activeFocus) {
                    if (!burst) { burst = true; Studio.beginGesture() }
                    typing.restart(); idle.restart()
                }
                function commit() { if (tp.style && tp.style.text !== text) tp.set("text", text) }
                function finish() {
                    if (typing.running) { typing.stop(); commit() }
                    idle.stop()
                    if (burst) { burst = false; Studio.endGesture(true) }
                }
                Keys.onShortcutOverride: (e) => e.accepted = (e.key === Qt.Key_Escape)
                Keys.onEscapePressed: focus = false
            }
        }
        Timer { id: typing; interval: 120; onTriggered: area.commit() }
        Timer { id: idle; interval: 1200; onTriggered: area.finish() }
    }

    // ── tipografía ──
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.s2
        ComboBox {
            id: family
            Layout.fillWidth: true
            implicitHeight: 30
            model: Studio.fontFamilies()
            editable: true
            currentIndex: tp.style ? Math.max(0, model.indexOf(tp.style.family)) : 0
            onActivated: tp.set("family", currentText)
            onAccepted: if (find(editText) >= 0) tp.set("family", editText)
            Accessible.name: qsTr("Tipografía")
            font { family: tp.style ? tp.style.family : Theme.sans; pixelSize: Theme.fontSmall }
            background: Rectangle { radius: Theme.radiusControl; color: Theme.surface2; border.color: family.activeFocus ? Theme.interactive : Theme.line; border.width: family.activeFocus ? 2 : 1 }
            contentItem: TextField {
                text: family.editText
                color: Theme.text1
                font: family.font
                background: null
                leftPadding: 8
                onAccepted: family.accepted()
                onTextEdited: family.editText = text
            }
        }
        Text { text: tp.style ? Math.round(tp.style.size) + " px" : ""; color: Theme.text2; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
    }
    SlimSlider {
        Layout.fillWidth: true
        from: 20; to: 320; stepSize: 1
        value: tp.style ? tp.style.size : 96
        onCommitted: (v) => tp.set("size", v)
        Accessible.name: qsTr("Tamaño del texto")
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: [[400, qsTr("Regular")], [600, qsTr("Semi")], [700, qsTr("Bold")], [800, qsTr("Extra")]]
            ChoiceChip {
                required property var modelData
                text: modelData[1]
                current: !!tp.style && tp.style.weight === modelData[0]
                onClicked: tp.set("weight", modelData[0])
            }
        }
    }
    // ── texto sobre un camino (como la herramienta de After Effects) ──
    RowLayout {
        Layout.fillWidth: true
        Label2 { Layout.fillWidth: true; text: qsTr("Sobre un camino") }
        Toggle {
            checked: !!tp.style && !!tp.style.onPath
            onToggled: tp.set("onPath", checked)
            Accessible.name: qsTr("Texto sobre un camino")
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: !!tp.style && !!tp.style.onPath
        spacing: Theme.s2
        RowLayout {
            Layout.fillWidth: true
            Label2 { Layout.fillWidth: true; text: qsTr("Inicio en el camino") }
            Text { text: tp.style ? Math.round((tp.style.pathStart || 0) * 100) + " %" : ""; color: Theme.text2; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
        }
        SlimSlider {
            Layout.fillWidth: true
            from: 0; to: 100; stepSize: 1
            value: tp.style ? (tp.style.pathStart || 0) * 100 : 0
            onCommitted: (v) => tp.set("pathStart", v / 100)
            Accessible.name: qsTr("Dónde empieza el texto en el camino")
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("Arrastra los puntos en el visor; con ⌥ añades uno y con ⌥ clic lo quitas. El texto va en una línea y se ajusta al camino.")
            color: Theme.text3
            wrapMode: Text.WordWrap
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        enabled: !tp.style || !tp.style.onPath
        opacity: enabled ? 1 : 0.4
        Label2 { Layout.fillWidth: true; text: qsTr("Alineación") }
        Repeater {
            model: [[0, "⇤"], [1, "≡"], [2, "⇥"]]
            ChoiceChip {
                required property var modelData
                Layout.fillWidth: false
                implicitWidth: 40
                text: modelData[1]
                current: !!tp.style && tp.style.align === modelData[0]
                onClicked: tp.set("align", modelData[0])
                ToolTip.text: [qsTr("Alinear a la izquierda"), qsTr("Centrar"), qsTr("Alinear a la derecha")][modelData[0]]
            }
        }
    }
    Label2 { text: qsTr("Color") }
    Swatches { current: tp.style ? tp.style.color : ""; onPicked: (c) => tp.set("color", c) }

    // ── contorno, sombra, caja ──
    RowLayout {
        Layout.fillWidth: true
        Label2 { Layout.fillWidth: true; text: qsTr("Contorno") }
        Toggle { checked: !!tp.style && tp.style.stroke; onToggled: tp.set("stroke", checked); Accessible.name: qsTr("Contorno") }
    }
    ColumnLayout {
        visible: !!tp.style && tp.style.stroke
        Layout.fillWidth: true
        Swatches { current: tp.style ? tp.style.strokeColor : ""; onPicked: (c) => tp.set("strokeColor", c) }
        SlimSlider { Layout.fillWidth: true; from: 1; to: 30; value: tp.style ? tp.style.strokeWidth : 6; onCommitted: (v) => tp.set("strokeWidth", v); Accessible.name: qsTr("Grosor del contorno") }
    }
    RowLayout {
        Layout.fillWidth: true
        Label2 { Layout.fillWidth: true; text: qsTr("Sombra") }
        Toggle { checked: !!tp.style && tp.style.shadow; onToggled: tp.set("shadow", checked); Accessible.name: qsTr("Sombra") }
    }
    RowLayout {
        Layout.fillWidth: true
        Label2 { Layout.fillWidth: true; text: qsTr("Caja de fondo") }
        Toggle { checked: !!tp.style && tp.style.box; onToggled: tp.set("box", checked); Accessible.name: qsTr("Caja de fondo") }
    }
    Swatches { visible: !!tp.style && tp.style.box; current: tp.style ? tp.style.boxColor : ""; onPicked: (c) => tp.set("boxColor", c) }
}
