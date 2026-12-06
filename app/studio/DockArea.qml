import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import DeathcoreStudio

// Contenedor acoplable estilo After Effects: barra de pestañas modificable con
// cierre (×), reordenamiento, movimiento entre Docks (Izquierda ↔ Derecha) y
// botón "+" para añadir cualquier panel de Deathcore Studio.
Rectangle {
    id: dock
    property string side: "left"         // "left" | "right"
    property var tabs: []
    property string activeTab: ""
    default property alias contentItem: contentHost.data
    readonly property alias hostItem: contentHost

    signal tabActivated(string id)
    signal tabClosed(string id)
    signal tabAdded(string id)
    signal tabMovedToOtherSide(string id)
    signal tabShifted(string id, int delta)

    color: Theme.glassBg
    radius: Theme.radiusPanel
    border.width: 1
    border.color: Theme.glassBorder
    clip: true

    // Reflejo especular superior de cristal
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 14; rightMargin: 14; topMargin: 1 }
        height: 1
        color: Theme.glassSpecular
        z: 10
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── Barra de pestañas estilo After Effects (Glassmorphism) ────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            color: Theme.glassBgSoft
            z: 5

            Rectangle {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 1
                color: Theme.line
            }

            RowLayout {
                anchors { fill: parent; leftMargin: 6; rightMargin: 6 }
                spacing: 4

                Flickable {
                    id: tabFlick
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentWidth: tabRow.implicitWidth
                    contentHeight: height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    Row {
                        id: tabRow
                        height: parent.height
                        spacing: 3

                        Repeater {
                            model: dock.tabs
                            delegate: Rectangle {
                                id: tabBtn
                                required property string modelData
                                required property int index
                                readonly property var info: WorkspaceLayout.infoOf(modelData)
                                readonly property bool current: dock.activeTab === modelData
                                width: tabInner.implicitWidth + 20
                                height: 32
                                y: 4
                                radius: 6
                                color: current ? Theme.surface0 : (tMa.containsMouse ? Theme.surface1 : "transparent")
                                border.width: current ? 1 : 0
                                border.color: current ? Theme.lineStrong : "transparent"

                                // Línea superior de acento en la pestaña activa (firma AE)
                                Rectangle {
                                    visible: tabBtn.current
                                    anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 6; rightMargin: 6 }
                                    height: 2
                                    radius: 1
                                    color: Theme.accent
                                }

                                // Tapa el borde inferior de la pestaña activa para fundirla con el panel
                                Rectangle {
                                    visible: tabBtn.current
                                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 1; rightMargin: 1 }
                                    height: 3
                                    color: Theme.surface0
                                }

                                Row {
                                    id: tabInner
                                    anchors.centerIn: parent
                                    spacing: 6

                                    IconImage {
                                        anchors.verticalCenter: parent.verticalCenter
                                        source: "icons/" + tabBtn.info.icon + ".svg"
                                        sourceSize: Qt.size(13, 13)
                                        color: tabBtn.current ? Theme.accentLight : (tMa.containsMouse ? Theme.text1 : Theme.text3)
                                    }

                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: tabBtn.info.label
                                        color: tabBtn.current ? Theme.text1 : (tMa.containsMouse ? Theme.text2 : Theme.text3)
                                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: tabBtn.current ? Font.Bold : Font.DemiBold }
                                    }

                                    // Botón cerrar pestaña (SVG)
                                    Rectangle {
                                        visible: dock.tabs.length > 0 && (tMa.containsMouse || tabBtn.current)
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 16
                                        height: 16
                                        radius: 4
                                        color: closeMa.containsMouse ? Theme.surface3 : "transparent"
                                        IconImage {
                                            anchors.centerIn: parent
                                            source: "icons/close.svg"
                                            sourceSize: Qt.size(10, 10)
                                            color: closeMa.containsMouse ? Theme.text1 : Theme.text3
                                        }
                                        MouseArea {
                                            id: closeMa
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: dock.tabClosed(tabBtn.modelData)
                                        }
                                    }
                                }

                                MouseArea {
                                    id: tMa
                                    anchors.fill: parent
                                    anchors.rightMargin: 24
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: (m) => {
                                        if (m.button === Qt.RightButton) {
                                            tabCtxMenu.panelId = tabBtn.modelData
                                            tabCtxMenu.panelIndex = tabBtn.index
                                            tabCtxMenu.popup()
                                            return
                                        }
                                        dock.tabActivated(tabBtn.modelData)
                                    }
                                }
                            }
                        }
                    }
                }

                // Botón "+" para añadir cualquier panel como pestaña en este Dock
                AbstractButton {
                    id: addTabBtn
                    Layout.preferredWidth: 26
                    Layout.preferredHeight: 26
                    hoverEnabled: true
                    onClicked: addMenu.popup(addTabBtn, 0, addTabBtn.height + 2)
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Añadir pestaña a este panel (estilo After Effects)")
                    contentItem: IconImage {
                        anchors.centerIn: parent
                        source: "icons/plus.svg"
                        sourceSize: Qt.size(13, 13)
                        color: addTabBtn.hovered ? Theme.accentLight : Theme.text2
                    }
                    background: Rectangle {
                        radius: 5
                        color: addTabBtn.hovered ? Theme.surface2 : Theme.surface1
                        border.color: addTabBtn.hovered ? Theme.accent : Theme.line
                    }
                }
            }
        }

        // ── Contenido del Dock ───────────────────────────────────────────
        Item {
            id: contentHost
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
        }
    }

    // Menú contextual de cada pestaña (mover dock, reordenar, cerrar)
    Menu {
        id: tabCtxMenu
        property string panelId: ""
        property int panelIndex: -1
        MenuItem {
            text: dock.side === "left" ? qsTr("Mover al panel derecho →") : qsTr("← Mover al panel izquierdo")
            onTriggered: dock.tabMovedToOtherSide(tabCtxMenu.panelId)
        }
        MenuItem {
            text: qsTr("Mover pestaña a la izquierda")
            enabled: tabCtxMenu.panelIndex > 0
            onTriggered: dock.tabShifted(tabCtxMenu.panelId, -1)
        }
        MenuItem {
            text: qsTr("Mover pestaña a la derecha")
            enabled: tabCtxMenu.panelIndex >= 0 && tabCtxMenu.panelIndex < dock.tabs.length - 1
            onTriggered: dock.tabShifted(tabCtxMenu.panelId, 1)
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Cerrar pestaña")
            onTriggered: dock.tabClosed(tabCtxMenu.panelId)
        }
    }

    // Menú "+" de catálogo de paneles acoplables
    Menu {
        id: addMenu
        Repeater {
            model: WorkspaceLayout.catalog
            delegate: MenuItem {
                required property var modelData
                readonly property bool alreadyHere: dock.tabs.indexOf(modelData.id) >= 0
                text: (alreadyHere ? "✓ " : "+ ") + modelData.label + "  (" + modelData.cat + ")"
                onTriggered: dock.tabAdded(modelData.id)
            }
        }
    }
}
