import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Barra de estado: estado del motor a la izquierda, métricas a la derecha y
// el acceso al Log (con el número de avisos y errores aún no vistos).
Rectangle {
    id: bar
    signal logRequested()
    color: Theme.surface0
    Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

    RowLayout {
        anchors { fill: parent; leftMargin: Theme.s3; rightMargin: Theme.s3 }
        spacing: Theme.s4
        Rectangle {
            Layout.preferredWidth: 6
            Layout.preferredHeight: 6
            radius: 3
            color: Studio.error ? Theme.danger : (Studio.engineReady ? Theme.interactive : Theme.snap)
        }
        Text {
            text: Studio.error ? Studio.error : (Studio.engineReady ? Studio.engineInfo : qsTr("Iniciando motor…"))
            color: Studio.error ? Theme.danger : Theme.text3
            elide: Text.ElideRight
            Layout.fillWidth: true
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Text {
            text: (Studio.playing ? qsTr("Reproduciendo") : qsTr("En pausa")) + (Studio.modified ? qsTr(" · cambios sin guardar") : "")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        AbstractButton {
            id: logBtn
            Layout.fillHeight: true
            leftPadding: 8
            rightPadding: 8
            focusPolicy: Qt.StrongFocus
            onClicked: bar.logRequested()
            Accessible.name: AppLog.unseenProblems > 0 ? qsTr("Abrir el log: %1 avisos o errores nuevos").arg(AppLog.unseenProblems) : qsTr("Abrir el log")
            ToolTip.visible: hovered
            ToolTip.delay: 500
            ToolTip.text: qsTr("Log de la aplicación (⌥⌘L)")
            readonly property color tone: AppLog.errors > 0 && AppLog.unseenProblems > 0 ? Theme.danger
                                        : AppLog.unseenProblems > 0 ? Theme.snap : Theme.text3
            contentItem: Row {
                spacing: 5
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Log")
                    color: logBtn.hovered ? Theme.text1 : logBtn.tone
                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                }
                Rectangle {
                    visible: AppLog.unseenProblems > 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(16, n.implicitWidth + 8); height: 14; radius: 7
                    color: logBtn.tone
                    Text { id: n; anchors.centerIn: parent; text: AppLog.unseenProblems; color: Theme.ink; font { family: Theme.mono; pixelSize: 10; weight: Font.Medium } }
                }
            }
            background: Rectangle {
                color: logBtn.hovered ? Theme.surface2 : "transparent"
                border.width: logBtn.visualFocus ? 2 : 0
                border.color: Theme.interactive
            }
        }
        Text {
            text: Studio.timecode(Studio.duration)
            color: Theme.text3
            font { family: Theme.mono; pixelSize: Theme.fontMeta }
        }
    }
}
