import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Grupo plegable de una pestaña del inspector: cabecera (‹▸› título · cuenta ·
// acciones) y su contenido debajo. Lo que la persona pliega se recuerda entre
// sesiones (por `key`, en los ajustes del inspector), así cada uno deja a la
// vista solo lo que usa.
//
// Uso:
//   InspSection {
//       key: "transform.composite"; title: qsTr("Composición")
//       trailing: Component { IconButton { … } }      // opcional
//       PropertyRow { … }                              // el contenido
//   }
ColumnLayout {
    id: sec
    property string key
    property string title
    property string count: ""            // un número o una etiqueta corta junto al título
    property bool accent: false          // el grupo tiene algo activo (3D encendido, máscaras…)
    property bool defaultOpen: true
    property Component trailing: null
    // Lo publica el InspectorPanel (Settings): ¿está abierta?
    readonly property bool open: InspectorState.sectionOpen(key, defaultOpen)
    default property alias content: body.data

    Layout.fillWidth: true
    spacing: 0

    // ── cabecera ─────────────────────────────────────────────────
    Item {
        Layout.fillWidth: true
        Layout.preferredHeight: 38
        AbstractButton {
            id: head
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; right: trail.left; rightMargin: 4 }
            focusPolicy: Qt.StrongFocus
            hoverEnabled: true
            Accessible.role: Accessible.Button
            Accessible.name: (sec.open ? qsTr("Plegar %1") : qsTr("Desplegar %1")).arg(sec.title)
            onClicked: InspectorState.setSectionOpen(sec.key, !sec.open)
            background: Rectangle {
                radius: Theme.radiusControl
                color: head.hovered ? Theme.surface2 : "transparent"
                border { width: head.visualFocus ? 2 : 0; color: Theme.interactive }
            }
            contentItem: RowLayout {
                spacing: 6
                IconImage {
                    Layout.leftMargin: 2
                    source: "icons/chevron-right.svg"
                    sourceSize: Qt.size(14, 14)
                    color: head.hovered ? Theme.text1 : Theme.text3
                    rotation: sec.open ? 90 : 0
                    Behavior on rotation { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
                }
                Text {
                    text: sec.title
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold; letterSpacing: 0.2 }
                }
                Rectangle {
                    visible: sec.count.length > 0
                    Layout.preferredHeight: 16
                    Layout.preferredWidth: Math.max(16, cnt.implicitWidth + 10)
                    radius: 8
                    color: sec.accent ? Theme.interactiveTint : Theme.surface3
                    Text {
                        id: cnt
                        anchors.centerIn: parent
                        text: sec.count
                        color: sec.accent ? Theme.interactive : Theme.text2
                        font { family: Theme.mono; pixelSize: 10; weight: Font.Medium }
                    }
                }
                Rectangle {
                    visible: sec.accent && sec.count.length === 0
                    Layout.preferredWidth: 6; Layout.preferredHeight: 6; radius: 3
                    color: Theme.interactive
                }
                Item { Layout.fillWidth: true }
            }
        }
        Loader {
            id: trail
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            sourceComponent: sec.trailing
            width: item ? item.implicitWidth : 0
        }
    }

    // ── contenido ────────────────────────────────────────────────
    ColumnLayout {
        id: body
        visible: sec.open
        Layout.fillWidth: true
        Layout.leftMargin: 4
        Layout.topMargin: 2
        Layout.bottomMargin: Theme.s3
        spacing: Theme.s2
    }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }
}
