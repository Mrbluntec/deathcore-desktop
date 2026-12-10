import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import DeathcoreStudio

// Espacio de trabajo Color (convención de Resolve): ruedas, curvas y LUT
// siempre listas sobre el clip seleccionado. Al entrar, la pila que falte se
// aprovisiona en UN paso de deshacer (PreviewWorker::ensureColorGrade); de
// ahí en adelante cada herramienta conduce su efecto por las rutas de
// siempre: ◆ = clave, un arrastre = un paso de deshacer, todo serializable.
ColumnLayout {
    id: panel
    property int clipId: 0
    property var found: clipId > 0 ? Project.find(clipId) : null
    readonly property var clip: found ? found.clip : null
    property int lastEnsured: 0          // id cuyo aprovisionamiento ya se pidió
    // Dentro del inspector el nombre del clip ya está en su cabecera.
    property bool showHeader: true

    function fxIndexOf(name) {
        if (!clip) return -1
        for (let i = 0; i < clip.fx.length; ++i)
            if (clip.fx[i].name === name) return i
        return -1
    }
    function fxOf(name) {
        if (!clip) return null
        for (let i = 0; i < clip.fx.length; ++i)
            if (clip.fx[i].name === name) return clip.fx[i]
        return null
    }
    readonly property var wheels: fxOf("color_wheels")
    readonly property var curves: fxOf("curves")
    readonly property var lut: fxOf("lut")

    // Aprovisionar una vez por clip: el publish() del motor rebind-ea `clip`
    // (objeto nuevo) y dispararía onClipChanged otra vez; lastEnsured corta
    // el bucle. Los clips de audio pura no llevan pila visual. Si el usuario
    // deshace la pila, el aviso de abajo ofrece prepararla de nuevo.
    onClipChanged: if (clip && clipId > 0 && clip.kind !== "audio" && lastEnsured !== clipId) {
        lastEnsured = clipId
        Studio.ensureColorGrade(clipId)
    }

    spacing: 10

    // ── cabecera ────────────────────────────────────────────────────────
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Rectangle { visible: panel.showHeader; Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 2; color: panel.found ? Theme.trackColor(panel.found.track.kind) : Theme.text3 }
        Text {
            Layout.fillWidth: true
            text: !panel.showHeader ? qsTr("Pila de etalonaje") : panel.clip ? panel.clip.name : qsTr("Sin clip seleccionado")
            elide: Text.ElideMiddle
            color: panel.clip ? Theme.text1 : Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
        }
        IconButton {
            name: "sparkle"; size: 26
            tip: qsTr("Preparar la pila de etalonaje (ruedas, curvas y LUT)")
            enabled: !!panel.clip
            // marca el clip como asegurado AQUÍ: el publish() del motor
            // rebind-eará `clip` y onClipChanged no debe volver a pedirlo
            onClicked: { panel.lastEnsured = panel.clipId; Studio.ensureColorGrade(panel.clipId) }
        }
    }
    Text {
        visible: !panel.clip
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Seleccione un clip en la línea de tiempo. El etalonaje se aplica a ese clip; los scopes del visor muestran el fotograma del cabezal.")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // ── ruedas (lift · gamma · gain) ──────────────────────────────────
    Text {
        visible: !!panel.wheels
        Layout.fillWidth: true
        text: qsTr("RUEDAS DE COLOR")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    ColorWheels {
        visible: !!panel.wheels
        Layout.fillWidth: true
        clipId: panel.clipId
        fxIndex: panel.fxIndexOf("color_wheels")
        params: panel.wheels ? panel.wheels.params : []
    }
    Repeater {
        id: wheelRows
        readonly property var list: panel.wheels ? panel.wheels.params.filter(p => p.name === "saturation" || p.name.indexOf("offset_") === 0) : []
        model: list.length            // por cuenta: un arrastre no recrea la fila
        delegate: PropertyRow {
            required property int index
            readonly property var modelData: wheelRows.list[index] || ({ name: "", min: 0, max: 1, step: 0.01, keys: [], def: 0 })
            Layout.fillWidth: true
            label: Theme.paramLabel(modelData.name)
            clipId: panel.clipId
            fxIndex: panel.fxIndexOf("color_wheels")
            prop: modelData.name
            pdata: modelData
            min: modelData.min
            max: modelData.max
            factor: modelData.max <= 1 && modelData.min >= -1 && modelData.step < 1 ? 100 : 1
            unit: factor === 100 ? " %" : ""
        }
    }

    // ── curvas ─────────────────────────────────────────────────────────
    Text {
        visible: !!panel.curves
        Layout.fillWidth: true
        text: qsTr("CURVAS")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    CurvesEditor {
        visible: !!panel.curves
        Layout.fillWidth: true
        clipId: panel.clipId
        fxIndex: panel.fxIndexOf("curves")
        curves: panel.curves ? (panel.curves.curves || []) : []
    }

    // ── LUT ────────────────────────────────────────────────────────────
    Text {
        visible: !!panel.lut
        Layout.fillWidth: true
        text: qsTr("LUT")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    RowLayout {
        visible: !!panel.lut
        Layout.fillWidth: true
        spacing: 6
        Text {
            Layout.fillWidth: true
            elide: Text.ElideMiddle
            text: panel.lut && panel.lut.asset ? panel.lut.asset.split("/").pop() : qsTr("Sin LUT cargada")
            color: panel.lut && panel.lut.asset ? Theme.text1 : Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        TextButton { text: qsTr("Cargar…"); onClicked: lutDialog.open() }
    }

    // ── Color Match ────────────────────────────────────────────────────
    // Mide este clip y el de referencia y escribe las ruedas que igualan el
    // primero al segundo (orden `color_match`; un solo paso de deshacer).
    Text {
        visible: !!panel.clip
        Layout.fillWidth: true
        text: qsTr("Color Match")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    ColumnLayout {
        id: matchBox
        visible: !!panel.clip
        Layout.fillWidth: true
        spacing: 6
        property string message: ""
        property bool failed: false
        // los clips de imagen (no audio) distintos de este
        readonly property var candidates: {
            Studio.tracks
            const out = []
            for (const t of Studio.tracks) {
                if (t.isAudio) continue
                for (const c of t.clips)
                    if (c.id !== panel.clipId) out.push({ id: c.id, label: c.name + "  ·  " + t.label })
            }
            return out
        }
        ComboBox {
            id: refBox
            Layout.fillWidth: true
            model: matchBox.candidates
            textRole: "label"
            enabled: count > 0
            currentIndex: -1
            displayText: currentIndex >= 0 ? currentText : qsTr("Clip de referencia…")
            Accessible.name: qsTr("Clip de referencia para igualar el color")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Intensidad"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            Slider {
                id: matchStrength
                Layout.fillWidth: true
                from: 0; to: 1; stepSize: 0.05; value: 1
                Accessible.name: qsTr("Intensidad de Color Match")
            }
            Text {
                Layout.preferredWidth: 36
                horizontalAlignment: Text.AlignRight
                text: Math.round(matchStrength.value * 100) + "%"
                color: Theme.text1
                font { family: Theme.mono; pixelSize: Theme.fontSmall }
            }
        }
        TextButton {
            text: qsTr("Igualar color")
            enabled: refBox.currentIndex >= 0 && panel.clipId > 0
            onClicked: {
                const ref = matchBox.candidates[refBox.currentIndex]
                const r = Commands.run("color_match", { "clip": panel.clipId, "reference": ref.id, "strength": matchStrength.value })
                matchBox.failed = !!r && r.ok === false
                matchBox.message = matchBox.failed ? (r.error || qsTr("No se pudo igualar el color."))
                                                   : qsTr("Color igualado. Afínelo con las ruedas de arriba.")
            }
        }
        Text {
            visible: matchBox.message !== ""
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: matchBox.message
            color: matchBox.failed ? Theme.danger : Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }

    Text {
        // la pila aún no está (el usuario deshizo o la GPU rechazó un efecto)
        visible: !!panel.clip && (!panel.wheels || !panel.curves || !panel.lut)
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Falta alguna herramienta de la pila (ruedas, curvas o LUT). Pulse el botón de arriba para prepararla; es un solo paso de deshacer.")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    Item { Layout.fillHeight: true }

    FileDialog {
        id: lutDialog
        title: qsTr("Cargar LUT")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("LUT (*.cube)"), qsTr("Todos los archivos (*)")]
        onAccepted: Studio.loadLut(panel.clipId, panel.fxIndexOf("lut"), selectedFile)
    }
}