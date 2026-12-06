import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña CLIP: tiempos, velocidad, visibilidad y acciones sobre el clip.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: 0

    component Field: RowLayout {
        property string label
        property string value
        Layout.fillWidth: true
        Text { Layout.preferredWidth: 96; text: parent.label; color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
        Text { Layout.fillWidth: true; text: parent.value; elide: Text.ElideRight; horizontalAlignment: Text.AlignRight; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
    }
    component Segment: Rectangle {
        id: seg
        property string label
        property bool current
        signal activated()
        Layout.fillWidth: true
        Layout.preferredHeight: 28
        radius: Theme.radiusControl
        color: current ? Theme.interactiveTint : (sm.containsMouse ? Theme.surface2 : "transparent")
        border { width: activeFocus ? 2 : 1; color: current || activeFocus ? Theme.interactive : Theme.lineStrong }
        activeFocusOnTab: true
        Accessible.role: Accessible.RadioButton
        Accessible.name: label
        Accessible.checked: current
        Keys.onSpacePressed: seg.activated()
        Text { anchors.centerIn: parent; text: seg.label; color: seg.current ? Theme.interactive : Theme.text2; font { family: Theme.mono; pixelSize: Theme.fontMeta; weight: Font.Medium } }
        MouseArea { id: sm; anchors.fill: parent; hoverEnabled: true; onClicked: seg.activated() }
    }

    InspSection {
        key: "clip.time"
        title: qsTr("Tiempo")
        Field { label: qsTr("Entrada"); value: pane.insp.clipData ? Studio.timecode(pane.insp.clipData.start) : "" }
        Field { label: qsTr("Duración"); value: pane.insp.clipData ? Studio.timecode(pane.insp.clipData.duration) : "" }
        Field { visible: !!pane.insp.clipData && pane.insp.clipData.kind === "video"; label: qsTr("Desde la fuente"); value: pane.insp.clipData ? Studio.timecode(pane.insp.clipData.in) : "" }
        Field {
            label: qsTr("Tipo")
            value: !pane.insp.clipData ? "" : ({
                video: qsTr("Video"), image: qsTr("Imagen"), text: qsTr("Título"),
                audio: qsTr("Audio"), comp: qsTr("Precomposición"),
                solid: qsTr("Sólido"), "null": qsTr("Objeto Nulo"),
                adjustment: qsTr("Capa de Ajuste"), shape: qsTr("Forma"),
                model3d: qsTr("Modelo 3D"), camera: qsTr("Cámara 3D"), light: qsTr("Luz 3D")
            })[pane.insp.clipData.kind] || pane.insp.clipData.kind
        }
        ColumnLayout {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind === "solid"
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Color del sólido"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: ["#0b0e17", "#1e1b4b", "#0f172a", "#ffffff", "#8b5cf6", "#06d6a0", "#ef4444", "#f59e0b"]
                    delegate: Rectangle {
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 22
                        radius: 6
                        color: modelData
                        border {
                            width: (pane.insp.clipData && pane.insp.clipData.solidColor === modelData) ? 2 : 1
                            color: (pane.insp.clipData && pane.insp.clipData.solidColor === modelData) ? Theme.interactive : Theme.lineStrong
                        }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: Studio.setSolidColor(pane.insp.clipId, modelData) }
                    }
                }
            }
        }
        TextButton {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind === "comp"
            Layout.fillWidth: true
            text: qsTr("Abrir la precomposición")
            onClicked: Studio.openComp(pane.insp.clipData.source)
        }
        Field { visible: !!pane.insp.clipData && pane.insp.clipData.keyframes.length > 0; label: qsTr("Keyframes"); value: pane.insp.clipData ? pane.insp.clipData.keyframes.length : "" }

        ColumnLayout {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind === "video"
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Velocidad"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: [0.5, 1, 1.5, 2, 4]
                    delegate: Segment {
                        required property real modelData
                        label: modelData + "×"
                        current: !!pane.insp.clipData && Math.abs(pane.insp.clipData.speed - modelData) < 0.01
                        onActivated: Studio.setClipSpeed(pane.insp.clipId, modelData)
                    }
                }
            }
            // Time Stretch (como el de After Effects): ralentizar el
            // clip y CONGELAR la imagen (sin congelar, salta frames
            // y a media velocidad se ve a tirones).
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Time Stretch (congelado)")
                    color: Theme.text2
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
                TextButton {
                    text: qsTr("½×")
                    onClicked: { Studio.setClipSpeed(pane.insp.clipId, 0.5); Studio.setPosterizeFps(pane.insp.clipId, 12) }
                    ToolTip.text: qsTr("Ralentizar a la mitad con la imagen congelada a 12 fps")
                }
                    TextButton {
                        text: qsTr("¼×")
                        onClicked: { Studio.setClipSpeed(pane.insp.clipId, 0.25); Studio.setPosterizeFps(pane.insp.clipId, 12) }
                        ToolTip.text: qsTr("Ralentizar a un cuarto con la imagen congelada a 12 fps")
                    }
            }
            // Rampa de velocidad (Speed Ramp)
            Text {
                text: (pane.insp.clipData && pane.insp.clipData.speedRamp) ? qsTr("Rampa de velocidad · Activa") : qsTr("Rampa de velocidad")
                color: (pane.insp.clipData && pane.insp.clipData.speedRamp) ? Theme.interactive : Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: (pane.insp.clipData && pane.insp.clipData.speedRamp) ? Font.Medium : Font.Normal }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 4
                rowSpacing: 4
                TextButton {
                    Layout.fillWidth: true
                    text: qsTr("Flash 1×→3×→1×")
                    onClicked: Studio.setSpeedRamp(pane.insp.clipId, [{ frac: 0.0, speed: 1.0 }, { frac: 0.35, speed: 3.0 }, { frac: 0.65, speed: 3.0 }, { frac: 1.0, speed: 1.0 }])
                }
                TextButton {
                    Layout.fillWidth: true
                    text: qsTr("Slow-Mo 1×→0.25×")
                    onClicked: Studio.setSpeedRamp(pane.insp.clipId, [{ frac: 0.0, speed: 1.0 }, { frac: 0.3, speed: 0.25 }, { frac: 0.7, speed: 0.25 }, { frac: 1.0, speed: 1.0 }])
                }
                TextButton {
                    Layout.fillWidth: true
                    text: qsTr("Acelerar 0.5×→2.5×")
                    onClicked: Studio.setSpeedRamp(pane.insp.clipId, [{ frac: 0.0, speed: 0.5 }, { frac: 1.0, speed: 2.5 }])
                }
                TextButton {
                    Layout.fillWidth: true
                    text: qsTr("Restaurar 1×")
                    onClicked: Studio.setSpeedRamp(pane.insp.clipId, [])
                }
            }
            // Posterize Time (como el de After Effects): la imagen solo
            // cambia las veces por segundo que se marquen.
            Text { text: qsTr("Posterize Time"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: [0, 6, 12, 15, 24]
                    delegate: Segment {
                        required property real modelData
                        label: modelData === 0 ? qsTr("Normal") : modelData + " fps"
                        current: !!pane.insp.clipData && Math.abs((pane.insp.clipData.posterizeFps || 0) - modelData) < 0.01
                        onActivated: Studio.setPosterizeFps(pane.insp.clipId, modelData)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Text { Layout.fillWidth: true; text: qsTr("Visible"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            Switch {
                id: vis
                checked: !!pane.insp.clipData && !pane.insp.clipData.hidden
                onToggled: Studio.setClipHidden(pane.insp.clipId, !checked)
                Accessible.name: qsTr("Clip visible")
                indicator: Rectangle {
                    implicitWidth: 30; implicitHeight: 18; radius: 9
                    x: vis.leftPadding; y: (vis.height - height) / 2
                    color: vis.checked ? Theme.interactive : Theme.surface3
                    border { width: vis.visualFocus ? 2 : 0; color: Theme.text1 }
                    Rectangle {
                        width: 14; height: 14; radius: 7; y: 2
                        x: vis.checked ? parent.width - width - 2 : 2
                        color: vis.checked ? Theme.ink : Theme.text3
                        Behavior on x { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
                    }
                }
            }
        }
    }

    InspSection {
        key: "clip.actions"
        title: qsTr("Acciones")
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Theme.s2
            rowSpacing: Theme.s2
            TextButton { Layout.fillWidth: true; iconName: "split"; text: qsTr("Dividir"); onClicked: Studio.split(pane.insp.clipId) }
            TextButton { Layout.fillWidth: true; iconName: "plus"; text: qsTr("Duplicar"); onClicked: Studio.duplicateClip(pane.insp.clipId) }
            TextButton {
                Layout.fillWidth: true
                iconName: "camera"
                text: qsTr("Congelar")
                ToolTip.text: qsTr("Inserta un fotograma congelado de 2 s en el cabezal")
                onClicked: Studio.freezeFrame(pane.insp.clipId, 2.0)
            }
            TextButton {
                visible: !!pane.insp.clipData && pane.insp.clipData.kind === "video"
                Layout.fillWidth: true
                iconName: "refresh"
                kind: (pane.insp.clipData && pane.insp.clipData.reversed) ? "accent" : "default"
                text: (pane.insp.clipData && pane.insp.clipData.reversed) ? qsTr("Normal") : qsTr("Invertir")
                ToolTip.text: qsTr("Invierte el sentido de reproducción del clip")
                onClicked: Studio.reverseClip(pane.insp.clipId)
            }
            TextButton {
                visible: !!pane.insp.clipData && pane.insp.clipData.kind === "video"
                Layout.fillWidth: true
                Layout.columnSpan: 2
                iconName: "audio"
                text: qsTr("Separar audio a pista A")
                ToolTip.text: qsTr("Silencia el video y extrae el audio sincronizado a una pista independiente")
                onClicked: Studio.detachAudio(pane.insp.clipId)
            }
            TextButton { Layout.fillWidth: true; kind: "danger"; iconName: "trash"; text: qsTr("Eliminar"); onClicked: Studio.removeClip(pane.insp.clipId, false) }
            TextButton { Layout.fillWidth: true; kind: "danger"; iconName: "close-gap"; text: qsTr("Y cerrar hueco"); onClicked: Studio.removeClip(pane.insp.clipId, true) }
        }
    }
}
