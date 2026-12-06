import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña TRANSFORMAR del inspector: dónde está la capa y cómo se mezcla con
// lo de debajo. Los grupos se pliegan (InspSection) y lo recuerdan.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    property bool scaleLinked: true
    readonly property int currentClipId: pane.insp ? pane.insp.clipId : 0
    onCurrentClipIdChanged: Qt.callLater(() => {
        if (!pane.insp || pane.currentClipId <= 0) { pane.scaleLinked = true; return }
        const sx = pane.insp.propData("scale_x"), sy = pane.insp.propData("scale_y")
        pane.scaleLinked = (!sx || !sy) || Math.abs(Project.evaluate(sx, Studio.position) - Project.evaluate(sy, Studio.position)) < 0.005
    })
    spacing: 0

    InspSection {
        key: "xf.transform"
        title: qsTr("Transformación")
        trailing: Component {
            AbstractButton {
                id: allKeys
                readonly property var props: pane.scaleLinked
                    ? [["pos_x", "pos_x"], ["pos_y", "pos_y"], ["scale", "scale_x"], ["rotation", "rotation"], ["opacity", "opacity"]]
                    : [["pos_x", "pos_x"], ["pos_y", "pos_y"], ["scale_x", "scale_x"], ["scale_y", "scale_y"], ["rotation", "rotation"], ["opacity", "opacity"]]
                readonly property bool allHere: {
                    Studio.position
                    if (!pane.insp.clipData) return false
                    for (const p of props) if (!Project.keyAt(pane.insp.clipData.props[p[1]], Studio.position)) return false
                    return true
                }
                implicitHeight: 22
                leftPadding: 7; rightPadding: 8
                focusPolicy: Qt.StrongFocus
                Accessible.name: allHere ? qsTr("Quitar los keyframes de todas las propiedades en el cabezal")
                                         : qsTr("Poner keyframe en todas las propiedades en el cabezal")
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: Accessible.name
                onClicked: {
                    const adding = !allHere
                    const list = []
                    for (const p of props)
                        if (Project.keyAt(pane.insp.clipData.props[p[1]], Studio.position) !== adding) list.push(p[0])
                    Studio.toggleKeyframes(pane.insp.clipId, list, adding)
                }
                contentItem: Row {
                    spacing: 5
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "◆"
                        color: allKeys.allHere ? Theme.interactive : Theme.text3
                        font { pixelSize: 10 }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Todas")
                        color: allKeys.hovered ? Theme.text1 : Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: allKeys.allHere ? Theme.interactiveTint : (allKeys.hovered ? Theme.surface2 : "transparent")
                    border.width: allKeys.visualFocus ? 2 : 1
                    border.color: allKeys.visualFocus || allKeys.allHere ? Theme.interactive : Theme.line
                }
            }
        }
        AlignBar { insp: pane.insp }
        PropertyRow {
            label: qsTr("Posición X"); clipId: pane.insp.clipId; prop: "pos_x"
            pdata: pane.insp.propData("pos_x")
            min: -2; max: 2; factor: Studio.frameWidth / 2; unit: " px"
        }
        PropertyRow {
            label: qsTr("Posición Y"); clipId: pane.insp.clipId; prop: "pos_y"
            pdata: pane.insp.propData("pos_y")
            min: -2; max: 2; factor: Studio.frameHeight / 2; unit: " px"
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                PropertyRow {
                    visible: pane.scaleLinked
                    label: qsTr("Escala"); clipId: pane.insp.clipId; prop: "scale"
                    pdata: pane.insp.propData("scale")
                    min: 0; max: 4; factor: 100; stepSize: 1; unit: " %"
                }
                PropertyRow {
                    visible: !pane.scaleLinked
                    label: qsTr("Escala X"); clipId: pane.insp.clipId; prop: "scale_x"
                    pdata: pane.insp.propData("scale_x")
                    min: 0; max: 4; factor: 100; stepSize: 1; unit: " %"
                }
                PropertyRow {
                    visible: !pane.scaleLinked
                    label: qsTr("Escala Y"); clipId: pane.insp.clipId; prop: "scale_y"
                    pdata: pane.insp.propData("scale_y")
                    min: 0; max: 4; factor: 100; stepSize: 1; unit: " %"
                }
            }
            AbstractButton {
                id: scaleLinkBtn
                hoverEnabled: true
                checkable: true
                checked: pane.scaleLinked
                Layout.preferredWidth: 28
                Layout.preferredHeight: pane.scaleLinked ? 30 : 62
                Layout.alignment: Qt.AlignVCenter
                focusPolicy: Qt.StrongFocus
                Accessible.name: pane.scaleLinked ? qsTr("Desenlazar proporción X/Y") : qsTr("Enlazar proporción X/Y")
                ToolTip.visible: hovered
                ToolTip.delay: 400
                ToolTip.text: pane.scaleLinked ? qsTr("Proporción bloqueada (clic para editar X e Y por unidad)")
                                               : qsTr("Proporción libre (clic para enlazar X e Y)")
                onClicked: {
                    const next = !pane.scaleLinked
                    pane.scaleLinked = next
                    if (next && pane.insp && pane.insp.clipId > 0) {
                        const sx = Project.evaluate(pane.insp.propData("scale_x"), Studio.position)
                        const sy = Project.evaluate(pane.insp.propData("scale_y"), Studio.position)
                        if (Math.abs(sx - sy) > 0.005) {
                            if (pane.insp.layerEdit) Studio.setLayerTransform(pane.insp.clipId, "scale", sx)
                            else Studio.setProperty(pane.insp.clipId, -1, "scale", sx)
                        }
                    }
                }
                contentItem: Column {
                    anchors.centerIn: parent
                    spacing: 2
                    IconImage {
                        anchors.horizontalCenter: parent.horizontalCenter
                        source: pane.scaleLinked ? "icons/lock.svg" : "icons/unlock.svg"
                        sourceSize: Qt.size(13, 13)
                        color: pane.scaleLinked ? Theme.accentLight : Theme.text3
                    }
                    Text {
                        visible: !pane.scaleLinked
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: "X·Y"
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: 9 }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: pane.scaleLinked ? Theme.accentTint : (scaleLinkBtn.hovered ? Theme.surface2 : Theme.surface1)
                    border.width: scaleLinkBtn.visualFocus ? 2 : 1
                    border.color: scaleLinkBtn.visualFocus || pane.scaleLinked ? Theme.accent : Theme.line
                }
            }
        }
        PropertyRow {
            label: qsTr("Rotación"); clipId: pane.insp.clipId; prop: "rotation"
            pdata: pane.insp.propData("rotation")
            min: -2 * Math.PI; max: 2 * Math.PI; factor: 180 / Math.PI; unit: " °"
        }
        PropertyRow {
            label: qsTr("Opacidad"); clipId: pane.insp.clipId; prop: "opacity"
            pdata: pane.insp.propData("opacity")
            min: 0; max: 1; factor: 100; unit: " %"
        }
        // Punto de anclaje: el pivote del giro y la escala (también se arrastra en el visor)
        PropertyRow {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            label: qsTr("Anclaje X"); clipId: pane.insp.clipId; prop: "anchor_x"
            pdata: pane.insp.propData("anchor_x")
            min: -1; max: 1; factor: Studio.frameWidth / 2; unit: " px"   // en px, como la posición y la línea de capas
        }
        PropertyRow {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            label: qsTr("Anclaje Y"); clipId: pane.insp.clipId; prop: "anchor_y"
            pdata: pane.insp.propData("anchor_y")
            min: -1; max: 1; factor: Studio.frameHeight / 2; unit: " px"   // en px, como la posición y la línea de capas
        }
        // Encajar o cubrir el lienzo (clave al pasar 16:9 a vertical).
        RowLayout {
            visible: !!pane.insp.clipData && !pane.insp.isText && pane.insp.clipData.kind !== "audio" && Math.abs(pane.insp.clipData.fillScale - 1) > 0.01
            Layout.fillWidth: true
            spacing: 4
            Text { Layout.preferredWidth: 70; text: qsTr("Encuadre"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            ChoiceChip {
                text: qsTr("Ajustar"); sub: qsTr("todo visible")
                current: !!pane.insp.clipData && Math.abs(Project.evaluate(pane.insp.clipData.props.scale_x, Studio.position) - 1) < 0.005
                onClicked: Studio.setFitMode(pane.insp.clipId, 0)
            }
            ChoiceChip {
                text: qsTr("Rellenar"); sub: qsTr("sin bandas")
                current: !!pane.insp.clipData && Math.abs(Project.evaluate(pane.insp.clipData.props.scale_x, Studio.position) - pane.insp.clipData.fillScale) < 0.005
                onClicked: Studio.setFitMode(pane.insp.clipId, 1)
            }
        }
    }

    InspSection {
        key: "xf.layer"
        visible: Studio.layerMode && !!pane.insp.clipData && !!pane.insp.track && !pane.insp.track.isAudio && !!pane.insp.layerData
        title: qsTr("Entrada y salida de la capa")
        accent: !!pane.insp.layerData && ((pane.insp.layerData.layerIn || 0) > 0 || (pane.insp.layerData.layerOut || 0) > 0)
        LayerInOut { layerData: pane.insp.layerData }
    }

    InspSection {
        key: "xf.composite"
        title: qsTr("Composición")
        accent: !!pane.insp.clipData && ((pane.insp.clipData.blend || 0) !== 0 || (!!pane.insp.clipData.matte && pane.insp.clipData.matte.mode > 0) || !!pane.insp.clipData.motionBlur || !!pane.insp.clipData.parent)
        // Modo de fusión con lo de debajo (Photoshop / After Effects)
        RowLayout {
            id: blendRow
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            Layout.fillWidth: true
            spacing: 4
            readonly property int mode: pane.insp.clipData ? (pane.insp.clipData.blend || 0) : 0
            // Los 32 modos de After Effects, indexados por su NÚMERO (que es
            // lo que se guarda en el proyecto). El menú los muestra en el
            // orden de After Effects: ver `order` más abajo.
            readonly property var names: [qsTr("Normal"), qsTr("Sumar"), qsTr("Multiplicar"), qsTr("Pantalla"), qsTr("Oscurecer"), qsTr("Aclarar"),
                                          qsTr("Superponer"), qsTr("Luz fuerte"), qsTr("Luz suave"), qsTr("Sobreexponer color"),
                                          qsTr("Subexponer color"), qsTr("Diferencia"), qsTr("Exclusión"),
                                          qsTr("Color más oscuro"), qsTr("Color más claro"), qsTr("Subexponer lineal"),
                                          qsTr("Subexponer color (clásico)"), qsTr("Sobreexponer color (clásico)"), qsTr("Sumar (lineal)"),
                                          qsTr("Luz lineal"), qsTr("Luz intensa"), qsTr("Luz fija"),
                                          qsTr("Mezcla fuerte"), qsTr("Diferencia (clásica)"), qsTr("Restar"),
                                          qsTr("Dividir"), qsTr("Disolver"), qsTr("Disolver bailando"),
                                          qsTr("Tono"), qsTr("Saturación"), qsTr("Color"), qsTr("Luminancia")]
            readonly property var hints: [qsTr("tal cual"), qsTr("suma luz: destellos, fuego"), qsTr("oscurece: sombras, texturas"),
                                          qsTr("aclara: luces, humo sobre negro"), qsTr("lo más oscuro de los dos"), qsTr("lo más claro de los dos"),
                                          qsTr("contraste y textura"), qsTr("contraste fuerte"), qsTr("contraste suave"), qsTr("brillo intenso"),
                                          qsTr("sombras profundas"), qsTr("invierte donde coincide"), qsTr("diferencia suave"),
                                          qsTr("el color entero más oscuro"), qsTr("el color entero más claro"), qsTr("oscurece por suma"),
                                          qsTr("como AE antes de 2019"), qsTr("como AE antes de 2019"), qsTr("igual que sumar"),
                                          qsTr("contraste lineal"), qsTr("contraste intenso"), qsTr("fija la luz"),
                                          qsTr("solo blanco o negro"), qsTr("como AE antes de 2019"), qsTr("resta luz"),
                                          qsTr("divide luz"), qsTr("píxeles aleatorios"), qsTr("píxeles que se mueven"),
                                          qsTr("color del fondo, luz del objeto"), qsTr("intensidad del color"), qsTr("tinte del fondo"), qsTr("solo la luz")]
            Text { Layout.preferredWidth: 70; text: qsTr("Fusión"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            AbstractButton {
                id: blendBtn
                Layout.fillWidth: true
                implicitHeight: 30
                focusPolicy: Qt.StrongFocus
                hoverEnabled: true
                Accessible.role: Accessible.ComboBox
                Accessible.name: qsTr("Modo de fusión: %1").arg(blendRow.names[blendRow.mode])
                onClicked: blendMenu.open()
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: blendBtn.hovered ? Theme.surface3 : Theme.surface2
                    border { width: blendBtn.visualFocus || blendRow.mode !== 0 ? (blendBtn.visualFocus ? 2 : 1) : 1
                             color: blendBtn.visualFocus ? Theme.interactive : (blendRow.mode !== 0 ? Theme.accent : Theme.line) }
                }
                contentItem: RowLayout {
                    spacing: 6
                    Text { Layout.leftMargin: 10; text: blendRow.names[blendRow.mode]; color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold } }
                    Text { Layout.fillWidth: true; text: blendRow.hints[blendRow.mode]; elide: Text.ElideRight; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Text { Layout.rightMargin: 10; text: "▾"; color: Theme.text3; font.pixelSize: 11 }
                }
                Menu {
                    id: blendMenu
                    y: blendBtn.height + 2
                    width: blendBtn.width
                    Repeater {
                        // Orden de After Effects (los números son los del enum
                        // BlendMode del núcleo; -1 = separador).
                        model: [0, -1, 26, 27, -1, 4, 2, 10, 16, 15, 13, -1, 1, 5, 3, 9, 17, 18, 14,
                                -1, 6, 8, 7, 19, 20, 21, 22, -1, 11, 23, 12, 24, 25, -1, 28, 29, 30, 31]
                        delegate: MenuItem {
                            id: mi
                            required property int modelData
                            enabled: modelData >= 0
                            height: modelData < 0 ? 9 : implicitHeight
                            text: modelData < 0 ? "" : blendRow.names[modelData]
                            checkable: modelData >= 0
                            checked: modelData === blendRow.mode
                            onTriggered: if (modelData >= 0) Studio.setBlendMode(pane.insp.clipId, modelData)
                            contentItem: Item {
                                implicitHeight: mi.modelData < 0 ? 9 : 30
                                Rectangle { visible: mi.modelData < 0; anchors.centerIn: parent; width: parent.width; height: 1; color: Theme.line }
                                Text {
                                    visible: mi.modelData >= 0
                                    anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter }
                                    text: mi.text
                                    color: mi.checked ? Theme.interactive : Theme.text1
                                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: mi.checked ? Font.Bold : Font.Normal }
                                }
                                Text {
                                    visible: mi.modelData >= 0
                                    anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                                    text: mi.modelData >= 0 ? blendRow.hints[mi.modelData] : ""
                                    color: Theme.text3
                                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                                }
                            }
                            background: Rectangle { color: mi.highlighted && mi.modelData >= 0 ? Theme.surface3 : "transparent"; radius: 4 }
                        }
                    }
                    background: Rectangle { implicitWidth: 220; color: Theme.surface2; border.color: Theme.lineStrong; radius: Theme.radiusControl }
                }
            }
        }
        // Máscara de capa (mate de seguimiento de After Effects)
        ColumnLayout {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            Layout.fillWidth: true
            spacing: 4
            readonly property int mode: pane.insp.clipData && pane.insp.clipData.matte ? pane.insp.clipData.matte.mode : 0
            readonly property var matteInfo: { Studio.tracks; return pane.insp.clipData && pane.insp.clipData.matte ? Project.find(pane.insp.clipData.matte.clip) : null }
            RowLayout {
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: qsTr("Máscara: capa de arriba"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                Text {
                    visible: !!parent.parent.matteInfo && !!parent.parent.matteInfo.clip
                    text: parent.parent.matteInfo && parent.parent.matteInfo.clip ? qsTr("usa «%1»").arg(parent.parent.matteInfo.clip.name) : ""
                    color: Theme.interactive
                    elide: Text.ElideRight
                    Layout.maximumWidth: 140
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 3
                columnSpacing: 4
                rowSpacing: 4
                Repeater {
                    model: [[0, qsTr("No"), ""], [1, qsTr("Forma"), qsTr("alfa")], [2, qsTr("Fuera de la forma"), qsTr("alfa inv.")],
                            [3, qsTr("Luz"), qsTr("luminancia")], [4, qsTr("Sombra"), qsTr("lum. inv.")]]
                    ChoiceChip {
                        required property var modelData
                        text: modelData[1]
                        sub: modelData[2]
                        current: parent.parent.mode === modelData[0]
                        enabled: modelData[0] === 0 || Project.layerAbove(pane.insp.clipId) > 0
                        onClicked: Studio.setTrackMatte(pane.insp.clipId, modelData[0], 0)
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                        ToolTip.text: [qsTr("Sin máscara"), qsTr("Se ve solo dentro de la capa de arriba (texto, forma, logo)"),
                                       qsTr("Se ve todo menos lo que tapa la capa de arriba"), qsTr("Se ve donde la capa de arriba es clara"),
                                       qsTr("Se ve donde la capa de arriba es oscura")][modelData[0]]
                    }
                }
            }
        }
        // «Seguir a» (emparentar): hereda el movimiento de otra capa
        RowLayout {
            id: parentRow
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            Layout.fillWidth: true
            spacing: 4
            readonly property var parentInfo: { Studio.tracks; return pane.insp.clipData && pane.insp.clipData.parent ? Project.find(pane.insp.clipData.parent) : null }
            readonly property var candidates: {
                const out = []
                for (const t of Studio.tracks) {
                    if (t.isAudio) continue
                    for (const c of t.clips) if (pane.insp.clipData && c.id !== pane.insp.clipData.id) out.push({ id: c.id, name: (c.kind === "text" && c.text ? "“" + c.text.text.split("\n")[0] + "”" : c.name), track: t.label })
                }
                return out
            }
            Text { Layout.preferredWidth: 70; text: qsTr("Seguir a"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            AbstractButton {
                id: parentBtn
                Layout.fillWidth: true
                implicitHeight: 30
                focusPolicy: Qt.StrongFocus
                hoverEnabled: true
                Accessible.role: Accessible.ComboBox
                Accessible.name: qsTr("Seguir a: %1").arg(parentRow.parentInfo ? parentRow.parentInfo.clip.name : qsTr("ninguna"))
                onClicked: parentMenu.open()
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("La capa hereda el movimiento, la escala y el giro de otra (como el látigo de After Effects). Al enlazar no se mueve.")
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: parentBtn.hovered ? Theme.surface3 : Theme.surface2
                    border { width: parentBtn.visualFocus ? 2 : 1; color: parentBtn.visualFocus ? Theme.interactive : (parentRow.parentInfo ? Theme.accent : Theme.line) }
                }
                contentItem: RowLayout {
                    spacing: 6
                    Text { Layout.leftMargin: 10; text: "⤴"; color: parentRow.parentInfo ? "#b9a0ff" : Theme.text4; font.pixelSize: 12 }
                    Text {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: parentRow.parentInfo ? parentRow.parentInfo.clip.name + "  ·  " + parentRow.parentInfo.track.label : qsTr("Ninguna")
                        color: parentRow.parentInfo ? Theme.text1 : Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: parentRow.parentInfo ? Font.DemiBold : Font.Normal }
                    }
                    Text { Layout.rightMargin: 10; text: "▾"; color: Theme.text3; font.pixelSize: 11 }
                }
                Menu {
                    id: parentMenu
                    y: parentBtn.height + 2
                    width: Math.max(parentBtn.width, 220)
                    MenuItem { text: qsTr("Ninguna (movimiento propio)"); onTriggered: Studio.setParentClip(pane.insp.clipId, 0) }
                    MenuSeparator {}
                    Repeater {
                        model: parentRow.candidates
                        MenuItem {
                            required property var modelData
                            text: modelData.name + "   " + modelData.track
                            checkable: true
                            checked: !!pane.insp.clipData && pane.insp.clipData.parent === modelData.id
                            onTriggered: { checked = Qt.binding(() => !!pane.insp.clipData && pane.insp.clipData.parent === modelData.id); Studio.setParentClip(pane.insp.clipId, modelData.id) }
                        }
                    }
                }
            }
        }
        RowLayout {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            Layout.fillWidth: true
            Text { Layout.fillWidth: true; text: qsTr("Desenfoque de movimiento"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
            AppSwitch {
                checked: !!pane.insp.clipData && !!pane.insp.clipData.motionBlur
                onToggled: Studio.setMotionBlur(pane.insp.clipId, checked)
                Accessible.name: qsTr("Desenfoque de movimiento")
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("Estela natural cuando la capa se mueve, escala o gira (obturador de 180°). Al exportar se calcula con más calidad.")
            }
        }
    }

    Text {
            Layout.fillWidth: true
            Layout.topMargin: Theme.s3
            wrapMode: Text.WordWrap
            text: qsTr("◆ pone un keyframe en el cabezal; con la propiedad animada, mover el valor crea otro. ‹ › saltan entre keyframes. Doble clic en el nombre: valor de fábrica. F9: suavizar los keyframes del cabezal.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
}
