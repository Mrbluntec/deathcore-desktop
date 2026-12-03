import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// El registro de atajos, para buscarlo y cambiarlo.
//
// La lista sale del ShortcutRegistry —la misma fuente de verdad que leen los
// `Shortcut {}`—, así que aquí no puede salir un atajo que el teclado no
// tenga, ni al revés. Pulsar una tecla la reasigna y se guarda en QSettings;
// el botón de ↺ la devuelve a la de fábrica.
Popup {
    id: dlg
    objectName: "shortcutsDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(700, parent.width - 48)
    height: Math.min(600, parent.height - 48)
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    // El atajo que se está reasignando (su id) o "" si no se está capturando.
    property string capturingId: ""
    // Lo que pasó en la última reasignación.
    property string notice: ""
    property bool noticeIsWarning: false
    // Las filas: cabeceras de grupo y atajos, ya filtrados.
    property var rows: []

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }

    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }

    onOpened: { query.text = ""; rebuild(); query.forceActiveFocus() }
    onClosed: stopCapture()

    // ── Datos ─────────────────────────────────────────────────────────────

    // Los grupos en el orden en que aparecen en el registro.
    readonly property var groups: [
        { scope: "general", title: qsTr("General") },
        { scope: "linea",   title: qsTr("Línea de tiempo") },
        { scope: "capas",   title: qsTr("Capas") },
        { scope: "log",     title: qsTr("Registro") }
    ]

    function rebuild() {
        const q = ShortcutRegistry.fold(query.text.trim())
        const rows = []
        for (const g of dlg.groups) {
            const items = []
            for (const e of ShortcutRegistry.entries) {
                if (e.scope !== g.scope) continue
                // Se busca por el nombre y por la tecla, con el texto de la
                // tecla y con el signo que se ve («←» y «left»).
                const seqs = ShortcutRegistry.allSequences(e.id)
                const hay = ShortcutRegistry.fold(e.description + " " + seqs.join(" ") + " " +
                                                  seqs.map(s => ShortcutRegistry.display(s)).join(" "))
                if (q && hay.indexOf(q) < 0) continue
                items.push({ kind: "entry", id: e.id, description: e.description })
            }
            if (!items.length) continue
            rows.push({ kind: "header", title: g.title })
            rows.push.apply(rows, items)
        }
        dlg.rows = rows
    }

    // Busca por texto (también desde la línea de órdenes).
    function search(text) {
        query.text = text || ""
        dlg.rebuild()
    }

    // Lo que se ve en la tecla: la de fábrica (o la que se puso), en el idioma
    // de las teclas del sistema.
    function keyText(id) {
        if (dlg.capturingId === id) return qsTr("pulsar…")
        return ShortcutRegistry.allSequences(id).map(s => ShortcutRegistry.display(s)).join(" · ")
    }

    function startCapture(id) {
        dlg.capturingId = id
        dlg.notice = ""
        // Los atajos se apartan mientras se captura: si no, la combinación
        // nueva dispararía el atajo viejo mientras se teclea.
        ShortcutRegistry.capturing = true
        // «Esc» cancela la captura, así que el diálogo no se cierra con ella.
        dlg.closePolicy = Popup.NoAutoClose
        grab.forceActiveFocus()
    }

    function stopCapture() {
        dlg.capturingId = ""
        ShortcutRegistry.capturing = false
        dlg.closePolicy = Popup.CloseOnEscape | Popup.CloseOnPressOutside
    }

    function applyCapture(seq) {
        const id = dlg.capturingId
        dlg.stopCapture()
        if (!id) return
        // El conflicto se aplica y se avisa: si se bloquease, no se podrían
        // cambiar dos atajos el uno por el otro.
        const clashes = ShortcutRegistry.assign(id, seq)
        if (clashes.length) {
            const names = clashes.map(c => {
                const e = ShortcutRegistry.entry(c)
                return e ? e.description : c
            }).join(", ")
            dlg.notice = qsTr("«%1» también lo usa: %2").arg(ShortcutRegistry.display(seq)).arg(names)
            dlg.noticeIsWarning = true
        } else {
            const e = ShortcutRegistry.entry(id)
            dlg.notice = qsTr("«%1» es ahora el atajo de «%2»").arg(ShortcutRegistry.display(seq)).arg(e ? e.description : id)
            dlg.noticeIsWarning = false
        }
        dlg.rebuild()
        query.forceActiveFocus()
    }

    function resetOne(id) {
        ShortcutRegistry.reset(id)
        dlg.notice = qsTr("Atajo restablecido")
        dlg.noticeIsWarning = false
        dlg.rebuild()
    }

    function resetEverything() {
        ShortcutRegistry.resetAll()
        dlg.notice = qsTr("Todos los atajos vuelven a los de fábrica")
        dlg.noticeIsWarning = false
        dlg.rebuild()
    }

    readonly property bool anyCustom: {
        for (const e of ShortcutRegistry.entries)
            if (ShortcutRegistry.isCustom(e.id)) return true
        return false
    }

    contentItem: ColumnLayout {
        spacing: 0

        // ── Cabecera ──────────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.s3
            spacing: Theme.s2
            Text {
                text: qsTr("Atajos de teclado")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.Bold }
            }
            Item { Layout.fillWidth: true }
            TextButton {
                text: qsTr("Restablecer todos")
                kind: "ghost"
                enabled: dlg.anyCustom
                onClicked: dlg.resetEverything()
            }
        }

        // ── Búsqueda ──────────────────────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.s3
            Layout.rightMargin: Theme.s3
            Layout.bottomMargin: Theme.s2
            implicitHeight: 38
            radius: Theme.radiusControl
            color: Theme.surface0
            border { width: 1; color: query.activeFocus ? Theme.interactive : Theme.lineStrong }
            Behavior on border.color { ColorAnimation { duration: Theme.quick } }

            TextField {
                id: query
                objectName: "shortcutsQuery"
                anchors { left: parent.left; right: parent.right; top: parent.top; bottom: parent.bottom; leftMargin: 10; rightMargin: 10 }
                verticalAlignment: TextInput.AlignVCenter
                placeholderText: qsTr("Buscar un atajo por nombre o por tecla…")
                placeholderTextColor: Theme.text4
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontBase }
                background: null
                onTextChanged: dlg.rebuild()
                Accessible.name: qsTr("Buscar atajos")
            }
        }

        // ── Lista ─────────────────────────────────────────────────────────
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: Theme.s3
            Layout.rightMargin: Theme.s3
            clip: true
            model: dlg.rows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { contentItem: Rectangle { implicitWidth: 5; radius: 2; color: Theme.surface3 } }

            delegate: Item {
                id: row
                required property var modelData
                width: list.width
                height: modelData.kind === "header" ? 26 : 34

                Text {
                    visible: row.modelData.kind === "header"
                    anchors { left: parent.left; leftMargin: 4; verticalCenter: parent.verticalCenter }
                    text: row.modelData.kind === "header" ? row.modelData.title : ""
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                }

                RowLayout {
                    visible: row.modelData.kind === "entry"
                    anchors { left: parent.left; right: parent.right; leftMargin: 4; rightMargin: 0; verticalCenter: parent.verticalCenter }
                    spacing: 8

                    Text {
                        Layout.fillWidth: true
                        text: row.modelData.kind === "entry" ? row.modelData.description : ""
                        elide: Text.ElideRight
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }

                    // «choca con otro atajo»: dos atajos con la misma tecla.
                    Rectangle {
                        visible: row.modelData.kind === "entry" && dlg.clashes(row.modelData.id).length > 0
                        implicitWidth: 16; implicitHeight: 16; radius: 8
                        color: Theme.warnTint
                        border { width: 1; color: Theme.snap }
                        Text {
                            anchors.centerIn: parent
                            text: "!"
                            color: Theme.snap
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                        }
                        HoverHandler { id: clashHover }
                        ToolTip.visible: clashHover.hovered
                        ToolTip.text: qsTr("La misma tecla la usa otro atajo")
                    }

                    // «lo cambió la persona».
                    Rectangle {
                        visible: row.modelData.kind === "entry" && ShortcutRegistry.isCustom(row.modelData.id)
                        implicitWidth: customText.implicitWidth + 12
                        implicitHeight: 18
                        radius: 4
                        color: Theme.accentTint
                        Text {
                            id: customText
                            anchors.centerIn: parent
                            text: qsTr("personalizado")
                            color: Theme.accentLight
                            font { family: Theme.sans; pixelSize: Theme.fontMeta }
                        }
                    }

                    // La tecla: se pulsa para reasignarla.
                    Rectangle {
                        id: chip
                        readonly property bool capturing: dlg.capturingId === row.modelData.id
                        Layout.preferredWidth: keyText.implicitWidth + 18
                        Layout.preferredHeight: 24
                        radius: Theme.radiusControl
                        color: capturing ? Theme.accentTint : Theme.surface3
                        border { width: 1; color: capturing ? Theme.accent : Theme.lineStrong }
                        Behavior on color { ColorAnimation { duration: Theme.quick } }

                        Text {
                            id: keyText
                            anchors.centerIn: parent
                            text: row.modelData.kind === "entry" ? dlg.keyText(row.modelData.id) : ""
                            color: chip.capturing ? Theme.accentLight : Theme.text1
                            font { family: Theme.mono; pixelSize: Theme.fontMeta }
                        }
                        MouseArea {
                            id: mouse
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: dlg.capturingId ? dlg.stopCapture() : dlg.startCapture(row.modelData.id)
                        }
                        ToolTip.visible: mouse.containsMouse
                        ToolTip.text: qsTr("Pulsar para cambiar esta tecla")
                    }

                    // Volver al atajo de fábrica.
                    TextButton {
                        visible: row.modelData.kind === "entry" && ShortcutRegistry.isCustom(row.modelData.id)
                        kind: "ghost"
                        text: "↺"
                        implicitWidth: 30
                        leftPadding: 0; rightPadding: 0
                        onClicked: dlg.resetOne(row.modelData.id)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Volver al atajo de fábrica")
                    }
                }
            }
        }

        // ── Aviso ─────────────────────────────────────────────────────────
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.s3
            Layout.rightMargin: Theme.s3
            Layout.topMargin: Theme.s1
            visible: dlg.notice.length > 0
            text: dlg.notice
            color: dlg.noticeIsWarning ? Theme.snap : Theme.interactive
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
            elide: Text.ElideRight
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

        // ── Pie ───────────────────────────────────────────────────────────
        Text {
            Layout.fillWidth: true
            Layout.margins: Theme.s3
            Layout.topMargin: Theme.s2
            wrapMode: Text.WordWrap
            text: dlg.capturingId
                  ? qsTr("Pulsa la combinación nueva. «Esc» cancela.")
                  : qsTr("Pulsa una tecla de la lista para cambiarla. En Windows, ⌘ es Ctrl.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }

        // El que recoge la pulsación mientras se reasigna.
        Item {
            id: grab
            implicitWidth: 0
            implicitHeight: 0
            Keys.onPressed: (event) => {
                if (!dlg.capturingId) return
                event.accepted = true
                if (event.key === Qt.Key_Escape) { dlg.stopCapture(); query.forceActiveFocus(); return }
                // En macOS, el ⌃ físico no tiene escritura: Qt traduce «Ctrl» a
                // ⌘, así que ese atajo no se puede asignar (y no se asigna
                // «⌘» en su lugar, que sería otra tecla).
                if (Qt.platform.os === "osx" && (event.modifiers & Qt.ControlModifier) && !(event.modifiers & Qt.MetaModifier)) {
                    dlg.notice = qsTr("En macOS, el ⌃ físico no se puede asignar.")
                    dlg.noticeIsWarning = true
                    return
                }
                const seq = ShortcutRegistry.sequenceFromEvent(event)
                if (seq) dlg.applyCapture(seq)
            }
        }
    }

    // Los atajos que comparten la tecla con éste.
    function clashes(id) {
        const s = ShortcutRegistry.allSequences(id)
        if (!s.length) return []
        return ShortcutRegistry.conflictsFor(id, s[0])
    }
}
