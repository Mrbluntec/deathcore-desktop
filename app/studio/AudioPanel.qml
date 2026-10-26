import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Espacio de trabajo Audio: el mezclador del clip seleccionado. Todo lo que
// se toca aquí ya vive en el núcleo (AudioMixer mezcla con estos valores y
// project_io los guarda), así que cada control es un PropertyRow normal:
// ◆ pone clave en el cabezal, un arrastre es un paso de deshacer y la
// exportación usa exactamente lo mismo que suena en el visor.
ColumnLayout {
    id: panel
    property int clipId: 0
    property var found: clipId > 0 ? Project.find(clipId) : null
    readonly property var clip: found ? found.clip : null
    // el audio vive en clips de video, de audio y dentro de precomposiciones
    readonly property bool hasAudio: !!clip && (clip.kind === "video" || clip.kind === "audio" || clip.kind === "comp")

    spacing: 10

    // ── cabecera ────────────────────────────────────────────────────────
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Rectangle { Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 2; color: panel.found ? Theme.trackColor(panel.found.track.kind) : Theme.text3 }
        Text {
            Layout.fillWidth: true
            text: panel.clip ? panel.clip.name : qsTr("Sin clip seleccionado")
            elide: Text.ElideMiddle
            color: panel.clip ? Theme.text1 : Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
        }
        Text {
            visible: panel.hasAudio
            text: qsTr("Silenciar")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        AppSwitch {
            visible: panel.hasAudio
            Binding on checked { value: !!(panel.clip && panel.clip.muted); when: panel.hasAudio }
            onToggled: Studio.setClipMuted(panel.clipId, checked)
            Accessible.name: qsTr("Silenciar el audio del clip")
        }
    }
    Text {
        visible: !panel.hasAudio
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: !panel.clip ? qsTr("Seleccione un clip en la línea de tiempo.")
                     : qsTr("Este clip no tiene audio. Los títulos y las imágenes suenan con lo que tengan debajo.")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // ── mezcla del proyecto: ducking ───────────────────────────────────
    // Ajuste GLOBAL (no del clip): la música cede cuando hay voz. Lo aplica
    // el AudioMixer del núcleo, el mismo del visor y de la exportación.
    Text {
        Layout.fillWidth: true
        text: qsTr("MEZCLA DEL PROYECTO")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Ducking: la música baja sola cuando hay voz")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        AppSwitch {
            checked: Studio.ducking
            onToggled: Studio.setDucking(checked, duckSlider.value)
            Accessible.name: qsTr("Bajar la música cuando hay voz")
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: Studio.ducking
        spacing: 6
        Text {
            text: qsTr("Cuánto baja")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Slider {
            id: duckSlider
            Layout.fillWidth: true
            from: 0; to: 1; stepSize: 0.05
            value: Studio.duckingAmount
            // El valor del proyecto puede cambiar al abrir otro proyecto: se
            // refresca sin pisar el arrastre en curso.
            Connections {
                target: Studio
                function onDuckingChanged() { if (!duckSlider.pressed) duckSlider.value = Studio.duckingAmount }
            }
            onPressedChanged: if (!pressed) Studio.setDucking(true, value)
            Keys.onReleased: (e) => { if (e.key === Qt.Key_Left || e.key === Qt.Key_Right) Studio.setDucking(true, value) }
            Accessible.name: qsTr("Cuánto baja la música con voz")
            background: Rectangle {
                x: duckSlider.leftPadding; y: duckSlider.topPadding + duckSlider.availableHeight / 2 - 2
                width: duckSlider.availableWidth; height: 4; radius: 2; color: Theme.surface3
                Rectangle { width: duckSlider.visualPosition * parent.width; height: 4; radius: 2; color: "#b9a0ff" }
            }
            handle: Rectangle {
                x: duckSlider.leftPadding + duckSlider.visualPosition * (duckSlider.availableWidth - width)
                y: duckSlider.topPadding + duckSlider.availableHeight / 2 - 6
                width: 12; height: 12; radius: 6; color: Theme.text1
                border { width: duckSlider.visualFocus ? 2 : 0; color: Theme.interactive }
            }
        }
        Text {
            Layout.preferredWidth: 40
            horizontalAlignment: Text.AlignRight
            text: Math.round(duckSlider.value * 100) + " %"
            color: Theme.text1
            font { family: Theme.mono; pixelSize: Theme.fontMeta }
        }
    }

    // ── sonoridad (EBU R128) ───────────────────────────────────────────
    // Lo que está sonando ahora y el conjunto de esta reproducción. La
    // referencia es −14 LUFS (lo que piden las redes); −16 es música y −23
    // podcast. Sirve para saber si el material ya está al nivel o hay que
    // normalizar al exportar.
    Text {
        Layout.fillWidth: true
        text: qsTr("SONORIDAD")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 42
        radius: Theme.radiusControl
        color: Theme.surface1
        border { width: 1; color: Theme.line }
        // Escala de −40 a 0 LUFS (la referencia de las redes está en −14).
        readonly property real lo: -40
        readonly property real hi: 0
        function xOf(lufs) { return (Math.max(lo, Math.min(hi, lufs)) - lo) / (hi - lo) * (width - 16) + 8 }
        Text {
            x: 8; y: 4
            text: qsTr("−40")
            color: Theme.text4
            font { family: Theme.mono; pixelSize: 9 }
        }
        Text {
            x: parent.width - 22; y: 4
            text: "0"
            color: Theme.text4
            font { family: Theme.mono; pixelSize: 9 }
        }
        // La referencia de las redes.
        Rectangle {
            x: parent.xOf(-14); y: 18; width: 1; height: 16
            color: Theme.interactive
        }
        // El nivel actual (momentario).
        Rectangle {
            visible: !isNaN(Studio.loudnessLufs)
            x: parent.xOf(Studio.loudnessLufs) - 1
            y: 16; width: 3; height: 18; radius: 1
            color: Studio.loudnessLufs < -23 ? Theme.snap : (Studio.loudnessLufs < -14 ? Theme.text2 : Theme.snap)
        }
        // El nivel integrado de la reproducción.
        Rectangle {
            visible: !isNaN(Studio.loudnessIntegrated)
            x: parent.xOf(Studio.loudnessIntegrated) - 1
            y: 16; width: 3; height: 18; radius: 1
            color: Theme.text3
        }
        Text {
            x: 8; y: 18
            text: isNaN(Studio.loudnessLufs) ? qsTr("sin señal")
                                              : qsTr("%1 LUFS").arg(Studio.loudnessLufs.toFixed(1))
            color: Theme.text1
            font { family: Theme.mono; pixelSize: Theme.fontMeta }
        }
        Text {
            x: 8; y: 32
            visible: !isNaN(Studio.loudnessIntegrated)
            text: qsTr("integrada %1").arg(Studio.loudnessIntegrated.toFixed(1))
            color: Theme.text4
            font { family: Theme.mono; pixelSize: 9 }
        }
    }

    // ── volumen ────────────────────────────────────────────────────────
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Volumen")
        clipId: panel.clipId; fxIndex: -1; prop: "volume"
        pdata: panel.clip ? panel.clip.props.volume : null
        min: 0; max: 2; factor: 100; unit: " %"
    }

    // ── ecualizador (3 bandas, ±15 dB) ─────────────────────────────────
    Text {
        visible: panel.hasAudio
        Layout.fillWidth: true
        text: qsTr("ECUALIZADOR")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Graves"); clipId: panel.clipId; fxIndex: -1; prop: "eq_low"
        pdata: panel.clip ? panel.clip.props.eq_low : null
        min: -15; max: 15; decimals: 1; unit: " dB"
    }
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Medios"); clipId: panel.clipId; fxIndex: -1; prop: "eq_mid"
        pdata: panel.clip ? panel.clip.props.eq_mid : null
        min: -15; max: 15; decimals: 1; unit: " dB"
    }
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Agudos"); clipId: panel.clipId; fxIndex: -1; prop: "eq_high"
        pdata: panel.clip ? panel.clip.props.eq_high : null
        min: -15; max: 15; decimals: 1; unit: " dB"
    }

    // ── tono ────────────────────────────────────────────────────────────
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Tono"); clipId: panel.clipId; fxIndex: -1; prop: "pitch"
        pdata: panel.clip ? panel.clip.props.pitch : null
        min: -12; max: 12; decimals: 1; unit: " st"
    }

    // ── reverb ──────────────────────────────────────────────────────────
    RowLayout {
        visible: panel.hasAudio
        Layout.fillWidth: true
        spacing: 6
        Text {
            Layout.fillWidth: true
            text: qsTr("REVERB")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        AppSwitch {
            id: reverbSwitch
            Binding on checked { value: !!(panel.clip && panel.clip.reverbOn); when: panel.hasAudio }
            onToggled: Studio.setClipAudioFlags(panel.clipId, checked, !!(panel.clip && panel.clip.gateOn))
            Accessible.name: qsTr("Activar la reverb del clip")
        }
    }
    PropertyRow {
        visible: panel.hasAudio && reverbSwitch.checked
        Layout.fillWidth: true
        label: qsTr("Sala"); clipId: panel.clipId; fxIndex: -1; prop: "reverb_room"
        pdata: panel.clip ? panel.clip.props.reverb_room : null
        min: 0; max: 1; factor: 100; unit: " %"
    }
    PropertyRow {
        visible: panel.hasAudio && reverbSwitch.checked
        Layout.fillWidth: true
        label: qsTr("Mezcla"); clipId: panel.clipId; fxIndex: -1; prop: "reverb_wet"
        pdata: panel.clip ? panel.clip.props.reverb_wet : null
        min: 0; max: 1; factor: 100; unit: " %"
    }

    // ── puerta de ruido ──────────────────────────────────────────────────
    RowLayout {
        visible: panel.hasAudio
        Layout.fillWidth: true
        spacing: 6
        Text {
            Layout.fillWidth: true
            text: qsTr("PUERTA DE RUIDO")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        AppSwitch {
            id: gateSwitch
            Binding on checked { value: !!(panel.clip && panel.clip.gateOn); when: panel.hasAudio }
            onToggled: Studio.setClipAudioFlags(panel.clipId, !!(panel.clip && panel.clip.reverbOn), checked)
            Accessible.name: qsTr("Activar la puerta de ruido del clip")
        }
    }
    PropertyRow {
        visible: panel.hasAudio && gateSwitch.checked
        Layout.fillWidth: true
        label: qsTr("Cantidad"); clipId: panel.clipId; fxIndex: -1; prop: "gate_amount"
        pdata: panel.clip ? panel.clip.props.gate_amount : null
        min: 0; max: 1; factor: 100; unit: " %"
    }

    // ── fundidos ────────────────────────────────────────────────────────
    Text {
        visible: panel.hasAudio
        Layout.fillWidth: true
        text: qsTr("FUNDIDOS")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Entrada"); clipId: panel.clipId; fxIndex: -1; prop: "fade_in"
        pdata: panel.clip ? panel.clip.props.fade_in : null
        min: 0; max: 5000; unit: " ms"
    }
    PropertyRow {
        visible: panel.hasAudio
        Layout.fillWidth: true
        label: qsTr("Salida"); clipId: panel.clipId; fxIndex: -1; prop: "fade_out"
        pdata: panel.clip ? panel.clip.props.fade_out : null
        min: 0; max: 5000; unit: " ms"
    }

    Item { Layout.fillHeight: true }
}