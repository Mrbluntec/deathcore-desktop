import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import DeathcoreStudio

// Barra superior: marca y proyecto · deshacer · espacios de trabajo · formato · Exportar.
Rectangle {
    id: bar
    // En ventanas estrechas los botones secundarios se quedan en lo esencial
    // para que Exportar no salga de la pantalla.
    readonly property bool compact: width < 1600
    // Ventana mínima (1280, o 1920 al 150 %): las pestañas además se aprietan.
    readonly property bool narrow: width < 1360
    signal exportRequested()
    signal compositionRequested()
    signal helpRequested()
    signal homeRequested()
    property int workspace: 0

    color: Theme.glassBgStrong
    radius: Theme.radiusPanel
    border.width: 0
    implicitHeight: Theme.topBarHeight

    RowLayout {
        anchors { fill: parent; leftMargin: Theme.s4; rightMargin: Theme.s3 }
        spacing: Theme.s3

        AbstractButton {
            id: homeBtn
            Layout.preferredWidth: 32
            Layout.preferredHeight: 32
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Pantalla de inicio y proyectos")
            ToolTip.visible: hovered
            ToolTip.delay: 400
            ToolTip.text: qsTr("Pantalla de inicio y proyectos")
            onClicked: bar.homeRequested()
            contentItem: Image {
                source: "icons/app_icon.png"
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
            background: Rectangle {
                radius: 8
                color: homeBtn.hovered ? Theme.surface2 : "transparent"
                border.width: homeBtn.visualFocus ? 2 : 1
                border.color: homeBtn.visualFocus ? Theme.interactive : (homeBtn.hovered ? Theme.lineStrong : "transparent")
            }
        }
        ColumnLayout {
            spacing: 0
            Text { text: Studio.projectName; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold } }
            RowLayout {
                spacing: 5
                Rectangle {
                    visible: Studio.engineReady && !Studio.error && !Studio.modified
                    Layout.preferredWidth: 6
                    Layout.preferredHeight: 6
                    radius: 3
                    color: Theme.interactive
                }
                Text {
                    // Estado del archivo: lo que importa al trabajar. El del motor va en la barra de estado.
                    text: !Studio.engineReady ? (Studio.error ? qsTr("Motor detenido") : qsTr("Iniciando motor…"))
                        : Studio.modified ? (Studio.projectPath ? qsTr("Cambios sin guardar") : qsTr("Sin guardar · ⌘S"))
                        : Studio.savedAt > 0 ? qsTr("Proyecto guardado (%1)").arg(new Date(Studio.savedAt).toLocaleTimeString(Qt.locale(), Locale.ShortFormat))
                        : qsTr("Proyecto guardado")
                    color: Studio.error ? Theme.danger : Studio.modified ? Theme.snap : Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
            }
        }
        Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 24; color: Theme.lineStrong }
        IconButton { name: "undo"; tip: Commands.undoLabel !== "" ? qsTr("Deshacer «%1» (⌘Z)").arg(Commands.undoLabel) : qsTr("Deshacer (⌘Z)"); size: 32; enabled: Studio.canUndo; onClicked: Studio.undo() }
        IconButton { name: "redo"; tip: Commands.redoLabel !== "" ? qsTr("Rehacer «%1» (⇧⌘Z)").arg(Commands.redoLabel) : qsTr("Rehacer (⇧⌘Z)"); size: 32; enabled: Studio.canRedo; onClicked: Studio.redo() }

        Item { Layout.fillWidth: true }

        // 5 espacios de trabajo contextuales: Editar · Animar · Color · Audio · Subtítulos
        Rectangle {
            id: wsPill
            Layout.preferredHeight: 38
            Layout.preferredWidth: tabs.implicitWidth + 10
            radius: 11
            color: Theme.glassBgSoft
            border.width: 1
            border.color: Theme.glassBorder
            Row {
                id: tabs
                anchors.centerIn: parent
                spacing: 4
                Accessible.role: Accessible.PageTabList
                Repeater {
                    model: [
                        { label: qsTr("Editar"),     icon: "cut" },
                        { label: qsTr("Animar"),     icon: "anim" },
                        { label: qsTr("Color"),      icon: "color" },
                        { label: qsTr("Audio"),      icon: "volume" },
                        { label: qsTr("Subtítulos"), icon: "captions" }
                    ]
                    delegate: Rectangle {
                        id: tab
                        required property var modelData
                        required property int index
                        readonly property bool current: bar.workspace === index
                        width: tabRowInner.implicitWidth + (bar.narrow ? 14 : 24)
                        height: 32
                        radius: Theme.radiusControl
                        color: current ? "#241c3d" : (ma.containsMouse ? Theme.surface2 : "transparent")
                        border.width: tab.activeFocus ? 2 : (current ? 1 : 0)
                        border.color: tab.activeFocus ? Theme.interactive : (current ? Theme.accent : "transparent")
                        activeFocusOnTab: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData.label
                        Accessible.selected: current
                        Keys.onSpacePressed: bar.workspace = index
                        Row {
                            id: tabRowInner
                            anchors.centerIn: parent
                            spacing: 6
                            IconImage {
                                anchors.verticalCenter: parent.verticalCenter
                                source: "icons/" + tab.modelData.icon + ".svg"
                                sourceSize: Qt.size(14, 14)
                                color: tab.current ? Theme.accentLight : (ma.containsMouse ? Theme.text1 : Theme.text3)
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: tab.modelData.label
                                color: tab.current ? Theme.text1 : (ma.containsMouse ? Theme.text2 : Theme.text3)
                                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: tab.current ? Font.Bold : Font.DemiBold }
                            }
                        }
                        Rectangle {
                            visible: tab.current
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 8; rightMargin: 8 }
                            height: 2; radius: 1
                            color: "#b9a0ff"
                        }
                        MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: bar.workspace = tab.index }
                    }
                }
            }
        }

        // Botón "Diseño ▾" estilo After Effects para gestionar pestañas y restablecer el espacio
        AbstractButton {
            id: layoutBtn
            Layout.preferredHeight: 30
            leftPadding: 10; rightPadding: 10
            hoverEnabled: true
            onClicked: layoutMenu.popup(layoutBtn, 0, layoutBtn.height + 4)
            ToolTip.visible: hovered
            ToolTip.delay: 400
            ToolTip.text: qsTr("Personalizar paneles y pestañas (estilo After Effects / Premiere)")
            contentItem: Row {
                spacing: 6
                IconImage {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "icons/layers.svg"
                    sourceSize: Qt.size(14, 14)
                    color: layoutBtn.hovered ? Theme.accentLight : Theme.text2
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !bar.compact
                    text: qsTr("Paneles")
                    color: layoutBtn.hovered ? Theme.text1 : Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                }
                IconImage {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "icons/chevron-down.svg"
                    sourceSize: Qt.size(11, 11)
                    color: Theme.text3
                }
            }
            background: Rectangle {
                radius: Theme.radiusControl
                color: layoutBtn.hovered ? Theme.surface2 : Theme.surface1
                border.color: layoutBtn.hovered ? Theme.accent : Theme.line
            }
            Menu {
                id: layoutMenu
                MenuItem { text: qsTr("Monitor de Origen (Premiere)"); onTriggered: WorkspaceLayout.focusPanel("source", "left") }
                MenuItem { text: qsTr("Biblioteca"); onTriggered: WorkspaceLayout.focusPanel("library", "left") }
                MenuItem { text: qsTr("Editor de Curvas"); onTriggered: WorkspaceLayout.focusPanel("graph", "left") }
                MenuItem { text: qsTr("Scopes de Video"); onTriggered: WorkspaceLayout.focusPanel("scopes", "left") }
                MenuSeparator {}
                MenuItem { text: qsTr("Inspector"); onTriggered: WorkspaceLayout.focusPanel("inspector", "right") }
                MenuItem { text: qsTr("Motion Tools"); onTriggered: WorkspaceLayout.focusPanel("motion", "right") }
                MenuItem { text: qsTr("Efectos"); onTriggered: WorkspaceLayout.focusPanel("effects", "right") }
                MenuItem { text: qsTr("Color y Etalonaje"); onTriggered: WorkspaceLayout.focusPanel("color", "right") }
                MenuItem { text: qsTr("Audio y Mezclador"); onTriggered: WorkspaceLayout.focusPanel("audio", "right") }
                MenuItem { text: qsTr("3D y Cámara"); onTriggered: WorkspaceLayout.focusPanel("3d", "right") }
                MenuItem { text: qsTr("Máscaras"); onTriggered: WorkspaceLayout.focusPanel("masks", "right") }
                MenuItem { text: qsTr("Subtítulos"); onTriggered: WorkspaceLayout.focusPanel("subs", "right") }
                MenuSeparator {}
                MenuItem { text: qsTr("Aplicar diseño del espacio actual"); onTriggered: WorkspaceLayout.applyWorkspacePreset(bar.workspace) }
                MenuItem { text: qsTr("Restablecer diseño por defecto"); onTriggered: WorkspaceLayout.resetLayout(bar.workspace) }
            }
        }

        Item { Layout.fillWidth: true }

        // Formato del lienzo: clic para cambiar la proporción del proyecto.
        AbstractButton {
            id: fmtBtn
            readonly property var formats: [
                { label: "16:9", w: 1280, h: 720, use: qsTr("YouTube, TV, comerciales") },
                { label: "9:16", w: 720, h: 1280, use: qsTr("Reels, TikTok, Shorts") },
                { label: "1:1", w: 960, h: 960, use: qsTr("Publicación cuadrada") },
                { label: "4:5", w: 864, h: 1080, use: qsTr("Feed de Instagram") },
                { label: "21:9", w: 2520, h: 1080, use: qsTr("Cine panorámico ultrawide") }
            ]
            readonly property string current: {
                for (const f of formats) if (f.w * Studio.frameHeight === f.h * Studio.frameWidth) return f.label
                return Studio.frameWidth + ":" + Studio.frameHeight
            }
            Layout.preferredHeight: 30
            Layout.preferredWidth: fmtRow.implicitWidth + 22
            leftPadding: 10; rightPadding: 10
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Formato del lienzo: %1").arg(current)
            ToolTip.visible: hovered && !fmtMenu.visible
            ToolTip.delay: 500
            ToolTip.text: qsTr("Cambiar la proporción del proyecto")
            onClicked: fmtMenu.open()
            contentItem: Row {
                id: fmtRow
                spacing: 6
                Text {
                    id: fmt
                    anchors.verticalCenter: parent.verticalCenter
                    text: bar.compact ? qsTr("%1 · %2 fps").arg(fmtBtn.current).arg(Math.round(Studio.fps))
                        : qsTr("%1 · %2×%3 · %4 fps").arg(fmtBtn.current).arg(Studio.frameWidth).arg(Studio.frameHeight).arg(Math.round(Studio.fps))
                    color: fmtBtn.hovered ? Theme.text1 : Theme.text2
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
                IconImage {
                    anchors.verticalCenter: parent.verticalCenter
                    source: "icons/chevron-down.svg"
                    sourceSize: Qt.size(11, 11)
                    color: Theme.text3
                }
            }
            background: Rectangle {
                radius: Theme.radiusControl
                color: fmtBtn.hovered ? Theme.surface2 : Theme.surface1
                border.width: fmtBtn.visualFocus ? 2 : 1
                border.color: fmtBtn.visualFocus ? Theme.interactive : Theme.line
            }
            Popup {
                id: fmtMenu
                y: parent.height + 6
                x: parent.width - width
                width: 260
                padding: 6
                background: Rectangle { radius: 10; color: Theme.surface1; border.color: Theme.lineStrong }
                contentItem: Column {
                    spacing: 2
                    // El espacio de trabajo flotante (HDR con margen real).
                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line; Layout.topMargin: 6; Layout.bottomMargin: 6 }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Espacio de trabajo flotante"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                            Text {
                                text: qsTr("RGBA16F: las altas luces no se recortan. Para video HDR.")
                                color: Theme.text3
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                                wrapMode: Text.WordWrap
                            }
                        }
                        AppSwitch {
                            checked: Studio.floatWorkspace
                            onToggled: Studio.setFloatWorkspace(checked)
                            Accessible.name: qsTr("Espacio de trabajo flotante")
                        }
                    }
                    Repeater {
                        model: fmtBtn.formats
                        delegate: AbstractButton {
                            id: opt
                            required property var modelData
                            readonly property bool active: fmtBtn.current === modelData.label
                            width: 248
                            height: 40
                            focusPolicy: Qt.StrongFocus
                            Accessible.name: modelData.label + ", " + modelData.use
                            onClicked: { fmtMenu.close(); if (!active) Studio.setCanvas(modelData.w, modelData.h) }
                            contentItem: RowLayout {
                                spacing: 10
                                // la silueta de la proporción
                                Item {
                                    Layout.preferredWidth: 26; Layout.preferredHeight: 26
                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: opt.modelData.w >= opt.modelData.h ? 22 : 22 * opt.modelData.w / opt.modelData.h
                                        height: opt.modelData.h >= opt.modelData.w ? 22 : 22 * opt.modelData.h / opt.modelData.w
                                        radius: 3
                                        color: "transparent"
                                        border.width: 1.5
                                        border.color: opt.active ? Theme.interactive : Theme.text3
                                    }
                                }
                                Column {
                                    Layout.fillWidth: true
                                    Text { text: opt.modelData.label; color: opt.active ? Theme.interactive : Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                                    Text { text: opt.modelData.use; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                                }
                                Text { visible: opt.active; text: "✓"; color: Theme.interactive; font.pixelSize: 13 }
                            }
                            background: Rectangle {
                                radius: 7
                                color: opt.hovered ? Theme.surface2 : "transparent"
                                border.width: opt.visualFocus ? 2 : 0
                                border.color: Theme.interactive
                            }
                        }
                    }
                    Rectangle { width: 248; height: 1; color: Theme.line }
                    AbstractButton {
                        id: compOpt
                        width: 248; height: 34
                        onClicked: { fmtMenu.close(); bar.compositionRequested() }
                        contentItem: RowLayout {
                            spacing: 10
                            Text { text: "⚙"; color: Theme.text2; font.pixelSize: 14; Layout.preferredWidth: 26; horizontalAlignment: Text.AlignHCenter }
                            Text { Layout.fillWidth: true; text: qsTr("Ajustes de composición…"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                            Text { text: "⌃⌥K"; color: Theme.text3; font { family: Theme.mono; pixelSize: 12 } }
                        }
                        background: Rectangle { radius: 7; color: compOpt.hovered ? Theme.surface2 : "transparent" }
                    }
                }
            }
        }
        // Botón Magic: conecta Claude / Claude Code, ChatGPT / Codex y Antigravity
        // y muestra las ediciones del asistente en tiempo real.
        AbstractButton {
            id: magicBtn
            objectName: "magicButton"
            Layout.preferredHeight: 32
            Layout.preferredWidth: magicRow.implicitWidth + 22
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.name: qsTr("Magic — Asistentes IA en tiempo real")
            ToolTip.visible: hovered && !magicPop.visible
            ToolTip.delay: 400
            ToolTip.text: Magic.running
                          ? qsTr("%1 está editando en tiempo real").arg(Magic.runningAgent)
                          : qsTr("Magic · Conectar Claude, Codex y Antigravity")
            onClicked: magicPop.visible ? magicPop.close() : magicPop.open()

            contentItem: Row {
                id: magicRow
                anchors.centerIn: parent
                spacing: 6
                Text {
                    text: "✦"
                    color: Magic.running || Magic.liveActive ? Magic.liveColor : "#c084fc"
                    font.pixelSize: 13
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: Magic.running ? (Magic.runningAgent || qsTr("Magic…")) : qsTr("Magic")
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                }
                Rectangle {
                    visible: Magic.running || Magic.liveActive || Magic.connectedCount > 0
                    width: 6; height: 6; radius: 3
                    anchors.verticalCenter: parent.verticalCenter
                    color: Magic.running || Magic.liveActive ? Magic.liveColor : Theme.interactive
                    SequentialAnimation on opacity {
                        running: Magic.running || Magic.liveBusy
                        loops: Animation.Infinite
                        NumberAnimation { from: 1.0; to: 0.25; duration: 450 }
                        NumberAnimation { from: 0.25; to: 1.0; duration: 450 }
                    }
                }
            }
            background: Rectangle {
                radius: Theme.radiusButton
                color: (Magic.running || magicPop.visible) ? Theme.accentTint
                       : (magicBtn.hovered ? "#2c2250" : Theme.surface2)
                border.width: magicBtn.visualFocus ? 2 : 1
                border.color: magicBtn.visualFocus ? Theme.interactive
                              : ((Magic.running || Magic.liveActive || magicPop.visible) ? Theme.accent : Theme.lineStrong)
            }

            MagicPopover {
                id: magicPop
                objectName: "magicPopover"
                y: magicBtn.height + 8
                x: magicBtn.width - width
            }
        }
        IconButton { name: "help"; tip: qsTr("Atajos de teclado (?)"); size: 32; onClicked: bar.helpRequested() }
        TextButton { kind: "primary"; text: qsTr("Exportar"); onClicked: bar.exportRequested() }
    }
}
