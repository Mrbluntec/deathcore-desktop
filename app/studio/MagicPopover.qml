import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Popover del botón Magic: conecta en 1 clic a Claude / Claude Code,
// ChatGPT / Codex y Antigravity, permite pedir ediciones desde aquí mismo
// y muestra en tiempo real lo que ejecuta el asistente.
Popup {
    id: pop
    width: 420
    padding: 14
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    onOpened: Magic.refreshClients()

    background: Rectangle {
        radius: Theme.radiusCard
        color: Theme.surface1
        border.width: 1
        border.color: Theme.lineStrong
    }

    readonly property var claudeDesktop: Magic.clients.claudeDesktop || ({})
    readonly property var claudeCode: Magic.clients.claudeCode || ({})
    readonly property var codex: Magic.clients.codex || ({})
    readonly property var antigravity: Magic.clients.antigravity || ({})
    readonly property var activeModelInfo: Magic.serviceModels[Magic.activeTab] || ({})
    readonly property var activeModelOptions: activeModelInfo.options || []
    readonly property var activeEfforts: activeModelInfo.efforts || []
    readonly property string selectedModelLabel: {
        const sel = activeModelInfo.selected || "auto"
        for (let i = 0; i < activeModelOptions.length; ++i)
            if (activeModelOptions[i].id === sel) return activeModelOptions[i].label
        return activeModelInfo.current || qsTr("Actual vigente")
    }

    readonly property bool tabCanRun: {
        if (Magic.activeTab === "local") return true
        if (Magic.activeTab === "claude") return !!claudeCode.runnable && (!!claudeCode.connected || !!claudeDesktop.connected)
        if (Magic.activeTab === "codex") return !!codex.runnable && !!codex.connected
        if (Magic.activeTab === "antigravity") return !!antigravity.runnable && !!antigravity.connected
        return false
    }

    function submitPrompt() {
        const text = promptField.text.trim()
        if (Magic.activeTab !== "local" && text.length === 0) return
        Magic.prompt = ""
        promptField.text = ""
        pop.close()
        Magic.startMagic(Magic.activeTab, text)
    }

    contentItem: ColumnLayout {
        spacing: 12

        // ── Cabecera + estado del servidor ─────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                text: "✦"
                color: "#c084fc"
                font.pixelSize: 15
            }
            Text {
                text: qsTr("Magic")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontBase + 1; weight: Font.Bold }
            }
            Rectangle {
                height: 20
                width: srvBadge.implicitWidth + 14
                radius: 10
                color: Magic.serverRunning ? Theme.interactiveTint : Theme.surface2
                border.width: 1
                border.color: Magic.serverRunning ? Theme.interactive : Theme.line
                Row {
                    id: srvBadge
                    anchors.centerIn: parent
                    spacing: 5
                    Rectangle {
                        width: 6; height: 6; radius: 3
                        anchors.verticalCenter: parent.verticalCenter
                        color: Magic.serverRunning ? Theme.interactive : Theme.text4
                    }
                    Text {
                        text: Magic.serverRunning ? qsTr("En vivo") : qsTr("Detenido")
                        color: Magic.serverRunning ? Theme.interactive : Theme.text3
                        font { family: Theme.sans; pixelSize: 12; weight: Font.DemiBold }
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                text: Magic.connectedCount > 0
                      ? qsTr("%1 conectado(s)").arg(Magic.connectedCount)
                      : qsTr("Sin conectar")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }

        // ── Pestañas de asistente (Claude · Codex · Antigravity · Local) ──
        Rectangle {
            Layout.fillWidth: true
            height: 34
            radius: 9
            color: Theme.surface0
            border.width: 1
            border.color: Theme.line

            RowLayout {
                anchors { fill: parent; margins: 3 }
                spacing: 3

                Repeater {
                    model: [
                        { id: "claude", label: "Claude", color: "#D97757" },
                        { id: "codex", label: "Codex", color: "#10A37F" },
                        { id: "antigravity", label: "Antigravity", color: "#8B5CF6" },
                        { id: "local", label: qsTr("Local"), color: "#06D6A0" }
                    ]
                    delegate: AbstractButton {
                        id: tabBtn
                        required property var modelData
                        readonly property bool active: Magic.activeTab === modelData.id
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        hoverEnabled: true
                        focusPolicy: Qt.StrongFocus
                        onClicked: Magic.activeTab = modelData.id

                        contentItem: Row {
                            anchors.centerIn: parent
                            spacing: 5
                            Rectangle {
                                width: 6; height: 6; radius: 3
                                anchors.verticalCenter: parent.verticalCenter
                                color: tabBtn.modelData.color
                                opacity: tabBtn.active ? 1.0 : 0.55
                            }
                            Text {
                                text: tabBtn.modelData.label
                                color: tabBtn.active ? Theme.text1 : (tabBtn.hovered ? Theme.text2 : Theme.text3)
                                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: tabBtn.active ? Font.Bold : Font.DemiBold }
                            }
                        }
                        background: Rectangle {
                            radius: 6
                            color: tabBtn.active ? Theme.surface2 : (tabBtn.hovered ? Theme.surface1 : "transparent")
                            border.width: tabBtn.active ? 1 : 0
                            border.color: Theme.lineStrong
                        }
                    }
                }
            }
        }

        // ── Tarjetas de conexión en 1 clic según la pestaña ────────
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: Magic.activeTab !== "local"

            // Componente reutilizable de fila de conexión
            component ClientRow: Rectangle {
                property string clientId: ""
                property var info: ({})
                property string subtitle: ""
                property string accentColor: Theme.accent
                Layout.fillWidth: true
                height: 48
                radius: Theme.radiusButton
                color: Theme.surface2
                border.width: 1
                border.color: info.connected ? accentColor : Theme.line

                RowLayout {
                    anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                    spacing: 10

                    Rectangle {
                        width: 8; height: 8; radius: 4
                        color: info.connected ? Theme.interactive : (info.installed ? Theme.snap : Theme.text4)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        Text {
                            text: info.title || clientId
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                        }
                        Text {
                            text: info.connected ? qsTr("Conectado · edición en tiempo real") : subtitle
                            color: info.connected ? Theme.interactive : Theme.text3
                            font { family: Theme.sans; pixelSize: 12 }
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                    AbstractButton {
                        id: connBtn
                        implicitHeight: 26
                        implicitWidth: Math.max(76, connTxt.implicitWidth + 18)
                        hoverEnabled: true
                        focusPolicy: Qt.StrongFocus
                        onClicked: {
                            if (info.connected) Magic.disconnectClient(clientId)
                            else if (info.installed) Magic.connectClient(clientId)
                            else Magic.openDownload(clientId)
                        }
                        contentItem: Text {
                            id: connTxt
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            text: info.connected ? qsTr("Desconectar")
                                  : (info.installed ? qsTr("Conectar") : qsTr("Instalar"))
                            color: info.connected ? Theme.text2 : (info.installed ? "#ffffff" : Theme.text1)
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                        }
                        background: Rectangle {
                            radius: Theme.radiusControl
                            color: info.connected
                                   ? (connBtn.hovered ? Theme.dangerTint : Theme.surface3)
                                   : (info.installed
                                      ? (connBtn.hovered ? Qt.lighter(accentColor, 1.12) : accentColor)
                                      : (connBtn.hovered ? Theme.surface3 : Theme.surface1))
                            border.width: 1
                            border.color: info.connected ? (connBtn.hovered ? Theme.danger : Theme.lineStrong) : "transparent"
                        }
                    }
                }
            }

            ClientRow {
                visible: Magic.activeTab === "claude"
                clientId: "claudeCode"
                info: pop.claudeCode
                subtitle: qsTr("CLI en vivo para Magic y terminal")
                accentColor: "#D97757"
            }
            ClientRow {
                visible: Magic.activeTab === "claude"
                clientId: "claudeDesktop"
                info: pop.claudeDesktop
                subtitle: qsTr("App de escritorio (puente automático)")
                accentColor: "#D97757"
            }
            ClientRow {
                visible: Magic.activeTab === "codex"
                clientId: "codex"
                info: pop.codex
                subtitle: qsTr("Registra MCP en ~/.codex/config.toml")
                accentColor: "#10A37F"
            }
            ClientRow {
                visible: Magic.activeTab === "antigravity"
                clientId: "antigravity"
                info: pop.antigravity
                subtitle: qsTr("Registra MCP en Antigravity (en vivo)")
                accentColor: "#8B5CF6"
            }
        }

        // ── Error de conexión si lo hubiera ────────────────────────
        Text {
            visible: Magic.lastError !== ""
            Layout.fillWidth: true
            text: Magic.lastError
            color: Theme.danger
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
            wrapMode: Text.WordWrap
        }

        // ── Cuadro de petición rápida (cuando puede ejecutarse aquí) ─
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                text: Magic.activeTab === "local"
                      ? qsTr("Auto-edición determinista en este Mac (sin IA externa)")
                      : (pop.tabCanRun
                         ? qsTr("¿Qué quieres que edite en tiempo real?")
                         : qsTr("Conecta el asistente arriba para editar desde Magic o desde su propia app."))
                color: pop.tabCanRun ? Theme.text1 : Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: pop.tabCanRun ? Font.DemiBold : Font.Normal }
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Rectangle {
                visible: pop.tabCanRun && Magic.activeTab !== "local"
                Layout.fillWidth: true
                height: 78
                radius: Theme.radiusButton
                color: Theme.surface0
                border.width: 1
                border.color: promptField.activeFocus ? Theme.accent : Theme.lineStrong

                ScrollView {
                    anchors { fill: parent; margins: 8 }
                    clip: true
                    TextArea {
                        id: promptField
                        text: Magic.prompt
                        onTextChanged: if (Magic.prompt !== text) Magic.prompt = text
                        placeholderText: qsTr("Ej: Añade Deep Glow al clip principal, corta silencios o crea un título de apertura…")
                        placeholderTextColor: Theme.text4
                        color: Theme.text1
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                        wrapMode: TextEdit.Wrap
                        background: null
                        Keys.onReturnPressed: (e) => {
                            if (e.modifiers & Qt.ShiftModifier) {
                                e.accepted = false
                            } else {
                                e.accepted = true
                                pop.submitPrompt()
                            }
                        }
                    }
                }
            }

            // Sugerencias rápidas
            Flow {
                visible: pop.tabCanRun && Magic.activeTab !== "local"
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: [
                        qsTr("Añade Deep Glow"),
                        qsTr("Título de apertura"),
                        qsTr("Corta a 9:16"),
                        qsTr("Look cinematográfico")
                    ]
                    delegate: AbstractButton {
                        id: chip
                        required property string modelData
                        implicitHeight: 24
                        implicitWidth: chipTxt.implicitWidth + 16
                        hoverEnabled: true
                        onClicked: promptField.text = chip.modelData
                        contentItem: Text {
                            id: chipTxt
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            text: chip.modelData
                            color: chip.hovered ? Theme.text1 : Theme.text3
                            font { family: Theme.sans; pixelSize: 13 }
                        }
                        background: Rectangle {
                            radius: 12
                            color: chip.hovered ? Theme.surface3 : Theme.surface2
                            border.width: 1
                            border.color: Theme.line
                        }
                    }
                }
            }

            // Selector de modelo vigente y esfuerzo (actualizado en vivo desde cada servicio)
            RowLayout {
                visible: pop.tabCanRun && Magic.activeTab !== "local"
                Layout.fillWidth: true
                spacing: 6

                // Chip selector de modelo
                AbstractButton {
                    id: modelBtn
                    Layout.fillWidth: true
                    implicitHeight: 28
                    hoverEnabled: true
                    onClicked: modelMenu.open()
                    contentItem: RowLayout {
                        spacing: 5
                        Text {
                            text: qsTr("Modelo:")
                            color: Theme.text3
                            font { family: Theme.sans; pixelSize: 12 }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: pop.selectedModelLabel
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: 13; weight: Font.DemiBold }
                            elide: Text.ElideRight
                        }
                        Text { text: "▾"; color: Theme.text3; font.pixelSize: 12 }
                    }
                    background: Rectangle {
                        radius: Theme.radiusControl
                        color: modelBtn.hovered ? Theme.surface3 : Theme.surface2
                        border.width: 1
                        border.color: Theme.line
                    }
                    Popup {
                        id: modelMenu
                        y: modelBtn.height + 4
                        width: Math.max(modelBtn.width, 230)
                        padding: 4
                        background: Rectangle { radius: 8; color: Theme.surface1; border.color: Theme.lineStrong }
                        contentItem: Column {
                            spacing: 2
                            Repeater {
                                model: pop.activeModelOptions
                                delegate: AbstractButton {
                                    id: mOpt
                                    required property var modelData
                                    readonly property bool sel: (pop.activeModelInfo.selected || "auto") === modelData.id
                                    width: modelMenu.width - 8
                                    height: 28
                                    hoverEnabled: true
                                    onClicked: { Magic.setSelectedModel(Magic.activeTab, modelData.id); modelMenu.close() }
                                    contentItem: RowLayout {
                                        anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                                        Text {
                                            Layout.fillWidth: true
                                            text: mOpt.modelData.label
                                            color: mOpt.sel ? Theme.interactive : Theme.text1
                                            font { family: Theme.sans; pixelSize: 13; weight: mOpt.sel ? Font.Bold : Font.Normal }
                                            elide: Text.ElideRight
                                        }
                                        Text { visible: mOpt.sel; text: "✓"; color: Theme.interactive; font.pixelSize: 13 }
                                    }
                                    background: Rectangle { radius: 6; color: mOpt.hovered ? Theme.surface2 : "transparent" }
                                }
                            }
                        }
                    }
                }

                // Chip de esfuerzo
                AbstractButton {
                    id: effBtn
                    implicitHeight: 28
                    implicitWidth: effRow.implicitWidth + 16
                    hoverEnabled: true
                    onClicked: effMenu.open()
                    contentItem: Row {
                        id: effRow
                        anchors.centerIn: parent
                        spacing: 4
                        Text {
                            text: {
                                const e = pop.activeModelInfo.effort || "auto"
                                return e === "auto" ? qsTr("Auto") : e
                            }
                            color: Theme.text2
                            font { family: Theme.mono; pixelSize: 12 }
                        }
                        Text { text: "▾"; color: Theme.text3; font.pixelSize: 12 }
                    }
                    background: Rectangle {
                        radius: Theme.radiusControl
                        color: effBtn.hovered ? Theme.surface3 : Theme.surface2
                        border.width: 1
                        border.color: Theme.line
                    }
                    Popup {
                        id: effMenu
                        y: effBtn.height + 4
                        x: effBtn.width - width
                        width: 120
                        padding: 4
                        background: Rectangle { radius: 8; color: Theme.surface1; border.color: Theme.lineStrong }
                        contentItem: Column {
                            spacing: 2
                            Repeater {
                                model: pop.activeEfforts
                                delegate: AbstractButton {
                                    id: eOpt
                                    required property string modelData
                                    readonly property bool sel: (pop.activeModelInfo.effort || "auto") === modelData
                                    width: effMenu.width - 8
                                    height: 26
                                    hoverEnabled: true
                                    onClicked: { Magic.setSelectedEffort(Magic.activeTab, modelData); effMenu.close() }
                                    contentItem: RowLayout {
                                        anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                                        Text {
                                            Layout.fillWidth: true
                                            text: eOpt.modelData === "auto" ? qsTr("Automático") : eOpt.modelData
                                            color: eOpt.sel ? Theme.interactive : Theme.text1
                                            font { family: Theme.sans; pixelSize: 13; weight: eOpt.sel ? Font.Bold : Font.Normal }
                                        }
                                        Text { visible: eOpt.sel; text: "✓"; color: Theme.interactive; font.pixelSize: 13 }
                                    }
                                    background: Rectangle { radius: 6; color: eOpt.hovered ? Theme.surface2 : "transparent" }
                                }
                            }
                        }
                    }
                }

                // Refrescar modelos vigentes
                AbstractButton {
                    id: refBtn
                    implicitWidth: 28
                    implicitHeight: 28
                    hoverEnabled: true
                    ToolTip.visible: hovered
                    ToolTip.delay: 300
                    ToolTip.text: qsTr("Actualizar modelos vigentes")
                    onClicked: Magic.refreshModels()
                    contentItem: Text {
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        text: "↻"
                        color: refBtn.hovered ? Theme.text1 : Theme.text3
                        font.pixelSize: 13
                    }
                    background: Rectangle {
                        radius: Theme.radiusControl
                        color: refBtn.hovered ? Theme.surface3 : Theme.surface2
                        border.width: 1
                        border.color: Theme.line
                    }
                }
            }

            // Botón principal: Aplicar con Magic / Detener
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: pop.tabCanRun || Magic.running

                Text {
                    Layout.fillWidth: true
                    text: Magic.running
                          ? qsTr("Ejecutando con %1…").arg(Magic.runningAgent)
                          : (Magic.activeTab === "local"
                             ? qsTr("Un paso de deshacer (⌘Z)")
                             : qsTr("Usa tu propio plan · sin API key"))
                    color: Magic.running ? Theme.interactive : Theme.text3
                    font { family: Theme.sans; pixelSize: 13 }
                }

                AbstractButton {
                    id: runBtn
                    implicitHeight: 32
                    implicitWidth: runTxt.implicitWidth + 26
                    hoverEnabled: true
                    enabled: Magic.running || Magic.activeTab === "local" || promptField.text.trim().length > 0
                    onClicked: Magic.running ? Magic.stopMagic() : pop.submitPrompt()

                    contentItem: Text {
                        id: runTxt
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        text: Magic.running ? qsTr("Detener")
                              : (Magic.activeTab === "local" ? qsTr("Auto-editar") : qsTr("Aplicar con Magic"))
                        color: "#ffffff"
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                    }
                    background: Rectangle {
                        radius: Theme.radiusButton
                        opacity: runBtn.enabled ? 1.0 : 0.45
                        color: Magic.running
                               ? (runBtn.hovered ? Qt.lighter(Theme.danger, 1.1) : Theme.danger)
                               : (runBtn.hovered ? Qt.lighter(Theme.accent, 1.12) : Theme.accent)
                    }
                }
            }
        }

        // ── Actividad reciente en tiempo real ──────────────────────
        Rectangle {
            visible: Magic.liveActivity.length > 0
            Layout.fillWidth: true
            height: Math.min(132, actList.contentHeight + 30)
            radius: Theme.radiusButton
            color: Theme.surface0
            border.width: 1
            border.color: Theme.line

            ColumnLayout {
                anchors { fill: parent; margins: 8 }
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        text: qsTr("Actividad en tiempo real (%1)").arg(Magic.liveActivity.length)
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: 12; weight: Font.Bold }
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: qsTr("Limpiar")
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: 12 }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: Magic.clearActivity() }
                    }
                }
                ListView {
                    id: actList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: Magic.liveActivity
                    spacing: 3
                    delegate: RowLayout {
                        required property var modelData
                        width: actList.width
                        spacing: 6
                        Rectangle {
                            width: 6; height: 6; radius: 3
                            color: modelData.ok ? (modelData.color || Theme.interactive) : Theme.danger
                        }
                        Text {
                            text: modelData.agent
                            color: Theme.text2
                            font { family: Theme.sans; pixelSize: 12; weight: Font.Bold }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.label
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: 13 }
                            elide: Text.ElideRight
                        }
                        Text {
                            text: modelData.time
                            color: Theme.text4
                            font { family: Theme.mono; pixelSize: 12 }
                        }
                    }
                }
            }
        }

        // ── Ajustes rápidos de Magic ───────────────────────────────
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.line }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: qsTr("Permitir importar medios por MCP en vivo")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
            }
            AppSwitch {
                checked: Magic.allowLiveImport
                onToggled: Magic.allowLiveImport = checked
                Accessible.name: qsTr("Permitir importar medios por MCP en vivo")
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Text {
                    text: qsTr("Mostrar asistente en tiempo real")
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                }
                Text {
                    text: Magic.serverEndpoint
                    color: Theme.text4
                    font { family: Theme.mono; pixelSize: 12 }
                }
            }
            AppSwitch {
                checked: Magic.showLiveWork
                onToggled: Magic.showLiveWork = checked
                Accessible.name: qsTr("Mostrar asistente en tiempo real")
            }
            AppSwitch {
                checked: Magic.serverEnabled
                onToggled: Magic.serverEnabled = checked
                Accessible.name: qsTr("Servidor MCP en vivo")
            }
        }
    }
}
