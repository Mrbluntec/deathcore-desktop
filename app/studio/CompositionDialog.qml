import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import DeathcoreStudio

// Ajustes de composición (como en After Effects): preajuste, ancho y alto en
// píxeles (con la proporción enlazada), fotogramas por segundo, duración fija
// o automática, color de fondo y resolución de la vista previa.
Popup {
    id: dlg
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 460
    modal: true
    focus: true                 // las teclas van al diálogo, no al campo que había detrás
    padding: 20
    background: Rectangle { radius: Theme.radiusCard; color: Theme.surface1; border.color: Theme.lineStrong }

    property int w: 1920
    property int h: 1080
    property bool linked: true
    property real fps: 0
    property bool autoDur: true
    property real durS: 10
    property string bg: ""
    property int preview: 0

    readonly property var presets: [
        { n: qsTr("HD 1080 · 16:9"), w: 1920, h: 1080 }, { n: qsTr("HD 720 · 16:9"), w: 1280, h: 720 }, { n: qsTr("4K UHD · 16:9"), w: 3840, h: 2160 },
        { n: qsTr("Vertical 9:16 (Reels, TikTok)"), w: 1080, h: 1920 }, { n: qsTr("Cuadrado 1:1"), w: 1080, h: 1080 },
        { n: qsTr("Feed 4:5"), w: 1080, h: 1350 }, { n: qsTr("Ultrawide 21:9"), w: 2520, h: 1080 }, { n: qsTr("Cine 2.39:1"), w: 2048, h: 858 }, { n: qsTr("Banner 3:1"), w: 1500, h: 500 }
    ]
    readonly property var fpsList: [0, 23.976, 24, 25, 29.97, 30, 50, 59.94, 60]

    function openSetup() {
        const c = Studio.composition || {}
        w = c.width || Studio.frameWidth; h = c.height || Studio.frameHeight
        fps = c.fps || 0
        autoDur = !(c.durationUs > 0)
        durS = c.durationUs > 0 ? c.durationUs / 1e6 : Math.max(1, (c.contentUs || Studio.duration) / 1e6)
        bg = c.background || ""
        preview = c.preview || 0
        open()
    }
    function apply() {
        Studio.setComposition({ width: w, height: h, fps: fps, durationUs: autoDur ? 0 : Math.round(durS * 1e6), background: bg, preview: preview })
        close()
    }
    function setW(v) { const a = h / Math.max(1, w); w = Math.max(16, Math.round(v / 2) * 2); if (linked) h = Math.max(16, Math.round(w * a / 2) * 2) }
    function setH(v) { const a = w / Math.max(1, h); h = Math.max(16, Math.round(v / 2) * 2); if (linked) w = Math.max(16, Math.round(h * a / 2) * 2) }

    component Combo: ComboBox {
        implicitHeight: 30
        font { family: Theme.sans; pixelSize: Theme.fontSmall }
        background: Rectangle { radius: 6; color: Theme.ink; border.color: parent.activeFocus ? Theme.interactive : Theme.line }
        contentItem: Text { leftPadding: 10; rightPadding: 24; text: parent.displayText; color: Theme.text1; verticalAlignment: Text.AlignVCenter; font: parent.font; elide: Text.ElideRight }
        indicator: Text { x: parent.width - 20; anchors.verticalCenter: parent.verticalCenter; text: "▾"; color: Theme.text3; font.pixelSize: 10 }
    }
    component Label: Text { color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } Layout.preferredWidth: 120 }
    component Num: TextField {
        implicitWidth: 90; implicitHeight: 28
        color: Theme.text1
        font { family: Theme.mono; pixelSize: 12 }
        selectByMouse: true
        validator: DoubleValidator { bottom: 0 }
        background: Rectangle { radius: 5; color: Theme.ink; border.color: parent.activeFocus ? Theme.interactive : Theme.line }
    }

    contentItem: ColumnLayout {
        spacing: 12
        Text { text: qsTr("Ajustes de composición"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold } }

        RowLayout {
            Label { text: qsTr("Preajuste") }
            Combo {
                id: presetBox
                Layout.fillWidth: true
                model: [qsTr("Personalizado")].concat(dlg.presets.map(p => p.n + "  ·  " + p.w + "×" + p.h))
                currentIndex: { const i = dlg.presets.findIndex(p => p.w === dlg.w && p.h === dlg.h); return i + 1 }
                onActivated: (i) => { if (i > 0) { dlg.w = dlg.presets[i - 1].w; dlg.h = dlg.presets[i - 1].h } }
            }
        }
        RowLayout {
            Label { text: qsTr("Ancho × alto") }
            Num { text: dlg.w; onEditingFinished: dlg.setW(Number(text)) }
            Text { text: "×"; color: Theme.text3 }
            Num { text: dlg.h; onEditingFinished: dlg.setH(Number(text)) }
            AbstractButton {
                implicitWidth: 28; implicitHeight: 28
                onClicked: dlg.linked = !dlg.linked
                contentItem: Text { text: dlg.linked ? "🔗" : "⛓"; opacity: dlg.linked ? 1 : 0.4; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                background: Rectangle { radius: 5; color: parent.hovered ? Theme.surface3 : "transparent" }
                ToolTip.visible: hovered; ToolTip.text: dlg.linked ? qsTr("Proporción enlazada") : qsTr("Proporción libre")
            }
        }
        Text {
            Layout.leftMargin: 124
            text: { const g = (a, b) => b ? g(b, a % b) : a; const d = g(dlg.w, dlg.h); return qsTr("Proporción %1:%2").arg(dlg.w / d).arg(dlg.h / d) }
            color: Theme.text3; font { family: Theme.mono; pixelSize: 10 }
        }
        RowLayout {
            Label { text: qsTr("Fotogramas/s") }
            Combo {
                Layout.fillWidth: true
                model: dlg.fpsList.map(f => f === 0 ? qsTr("Automático (el del video: %1)").arg(Math.round((Studio.composition && Studio.composition.detectedFps) || Studio.fps)) : String(f))
                currentIndex: Math.max(0, dlg.fpsList.findIndex(f => Math.abs(f - dlg.fps) < 0.01))
                onActivated: (i) => dlg.fps = dlg.fpsList[i]
            }
        }
        RowLayout {
            Label { text: qsTr("Duración") }
            CheckBox { id: autoBox; text: qsTr("Automática"); checked: dlg.autoDur; onToggled: dlg.autoDur = checked
                contentItem: Text { leftPadding: autoBox.indicator.width + 6; text: autoBox.text; color: Theme.text1; verticalAlignment: Text.AlignVCenter; font { family: Theme.sans; pixelSize: Theme.fontSmall } } }
            Num { enabled: !dlg.autoDur; text: dlg.durS.toFixed(2); onEditingFinished: dlg.durS = Math.max(0.1, Number(text)) }
            Text { text: qsTr("s"); color: Theme.text3 }
        }
        RowLayout {
            Label { text: qsTr("Fondo") }
            Rectangle {
                implicitWidth: 28; implicitHeight: 28; radius: 5
                color: dlg.bg ? dlg.bg : "transparent"
                border.color: Theme.lineStrong
                Text { anchors.centerIn: parent; visible: !dlg.bg; text: "∅"; color: Theme.text3 }
                MouseArea { anchors.fill: parent; onClicked: colorDlg.open() }
            }
            Text { Layout.fillWidth: true; text: dlg.bg ? dlg.bg.toUpperCase() : qsTr("Transparente (negro al exportar)"); color: Theme.text2; font { family: Theme.mono; pixelSize: 11 } }
            TextButton { visible: !!dlg.bg; text: qsTr("Quitar"); onClicked: dlg.bg = "" }
        }
        RowLayout {
            Label { text: qsTr("Vista previa") }
            Repeater {
                model: [qsTr("Auto"), qsTr("Completa"), qsTr("Mitad"), qsTr("Tercio"), qsTr("Cuarto")]
                delegate: ChoiceChip { required property string modelData; required property int index; text: modelData; current: dlg.preview === index; onClicked: dlg.preview = index }
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("El tamaño de la composición es el real: los píxeles de posición y la exportación por defecto. La vista previa se dibuja a una fracción para ir fluida.")
            color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            TextButton { text: qsTr("Cancelar"); onClicked: dlg.close() }
            TextButton { text: qsTr("Aceptar"); onClicked: dlg.apply() }
        }
    }
    ColorDialog {
        id: colorDlg
        selectedColor: dlg.bg ? dlg.bg : "#000000"
        onAccepted: dlg.bg = selectedColor.toString()
    }
}
