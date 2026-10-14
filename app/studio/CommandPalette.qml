import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// ⌘P: buscar y hacer cualquier cosa del editor (Quick Apply de After Effects).
// Las órdenes salen del registro único (Commands), más entradas directas para
// cada efecto, estilo de animación y comportamiento, aplicadas al clip
// seleccionado. La primera fila puede mandarle la frase al asistente de IA.
Popup {
    id: pal
    objectName: "commandPalette"
    signal askAssistant(string text)
    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round(parent.height * 0.14)
    width: Math.min(640, parent.width - 48)
    height: Math.min(460, parent.height * 0.7)
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    property string initialText: ""
    onOpened: { query.text = initialText; initialText = ""; query.forceActiveFocus(); rebuild() }
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.45) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 120; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 90; easing.type: Easing.InCubic } }

    property var all: []
    property var shown: []

    function norm(s) { return (s || "").toLowerCase().normalize("NFD").replace(/[̀-ͯ]/g, "") }
    function rebuild() {
        const items = []
        const hasClip = Commands.currentClip > 0
        for (const c of Commands.paletteItems()) {
            if (c.needsArgs && c.name !== "add_title" && c.name !== "stagger" && c.name !== "apply_animation_style") continue
            if (c.name === "apply_animation_style") continue          // se ofrecen los estilos uno a uno, abajo
            items.push({ title: c.title, sub: c.description, cat: c.category, cmd: c.name,
                         args: c.name === "add_title" ? { text: qsTr("Escriba su texto") } : (c.name === "stagger" ? { step: 0.15 } : {}),
                         needsClip: c.needsClip })
        }
        const styles = [["comercial", qsTr("Comercial")], ["elegante", qsTr("Elegante")], ["impacto", qsTr("Impacto")],
                        ["precio", qsTr("Precio")], ["historia", qsTr("Historia")], ["maquina", qsTr("Máquina de escribir")]]
        for (const s of styles)
            items.push({ title: qsTr("Estilo de animación: %1").arg(s[1]), sub: qsTr("Entrada, bucle y salida de una vez"), cat: qsTr("Animación"),
                         cmd: "apply_animation_style", args: { style: s[0] }, needsClip: true })
        for (const b of Studio.behaviorTypes())
            items.push({ title: qsTr("Comportamiento: %1").arg(b.name), sub: b.hint, cat: qsTr("Animación"),
                         cmd: "add_behavior", args: { type: b.id }, needsClip: true })
        for (const e of Studio.effectNames)
            items.push({ title: qsTr("Efecto: %1").arg(Theme.effectLabel(e)), sub: e, cat: qsTr("Efectos"),
                         cmd: "add_effect", args: { effect: e }, needsClip: true })
        all = items
        filter()
    }
    function filter() {
        const q = norm(query.text.trim())
        const words = q.split(/\s+/).filter(w => w.length)
        let out = all.filter(it => {
            const hay = norm(it.title + " " + it.sub + " " + it.cat + " " + it.cmd)
            return words.every(w => hay.indexOf(w) >= 0)
        })
        // los títulos que empiezan por la búsqueda, primero (orden estable)
        if (q.length) {
            const first = [], rest = []
            for (const it of out) (norm(it.title).startsWith(q) || norm(it.title).indexOf(": " + q) >= 0 ? first : rest).push(it)
            out = first.concat(rest)
        }
        if (q.length > 3 && Assistant.ready)
            out.unshift({ title: qsTr("Pedir a la IA: «%1»").arg(query.text.trim()), sub: qsTr("El asistente lo hace por usted en el proyecto"),
                          cat: qsTr("Asistente"), ai: true })
        shown = out.slice(0, 80)
        list.currentIndex = 0
    }
    function runAt(i) {
        const it = shown[i]
        if (!it) return
        close()
        if (it.ai) { pal.askAssistant(query.text.trim()); return }
        if (it.needsClip && Commands.currentClip <= 0 && it.cmd !== "stagger") {
            Studio.notice(qsTr("Seleccione primero un clip en la línea de tiempo."), true)
            return
        }
        const r = Commands.run(it.cmd, it.args || {})
        if (!r.ok) Studio.notice(r.error, true)
    }

    background: Rectangle { radius: 14; color: Theme.surface1; border { width: 1; color: Theme.lineStrong } }
    contentItem: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            spacing: 10
            Text { text: "⌘P"; color: Theme.text3; font { family: Theme.mono; pixelSize: 12 } }
            TextField {
                id: query
                objectName: "paletteQuery"
                Layout.fillWidth: true
                placeholderText: qsTr("Buscar orden, efecto, estilo… o describa lo que quiere")
                placeholderTextColor: Theme.text4
                color: Theme.text1
                font { family: Theme.sans; pixelSize: 15 }
                background: null
                onTextChanged: pal.filter()
                Keys.onDownPressed: list.currentIndex = Math.min(list.count - 1, list.currentIndex + 1)
                Keys.onUpPressed: list.currentIndex = Math.max(0, list.currentIndex - 1)
                Keys.onReturnPressed: pal.runAt(list.currentIndex)
                Keys.onEnterPressed: pal.runAt(list.currentIndex)
                Accessible.name: qsTr("Buscar órdenes")
            }
            Text {
                text: Commands.currentClip > 0 ? qsTr("clip seleccionado") : qsTr("sin clip")
                color: Commands.currentClip > 0 ? Theme.interactive : Theme.text4
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: pal.shown
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar { contentItem: Rectangle { implicitWidth: 5; radius: 2; color: Theme.surface3 } }
            delegate: Rectangle {
                id: item
                required property var modelData
                required property int index
                readonly property bool cur: ListView.isCurrentItem
                width: list.width
                height: 50
                color: cur ? Theme.surface3 : (ma.containsMouse ? Theme.surface2 : "transparent")
                Rectangle { visible: item.cur; width: 3; height: parent.height; color: item.modelData.ai ? "#b9a0ff" : Theme.interactive }
                ColumnLayout {
                    anchors { left: parent.left; right: catLbl.left; leftMargin: 16; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Text {
                        Layout.fillWidth: true
                        text: (item.modelData.ai ? "✦  " : "") + item.modelData.title
                        elide: Text.ElideRight
                        color: item.modelData.ai ? "#c9b2ff" : Theme.text1
                        font { family: Theme.sans; pixelSize: 13; weight: Font.DemiBold }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: item.modelData.sub
                        elide: Text.ElideRight
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                }
                Text {
                    id: catLbl
                    anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                    text: item.modelData.cat
                    color: Theme.text4
                    font { family: Theme.sans; pixelSize: 10; weight: Font.Bold }
                }
                MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; onClicked: pal.runAt(item.index) }
            }
            Text {
                visible: list.count === 0
                anchors.centerIn: parent
                text: qsTr("Nada coincide. Pruebe con otra palabra.")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }
        Text {
            Layout.margins: 10
            text: qsTr("↑↓ elegir · ↵ hacer · Esc cerrar")
            color: Theme.text4
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }
}
