import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña MÁSCARAS: los caminos que recortan la capa (After Effects). La
// tarjeta elegida es la que se edita en el visor.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: Theme.s2

    RowLayout {
        Layout.fillWidth: true
        Text {
            Layout.fillWidth: true
            text: pane.insp.clipData && pane.insp.clipData.masks && pane.insp.clipData.masks.length
                  ? qsTr("Se combinan de arriba abajo. La elegida se edita en el visor.") : ""
            wrapMode: Text.WordWrap
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        TextButton {
            iconName: "plus"
            text: qsTr("Añadir")
            // La nueva queda elegida para editar su camino en el visor.
            onClicked: { pane.insp.maskActivated(pane.insp.clipData && pane.insp.clipData.masks ? pane.insp.clipData.masks.length : 0); Studio.addMask(pane.insp.clipId) }
        }
    }
    Text {
        visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio" && (!pane.insp.clipData.masks || pane.insp.clipData.masks.length === 0)
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Sin máscaras. Una máscara recorta la capa con un camino (como en After Effects).")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
    Repeater {
        model: pane.insp.clipData && pane.insp.clipData.masks ? pane.insp.clipData.masks.length : 0
        delegate: Rectangle {
            id: maskCard
            required property int index
            readonly property var mask: pane.insp.clipData && pane.insp.clipData.masks && pane.insp.clipData.masks[index] ? pane.insp.clipData.masks[index] : ({})
            Layout.fillWidth: true
            Layout.preferredHeight: maskCol.implicitHeight + 16
            readonly property bool active: index === pane.insp.activeMask
            radius: Theme.radiusButton
            color: Theme.surface1
            border.color: active ? Theme.interactive : Theme.line
            border.width: active ? 2 : 1
            // Clic en la tarjeta: su camino es el que se edita en el visor.
            TapHandler { onTapped: pane.insp.maskActivated(maskCard.index) }
            ColumnLayout {
                id: maskCol
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
                spacing: 2
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.s2
                    Text { text: qsTr("Máscara %1").arg(maskCard.index + 1); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold } }
                    Item { Layout.fillWidth: true }
                    Text { text: qsTr("%1 puntos").arg(maskCard.mask.points || 0); color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                    IconButton {
                        name: "select"; size: 22
                        tip: maskCard.active ? qsTr("Su camino se edita en el visor") : qsTr("Editar su camino en el visor")
                        onClicked: pane.insp.maskActivated(maskCard.index)
                    }
                    IconButton {
                        name: "trash"; tip: qsTr("Quitar la máscara"); size: 22
                        onClicked: {
                            // La elegida sigue siendo la misma máscara: si estaba
                            // detrás de la que se quita, baja un puesto; si era la
                            // quitada y la última, pasa a la anterior.
                            const n = pane.insp.clipData && pane.insp.clipData.masks ? pane.insp.clipData.masks.length : 0
                            let a = pane.insp.activeMask
                            if (a > maskCard.index || (a === maskCard.index && a === n - 1)) a = Math.max(0, a - 1)
                            pane.insp.maskActivated(a)
                            Studio.removeMask(pane.insp.clipId, maskCard.index)
                        }
                    }
                }
                // El modo: sumar, restar, intersecar o diferencia ✓.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Repeater {
                        model: [[0, qsTr("Sumar")], [1, qsTr("Restar")], [2, qsTr("Intersecar")], [3, qsTr("Diferencia")]]
                        delegate: AbstractButton {
                            required property var modelData
                            readonly property bool active: (maskCard.mask.mode || 0) === modelData[0]
                            height: 24
                            focusPolicy: Qt.StrongFocus
                            Accessible.name: modelData[1]
                            onClicked: Studio.setMask(pane.insp.clipId, maskCard.index, { "mode": modelData[0] })
                            background: Rectangle {
                                radius: Theme.radiusControl
                                color: parent.active ? Theme.interactive : Theme.surface2
                                border.color: parent.active ? Theme.interactive : Theme.line
                            }
                            contentItem: Text {
                                text: parent.modelData ? parent.modelData[1] : ""
                                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                                color: parent.active ? Theme.ink : Theme.text2
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                        }
                    }
                }
                // Los deslizadores: difuminado, engorde y opacidad ✓.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Text { Layout.preferredWidth: 78; text: qsTr("Difuminado"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Slider {
                        Layout.fillWidth: true
                        from: 0; to: 200; stepSize: 1
                        value: maskCard.mask.feather || 0
                        onMoved: Studio.setMask(pane.insp.clipId, maskCard.index, { "feather": value })
                        Accessible.name: qsTr("Difuminado de la máscara")
                    }
                    Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round(maskCard.mask.feather || 0) + " px"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Text { Layout.preferredWidth: 78; text: qsTr("Engorde"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Slider {
                        Layout.fillWidth: true
                        from: -100; to: 100; stepSize: 1
                        value: maskCard.mask.expansion || 0
                        onMoved: Studio.setMask(pane.insp.clipId, maskCard.index, { "expansion": value })
                        Accessible.name: qsTr("Engorde de la máscara")
                    }
                    Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round(maskCard.mask.expansion || 0) + " px"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Text { Layout.preferredWidth: 78; text: qsTr("Opacidad"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Slider {
                        Layout.fillWidth: true
                        from: 0; to: 1; stepSize: 0.01
                        value: maskCard.mask.opacity !== undefined ? maskCard.mask.opacity : 1
                        onMoved: Studio.setMask(pane.insp.clipId, maskCard.index, { "opacity": value })
                        Accessible.name: qsTr("Opacidad de la máscara")
                    }
                    Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round((maskCard.mask.opacity !== undefined ? maskCard.mask.opacity : 1) * 100) + " %"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: qsTr("Invertir"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    AppSwitch {
                        checked: !!maskCard.mask.inverted
                        onToggled: Studio.setMask(pane.insp.clipId, maskCard.index, { "inverted": checked })
                        Accessible.name: qsTr("Invertir la máscara")
                    }
                }
                // La ROTOSCOPIA: la máscara puede perseguir al rasgo que se
                // está siguiendo ✓ (en vez de quedarse clavada en el cuadro ✓).
                RowLayout {
                    Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: qsTr("Seguir el rasgo"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    AppSwitch {
                        // El estado sale del MODELO ✓ (el motor lo publica ✓):
                        // una máscara puede tener desplazamiento y no estar
                        // siguiendo al rasgo ✗ (por eso no se deduce de las
                        // claves ✗).
                        checked: !!maskCard.mask.followsTrack
                        onToggled: {
                            const r = Commands.run("rotoscope_mask", { "clip": pane.insp.clipId, "index": maskCard.index, "follow": checked })
                            if (r && r.ok === false) console.warn(r.error)
                        }
                        Accessible.name: qsTr("Seguir el rasgo con esta máscara")
                    }
                }
                // El PLANO PROPIO de la máscara (3D ✓): solo en las capas 3D
                // ✓ (en una capa 2D no hay cámara que lo vea en perspectiva ✓).
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
                    Text { text: qsTr("Plano propio (3D)"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text { Layout.preferredWidth: 78; text: qsTr("Profundidad"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                        Slider {
                            Layout.fillWidth: true
                            from: -600; to: 600; stepSize: 1
                            value: maskCard.mask.posZ !== undefined ? maskCard.mask.posZ : 0
                            onMoved: Studio.setMask(pane.insp.clipId, maskCard.index, { "posZ": value })
                            Accessible.name: qsTr("Profundidad de la máscara")
                        }
                        Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round(maskCard.mask.posZ !== undefined ? maskCard.mask.posZ : 0) + " px"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text { Layout.preferredWidth: 78; text: qsTr("Giro X"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                        Slider {
                            Layout.fillWidth: true
                            from: -90; to: 90; stepSize: 1
                            value: maskCard.mask.rotX !== undefined ? maskCard.mask.rotX : 0
                            onMoved: Studio.setMask(pane.insp.clipId, maskCard.index, { "rotX": value })
                            Accessible.name: qsTr("Giro de la máscara en X")
                        }
                        Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round(maskCard.mask.rotX !== undefined ? maskCard.mask.rotX : 0) + "°"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text { Layout.preferredWidth: 78; text: qsTr("Giro Y"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                        Slider {
                            Layout.fillWidth: true
                            from: -90; to: 90; stepSize: 1
                            value: maskCard.mask.rotY !== undefined ? maskCard.mask.rotY : 0
                            onMoved: Studio.setMask(pane.insp.clipId, maskCard.index, { "rotY": value })
                            Accessible.name: qsTr("Giro de la máscara en Y")
                        }
                        Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round(maskCard.mask.rotY !== undefined ? maskCard.mask.rotY : 0) + "°"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                    }
                }
            }
        }
    }
}
