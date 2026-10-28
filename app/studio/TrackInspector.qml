import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Inspector de PISTA: lo que se ve al elegir la cabecera de una pista. El
// estado de la pista (bloqueo, sonido, cesión ante la voz), el transform de la
// CAPA entera (se compone con el de cada clip), su entrada y salida, y la
// lista de sus clips para saltar a cualquiera.
ColumnLayout {
    id: ti
    property int trackIndex: -1
    property bool isAudio: false
    signal selectClip(int id)

    readonly property var tdata: {
        for (const t of Studio.tracks)
            if (t.index === ti.trackIndex && !!t.isAudio === ti.isAudio) return t
        return null
    }
    readonly property var clips: tdata ? (tdata.clips || []) : []
    // El transform de la capa se escribe a través de cualquiera de sus clips.
    readonly property int anyClip: clips.length > 0 ? clips[0].id : 0

    spacing: 0

    component SwitchRow: RowLayout {
        id: sr
        property string label
        property string hint
        property bool on
        signal toggled(bool v)
        Layout.fillWidth: true
        spacing: Theme.s2
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            Text { text: sr.label; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            Text {
                visible: sr.hint.length > 0
                Layout.fillWidth: true
                text: sr.hint
                wrapMode: Text.WordWrap
                color: Theme.text3
                font { family: Theme.sans; pixelSize: 10 }
            }
        }
        AppSwitch {
            checked: sr.on
            onToggled: sr.toggled(checked)
            Accessible.name: sr.label
        }
    }

    InspSection {
        key: "track.state"
        title: qsTr("Estado")
        SwitchRow {
            label: qsTr("Bloqueada")
            hint: qsTr("No se mueve al cerrar huecos en otras pistas.")
            on: !!ti.tdata && !!ti.tdata.locked
            onToggled: (v) => Studio.setTrackLocked(ti.trackIndex, ti.isAudio, v)
        }
        SwitchRow {
            label: qsTr("Silenciada")
            hint: qsTr("El sonido de todos sus clips deja de oírse (y de exportarse).")
            on: !!ti.tdata && !!ti.tdata.muted
            onToggled: (v) => Studio.setTrackMuted(ti.trackIndex, ti.isAudio, v)
        }
        SwitchRow {
            label: qsTr("Cede ante la voz")
            hint: qsTr("Es música: baja cuando suena una voz (con el ducking activado).")
            on: !!ti.tdata && !!ti.tdata.ducked
            onToggled: (v) => Studio.setTrackDucked(ti.trackIndex, ti.isAudio, v)
        }
        SwitchRow {
            visible: !ti.isAudio && !!ti.tdata && (ti.tdata.kind === "main" || ti.tdata.kind === "layer")
            label: qsTr("Pista de destino")
            hint: qsTr("Pegar y precomponer van a esta pista.")
            on: Studio.activeTrackTarget === ti.trackIndex
            onToggled: (v) => { if (v) Studio.setActiveTrackTarget(ti.trackIndex) }
        }
    }

    InspSection {
        key: "track.layer"
        visible: !ti.isAudio && ti.anyClip > 0
        title: qsTr("Transformación de la capa")
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Mueve la pista entera como una sola capa; se suma a la transformación de cada clip.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        PropertyRow {
            label: qsTr("Posición X"); clipId: ti.anyClip; prop: "pos_x"; asLayer: true
            pdata: ti.tdata ? ti.tdata.tpx : null
            min: -2; max: 2; factor: Studio.frameWidth / 2; unit: " px"
        }
        PropertyRow {
            label: qsTr("Posición Y"); clipId: ti.anyClip; prop: "pos_y"; asLayer: true
            pdata: ti.tdata ? ti.tdata.tpy : null
            min: -2; max: 2; factor: Studio.frameHeight / 2; unit: " px"
        }
        PropertyRow {
            label: qsTr("Escala"); clipId: ti.anyClip; prop: "scale"; asLayer: true
            pdata: ti.tdata ? ti.tdata.tsx : null
            min: 0; max: 4; factor: 100; unit: " %"
        }
        PropertyRow {
            label: qsTr("Rotación"); clipId: ti.anyClip; prop: "rotation"; asLayer: true
            pdata: ti.tdata ? ti.tdata.trot : null
            min: -2 * Math.PI; max: 2 * Math.PI; factor: 180 / Math.PI; unit: " °"
        }
        PropertyRow {
            label: qsTr("Opacidad"); clipId: ti.anyClip; prop: "opacity"; asLayer: true
            pdata: ti.tdata ? ti.tdata.topacity : null
            min: 0; max: 1; factor: 100; unit: " %"
        }
    }

    InspSection {
        key: "track.inout"
        visible: !ti.isAudio && ti.anyClip > 0
        title: qsTr("Entrada y salida de la capa")
        accent: !!ti.tdata && ((ti.tdata.layerIn || 0) > 0 || (ti.tdata.layerOut || 0) > 0)
        LayerInOut { layerData: ti.isAudio ? null : ti.tdata }
    }

    InspSection {
        key: "track.clips"
        title: qsTr("Clips")
        count: String(ti.clips.length)
        Text {
            visible: ti.clips.length === 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Pista vacía. Arrastre aquí medios desde la biblioteca.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Repeater {
            model: ti.clips
            delegate: AbstractButton {
                id: cl
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: 34
                focusPolicy: Qt.StrongFocus
                hoverEnabled: true
                Accessible.name: qsTr("Elegir el clip %1").arg(modelData.name)
                onClicked: ti.selectClip(modelData.id)
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: cl.hovered ? Theme.surface2 : Theme.surface1
                    border { width: cl.visualFocus ? 2 : 1; color: cl.visualFocus ? Theme.interactive : Theme.line }
                }
                contentItem: RowLayout {
                    spacing: Theme.s2
                    Text {
                        Layout.leftMargin: Theme.s2
                        Layout.fillWidth: true
                        text: cl.modelData.kind === "text" && cl.modelData.text ? "“" + cl.modelData.text.text.split("\n")[0] + "”" : cl.modelData.name
                        elide: Text.ElideRight
                        color: Theme.text1
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                    Text {
                        Layout.rightMargin: Theme.s2
                        text: Studio.timecode(cl.modelData.start)
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: Theme.fontMeta }
                    }
                }
            }
        }
    }
}
