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
    // Dentro del inspector el nombre del clip ya está en su cabecera.
    property bool showHeader: true

    spacing: 10

    // ── mezclador de canales por pista (tiras verticales V1 / A1 / A2) ───
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6
        Text {
            text: qsTr("MEZCLADOR DE AUDIO")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 158
            radius: Theme.radiusControl
            color: Theme.surface1
            border.color: Theme.line
            RowLayout {
                anchors { fill: parent; margins: 8 }
                spacing: 6
                Repeater {
                    model: {
                        Studio.tracks
                        return Studio.tracks.filter(t => t.isAudio || t.index === 0).slice(0, 4)
                    }
                    delegate: Rectangle {
                        id: ch
                        required property var modelData
                        readonly property var trackClip: {
                            const clips = modelData.clips || []
                            for (const c of clips) if (Studio.position >= c.start && Studio.position < c.start + c.duration) return c
                            return clips.length > 0 ? clips[0] : null
                        }
                        readonly property real vol: trackClip && trackClip.props && trackClip.props.volume
                                                  ? Project.evaluate(trackClip.props.volume, Studio.position) : 1.0
                        readonly property string dbStr: vol <= 0.001 ? "-∞" : (20 * Math.log(vol) / Math.LN10).toFixed(1) + " dB"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 5
                        color: Theme.ink
                        border.color: Theme.line
                        ColumnLayout {
                            anchors { fill: parent; margins: 5 }
                            spacing: 4
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                                text: ch.modelData.label
                                color: ch.modelData.isAudio ? "#5ab4ff" : Theme.interactive
                                font { family: Theme.mono; pixelSize: 12; weight: Font.Bold }
                            }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: ch.dbStr
                                color: Theme.text2
                                font { family: Theme.mono; pixelSize: 12 }
                            }
                            Slider {
                                id: chFader
                                Layout.alignment: Qt.AlignHCenter
                                Layout.fillHeight: true
                                orientation: Qt.Vertical
                                from: 0; to: 2; value: ch.vol
                                enabled: !!ch.trackClip
                                onMoved: if (ch.trackClip) Studio.setProperty(ch.trackClip.id, -1, "volume", value)
                                background: Rectangle {
                                    x: chFader.leftPadding + (chFader.availableWidth - width) / 2
                                    y: chFader.topPadding
                                    width: 4; height: chFader.availableHeight; radius: 2; color: Theme.surface3
                                    Rectangle {
                                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                                        height: (1 - chFader.visualPosition) * parent.height
                                        radius: 2; color: ch.modelData.muted ? Theme.text4 : Theme.accent
                                    }
                                }
                                handle: Rectangle {
                                    x: chFader.leftPadding + (chFader.availableWidth - width) / 2
                                    y: chFader.topPadding + chFader.visualPosition * (chFader.availableHeight - height)
                                    width: 16; height: 8; radius: 2
                                    color: Theme.text1
                                    border.color: Theme.accent
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 3
                                AbstractButton {
                                    Layout.fillWidth: true; implicitHeight: 18
                                    onClicked: Studio.setTrackMuted(ch.modelData.index, !!ch.modelData.isAudio, !ch.modelData.muted)
                                    contentItem: Text { text: "M"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: ch.modelData.muted ? Theme.ink : Theme.text2; font { family: Theme.mono; pixelSize: 12; weight: Font.Bold } }
                                    background: Rectangle { radius: 3; color: ch.modelData.muted ? Theme.danger : Theme.surface2 }
                                }
                                AbstractButton {
                                    Layout.fillWidth: true; implicitHeight: 18
                                    onClicked: Studio.setTrackDucked(ch.modelData.index, !!ch.modelData.isAudio, !ch.modelData.ducked)
                                    contentItem: Text { text: "⇣"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: ch.modelData.ducked ? Theme.ink : Theme.text2; font { family: Theme.mono; pixelSize: 12; weight: Font.Bold } }
                                    background: Rectangle { radius: 3; color: ch.modelData.ducked ? Theme.snap : Theme.surface2 }
                                    ToolTip.visible: hovered; ToolTip.text: qsTr("Cede ante voz (Ducking)")
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ── cabecera ────────────────────────────────────────────────────────
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Rectangle { visible: panel.showHeader; Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 2; color: panel.found ? Theme.trackColor(panel.found.track.kind) : Theme.text3 }
        Text {
            Layout.fillWidth: true
            text: !panel.showHeader ? qsTr("Sonido del clip") : panel.clip ? panel.clip.name : qsTr("Sin clip seleccionado")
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
    // referencia sigue al objetivo elegido (−14 LUFS redes, −16 música,
    // −20 cine, −23 podcast/TV).
    // El título encima y los objetivos debajo, repartidos: en una sola fila
    // no cabían en el ancho del inspector y tapaban el título.
    Text {
        text: qsTr("SONORIDAD")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: [
                { label: qsTr("Redes −14"), lufs: -14 },
                { label: qsTr("Música −16"), lufs: -16 },
                { label: qsTr("Cine −20"), lufs: -20 },
                { label: qsTr("Podcast −23"), lufs: -23 }
            ]
            delegate: AbstractButton {
                required property var modelData
                readonly property bool active: Math.abs(Studio.loudnessTarget - modelData.lufs) < 0.1
                Layout.fillWidth: true
                implicitHeight: 22
                leftPadding: 4; rightPadding: 4
                onClicked: Studio.loudnessTarget = modelData.lufs
                Accessible.name: modelData.label + " LUFS"
                background: Rectangle {
                    radius: 4
                    color: parent.active ? Theme.interactiveTint : (parent.hovered ? Theme.surface3 : Theme.surface2)
                    border { width: 1; color: parent.active ? Theme.interactive : Theme.line }
                }
                contentItem: Text {
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: parent.modelData.label
                    color: parent.active ? Theme.text1 : Theme.text3
                    font { family: Theme.mono; pixelSize: 12; weight: parent.active ? Font.DemiBold : Font.Normal }
                }
            }
        }
    }
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 42
        radius: Theme.radiusControl
        color: Theme.surface1
        border { width: 1; color: Theme.line }
        // Escala de −40 a 0 LUFS (la referencia sigue a Studio.loudnessTarget).
        readonly property real lo: -40
        readonly property real hi: 0
        function xOf(lufs) { return (Math.max(lo, Math.min(hi, lufs)) - lo) / (hi - lo) * (width - 16) + 8 }
        Text {
            x: 8; y: 4
            text: qsTr("−40")
            color: Theme.text4
            font { family: Theme.mono; pixelSize: 12 }
        }
        Text {
            x: parent.width - 22; y: 4
            text: "0"
            color: Theme.text4
            font { family: Theme.mono; pixelSize: 12 }
        }
        // La referencia del objetivo activo.
        Rectangle {
            x: parent.xOf(Studio.loudnessTarget); y: 18; width: 1; height: 16
            color: Theme.interactive
        }
        // El nivel actual (momentario).
        Rectangle {
            visible: !isNaN(Studio.loudnessLufs)
            x: parent.xOf(Studio.loudnessLufs) - 1
            y: 16; width: 3; height: 18; radius: 1
            color: Studio.loudnessLufs < -23 ? Theme.snap : (Studio.loudnessLufs < Studio.loudnessTarget ? Theme.text2 : Theme.snap)
        }
        // El nivel integrado de la reproducción.
        Rectangle {
            visible: !isNaN(Studio.loudnessIntegrated)
            x: parent.xOf(Studio.loudnessIntegrated) - 1
            y: 16; width: 3; height: 18; radius: 1
            color: Theme.text3
        }
        Text {
            x: 8; y: 15
            text: isNaN(Studio.loudnessLufs) ? qsTr("sin señal")
                                              : qsTr("%1 LUFS").arg(Studio.loudnessLufs.toFixed(1))
            color: Theme.interactive
            font { family: Theme.mono; pixelSize: Theme.fontBase; weight: Font.Bold }
        }
        Text {
            x: 112; y: 19
            visible: !isNaN(Studio.loudnessIntegrated)
            text: qsTr("integrada %1 LUFS").arg(Studio.loudnessIntegrated.toFixed(1))
            color: Theme.text3
            font { family: Theme.mono; pixelSize: 12 }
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

    // ── sidechain del clip ──────────────────────────────────────────────
    readonly property int clipDuckRole: panel.clip && panel.clip.duckRole !== undefined ? panel.clip.duckRole : 0
    readonly property int clipSidechainSrc: panel.clip && panel.clip.sidechainSource !== undefined ? panel.clip.sidechainSource : 0
    readonly property bool clipCedes: clipDuckRole === 2 || clipSidechainSrc > 0
                                      || (clipDuckRole === 0 && panel.found && (panel.found.track.ducked || panel.found.track.kind === "audio"))
    readonly property var sidechainCandidates: {
        const out = [{ id: 0, label: qsTr("Cualquier voz del proyecto") }]
        const tracks = Project.tracks || []
        for (let ti = 0; ti < tracks.length; ++ti) {
            const clips = tracks[ti].clips || []
            for (let ci = 0; ci < clips.length; ++ci) {
                const c = clips[ci]
                if (c.id !== panel.clipId && (c.kind === "video" || c.kind === "audio" || c.kind === "comp"))
                    out.push({ id: c.id, label: c.name + " (#" + c.id + ")" })
            }
        }
        return out
    }
    Text {
        visible: panel.hasAudio
        Layout.fillWidth: true
        text: qsTr("SIDECHAIN DEL CLIP")
        color: Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
    }
    RowLayout {
        visible: panel.hasAudio
        Layout.fillWidth: true
        spacing: 6
        Text {
            text: qsTr("Rol")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Repeater {
            model: [
                { role: 0, label: qsTr("Según pista") },
                { role: 1, label: qsTr("Voz (manda)") },
                { role: 2, label: qsTr("Música (cede)") }
            ]
            delegate: AbstractButton {
                required property var modelData
                readonly property bool active: panel.clipDuckRole === modelData.role
                Layout.fillWidth: true
                implicitHeight: 24
                onClicked: Studio.setClipSidechain(panel.clipId, modelData.role, modelData.role === 1 ? 0 : panel.clipSidechainSrc)
                Accessible.name: modelData.label
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: parent.active ? Theme.interactiveTint : (parent.hovered ? Theme.surface3 : Theme.surface2)
                    border { width: 1; color: parent.active ? Theme.interactive : Theme.line }
                }
                contentItem: Text {
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: parent.modelData.label
                    color: parent.active ? Theme.text1 : Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: parent.active ? Font.DemiBold : Font.Normal }
                }
            }
        }
    }
    RowLayout {
        visible: panel.hasAudio && panel.clipCedes
        Layout.fillWidth: true
        spacing: 6
        Text {
            text: qsTr("Cede ante")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        ComboBox {
            id: scCombo
            Layout.fillWidth: true
            model: panel.sidechainCandidates
            textRole: "label"
            valueRole: "id"
            currentIndex: Math.max(0, panel.sidechainCandidates.findIndex(item => item.id === panel.clipSidechainSrc))
            onActivated: (i) => {
                const srcId = panel.sidechainCandidates[i].id
                const nextRole = srcId > 0 && panel.clipDuckRole === 1 ? 2 : panel.clipDuckRole
                Studio.setClipSidechain(panel.clipId, nextRole, srcId)
            }
            Accessible.name: qsTr("Clip de voz que activa el sidechain")
        }
    }
    PropertyRow {
        visible: panel.hasAudio && panel.clipCedes
        Layout.fillWidth: true
        label: qsTr("Ataque"); clipId: panel.clipId; fxIndex: -1; prop: "duck_attack"
        pdata: panel.clip ? panel.clip.props.duck_attack : null
        min: 1; max: 500; unit: " ms"
    }
    PropertyRow {
        visible: panel.hasAudio && panel.clipCedes
        Layout.fillWidth: true
        label: qsTr("Relajación"); clipId: panel.clipId; fxIndex: -1; prop: "duck_release"
        pdata: panel.clip ? panel.clip.props.duck_release : null
        min: 20; max: 3000; unit: " ms"
    }

    Item { Layout.fillHeight: true }
}