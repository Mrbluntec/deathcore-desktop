import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Bienvenida: qué es esto y por dónde empezar. Aparece la primera vez que
// se abre la app y también desde el menú Ayuda («¿Qué es esto?»).
//
// No es un manual: es la puerta de entrada. Cada botón lleva a la acción
// de verdad (abrir un proyecto, ver los atajos, Preferences).
Popup {
    id: dlg
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 560
    modal: true
    focus: true
    padding: 28
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.65) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 16; color: Theme.surface1; border.color: Theme.lineStrong }

    signal tourRequested()
    signal openProjectRequested()
    signal shortcutsRequested()
    signal preferencesRequested()

    contentItem: ColumnLayout {
        spacing: Theme.s2

        // ── cabecera ────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Rectangle {
                Layout.preferredWidth: 48; Layout.preferredHeight: 48; radius: 12
                color: Theme.surface2
                border { width: 1; color: Theme.line }
                Image {
                    anchors.fill: parent
                    anchors.margins: 4
                    source: "icons/app_icon.png"
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: "Deathcore Studio"
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Editor de vídeo y motion graphics: una línea de tiempo de verdad, efectos en la GPU y un asistente de IA que hace lo que le pidas.")
                    wrapMode: Text.WordWrap
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line; Layout.topMargin: 10; Layout.bottomMargin: 6 }

        // ── por dónde empezar ───────────────────────────────────────
        Text {
            text: qsTr("POR DÓNDE EMPEZAR")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }

        Repeater {
            model: [
                { icon: "▤", title: qsTr("Trae tu material"),
                  body: qsTr("Arrastra un vídeo a la ventana o usa Archivo › Importar medios (⌘I). La app ya viene con una escena de ejemplo para trastear."),
                  action: qsTr("Abrir un proyecto…") },
                { icon: "✂", title: qsTr("Corta y monta"),
                  body: qsTr("Corta con Ctrl+B donde esté el cabezal, arrastra los bordes para ajustar, y haz roll o slide sobre las uniones."),
                  action: qsTr("Ver los atajos") },
                { icon: "✦", title: qsTr("Pídelo al asistente"),
                  body: qsTr("El asistente (⌘J) entiende el proyecto: «pon un título», «oscurece el fondo», «exporta a ProRes con alfa»."),
                  action: qsTr("Abrir el asistente") }
            ]
            delegate: Rectangle {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredHeight: bodyCol.implicitHeight + 16
                radius: Theme.radiusControl
                color: Theme.surface0
                border { width: 1; color: Theme.line }
                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 12
                    Text {
                        text: modelData.icon
                        color: Theme.interactive
                        font { family: Theme.sans; pixelSize: 18; weight: Font.Bold }
                        Layout.preferredWidth: 24
                        horizontalAlignment: Text.AlignHCenter
                    }
                    ColumnLayout {
                        id: bodyCol
                        Layout.fillWidth: true
                        spacing: 3
                        Text {
                            text: modelData.title
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.body
                            wrapMode: Text.WordWrap
                            color: Theme.text3
                            font { family: Theme.sans; pixelSize: Theme.fontMeta }
                        }
                    }
                }
            }
        }

        Item { Layout.fillWidth: true; Layout.preferredHeight: 6 }

        // ── botones ─────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextButton {
                text: qsTr("Recorrido rápido (2 min)")
                onClicked: { dlg.close(); dlg.tourRequested() }
            }
            TextButton {
                text: qsTr("Abrir un proyecto…")
                onClicked: { dlg.close(); dlg.openProjectRequested() }
            }
            TextButton {
                text: qsTr("Ver los atajos")
                onClicked: { dlg.close(); dlg.shortcutsRequested() }
            }
            TextButton {
                text: qsTr("Preferencias…")
                onClicked: { dlg.close(); dlg.preferencesRequested() }
            }
            Item { Layout.fillWidth: true }
            TextButton {
                kind: "primary"
                text: qsTr("Empezar")
                onClicked: dlg.close()
            }
        }

        Text {
            Layout.fillWidth: true
            text: qsTr("El manual completo está en Ayuda › Manual (F1).")
            wrapMode: Text.WordWrap
            color: Theme.text4
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }
}
