import QtQuick
import QtQuick.Controls.Basic
import DeathcoreStudio

// Aviso breve abajo a la derecha. No bloquea: se cierra solo o con Esc.
Popup {
    id: toast
    property string text
    property bool error: false
    property int burst: 0                 // avisos seguidos mientras estaba abierto
    function show(t, isError) {
        if (opened && t === text) burst++; else burst = 0
        text = t; error = isError
        if (opened) timer.restart(); else open()
    }

    parent: Overlay.overlay
    x: parent ? parent.width - width - 24 : 0
    y: parent ? parent.height - height - 48 : 0
    width: Math.min(420, label.implicitWidth + 40)
    padding: 14
    // Ni Esc ni modal: un Popup abierto con CloseOnEscape bloquea TODOS los
    // atajos de la ventana mientras se ve (espacio, J/K/L, ⌘Z…). Se cierra
    // solo, o con un clic encima.
    closePolicy: Popup.NoAutoClose
    onOpened: timer.restart()

    Timer { id: timer; interval: toast.error ? 7000 : 4500; onTriggered: toast.close() }

    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.medium; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.quick; easing.type: Easing.InCubic } }

    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface2
        border.color: toast.error ? Theme.danger : Theme.lineStrong
        // franja de estado: no solo color, también forma (WCAG 1.4.1)
        Rectangle { width: 3; height: parent.height - 16; x: 6; y: 8; radius: 2; color: toast.error ? Theme.danger : Theme.interactive }
    }
    leftPadding: 22
    contentItem: Text {
        id: label
        text: (toast.error ? "⚠  " : "") + toast.text + (toast.burst > 0 ? "  ×" + (toast.burst + 1) : "")
        wrapMode: Text.WordWrap
        color: Theme.text1
        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
        Accessible.role: Accessible.AlertMessage
        MouseArea { anchors.fill: parent; anchors.margins: -14; cursorShape: Qt.PointingHandCursor; onClicked: toast.close() }
    }
}
