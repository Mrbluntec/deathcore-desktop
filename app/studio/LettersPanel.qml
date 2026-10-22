import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Animación POR LETRA (o palabra, o línea) de un título: como los animadores
// de texto de After Effects, pero escogidos desde presets con vista previa.
// Cada tarjeta enseña el efecto letra a letra con la misma matemática que el
// motor (text_letters.cpp).
ColumnLayout {
    id: lp
    property int clipId: 0
    property var style: null                 // estilo del título (incluye "letters" si hay)
    readonly property var cfg: style && style.letters ? style.letters
                           : ({ "in": "none", "out": "none", "by": "letter", "loop": "none", "stagger": 0.05, "dur": 0.5,
                                "outDur": 0.35, "loopAmt": 1, "rangeStart": 0, "rangeEnd": 1 })
    property int passIndex: 0                // 0 = pase base; 1+ = pases de la serie
    readonly property int passCount: 1 + (cfg.series ? cfg.series.length : 0)
    readonly property var editCfg: passIndex <= 0 || !cfg.series || passIndex > cfg.series.length ? cfg : cfg.series[passIndex - 1]
    onClipIdChanged: passIndex = 0
    onPassCountChanged: if (passIndex >= passCount) passIndex = Math.max(0, passCount - 1)
    spacing: Theme.s2

    readonly property var presets: [
        { id: "none", name: qsTr("Ninguna") }, { id: "fade", name: qsTr("Aparecer") }, { id: "rise", name: qsTr("Subir") },
        { id: "cascade", name: qsTr("Cascada") }, { id: "pop", name: qsTr("Rebote") }, { id: "drop", name: qsTr("Caer") },
        { id: "flip", name: qsTr("Voltear") }, { id: "spin", name: qsTr("Girar") }, { id: "spread", name: qsTr("Expandir") },
        { id: "scramble", name: qsTr("Descifrar") }, { id: "typewriter", name: qsTr("Máquina") }
    ]
    readonly property var loopsList: [
        { id: "none", name: qsTr("Quieto") }, { id: "wave", name: qsTr("Ola") }, { id: "bounce", name: qsTr("Saltos") }, { id: "jitter", name: qsTr("Temblor") }
    ]
    function set(changes) {
        const m = Object.assign({}, lp.editCfg, changes)
        delete m.clipDur
        delete m.series
        if (lp.passIndex <= 0) {
            Studio.setTextStyle(lp.clipId, { letters: m })
            return
        }
        const series = []
        for (let i = 0; i < lp.cfg.series.length; ++i) series.push(Object.assign({}, lp.cfg.series[i]))
        series[lp.passIndex - 1] = m
        Studio.setTextStyle(lp.clipId, { letters: { series: series } })
    }
    function addPass() {
        if (lp.passCount >= 9) return
        const m = Object.assign({}, lp.editCfg)
        delete m.clipDur
        delete m.series
        const series = []
        for (let i = 0; i < (lp.cfg.series ? lp.cfg.series.length : 0); ++i) series.push(Object.assign({}, lp.cfg.series[i]))
        series.push(m)
        Studio.setTextStyle(lp.clipId, { letters: { series: series } })
        lp.passIndex = series.length
    }
    function removePass() {
        if (lp.passIndex <= 0 || !lp.cfg.series) return
        const series = []
        for (let i = 0; i < lp.cfg.series.length; ++i)
            if (i !== lp.passIndex - 1) series.push(Object.assign({}, lp.cfg.series[i]))
        Studio.setTextStyle(lp.clipId, { letters: { series: series } })
        lp.passIndex = Math.max(0, lp.passIndex - 1)
    }

    // ── misma pose que el motor, para las miniaturas ──
    function eOut(f) { const g = 1 - f; return 1 - g * g * g }
    function eBack(f) { const c1 = 1.70158, c3 = c1 + 1, g = f - 1; return 1 + c3 * g * g * g + c1 * g * g }
    function eBounce(f) { return Project.ease(7, f) }
    function pose(id, p, em, spread) {
        const q = { dx: 0, dy: 0, s: 1, sx: 1, r: 0, o: 1, sc: false }
        if (id === "none" || p >= 1) return q
        const e = eOut(p), c = v => Math.max(0, Math.min(1, v))
        switch (id) {
        case "fade": q.o = p; break
        case "rise": q.dy = 0.7 * em * (1 - e); q.o = c(p * 1.6); break
        case "cascade": q.dy = -0.8 * em * (1 - eBack(p)); q.o = c(p * 2.5); break
        case "pop": q.s = Math.max(0, eBack(p)); q.o = c(p * 3); break
        case "drop": q.dy = -1.4 * em * (1 - eBounce(p)); q.o = c(p * 4); break
        case "flip": q.sx = Math.max(0, eBack(p)); q.o = c(p * 3); break
        case "spin": q.r = -120 * (1 - e); q.s = 0.4 + 0.6 * e; q.o = c(p * 2); break
        case "spread": q.dx = spread * (1 - e); q.o = p; break
        case "scramble": q.sc = p > 0 && p < 1; q.o = p > 0 ? 1 : 0; break
        case "typewriter": q.o = p > 0 ? 1 : 0; break
        default: q.o = p
        }
        return q
    }
    readonly property real cycle: 2.2
    property real clock: 0
    NumberAnimation on clock { from: 0; to: 1; duration: lp.cycle * 1000; loops: Animation.Infinite; running: lp.visible && lp.clipId > 0 }

    component LetterCard: AbstractButton {
        id: card
        property var item
        readonly property bool current: lp.editCfg["in"] === item.id
        readonly property bool live: (hovered || current || visualFocus) && item.id !== "none"
        readonly property string word: "Hola"
        Layout.fillWidth: true
        Layout.preferredWidth: 10
        implicitHeight: 66
        padding: 4
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: item.name
        Accessible.checked: current
        onClicked: lp.set({ "in": item.id, out: item.id === "none" ? "none" : (lp.editCfg.out === "none" ? "none" : item.id),
                            stagger: item.id === "typewriter" ? 0.06 : lp.editCfg.stagger, dur: item.id === "typewriter" ? 0.05 : (lp.editCfg.dur < 0.1 ? 0.5 : lp.editCfg.dur) })
        contentItem: ColumnLayout {
            spacing: 3
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 42
                radius: 5
                color: Theme.ink
                clip: true
                Text { visible: card.item.id === "none"; anchors.centerIn: parent; text: "⦸"; color: card.current ? Theme.interactive : Theme.text4; font.pixelSize: 17 }
                Row {
                    visible: card.item.id !== "none"
                    anchors.centerIn: parent
                    spacing: 1
                    Repeater {
                        model: card.word.length
                        Text {
                            required property int index
                            readonly property real tt: lp.clock * lp.cycle
                            readonly property real p: !card.live ? (card.item.id === "typewriter" ? (index < 3 ? 1 : 0) : 1)
                                                     : Math.max(0, Math.min(1, (tt - 0.15 - index * (card.item.id === "typewriter" ? 0.18 : 0.09)) / (card.item.id === "typewriter" ? 0.02 : 0.45)))
                            readonly property var q: lp.pose(card.item.id, p, 15, (index - 1.5) * 9)
                            text: q.sc ? "#%&@XQ7".charAt(Math.floor(tt * 20 + index * 3) % 7) : card.word.charAt(index)
                            color: Theme.text1
                            opacity: q.o
                            font { family: Theme.sans; pixelSize: 15; weight: Font.ExtraBold }
                            transform: [
                                Scale { origin.x: width / 2; origin.y: height / 2; xScale: q.s * q.sx; yScale: q.s },
                                Rotation { origin.x: width / 2; origin.y: height / 2; angle: q.r },
                                Translate { x: q.dx; y: q.dy }
                            ]
                        }
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: card.item.name
                color: card.current ? Theme.interactive : (card.hovered ? Theme.text1 : Theme.text2)
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: card.current ? Font.Bold : Font.DemiBold }
            }
        }
        background: Rectangle {
            radius: Theme.radiusControl + 2
            color: card.current ? Theme.interactiveTint : (card.hovered ? Theme.surface2 : "transparent")
            border { width: card.current || card.visualFocus ? 2 : 1; color: card.current || card.visualFocus ? Theme.interactive : Theme.line }
        }
    }
    component Lbl: Text { color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
    component Slide: RowLayout {
        id: sr
        property string label
        property string key
        property real value
        property real from: 0
        property real to: 1
        property string suffix: " s"
        Layout.fillWidth: true
        Text { Layout.preferredWidth: 70; text: sr.label; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
        Slider {
            id: sl
            Layout.fillWidth: true
            from: sr.from; to: sr.to; stepSize: 0.01
            value: sr.value
            onPressedChanged: if (!pressed) { const m = {}; m[sr.key] = value; lp.set(m) }
            Accessible.name: sr.label
            background: Rectangle {
                x: sl.leftPadding; y: sl.topPadding + sl.availableHeight / 2 - 2
                width: sl.availableWidth; height: 4; radius: 2; color: Theme.surface3
                Rectangle { width: sl.visualPosition * parent.width; height: 4; radius: 2; color: Theme.snap }
            }
            handle: Rectangle {
                x: sl.leftPadding + sl.visualPosition * (sl.availableWidth - width)
                y: sl.topPadding + sl.availableHeight / 2 - 6
                width: 12; height: 12; radius: 6; color: Theme.text1
                border { width: sl.visualFocus ? 2 : 0; color: Theme.interactive }
            }
        }
        Text { Layout.preferredWidth: 40; horizontalAlignment: Text.AlignRight; text: sl.value.toFixed(2) + sr.suffix; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Lbl { Layout.preferredWidth: 70; text: qsTr("Pase") }
        Repeater {
            model: lp.passCount
            ChoiceChip {
                required property int index
                text: (index + 1).toString()
                current: lp.passIndex === index
                onClicked: lp.passIndex = index
            }
        }
        ChoiceChip { text: "+"; enabled: lp.passCount < 9; onClicked: lp.addPass() }
        ChoiceChip { text: "−"; enabled: lp.passIndex > 0; onClicked: lp.removePass() }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: 3
        columnSpacing: 6
        rowSpacing: 6
        Repeater { model: lp.presets; LetterCard { required property var modelData; item: modelData } }
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: lp.passCount > 1
        text: qsTr("Los pases se aplican a la vez; dale a cada uno su rango para repartir el efecto.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
    ColumnLayout {
        visible: lp.editCfg["in"] !== "none" || lp.editCfg.loop !== "none"
        Layout.fillWidth: true
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Lbl { Layout.preferredWidth: 70; text: qsTr("Por") }
            Repeater {
                model: [["letter", qsTr("Letra")], ["word", qsTr("Palabra")], ["line", qsTr("Línea")]]
                ChoiceChip { required property var modelData; text: modelData[1]; current: lp.editCfg.by === modelData[0]; onClicked: lp.set({ by: modelData[0] }) }
            }
        }
        Slide { label: qsTr("Retardo"); key: "stagger"; value: lp.editCfg.stagger; from: 0; to: 0.3 }
        Slide { label: qsTr("Duración"); key: "dur"; value: lp.editCfg.dur; from: 0.05; to: 1.5 }
        Slide { label: qsTr("Desde"); key: "rangeStart"; value: lp.editCfg.rangeStart !== undefined ? lp.editCfg.rangeStart : 0; from: 0; to: 1; suffix: "" }
        Slide { label: qsTr("Hasta"); key: "rangeEnd"; value: lp.editCfg.rangeEnd !== undefined ? lp.editCfg.rangeEnd : 1; from: 0; to: 1; suffix: "" }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Lbl { Layout.preferredWidth: 70; text: qsTr("Salida") }
            ChoiceChip { text: qsTr("Ninguna"); current: lp.editCfg.out === "none"; onClicked: lp.set({ out: "none" }) }
            ChoiceChip { text: qsTr("Igual, al revés"); enabled: lp.editCfg["in"] !== "none"; current: lp.editCfg.out !== "none"; onClicked: lp.set({ out: lp.editCfg["in"] }) }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Lbl { Layout.preferredWidth: 70; text: qsTr("Mientras") }
            Repeater {
                model: lp.loopsList
                ChoiceChip { required property var modelData; text: modelData.name; current: lp.editCfg.loop === modelData.id; onClicked: lp.set({ loop: modelData.id }) }
            }
        }
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: lp.editCfg["in"] !== "none" || lp.editCfg.loop !== "none"
        text: qsTr("Se combina con la animación del bloque (sección Animación): el bloque entra y, dentro, cada letra hace lo suyo.")
        color: Theme.text4
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
}
