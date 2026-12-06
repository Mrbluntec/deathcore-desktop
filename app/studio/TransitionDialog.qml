import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Transición entre dos clips pegados (a → b). Cada miniatura es el motor
// dibujando ESE cruce sobre los dos clips reales, a mitad de camino. Un clic
// la aplica (un paso de deshacer); la duración se ajusta abajo.
Popup {
    id: dlg
    property int aId: 0
    property int bId: 0
    readonly property var a: { Studio.tracks; return Project.find(aId) }
    readonly property var b: { Studio.tracks; return Project.find(bId) }
    readonly property int current: a && a.clip ? a.clip.transitionOut : 0
    // 1 = centrada en el corte (por defecto en las nuevas), 0 = al final del primer clip
    readonly property int align: a && a.clip && a.clip.transitionOut > 0 ? (a.clip.transitionAlign || 0) : 1
    readonly property real maxDur: a && b ? Math.min(a.clip.duration, b.clip.duration) : 1e6
    property real duration: 800000          // µs: la del cruce actual o 0,8 s

    function openFor(aClip, bClip) {
        aId = aClip; bId = bClip
        const cur = Project.find(aClip)
        duration = cur && cur.clip.transitionOut > 0 ? cur.clip.transitionDur : Math.min(800000, maxDur)
        open()
        Studio.requestTransitionThumbs(aId, bId, duration)
    }
    function apply(type) { Studio.setTransition(aId, bId, type, Math.min(duration, maxDur)) }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 80 : 900, 900)
    height: Math.min(parent ? parent.height - 80 : 700, 700)
    modal: true
    focus: true
    padding: 20
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }

    // Si a y b dejan de estar pegados (se movieron o borraron), no hay cruce que editar.
    Connections {
        target: Studio
        function onProjectChanged() {
            if (dlg.opened && (!dlg.a || !dlg.b || Math.abs(dlg.b.clip.start - (dlg.a.clip.start + dlg.a.clip.duration)) > 1)) dlg.close()
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.s3

        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: qsTr("Transición")
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
                }
                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: dlg.a && dlg.b ? qsTr("%1  →  %2").arg(dlg.a.clip.name).arg(dlg.b.clip.name) : ""
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
            }
            TextButton {
                kind: "danger"
                iconName: "trash"
                text: qsTr("Quitar")
                enabled: dlg.current > 0
                onClicked: Studio.clearTransition(dlg.aId, dlg.bId)
            }
            IconButton { name: "close"; tip: qsTr("Cerrar (Esc)"); onClicked: dlg.close() }
        }

        GridView {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            cellWidth: Math.floor(width / 5)
            cellHeight: Math.round(cellWidth * 9 / 16) + 30
            model: Theme.transitions
            activeFocusOnTab: true
            keyNavigationEnabled: true
            Keys.onShortcutOverride: (e) => { if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter) e.accepted = true }
            Keys.onReturnPressed: if (currentIndex >= 0) dlg.apply(Theme.transitions[currentIndex].type)
            Keys.onEnterPressed: if (currentIndex >= 0) dlg.apply(Theme.transitions[currentIndex].type)
            ScrollBar.vertical: ScrollBar { contentItem: Rectangle { implicitWidth: 6; radius: 3; color: Theme.surface3 } }
            delegate: Item {
                id: tile
                required property var modelData
                required property int index
                readonly property string thumbName: "tr_" + modelData.type
                readonly property int version: Studio.thumbVersions[thumbName] || 0
                readonly property bool applied: dlg.current === modelData.type
                width: GridView.view.cellWidth
                height: GridView.view.cellHeight
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Aplicar transición %1").arg(modelData.name)

                Rectangle {
                    id: frame
                    x: 4; y: 4
                    width: parent.width - 8
                    height: Math.round(width * 9 / 16)
                    radius: Theme.radiusControl
                    color: Theme.surface2
                    clip: true
                    Text {
                        anchors.centerIn: parent
                        visible: tile.version === 0
                        text: qsTr("Dibujando…")
                        color: Theme.text4
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                    Image {
                        anchors.fill: parent
                        visible: tile.version > 0
                        source: tile.version > 0 ? "image://fx/" + tile.thumbName + "?" + tile.version : ""
                        cache: false
                        asynchronous: true
                        fillMode: Image.PreserveAspectCrop
                        sourceSize: Qt.size(224, 126)
                    }
                    Rectangle {
                        anchors.fill: parent
                        radius: parent.radius
                        color: "transparent"
                        border.width: tile.applied || (tile.GridView.isCurrentItem && grid.activeFocus) ? 2 : (tm.containsMouse ? 1 : 0)
                        border.color: tile.applied || grid.activeFocus ? Theme.interactive : Theme.lineStrong
                    }
                }
                Text {
                    anchors { left: parent.left; right: parent.right; top: frame.bottom; topMargin: 4; leftMargin: 6; rightMargin: 6 }
                    text: tile.modelData.name
                    elide: Text.ElideRight
                    color: tile.applied ? Theme.interactive : Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: tile.applied ? Font.Bold : Font.DemiBold }
                }
                MouseArea {
                    id: tm
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: { grid.currentIndex = tile.index; dlg.apply(tile.modelData.type) }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.s3
            Text { text: qsTr("Duración"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            Slider {
                id: durSlider
                Layout.fillWidth: true
                from: 100000
                to: Math.max(100000, Math.min(3000000, dlg.maxDur))
                value: dlg.duration
                Accessible.name: qsTr("Duración de la transición")
                onMoved: {
                    dlg.duration = value
                    if (dlg.current > 0) Studio.setTransition(dlg.aId, dlg.bId, dlg.current, value)
                }
                onPressedChanged: {
                    if (pressed) Studio.beginGesture()
                    else { Studio.endGesture(true); Studio.requestTransitionThumbs(dlg.aId, dlg.bId, dlg.duration) }
                }
                background: Rectangle {
                    x: durSlider.leftPadding; y: durSlider.topPadding + durSlider.availableHeight / 2 - 2
                    width: durSlider.availableWidth; height: 4; radius: 2; color: Theme.surface3
                    Rectangle { width: durSlider.visualPosition * parent.width; height: 4; radius: 2; color: Theme.interactive }
                }
                handle: Rectangle {
                    x: durSlider.leftPadding + durSlider.visualPosition * (durSlider.availableWidth - width)
                    y: durSlider.topPadding + durSlider.availableHeight / 2 - 7
                    width: 14; height: 14; radius: 7; color: Theme.text1
                    border { width: durSlider.visualFocus ? 2 : 0; color: Theme.interactive }
                }
            }
            Text {
                Layout.preferredWidth: 56
                horizontalAlignment: Text.AlignRight
                text: (dlg.duration / 1e6).toFixed(2) + " s"
                color: Theme.text1
                font { family: Theme.mono; pixelSize: Theme.fontSmall }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Posición"); color: Theme.text2; Layout.preferredWidth: 64; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            ChoiceChip {
                text: qsTr("Centrada en el corte")
                current: dlg.align === 1
                enabled: dlg.current > 0
                onClicked: { Studio.setTransition(dlg.aId, dlg.bId, dlg.current, Math.min(dlg.duration, dlg.maxDur), 1); Studio.requestTransitionThumbs(dlg.aId, dlg.bId, dlg.duration) }
            }
            ChoiceChip {
                text: qsTr("Al final del primero")
                current: dlg.align === 0
                enabled: dlg.current > 0
                onClicked: { Studio.setTransition(dlg.aId, dlg.bId, dlg.current, Math.min(dlg.duration, dlg.maxDur), 0); Studio.requestTransitionThumbs(dlg.aId, dlg.bId, dlg.duration) }
            }
            Item { Layout.fillWidth: true }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: dlg.current > 0
                  ? (dlg.align === 1
                     ? qsTr("Aplicada: %1, centrada en el corte: empieza antes del corte y termina después. Si un clip no tiene material de sobra, se sostiene su último o primer fotograma.").arg(Theme.transitionLabel(dlg.current))
                     : qsTr("Aplicada: %1. Ocupa el final del primer clip; nunca dura más que el clip más corto.").arg(Theme.transitionLabel(dlg.current)))
                  : qsTr("Clic en una transición para aplicarla. Cada miniatura es el cruce real entre estos dos clips, a mitad de camino.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }
}
