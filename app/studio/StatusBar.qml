import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Barra de estado enriquecida: composición · resolución · fps · profundidad de
// bits a la izquierda; estado de vista previa GPU, métricas y acceso al Log a la derecha.
Rectangle {
    id: bar
    signal logRequested()
    color: Theme.surface0
    Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

    readonly property string aspectStr: {
        const w = Studio.frameWidth, h = Studio.frameHeight
        if (w * 9 === h * 16) return "16:9"
        if (w * 16 === h * 9) return "9:16"
        if (w === h) return "1:1"
        if (w * 5 === h * 4) return "4:5"
        return w + ":" + h
    }

    RowLayout {
        anchors { fill: parent; leftMargin: Theme.s3; rightMargin: Theme.s3 }
        spacing: Theme.s3

        Text {
            text: qsTr("Composición: %1").arg(Studio.projectName)
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        Text { text: "|"; color: Theme.text4; font.pixelSize: Theme.fontMeta }
        Text {
            text: "%1×%2 (%3)  |  %4 fps  |  %5".arg(Studio.frameWidth).arg(Studio.frameHeight).arg(bar.aspectStr).arg(Math.round(Studio.fps)).arg(Studio.floatWorkspace ? qsTr("32 bits (float)") : qsTr("8 bits (SDR)"))
            color: Theme.text3
            font { family: Theme.mono; pixelSize: Theme.fontMeta }
        }

        Item { Layout.fillWidth: true }

        Rectangle {
            Layout.preferredWidth: 7
            Layout.preferredHeight: 7
            radius: 3.5
            color: Studio.error ? Theme.danger : (Studio.engineReady ? Theme.interactive : Theme.snap)
        }
        Text {
            text: Studio.error ? Studio.error
                : Studio.engineReady ? qsTr("Render de vista previa: GPU · %1").arg(Studio.engineInfo)
                : qsTr("Iniciando motor…")
            color: Studio.error ? Theme.danger : Theme.text2
            elide: Text.ElideRight
            Layout.maximumWidth: 340
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Text {
            text: (Studio.playing ? qsTr("Reproduciendo") : qsTr("En pausa")) + (Studio.modified ? qsTr(" · sin guardar") : "")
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
