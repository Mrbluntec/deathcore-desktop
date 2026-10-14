import QtQuick
import QtQuick.Controls.Basic
import DeathcoreStudio

// Interruptor con los tokens de la app (el mismo que el del panel de texto).
Switch {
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
            Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        }
    }
}
