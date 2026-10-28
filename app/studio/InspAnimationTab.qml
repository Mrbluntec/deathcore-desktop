import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña ANIMACIÓN: estilos de entrada/salida/continuo, la curva de los
// keyframes, la gráfica, los comportamientos y (en los textos) la animación
// por letra.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: 0

    InspSection {
        key: "anim.presets"
        title: qsTr("Entrada, continuo y salida")
        accent: !!pane.insp.clipData && !!pane.insp.clipData.anim && ((pane.insp.clipData.anim.animIn || "none") !== "none" || (pane.insp.clipData.anim.animOut || "none") !== "none")
        AnimationPanel {
            Layout.fillWidth: true
            clipId: pane.insp.clipId
            clip: pane.insp.clipData
            anim: pane.insp.clipData ? pane.insp.clipData.anim : null
            isText: pane.insp.isText
        }
    }

    InspSection {
        key: "anim.letters"
        visible: pane.insp.isText
        title: qsTr("Animación por letra")
        LettersPanel {
            Layout.fillWidth: true
            clipId: pane.insp.clipId
            style: pane.insp.clipData && pane.insp.clipData.text ? pane.insp.clipData.text : null
        }
    }

    InspSection {
        key: "anim.curve"
        title: qsTr("Keyframes")
        count: pane.insp.clipData && pane.insp.clipData.keyframes.length > 0 ? String(pane.insp.clipData.keyframes.length) : ""
        accent: !!pane.insp.clipData && pane.insp.clipData.keyframes.length > 0
        Text {
            visible: !!pane.insp.clipData && pane.insp.clipData.keyframes.length === 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Sin keyframes. Ponga uno con ◆ en cualquier propiedad (Transformar, Efectos…) y aquí elegirá su curva.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        // Curva de los keyframes en el cabezal (After Effects: Easy Ease = F9).
        ColumnLayout {
            visible: !!pane.insp.clipData && pane.insp.clipData.keyframes.length > 0
            Layout.fillWidth: true
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                Column {
                    Layout.fillWidth: true
                    Text { text: qsTr("Curva del keyframe"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    Text {
                        text: pane.insp.curve >= 0 ? qsTr("◆ en el cabezal") : qsTr("sin ◆ en el cabezal: se aplica a todos")
                        color: pane.insp.curve >= 0 ? Theme.interactive : Theme.text3
                        font { family: Theme.sans; pixelSize: 10 }
                    }
                }
                AbstractButton {
                    visible: pane.insp.curve >= 0
                    implicitHeight: 22
                    text: qsTr("A todas")
                    onClicked: Studio.setKeyInterp(pane.insp.clipId, -1, "*", pane.insp.curve, true)
                    Accessible.name: qsTr("Aplicar esta curva a todos los keyframes del clip")
                    contentItem: Text { text: parent.text; color: parent.hovered ? Theme.text1 : Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta; underline: parent.hovered } }
                    background: null
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 4
                columnSpacing: 4
                rowSpacing: 4
                Repeater {
                    model: [[0, qsTr("Lineal")], [2, qsTr("Suave")], [3, qsTr("Acelerar")], [4, qsTr("Frenar")],
                            [1, qsTr("Mantener")], [5, qsTr("Pasarse")], [6, qsTr("Muelle")], [7, qsTr("Rebote")]]
                    CurveChip {
                        required property var modelData
                        mode: modelData[0]
                        text: modelData[1]
                        current: pane.insp.curve === modelData[0]
                        onClicked: Studio.setKeyInterp(pane.insp.clipId, -1, "*", modelData[0], pane.insp.curve < 0)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: [qsTr("Velocidad constante"), qsTr("Salta de golpe en la clave siguiente"), qsTr("Easy Ease: arranca y llega suave"),
                                       qsTr("Arranca lento y sale rápido (para salidas)"), qsTr("Llega frenando (para entradas)"),
                                       qsTr("Se pasa un poco y vuelve"), qsTr("Oscila como un muelle"), qsTr("Rebota contra el valor final")][modelData[0]]
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("◆ pone un keyframe en el cabezal; con la propiedad animada, mover el valor crea otro. ‹ › saltan entre keyframes. Doble clic en el nombre: valor de fábrica. F9: suavizar los keyframes del cabezal.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }

    InspSection {
        key: "anim.graph"
        title: qsTr("Gráfica de animación")
        defaultOpen: false
        GraphEditor {
            Layout.fillWidth: true
            clip: pane.insp.clipData
        }
    }

    InspSection {
        key: "anim.behaviors"
        title: qsTr("Comportamientos")
        count: pane.insp.clipData && pane.insp.clipData.behaviors && pane.insp.clipData.behaviors.length ? String(pane.insp.clipData.behaviors.length) : ""
        accent: !!pane.insp.clipData && !!pane.insp.clipData.behaviors && pane.insp.clipData.behaviors.length > 0
        BehaviorsPanel {
            Layout.fillWidth: true
            clipId: pane.insp.clipId
            list: pane.insp.clipData && pane.insp.clipData.behaviors ? pane.insp.clipData.behaviors : []
        }
    }
}
