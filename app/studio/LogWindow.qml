import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import DeathcoreStudio

// Ventana Log: todo lo que pasa en la aplicación, en vivo. Motor, Qt/QML,
// FFmpeg y cada acción del editor. Se abre desde Ventana › Log (⌥⌘L) o desde
// el indicador de la barra de estado. El mismo texto queda en un archivo.
Window {
    id: logWin
    objectName: "logWindow"
    title: qsTr("Log — Deathcore Studio")
    width: 1000
    height: 620
    minimumWidth: 680
    minimumHeight: 320
    color: Theme.ink

    property bool follow: true          // pegado al final mientras llegan entradas
    property int selectedRow: -1
    property bool autoScrolling: false

    function present() {
        show(); raise(); requestActivate()
        AppLog.markSeen()
        if (follow) Qt.callLater(toEnd)
    }
    function toEnd() { autoScrolling = true; list.positionViewAtEnd(); autoScrolling = false }
    function levelColor(l) { return l === 3 ? Theme.danger : l === 2 ? Theme.snap : l === 1 ? Theme.interactive : Theme.text4 }
    function levelName(l) { return l === 3 ? qsTr("ERROR") : l === 2 ? qsTr("AVISO") : l === 1 ? qsTr("INFO") : qsTr("DEBUG") }

    onActiveChanged: if (active) AppLog.markSeen()
    Connections {
        target: AppLog
        function onCountsChanged() { if (logWin.visible && logWin.active) AppLog.markSeen() }
        function onFilterChanged() { logWin.selectedRow = -1 }
    }

    Shortcut { sequences: ShortcutRegistry.sequences("log.copy"); onActivated: logWin.selectedRow >= 0 ? AppLog.copyRow(logWin.selectedRow) : AppLog.copyVisible() }
    Shortcut { sequences: ShortcutRegistry.sequences("log.find"); onActivated: search.forceActiveFocus() }
    Shortcut { sequences: ShortcutRegistry.sequences("log.close"); onActivated: logWin.close() }

    // Botón compacto de la barra: filtro de nivel o interruptor.
    component Chip: AbstractButton {
        id: chip
        property color dot: "transparent"
        property int count: -1   // sin checkable: el estado lo fija `checked` (binding)
        implicitHeight: 28
        leftPadding: 10
        rightPadding: 10
        focusPolicy: Qt.StrongFocus
        Accessible.name: text
        contentItem: Row {
            spacing: 6
            Rectangle {
                visible: chip.dot.a > 0
                anchors.verticalCenter: parent.verticalCenter
                width: 6; height: 6; radius: 3; color: chip.dot
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: chip.text
                color: chip.checked ? Theme.text1 : (chip.hovered ? Theme.text1 : Theme.text2)
                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: chip.checked ? Font.Bold : Font.DemiBold }
            }
            Text {
                visible: chip.count >= 0
                anchors.verticalCenter: parent.verticalCenter
                text: chip.count
                color: chip.count > 0 ? chip.dot : Theme.text4
                font { family: Theme.mono; pixelSize: Theme.fontMeta }
            }
        }
        background: Rectangle {
            radius: Theme.radiusControl
            color: chip.checked ? Theme.surface3 : (chip.hovered ? Theme.surface2 : "transparent")
            border.width: chip.visualFocus ? 2 : (chip.checked ? 1 : 0)
            border.color: chip.visualFocus ? Theme.interactive : Theme.lineStrong
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── barra de herramientas ─────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }

            RowLayout {
                anchors { fill: parent; leftMargin: Theme.s3; rightMargin: Theme.s3 }
                spacing: Theme.s2

                Row {
                    spacing: 2
                    Accessible.role: Accessible.Grouping
                    Accessible.name: qsTr("Nivel mínimo")
                    Repeater {
                        model: [
                            { level: 0, label: qsTr("Todo"), count: -1 },
                            { level: 1, label: qsTr("Info"), count: -1 },
                            { level: 2, label: qsTr("Avisos"), count: AppLog.warnings },
                            { level: 3, label: qsTr("Errores"), count: AppLog.errors }
                        ]
                        delegate: Chip {
                            required property var modelData
                            text: modelData.label
                            count: modelData.count
                            dot: modelData.level >= 2 ? logWin.levelColor(modelData.level) : "transparent"
                            checked: AppLog.minLevel === modelData.level
                            onClicked: AppLog.minLevel = modelData.level
                        }
                    }
                }

                Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 20; color: Theme.line }

                TextField {
                    id: search
                    Layout.preferredWidth: 260
                    implicitHeight: 30
                    leftPadding: 30
                    placeholderText: qsTr("Buscar en el log  (⌘F)")
                    placeholderTextColor: Theme.text4
                    color: Theme.text1
                    selectionColor: Theme.interactiveTint
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    onTextChanged: AppLog.filter = text
                    Keys.onEscapePressed: { text = ""; list.forceActiveFocus() }
                    Accessible.name: qsTr("Buscar en el log")
                    background: Rectangle {
                        radius: Theme.radiusControl
                        color: Theme.surface2
                        border.width: search.activeFocus ? 2 : 1
                        border.color: search.activeFocus ? Theme.interactive : Theme.line
                        IconImage {
                            x: 9; anchors.verticalCenter: parent.verticalCenter
                            source: "icons/search.svg"; sourceSize: Qt.size(14, 14); color: Theme.text3
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                Chip {
                    text: logWin.follow ? qsTr("Siguiendo") : qsTr("Seguir")
                    dot: logWin.follow ? Theme.interactive : Theme.text4
                    checked: logWin.follow
                    onClicked: { logWin.follow = !logWin.follow; if (logWin.follow) logWin.toEnd() }
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Mantener a la vista las entradas nuevas")
                }
                TextButton {
                    kind: "ghost"
                    text: logWin.selectedRow >= 0 ? qsTr("Copiar línea") : qsTr("Copiar")
                    onClicked: logWin.selectedRow >= 0 ? AppLog.copyRow(logWin.selectedRow) : AppLog.copyVisible()
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: logWin.selectedRow >= 0 ? qsTr("Copia la línea seleccionada (⌘C)") : qsTr("Copia todo lo que se ve con el filtro actual (⌘C)")
                }
                TextButton {
                    kind: "ghost"
                    text: qsTr("Mostrar archivo")
                    enabled: AppLog.filePath.length > 0
                    onClicked: AppLog.revealFile()
                }
                TextButton {
                    kind: "danger"
                    iconName: "trash"
                    text: qsTr("Limpiar")
                    enabled: AppLog.total > 0
                    onClicked: { AppLog.clear(); logWin.selectedRow = -1 }
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Vacía esta vista. El archivo de la sesión no se toca.")
                }
            }
        }

        // ── cabecera de columnas ──────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Theme.surface1
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
            Row {
                anchors { left: parent.left; leftMargin: 14; verticalCenter: parent.verticalCenter }
                Repeater {
                    model: [[qsTr("Hora"), 100], [qsTr("Nivel"), 62], [qsTr("Origen"), 108], [qsTr("Mensaje"), 200]]
                    Text {
                        required property var modelData
                        width: modelData[1]
                        text: modelData[0]
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                    }
                }
            }
        }

        // ── entradas ──────────────────────────────────────────────────
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: AppLog
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            activeFocusOnTab: true
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Entradas del log")
            ScrollBar.vertical: ScrollBar {
                id: vbar
                policy: ScrollBar.AsNeeded
                contentItem: Rectangle { implicitWidth: 8; radius: 4; color: vbar.pressed ? Theme.text3 : Theme.surface3 }
            }
            onCountChanged: if (logWin.follow) Qt.callLater(logWin.toEnd)
            // El usuario sube a leer → se deja de seguir; vuelve al final → se sigue.
            onContentYChanged: if (!logWin.autoScrolling && (moving || vbar.pressed)) logWin.follow = atYEnd
            Keys.onUpPressed: logWin.selectedRow = Math.max(0, logWin.selectedRow - 1)
            Keys.onDownPressed: logWin.selectedRow = Math.min(count - 1, logWin.selectedRow + 1)

            delegate: Rectangle {
                id: row
                required property int index
                required property string time
                required property int level
                required property string category
                required property string message
                readonly property bool selected: logWin.selectedRow === index
                width: ListView.view.width
                height: Math.max(24, msg.implicitHeight + 8)
                color: selected ? Theme.surface3
                     : level === 3 ? Theme.dangerTint
                     : level === 2 ? Theme.warnTint
                     : (hover.hovered ? Theme.surface1 : "transparent")

                Rectangle {
                    visible: row.level >= 2 || row.selected
                    width: 2; height: parent.height
                    color: row.selected ? Theme.interactive : logWin.levelColor(row.level)
                }
                Text {
                    x: 14; y: 4; width: 100
                    text: row.time
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
                Text {
                    x: 114; y: 4; width: 62
                    text: logWin.levelName(row.level)
                    color: logWin.levelColor(row.level)
                    font { family: Theme.mono; pixelSize: Theme.fontMeta; weight: Font.Medium }
                }
                Text {
                    x: 176; y: 4; width: 100
                    text: row.category
                    elide: Text.ElideRight
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                }
                Text {
                    id: msg
                    x: 284; y: 4
                    width: row.width - x - 18
                    text: row.message
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                    color: row.level === 0 ? Theme.text3 : Theme.text1
                    font { family: Theme.mono; pixelSize: Theme.fontSmall }
                }
                HoverHandler { id: hover }
                TapHandler {
                    onTapped: { logWin.selectedRow = row.selected ? -1 : row.index; list.forceActiveFocus() }
                    onDoubleTapped: AppLog.copyRow(row.index)
                }
            }

            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                text: AppLog.total === 0 ? qsTr("El log está vacío.") : qsTr("Nada coincide con el filtro.")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontBase }
            }
        }

        // ── pie ───────────────────────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }
            RowLayout {
                anchors { fill: parent; leftMargin: 14; rightMargin: Theme.s3 }
                spacing: Theme.s4
                Text {
                    text: AppLog.visibleCount === AppLog.total
                          ? qsTr("%n entradas", "", AppLog.total)
                          : qsTr("%1 de %2 entradas").arg(AppLog.visibleCount).arg(AppLog.total)
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                Text {
                    text: qsTr("Doble clic copia una línea")
                    color: Theme.text4
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                Item { Layout.fillWidth: true }
                Text {
                    Layout.maximumWidth: 520
                    elide: Text.ElideMiddle
                    text: AppLog.filePath
                    color: Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
            }
        }
    }
}
