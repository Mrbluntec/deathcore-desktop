import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Asistente de edición y animación: la persona describe la idea y la IA la
// hace en el proyecto con las mismas órdenes que la interfaz. Cada acción se
// ve como una fila (✓ / ✕); "Deshacer lo de la IA" revierte el encargo entero.
Rectangle {
    id: ap
    signal closeRequested()
    signal dragged(real dx, real dy)
    property bool floating: false
    color: Theme.surface0
    radius: floating ? 12 : 0
    clip: floating
    border { width: floating ? 1 : 0; color: Theme.lineStrong }
    Rectangle { visible: !ap.floating; anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

    component Lbl: Text { color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold } }
    component Field: TextField {
        Layout.fillWidth: true
        color: Theme.text1
        placeholderTextColor: Theme.text4
        font { family: Theme.mono; pixelSize: 12 }
        background: Rectangle { radius: 6; color: Theme.surface2; border { width: parent.activeFocus ? 2 : 1; color: parent.activeFocus ? Theme.interactive : Theme.line } }
    }
    property bool settingsOpen: !Assistant.ready
    function send() {
        const t = input.text.trim()
        if (!t.length || Assistant.busy) return
        Assistant.send(t)
        input.text = ""
    }
    function ask(t) { input.text = t; send() }
    function draft(t) { input.text = t; input.forceActiveFocus(); input.cursorPosition = input.text.length }

    readonly property var suggestions: [
        qsTr("Pon un titular «OFERTA 2x1» con estilo Impacto y que lata hasta el final"),
        qsTr("Convierte el proyecto en un reel vertical y rellena el encuadre del video"),
        qsTr("Añade tres títulos con los beneficios del producto, escalonados cada 0,4 s"),
        qsTr("Haz que la insignia flote suave y entre con estilo elegante")
    ]

    ColumnLayout {
        anchors { fill: parent; leftMargin: 1 }
        spacing: 0

        // ── cabecera (en flotante, también el asa para moverlo) ──
        RowLayout {
            id: header
            Layout.fillWidth: true
            Layout.margins: Theme.s3
            spacing: 8
            DragHandler {
                enabled: ap.floating
                target: null
                cursorShape: Qt.ClosedHandCursor
                property point last
                onActiveChanged: last = centroid.scenePosition
                onCentroidChanged: if (active) { const p = centroid.scenePosition; ap.dragged(p.x - last.x, p.y - last.y); last = p }
            }
            Text { text: "✦"; color: "#b9a0ff"; font { pixelSize: 16 } }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Text { text: qsTr("Asistente"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold } }
                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: Assistant.ready ? Assistant.model : (Assistant.configured ? qsTr("Falta la llave o el modelo") : qsTr("Elija un servicio para empezar"))
                    color: Assistant.ready ? Theme.text3 : Theme.snap
                    font { family: Theme.mono; pixelSize: 10 }
                }
            }
            AbstractButton {
                id: eyeBtn
                visible: Assistant.configured
                implicitWidth: 28; implicitHeight: 28
                checkable: true
                checked: Assistant.vision
                onToggled: Assistant.vision = checked
                Accessible.name: Assistant.vision ? qsTr("La IA mira el visor (clic para apagar)") : qsTr("Dejar que la IA mire el visor")
                ToolTip.visible: hovered; ToolTip.delay: 400
                ToolTip.text: Assistant.vision ? qsTr("Mirar el visor: activado. La IA ve el fotograma al recibir su encargo y puede revisar el resultado (cuesta más por consulta).")
                                               : qsTr("Mirar el visor: apagado. Actívelo para que la IA vea encuadre, color y legibilidad.")
                contentItem: Item {
                    // ojo: almendra + pupila; tachado cuando está apagado
                    Rectangle { anchors.centerIn: parent; width: 16; height: 10; radius: 5; color: "transparent"; border { width: 1.5; color: eyeBtn.checked ? "#b9a0ff" : Theme.text3 } }
                    Rectangle { anchors.centerIn: parent; width: 5; height: 5; radius: 2.5; color: eyeBtn.checked ? "#b9a0ff" : Theme.text3 }
                    Rectangle { visible: !eyeBtn.checked; anchors.centerIn: parent; width: 19; height: 1.5; rotation: -35; color: Theme.text3 }
                }
                background: Rectangle { radius: 6; color: eyeBtn.checked ? Theme.surface3 : (eyeBtn.hovered ? Theme.surface2 : "transparent"); border { width: eyeBtn.visualFocus ? 2 : 0; color: Theme.interactive } }
            }
            IconButton { name: "trash"; tip: qsTr("Nueva conversación"); enabled: Assistant.messages.length > 0; onClicked: Assistant.clear() }
            AbstractButton {
                visible: Assistant.configured
                implicitWidth: 28; implicitHeight: 28
                checked: ap.settingsOpen
                onClicked: ap.settingsOpen = !ap.settingsOpen
                Accessible.name: qsTr("Ajustes del asistente")
                ToolTip.visible: hovered; ToolTip.text: Accessible.name
                contentItem: Text { text: "⚙︎"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: parent.checked ? Theme.interactive : Theme.text2; font.pixelSize: 15 }
                background: Rectangle { radius: 6; color: parent.checked ? Theme.surface3 : (parent.hovered ? Theme.surface2 : "transparent") }
            }
            IconButton { name: "close"; tip: qsTr("Cerrar el asistente"); onClicked: ap.closeRequested() }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

        // ── bienvenida: elegir servicio (nada viene elegido de fábrica) ──
        ColumnLayout {
            visible: !Assistant.configured
            Layout.fillWidth: true
            Layout.margins: Theme.s3
            spacing: 8
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Un asistente que edita y anima por usted"); color: Theme.text1; font { family: Theme.sans; pixelSize: 15; weight: Font.Bold } }
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap
                text: qsTr("Usa su propia cuenta de IA: elija el servicio que ya tiene. La llave queda en el Llavero de este equipo y nunca sale hacia otro sitio que ese servicio.")
                color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            Repeater {
                model: Assistant.providers
                AbstractButton {
                    id: pcard
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: pcol.implicitHeight + 18
                    topPadding: 9; bottomPadding: 9
                    focusPolicy: Qt.StrongFocus
                    onClicked: { Assistant.provider = modelData.id; ap.settingsOpen = true }
                    Accessible.name: modelData.name
                    contentItem: ColumnLayout {
                        id: pcol
                        spacing: 2
                        Text { text: pcard.modelData.name; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                        Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: pcard.modelData.needsKey ? qsTr("Necesita llave · ") + pcard.modelData.keyHelp : pcard.modelData.keyHelp; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    }
                    leftPadding: 12; rightPadding: 12
                    background: Rectangle { radius: 10; color: pcard.hovered ? Theme.surface2 : Theme.surface1; border { width: pcard.visualFocus ? 2 : 1; color: pcard.visualFocus ? "#b9a0ff" : Theme.line } }
                }
            }
        }

        // ── ajustes: proveedor, llave, modelo ────────────────
        ColumnLayout {
            visible: ap.settingsOpen && Assistant.configured
            Layout.fillWidth: true
            Layout.margins: Theme.s3
            spacing: 8
            Lbl { text: qsTr("Proveedor") }
            ComboBox {
                id: prov
                Layout.fillWidth: true
                model: Assistant.providers
                textRole: "name"
                currentIndex: Math.max(0, Assistant.providers.findIndex(p => p.id === Assistant.provider))
                onActivated: (i) => Assistant.provider = Assistant.providers[i].id
                font { family: Theme.sans; pixelSize: 12 }
                background: Rectangle { radius: 6; color: Theme.surface2; border { width: prov.visualFocus ? 2 : 1; color: prov.visualFocus ? Theme.interactive : Theme.line } }
                contentItem: Text { leftPadding: 8; text: prov.displayText; color: Theme.text1; verticalAlignment: Text.AlignVCenter; font: prov.font }
                Accessible.name: qsTr("Proveedor de IA")
            }
            readonly property var pinfo: Assistant.providers[Math.max(0, Assistant.providers.findIndex(p => p.id === Assistant.provider))]
            Lbl { visible: Assistant.needsKey; text: Assistant.hasKey ? qsTr("Llave de API · guardada en el Llavero ✓") : qsTr("Llave de API") }
            RowLayout {
                visible: Assistant.needsKey
                Layout.fillWidth: true
                Field {
                    id: keyField
                    echoMode: TextInput.Password
                    placeholderText: Assistant.hasKey ? "••••••••••••" : qsTr("pegue aquí su llave")
                    onAccepted: { Assistant.setApiKey(text); text = "" }
                    Accessible.name: qsTr("Llave de API")
                }
                TextButton { text: qsTr("Guardar"); enabled: keyField.text.length > 0; onClicked: { Assistant.setApiKey(keyField.text); keyField.text = "" } }
                TextButton { visible: Assistant.hasKey; text: qsTr("Borrar"); onClicked: Assistant.setApiKey("") }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: parent.pinfo ? parent.pinfo.keyHelp : ""
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            Lbl { visible: Assistant.provider === "custom" || Assistant.provider === "ollama"; text: qsTr("Dirección") }
            Field {
                visible: Assistant.provider === "custom" || Assistant.provider === "ollama"
                text: Assistant.baseUrl
                placeholderText: "http://localhost:1234/v1"
                onEditingFinished: Assistant.baseUrl = text
            }
            RowLayout {
                Layout.fillWidth: true
                Lbl { Layout.fillWidth: true; text: qsTr("Modelo") }
                AbstractButton {
                    implicitHeight: 20
                    text: qsTr("Actualizar lista")
                    onClicked: Assistant.refreshModels()
                    contentItem: Text { text: parent.text; color: parent.hovered ? Theme.text1 : Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta; underline: parent.hovered } }
                    background: null
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Field {
                    id: modelField
                    text: Assistant.model
                    placeholderText: Assistant.models.length ? qsTr("elija de la lista ▾") : qsTr("nombre del modelo")
                    onEditingFinished: Assistant.model = text
                    Accessible.name: qsTr("Modelo")
                }
                AbstractButton {
                    id: modelPick
                    implicitWidth: 30; implicitHeight: 30
                    enabled: Assistant.models.length > 0
                    onClicked: modelMenu.open()
                    Accessible.name: qsTr("Elegir modelo de la lista")
                    contentItem: Text { text: "▾"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: modelPick.enabled ? Theme.text1 : Theme.text4; font.pixelSize: 13 }
                    background: Rectangle { radius: 6; color: modelPick.hovered ? Theme.surface3 : Theme.surface2; border { width: 1; color: Theme.line } }
                    Menu {
                        id: modelMenu
                        y: modelPick.height + 2
                        x: modelPick.width - width
                        height: Math.min(implicitHeight, 360)
                        Repeater {
                            model: Assistant.models
                            MenuItem {
                                required property string modelData
                                text: modelData
                                checkable: true
                                checked: modelData === Assistant.model
                                onTriggered: { checked = Qt.binding(() => modelData === Assistant.model); Assistant.model = modelData }
                            }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true; spacing: 0
                    Lbl { text: qsTr("Respuestas en tiempo real") }
                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Ve el texto mientras la IA lo escribe."); color: Theme.text4; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                }
                AppSwitch { checked: Assistant.stream; onToggled: Assistant.stream = checked; Accessible.name: qsTr("Respuestas en tiempo real") }
            }
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true; spacing: 0
                    Lbl { text: qsTr("Mirar el visor") }
                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Envía el fotograma a la IA para que juzgue encuadre, color y legibilidad. Requiere un modelo con visión; cuesta más."); color: Theme.text4; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                }
                AppSwitch { checked: Assistant.vision; onToggled: Assistant.vision = checked; Accessible.name: qsTr("Mirar el visor") }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Use un modelo con herramientas (function calling) y, si puede, de razonamiento. La IA solo usa las órdenes del editor: no lee sus archivos ni sale del proyecto.")
                color: Theme.text4
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            TextButton {
                Layout.alignment: Qt.AlignRight
                visible: Assistant.ready
                text: qsTr("Listo")
                onClicked: ap.settingsOpen = false
            }
        }
        Rectangle { visible: ap.settingsOpen && Assistant.configured; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

        // ── conversación ─────────────────────────────────────
        ListView {
            id: chat
            visible: Assistant.configured
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            topMargin: 12; bottomMargin: 12
            model: Assistant.messages
            boundsBehavior: Flickable.StopAtBounds
            onCountChanged: Qt.callLater(() => chat.positionViewAtEnd())
            ScrollBar.vertical: ScrollBar { contentItem: Rectangle { implicitWidth: 5; radius: 2; color: Theme.surface3 } }
            delegate: Item {
                id: msg
                required property var modelData
                required property int index
                width: chat.width
                height: msg.modelData.role === "action" ? actRow.implicitHeight + 2 : (msg.modelData.role === "confirm" ? confirmCard.height : bubble.height)
                // acción ejecutada
                RowLayout {
                    id: actRow
                    visible: msg.modelData.role === "action"
                    x: 18; width: parent.width - 36
                    spacing: 6
                    Text { text: msg.modelData.ok ? "✓" : "✕"; color: msg.modelData.ok ? Theme.interactive : Theme.danger; font { pixelSize: 12; weight: Font.Bold } }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: msg.modelData.text + (msg.modelData.detail ? " — " + msg.modelData.detail : "")
                        color: msg.modelData.ok ? Theme.text2 : Theme.danger
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                }
                // la IA pide permiso (borrar, exportar)
                Rectangle {
                    id: confirmCard
                    visible: msg.modelData.role === "confirm"
                    readonly property bool live: Assistant.awaitingConfirm && msg.index === chat.count - 1
                    x: 14; width: parent.width - 28
                    height: visible ? ccol.implicitHeight + 20 : 0
                    radius: 12
                    color: Theme.warnTint
                    border { width: 1; color: live ? Theme.snap : Theme.line }
                    ColumnLayout {
                        id: ccol
                        x: 12; y: 10; width: parent.width - 24
                        spacing: 8
                        Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: msg.modelData.text; color: Theme.text1; font { family: Theme.sans; pixelSize: 13; weight: Font.DemiBold } }
                        RowLayout {
                            visible: confirmCard.live
                            spacing: 8
                            AbstractButton {
                                id: okBtn
                                implicitHeight: 28; leftPadding: 14; rightPadding: 14
                                text: qsTr("Sí, adelante")
                                onClicked: Assistant.confirm(true)
                                contentItem: Text { text: okBtn.text; color: Theme.ink; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                                background: Rectangle { radius: 6; color: okBtn.hovered ? Qt.lighter(Theme.snap, 1.1) : Theme.snap; border { width: okBtn.visualFocus ? 2 : 0; color: Theme.text1 } }
                            }
                            AbstractButton {
                                id: noBtn
                                implicitHeight: 28; leftPadding: 14; rightPadding: 14
                                text: qsTr("No")
                                onClicked: Assistant.confirm(false)
                                contentItem: Text { text: noBtn.text; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }
                                background: Rectangle { radius: 6; color: noBtn.hovered ? Theme.surface3 : Theme.surface2; border { width: noBtn.visualFocus ? 2 : 1; color: noBtn.visualFocus ? Theme.interactive : Theme.lineStrong } }
                            }
                        }
                    }
                }
                // mensaje
                Rectangle {
                    id: bubble
                    visible: msg.modelData.role !== "action" && msg.modelData.role !== "confirm"
                    readonly property bool mine: msg.modelData.role === "user"
                    readonly property bool err: msg.modelData.role === "error"
                    width: Math.min(parent.width - 48, body.implicitWidth + 24)
                    height: body.implicitHeight + 18
                    x: mine ? parent.width - width - 14 : 14
                    radius: 12
                    color: mine ? "#1d2b26" : (err ? Theme.dangerTint : Theme.surface2)
                    border { width: 1; color: mine ? "#2a5a47" : (err ? Theme.danger : Theme.line) }
                    TextEdit {
                        id: body
                        x: 12; y: 9
                        width: Math.min(implicitWidth, msg.width - 72)
                        readOnly: true
                        selectByMouse: true
                        wrapMode: Text.WordWrap
                        textFormat: TextEdit.MarkdownText
                        text: msg.modelData.text
                        color: bubble.err ? "#ffc2ca" : Theme.text1
                        font { family: Theme.sans; pixelSize: 13 }
                    }
                }
            }
            // la respuesta mientras se escribe (streaming)
            footer: Item {
                width: chat.width
                height: Assistant.streamText.length > 0 ? live.height + 8 : 0
                Rectangle {
                    id: live
                    visible: Assistant.streamText.length > 0
                    x: 14; y: 8
                    width: Math.min(parent.width - 48, liveTxt.implicitWidth + 24)
                    height: liveTxt.implicitHeight + 18
                    radius: 12
                    color: Theme.surface2
                    border { width: 1; color: "#4a3d78" }
                    Text {
                        id: liveTxt
                        x: 12; y: 9
                        width: Math.min(implicitWidth, chat.width - 72)
                        wrapMode: Text.WordWrap
                        textFormat: Text.MarkdownText
                        text: Assistant.streamText + " ▍"
                        color: Theme.text1
                        font { family: Theme.sans; pixelSize: 13 }
                    }
                }
                onHeightChanged: Qt.callLater(() => chat.positionViewAtEnd())
            }
            // vacío: qué puede pedir
            ColumnLayout {
                visible: chat.count === 0 && !ap.settingsOpen
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 18 }
                spacing: 10
                Text {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("Cuénteme la idea y la hago en el proyecto.")
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: 14; weight: Font.Bold }
                }
                Repeater {
                    model: ap.suggestions
                    AbstractButton {
                        id: sug
                        required property string modelData
                        Layout.fillWidth: true
                        implicitHeight: sugTxt.implicitHeight + 16
                        enabled: Assistant.ready
                        onClicked: ap.ask(modelData)
                        contentItem: Text { id: sugTxt; text: sug.modelData; wrapMode: Text.WordWrap; color: sug.hovered ? Theme.text1 : Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                        background: Rectangle { radius: 8; color: sug.hovered ? Theme.surface2 : "transparent"; border { width: 1; color: Theme.line } }
                        leftPadding: 10; rightPadding: 10
                    }
                }
            }
        }

        // ── estado y deshacer ────────────────────────────────
        RowLayout {
            visible: Assistant.busy || Assistant.lastRunEdits > 0
            Layout.fillWidth: true
            Layout.leftMargin: Theme.s3; Layout.rightMargin: Theme.s3; Layout.bottomMargin: 6
            spacing: 8
            Rectangle {
                visible: Assistant.busy
                Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 4
                color: "#b9a0ff"
                SequentialAnimation on opacity { running: Assistant.busy; loops: Animation.Infinite; NumberAnimation { to: 0.25; duration: 500 } NumberAnimation { to: 1; duration: 500 } }
            }
            Text { visible: Assistant.busy; Layout.fillWidth: true; text: Assistant.status; color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
            Item { visible: !Assistant.busy; Layout.fillWidth: true }
            AbstractButton {
                visible: !Assistant.busy && Assistant.lastRunEdits > 0
                implicitHeight: 24
                text: qsTr("↶ Deshacer lo de la IA (%1)").arg(Assistant.lastRunEdits)
                onClicked: Assistant.undoLastRun()
                contentItem: Text { text: parent.text; color: parent.hovered ? Theme.text1 : Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold } }
                background: Rectangle { radius: 6; color: parent.hovered ? Theme.surface3 : Theme.surface2; border { width: 1; color: Theme.lineStrong } }
                leftPadding: 10; rightPadding: 10
            }
        }

        // ── entrada ──────────────────────────────────────────
        Item { visible: !Assistant.configured; Layout.fillHeight: true }
        Rectangle {
            visible: Assistant.configured
            Layout.fillWidth: true
            Layout.margins: Theme.s3
            Layout.topMargin: 0
            implicitHeight: Math.min(160, Math.max(44, input.implicitHeight + 16))
            radius: 12
            color: Theme.surface1
            border { width: input.activeFocus ? 2 : 1; color: input.activeFocus ? "#b9a0ff" : Theme.lineStrong }
            ScrollView {
                anchors { left: parent.left; right: sendBtn.left; top: parent.top; bottom: parent.bottom; margins: 4 }
                TextArea {
                    id: input
                    wrapMode: TextEdit.Wrap
                    placeholderText: Assistant.ready ? qsTr("Describa la idea… (↵ enviar · ⇧↵ nueva línea)") : qsTr("Configure el asistente con ⚙︎")
                    placeholderTextColor: Theme.text4
                    color: Theme.text1
                    enabled: Assistant.ready && !Assistant.awaitingConfirm
                    font { family: Theme.sans; pixelSize: 13 }
                    background: null
                    Keys.onReturnPressed: (e) => { if (e.modifiers & Qt.ShiftModifier) e.accepted = false; else ap.send() }
                    Keys.onEnterPressed: ap.send()
                    Accessible.name: qsTr("Mensaje para el asistente")
                }
            }
            AbstractButton {
                id: sendBtn
                anchors { right: parent.right; bottom: parent.bottom; margins: 7 }
                width: 30; height: 30
                enabled: Assistant.busy || (Assistant.ready && input.text.trim().length > 0)
                onClicked: Assistant.busy ? Assistant.stop() : ap.send()
                Accessible.name: Assistant.busy ? qsTr("Detener") : qsTr("Enviar")
                ToolTip.visible: hovered; ToolTip.text: Accessible.name
                contentItem: Text { text: Assistant.busy ? "■" : "↑"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: Theme.ink; font { pixelSize: Assistant.busy ? 11 : 15; weight: Font.Bold } }
                background: Rectangle { radius: 15; color: !sendBtn.enabled ? Theme.surface3 : (Assistant.busy ? Theme.text2 : "#b9a0ff") }
            }
        }
    }
}
