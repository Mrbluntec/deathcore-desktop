import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña 3D del inspector: la capa en el espacio, y la cámara, su
// profundidad de campo y la luz de la composición (son de la composición:
// afectan a todas las capas 3D).
ColumnLayout {
    id: pane
    property Item insp
    spacing: 0
    readonly property var cam: Studio.composition && Studio.composition.camera ? Studio.composition.camera : null
    readonly property var light: Studio.composition && Studio.composition.light ? Studio.composition.light : null
    // Fase B1: la capa elegida ES la cámara de la composición.
    readonly property bool isCamLayer: !!pane.insp.clipData && pane.insp.clipData.kind === "camera"
    readonly property bool isLightLayer: !!pane.insp.clipData && pane.insp.clipData.kind === "light"
    readonly property var activeLight: isLightLayer ? pane.insp.clipData.light : light
    readonly property int activeLightClipId: isLightLayer ? pane.insp.clipId : 0
    function setLightVal(prop, val) {
        if (isLightLayer) Studio.setLightLayerProperty(pane.insp.clipId, prop, val)
        else Studio.setLightProperty(prop, val)
    }
    readonly property bool isModel3D: !!pane.insp.clipData && pane.insp.clipData.kind === "model3d" && !!pane.insp.clipData.model3d
    readonly property var m3d: isModel3D ? pane.insp.clipData.model3d : null
    readonly property bool canExtrude: !!pane.insp.clipData && (pane.insp.clipData.kind === "text" || pane.insp.clipData.kind === "shape" || pane.insp.clipData.kind === "image")
    readonly property bool isText3D: isModel3D && !!m3d.source && String(m3d.source).indexOf("text3d:") === 0
    readonly property var text3DData: {
        if (!isText3D) return null
        try { return JSON.parse(String(m3d.source).slice(7)) } catch (e) { return null }
    }
    property real extrudeDepth: 0.28
    function setM3D(k, v) { const o = {}; o[k] = v; Studio.setModel3DStyle(pane.insp.clipId, o) }
    function m3dProp(name, fallback) {
        const p = pane.insp.propData(name)
        return p ? p : { def: fallback, keys: [] }
    }

    // Color de un objeto 3D ya creado. Las letras, formas e imágenes extruidas
    // lo llevan en su fuente (cara y costado); primitivas y modelos, en el tinte.
    readonly property string sourceKind: isModel3D ? String(m3d.source || "").split(":")[0] : ""
    readonly property bool isExtruded: sourceKind === "text3d" || sourceKind === "shape3d" || sourceKind === "image3d"
    readonly property var extrudeData: {
        if (!isExtruded) return null
        const src = String(m3d.source)
        try { return JSON.parse(src.slice(src.indexOf(":") + 1)) } catch (e) { return null }
    }
    function setExtrudeColor(key, value) {
        if (!extrudeData) return
        const next = Object.assign({}, extrudeData)
        next[key] = value
        setM3D("source", sourceKind + ":" + JSON.stringify(next))
    }
    function extrudeColor(key) {
        if (!extrudeData) return ""
        if (extrudeData[key]) return extrudeData[key]
        if (key === "sideColor") return sourceKind === "text3d" ? "#8b5cf6" : "#3b4256"
        return sourceKind === "shape3d" && extrudeData.shape ? String(extrudeData.shape.fillColor || "#f5f7fb") : "#f5f7fb"
    }
    function tintColor() {
        const c = (ch) => isModel3D ? Project.evaluate(m3dProp("m3d_tint_" + ch, 1.0), Studio.position) : 1
        return Qt.rgba(c("r"), c("g"), c("b"), 1).toString()
    }

    component ColorRow: RowLayout {
        id: row
        property string label
        property string current
        signal picked(string c)
        Layout.fillWidth: true
        spacing: 8
        Text {
            Layout.preferredWidth: 62
            text: row.label
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 5
            Repeater {
                model: ["#ffffff", "#ff4d5e", "#ff9f43", "#ffd93d", "#2ee59d", "#22d3ee", "#4d7cff", "#8b5cf6", "#ff5fb0", "#9aa3b5", "#1b1e28"]
                delegate: AbstractButton {
                    required property string modelData
                    readonly property bool chosen: row.current.toLowerCase().slice(-6) === modelData.slice(1)
                    width: 22
                    height: 22
                    focusPolicy: Qt.StrongFocus
                    Accessible.name: row.label + " " + modelData
                    onClicked: row.picked(modelData)
                    background: Rectangle {
                        radius: 11
                        color: parent.modelData
                        border.width: parent.chosen || parent.visualFocus ? 2 : 1
                        border.color: parent.chosen || parent.visualFocus ? Theme.interactive : Theme.lineStrong
                    }
                }
            }
            // Cualquier otro color.
            AbstractButton {
                width: 22
                height: 22
                focusPolicy: Qt.StrongFocus
                Accessible.name: qsTr("Otro color") + " · " + row.label
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Otro color")
                onClicked: { dlg.selectedColor = row.current || "#ffffff"; dlg.open() }
                background: Rectangle {
                    radius: 11
                    color: row.current || "#ffffff"
                    border { width: 2; color: parent.visualFocus ? Theme.interactive : Theme.lineStrong }
                }
                contentItem: IconImage {
                    source: "icons/plus.svg"
                    sourceSize: Qt.size(11, 11)
                    color: Qt.color(row.current || "#ffffff").hslLightness > 0.55 ? "#000000" : "#ffffff"
                }
            }
        }
        ColorDialog {
            id: dlg
            title: qsTr("Color del objeto 3D")
            onAccepted: row.picked(selectedColor.toString())
        }
    }

    component KeyDiamond: Item {
        id: kd
        property int clipId: 0
        property int fxIndex: -1
        property string prop: ""
        property var pdata: null
        readonly property bool anim: Project.animated(pdata)
        readonly property bool keyHere: Project.keyAt(pdata, Studio.position)
        width: 18; height: 22
        Accessible.role: Accessible.Button
        Accessible.name: keyHere ? qsTr("Quitar keyframe de %1").arg(prop) : qsTr("Añadir keyframe en %1").arg(prop)
        Rectangle {
            anchors.centerIn: parent
            width: 9; height: 9; rotation: 45
            color: kd.keyHere ? Theme.accent : "transparent"
            border { width: 1.5; color: kd.anim ? Theme.accentLight : (kma.containsMouse ? Theme.text1 : Theme.text3) }
        }
        MouseArea {
            id: kma
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: Studio.toggleKeyframe(kd.clipId, kd.fxIndex, kd.prop)
        }
        ToolTip.visible: kma.containsMouse
        ToolTip.delay: 400
        ToolTip.text: kd.keyHere ? qsTr("Quitar keyframe") : qsTr("Animar propiedad con keyframe en el cabezal")
    }
    function updateText3D(changes) {
        if (!text3DData) return
        const next = Object.assign({}, text3DData, changes)
        setM3D("source", "text3d:" + JSON.stringify(next))
    }

    // Conversión 1-clic de cualquier gráfico 2D (Texto, Forma, Pluma o Logo PNG) a 3D extruido
    InspSection {
        key: "3d.color"
        visible: pane.isModel3D
        title: qsTr("Color")
        accent: true

        ColorRow {
            visible: !pane.isExtruded
            label: qsTr("Color")
            current: pane.tintColor()
            onPicked: (c) => pane.setM3D("tint", c)
        }
        ColorRow {
            visible: pane.sourceKind === "text3d" || pane.sourceKind === "shape3d"
            label: qsTr("Cara")
            current: pane.extrudeColor("frontColor")
            onPicked: (c) => pane.setExtrudeColor("frontColor", c)
        }
        ColorRow {
            visible: pane.isExtruded
            label: qsTr("Costado")
            current: pane.extrudeColor("sideColor")
            onPicked: (c) => pane.setExtrudeColor("sideColor", c)
        }
    }

    InspSection {
        key: "3d.extrude"
        visible: pane.canExtrude
        title: qsTr("Extrudir gráfico a 3D")
        accent: true
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Convierte este texto, forma o logo PNG en una malla 3D real con volumen, iluminación PBR y rotación animable.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Text { text: qsTr("Grosor:"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
            ChoiceChip { text: qsTr("Fino"); current: Math.abs(pane.extrudeDepth - 0.16) < 0.02; onClicked: pane.extrudeDepth = 0.16 }
            ChoiceChip { text: qsTr("Normal"); current: Math.abs(pane.extrudeDepth - 0.28) < 0.02; onClicked: pane.extrudeDepth = 0.28 }
            ChoiceChip { text: qsTr("Grueso"); current: Math.abs(pane.extrudeDepth - 0.50) < 0.02; onClicked: pane.extrudeDepth = 0.50 }
        }
        ChoiceChip {
            Layout.fillWidth: true
            iconName: "cube"
            current: true
            text: qsTr("Convertir a 3D ahora")
            onClicked: Studio.extrudeClipTo3D(pane.insp.clipId, pane.extrudeDepth)
        }
    }

    // Editor en vivo para Letras 3D (texto, grosor y colores frontal/canto)
    InspSection {
        key: "3d.text3d"
        visible: pane.isText3D && !!pane.text3DData
        title: qsTr("Letras 3D · Contenido")
        accent: true
        TextField {
            Layout.fillWidth: true
            text: pane.text3DData ? (pane.text3DData.text || "") : ""
            placeholderText: qsTr("Escribe tus letras 3D…")
            color: Theme.text1
            font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
            background: Rectangle { radius: 6; color: Theme.ink; border.color: parent.activeFocus ? Theme.accent : Theme.lineStrong }
            onEditingFinished: pane.updateText3D({ text: text })
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Text { text: qsTr("Grosor:"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
            ChoiceChip { text: qsTr("Fino"); current: pane.text3DData && Math.abs((pane.text3DData.depth || 0.28) - 0.16) < 0.04; onClicked: pane.updateText3D({ depth: 0.16 }) }
            ChoiceChip { text: qsTr("Normal"); current: pane.text3DData && Math.abs((pane.text3DData.depth || 0.28) - 0.28) < 0.04; onClicked: pane.updateText3D({ depth: 0.28 }) }
            ChoiceChip { text: qsTr("Grueso"); current: pane.text3DData && Math.abs((pane.text3DData.depth || 0.28) - 0.50) < 0.04; onClicked: pane.updateText3D({ depth: 0.50 }) }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Text { text: qsTr("Estilo:"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
            ChoiceChip { text: qsTr("Neón"); current: false; onClicked: pane.updateText3D({ frontColor: "#f5f7fb", sideColor: "#8b5cf6" }) }
            ChoiceChip { text: qsTr("Oro"); current: false; onClicked: pane.updateText3D({ frontColor: "#ffd166", sideColor: "#b45309" }) }
            ChoiceChip { text: qsTr("Esmeralda"); current: false; onClicked: pane.updateText3D({ frontColor: "#06d6a0", sideColor: "#0f766e" }) }
            ChoiceChip { text: qsTr("Cromo"); current: false; onClicked: pane.updateText3D({ frontColor: "#e2e8f0", sideColor: "#475569" }) }
        }
    }

    InspSection {
        key: "3d.model"
        visible: pane.isModel3D
        title: qsTr("Modelo 3D (.obj / .glb) · Animable")
        accent: true

        PropertyRow { label: qsTr("Giro X"); clipId: pane.insp.clipId; prop: "m3d_rot_x"; pdata: pane.m3dProp("m3d_rot_x", pane.m3d ? pane.m3d.rotX : 12); min: -360; max: 360; unit: "°" }
        PropertyRow { label: qsTr("Giro Y"); clipId: pane.insp.clipId; prop: "m3d_rot_y"; pdata: pane.m3dProp("m3d_rot_y", pane.m3d ? pane.m3d.rotY : -25); min: -360; max: 360; unit: "°" }
        PropertyRow { label: qsTr("Giro Z"); clipId: pane.insp.clipId; prop: "m3d_rot_z"; pdata: pane.m3dProp("m3d_rot_z", pane.m3d ? pane.m3d.rotZ : 0); min: -360; max: 360; unit: "°" }
        PropertyRow { label: qsTr("Rotación auto"); clipId: pane.insp.clipId; prop: "m3d_spin"; pdata: pane.m3dProp("m3d_spin", pane.m3d ? pane.m3d.spinSpeed : 0); min: -180; max: 180; unit: "°/s" }
        PropertyRow { label: qsTr("Escala 3D"); clipId: pane.insp.clipId; prop: "m3d_scale"; pdata: pane.m3dProp("m3d_scale", pane.m3d ? pane.m3d.scale : 1.0); min: 0.05; max: 6.0; decimals: 2; unit: "×" }
        PropertyRow { label: qsTr("Luz ángulo"); clipId: pane.insp.clipId; prop: "m3d_light_az"; pdata: pane.m3dProp("m3d_light_az", pane.m3d ? pane.m3d.lightAzimuth : 40); min: -180; max: 180; unit: "°" }
        PropertyRow { label: qsTr("Luz altura"); clipId: pane.insp.clipId; prop: "m3d_light_el"; pdata: pane.m3dProp("m3d_light_el", pane.m3d ? pane.m3d.lightElevation : 42); min: -80; max: 80; unit: "°" }
        PropertyRow { label: qsTr("Intensidad luz"); clipId: pane.insp.clipId; prop: "m3d_light_int"; pdata: pane.m3dProp("m3d_light_int", pane.m3d ? pane.m3d.lightIntensity : 1.35); min: 0.1; max: 3.0; decimals: 2 }
        PropertyRow { label: qsTr("Metálico"); clipId: pane.insp.clipId; prop: "m3d_metallic"; pdata: pane.m3dProp("m3d_metallic", pane.m3d && pane.m3d.metallic >= 0 ? pane.m3d.metallic : 0.2); min: 0.0; max: 1.0; factor: 100; unit: " %" }
        PropertyRow { label: qsTr("Rugosidad"); clipId: pane.insp.clipId; prop: "m3d_roughness"; pdata: pane.m3dProp("m3d_roughness", pane.m3d && pane.m3d.roughness >= 0 ? pane.m3d.roughness : 0.4); min: 0.08; max: 1.0; factor: 100; unit: " %" }
        PropertyRow { label: qsTr("Luz borde"); clipId: pane.insp.clipId; prop: "m3d_rim"; pdata: pane.m3dProp("m3d_rim", pane.m3d ? pane.m3d.rimIntensity : 0.45); min: 0.0; max: 3.0; decimals: 2 }
        PropertyRow { label: qsTr("Tinte rojo"); clipId: pane.insp.clipId; prop: "m3d_tint_r"; pdata: pane.m3dProp("m3d_tint_r", 1.0); min: 0.0; max: 1.0; factor: 100; unit: " %" }
        PropertyRow { label: qsTr("Tinte verde"); clipId: pane.insp.clipId; prop: "m3d_tint_g"; pdata: pane.m3dProp("m3d_tint_g", 1.0); min: 0.0; max: 1.0; factor: 100; unit: " %" }
        PropertyRow { label: qsTr("Tinte azul"); clipId: pane.insp.clipId; prop: "m3d_tint_b"; pdata: pane.m3dProp("m3d_tint_b", 1.0); min: 0.0; max: 1.0; factor: 100; unit: " %" }
        RowLayout {
            Layout.fillWidth: true
            KeyDiamond { clipId: pane.insp.clipId; fxIndex: -1; prop: "m3d_wireframe"; pdata: pane.m3dProp("m3d_wireframe", pane.m3d && pane.m3d.wireframe ? 1 : 0) }
            Text {
                Layout.preferredWidth: 68
                text: qsTr("Alambre")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            AppSwitch {
                checked: Project.evaluate(pane.m3dProp("m3d_wireframe", pane.m3d && pane.m3d.wireframe ? 1 : 0), Studio.position) >= 0.5
                onToggled: Studio.setProperty(pane.insp.clipId, -1, "m3d_wireframe", checked ? 1.0 : 0.0)
                Accessible.name: qsTr("Modo alambre 3D")
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            TextButton {
                Layout.fillWidth: true
                iconName: "sparkle"
                text: qsTr("+ Deep Glow 2")
                ToolTip.text: qsTr("Aplica resplandor físico multi-nivel GPU (Deep Glow 2) sobre este objeto 3D")
                onClicked: Studio.addEffect(pane.insp.clipId, "deep_glow")
            }
            TextButton {
                Layout.fillWidth: true
                iconName: "cube"
                text: qsTr("+ Suelo Sombras")
                ToolTip.text: qsTr("Añade un plano horizontal receptor de sombras 3D debajo del objeto")
                onClicked: Studio.addModel3D("primitive:plane")
            }
        }
    }

    InspSection {
        key: "3d.layer"
        visible: !pane.isCamLayer && !pane.isLightLayer
        title: qsTr("Capa 3D")
        accent: !!pane.insp.clipData && !!pane.insp.clipData.is3D
        RowLayout {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind !== "audio"
            Layout.fillWidth: true
            Text {
                Layout.preferredWidth: 70
                text: qsTr("Activar")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: !!(pane.insp.clipData && pane.insp.clipData.is3D)
                onToggled: Studio.setLayer3D(pane.insp.clipId, checked)
                Accessible.name: qsTr("Capa 3D")
            }
        }
        Text {
            visible: !!pane.insp.clipData && !pane.insp.clipData.is3D
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Una capa 3D tiene profundidad: se ordena por ella, se puede girar en los tres ejes y la ven la cámara y la luz.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
        PropertyRow {
            visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
            label: qsTr("Profundidad"); clipId: pane.insp.clipId; prop: "pos_z"
            pdata: pane.insp.propData("pos_z")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
            label: qsTr("Orientación X"); clipId: pane.insp.clipId; prop: "rot_x"
            pdata: pane.insp.propData("rot_x")
            min: -180; max: 180; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
            label: qsTr("Orientación Y"); clipId: pane.insp.clipId; prop: "rot_y"
            pdata: pane.insp.propData("rot_y")
            min: -180; max: 180; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
            label: qsTr("Orientación Z"); clipId: pane.insp.clipId; prop: "rot_z"
            pdata: pane.insp.propData("rot_z")
            min: -180; max: 180; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
            label: qsTr("Anclaje Z"); clipId: pane.insp.clipId; prop: "anchor_z"
            pdata: pane.insp.propData("anchor_z")
            min: -1000; max: 1000; factor: 1; unit: " px"
        }
        RowLayout {
            visible: !!(pane.insp.clipData && pane.insp.clipData.is3D)
            Layout.fillWidth: true
            Text {
                Layout.preferredWidth: 70
                text: qsTr("Recibir luz")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: !!(pane.insp.clipData && pane.insp.clipData.acceptLights !== false)
                onToggled: Studio.setLayerAcceptLights(pane.insp.clipId, checked)
                Accessible.name: qsTr("Recibir luz 3D")
            }
        }
    }

    InspSection {
        key: "3d.camera"
        title: qsTr("Cámara")
        accent: !!pane.cam && !!pane.cam.enabled
        RowLayout {
            visible: true
            Layout.fillWidth: true
            Text {
                Layout.preferredWidth: 70
                text: qsTr("Activar")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                onToggled: Studio.setCameraEnabled(checked)
                Accessible.name: qsTr("Cámara 3D")
            }
        }
        TextButton {
            visible: !!pane.insp.clipData && pane.insp.clipData.kind === "video"
            Layout.fillWidth: true
            iconName: "camera"
            text: qsTr("Rastrear cámara 3D del clip")
            ToolTip.text: qsTr("Analiza el movimiento del vídeo (RANSAC) y crea una capa de Cámara 3D animada")
            onClicked: Studio.trackCamera3D(pane.insp.clipId)
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Cám. X"); clipId: 0; fxIndex: -2; prop: "pos_x"
            pdata: pane.insp.camPropData("pos_x")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Cám. Y"); clipId: 0; fxIndex: -2; prop: "pos_y"
            pdata: pane.insp.camPropData("pos_y")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Cám. Z"); clipId: 0; fxIndex: -2; prop: "pos_z"
            pdata: pane.insp.camPropData("pos_z")
            min: -3000; max: 3000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Mira X"); clipId: 0; fxIndex: -2; prop: "poi_x"
            pdata: pane.insp.camPropData("poi_x")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Mira Y"); clipId: 0; fxIndex: -2; prop: "poi_y"
            pdata: pane.insp.camPropData("poi_y")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Mira Z"); clipId: 0; fxIndex: -2; prop: "poi_z"
            pdata: pane.insp.camPropData("poi_z")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Cám. Gi X"); clipId: 0; fxIndex: -2; prop: "rot_x"
            pdata: pane.insp.camPropData("rot_x")
            min: -180; max: 180; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Cám. Gi Y"); clipId: 0; fxIndex: -2; prop: "rot_y"
            pdata: pane.insp.camPropData("rot_y")
            min: -180; max: 180; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("Cám. Gi Z"); clipId: 0; fxIndex: -2; prop: "rot_z"
            pdata: pane.insp.camPropData("rot_z")
            min: -180; max: 180; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            label: qsTr("FOV cámara"); clipId: 0; fxIndex: -2; prop: "fov"
            pdata: pane.insp.camPropData("fov")
            min: 10; max: 140; factor: 1; unit: " °"
        }
    }

    InspSection {
        key: "3d.dof"
        visible: !!pane.cam && !!pane.cam.enabled
        title: qsTr("Profundidad de campo")
        accent: !!pane.cam && !!pane.cam.dof
        RowLayout {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
            Layout.fillWidth: true
            Text {
                Layout.preferredWidth: 70
                text: qsTr("Activar")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.dof)
                onToggled: Studio.setCameraDof(checked, Studio.composition.camera.iris_sides || 0)
                Accessible.name: qsTr("Profundidad de campo")
            }
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
            label: qsTr("Foco"); clipId: 0; fxIndex: -2; prop: "dof_focus"
            pdata: pane.insp.camPropData("dof_focus")
            min: 1; max: 5000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
            label: qsTr("Apertura"); clipId: 0; fxIndex: -2; prop: "dof_aperture"
            pdata: pane.insp.camPropData("dof_aperture")
            min: 0; max: 500; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
            label: qsTr("Desenfoque"); clipId: 0; fxIndex: -2; prop: "dof_blur"
            pdata: pane.insp.camPropData("dof_blur")
            min: 0; max: 400; factor: 1; unit: " %"
        }
        RowLayout {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
            Layout.fillWidth: true
            spacing: 6
            Text {
                Layout.preferredWidth: 70
                text: qsTr("Iris")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            ComboBox {
                id: irisCombo
                Layout.fillWidth: true
                readonly property var sides: [0, 3, 4, 5, 6, 7, 8, 9, 10]
                model: [qsTr("Disco"), qsTr("Triángulo"), qsTr("Cuadrado"), qsTr("Pentágono"), qsTr("Hexágono"),
                        qsTr("Heptágono"), qsTr("Octágono"), qsTr("Nonágono"), qsTr("Decágono")]
                currentIndex: Math.max(0, sides.indexOf(Studio.composition && Studio.composition.camera
                                                        ? (Studio.composition.camera.iris_sides || 0) : 0))
                onActivated: (i) => Studio.setCameraDof(true, sides[i])
                Accessible.name: qsTr("Forma del iris")
            }
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
            label: qsTr("Giro iris"); clipId: 0; fxIndex: -2; prop: "iris_rotation"
            pdata: pane.insp.camPropData("iris_rotation")
            min: -180; max: 180; factor: 1; unit: " °"
        }
    }

    InspSection {
        key: "3d.light"
        title: pane.isLightLayer ? qsTr("Capa de Luz 3D (AE)") : qsTr("Luz de Composición")
        accent: !!pane.activeLight && !!pane.activeLight.enabled
        RowLayout {
            visible: true
            Layout.fillWidth: true
            Text {
                Layout.preferredWidth: 70
                text: qsTr("Activar")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: !!(pane.activeLight && pane.activeLight.enabled)
                onToggled: pane.isLightLayer ? Studio.setLightLayerProperty(pane.insp.clipId, "enabled", checked ? 1 : 0) : Studio.setLightEnabled(checked)
                Accessible.name: qsTr("Luz 3D")
            }
        }
        // Tipo de luz 3D (Puntual · Foco/Spot · Direccional · Ambiente)
        RowLayout {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            Layout.fillWidth: true
            spacing: 4
            KeyDiamond { clipId: pane.activeLightClipId; fxIndex: -3; prop: "light_type"; pdata: pane.insp.lightPropData("light_type") }
            Repeater {
                model: [
                    { v: 0, t: qsTr("Puntual") },
                    { v: 1, t: qsTr("Foco") },
                    { v: 2, t: qsTr("Direcc.") },
                    { v: 3, t: qsTr("Ambiente") }
                ]
                delegate: ChoiceChip {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.t
                    current: ((pane.activeLight && pane.activeLight.light_type !== undefined)
                              ? pane.activeLight.light_type : 0) === modelData.v
                    onClicked: pane.setLightVal("light_type", modelData.v)
                }
            }
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled && (pane.activeLight.light_type === 1))
            label: qsTr("Cono"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "cone_angle"
            pdata: pane.insp.lightPropData("cone_angle")
            min: 5; max: 160; factor: 1; unit: " °"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled && (pane.activeLight.light_type === 1))
            label: qsTr("Difuminado"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "cone_feather"
            pdata: pane.insp.lightPropData("cone_feather")
            min: 0; max: 100; factor: 1; unit: " %"
        }
        // Color RGB de la luz (After Effects Light Color)
        RowLayout {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            Layout.fillWidth: true
            spacing: 4
            Text {
                Layout.preferredWidth: 52
                text: qsTr("Color")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            Repeater {
                model: [
                    { hex: "#fffaf2", r: 1.0, g: 0.98, b: 0.95 },
                    { hex: "#ffd08a", r: 1.0, g: 0.82, b: 0.54 },
                    { hex: "#8ac7ff", r: 0.54, g: 0.78, b: 1.0 },
                    { hex: "#a78bfa", r: 0.65, g: 0.55, b: 0.98 },
                    { hex: "#34d399", r: 0.20, g: 0.83, b: 0.60 },
                    { hex: "#f87171", r: 0.97, g: 0.44, b: 0.44 }
                ]
                delegate: Rectangle {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredHeight: 18
                    radius: 4
                    color: modelData.hex
                    border {
                        width: (pane.activeLight && Math.abs((pane.activeLight.color_r || 0) - modelData.r) < 0.05 && Math.abs((pane.activeLight.color_g || 0) - modelData.g) < 0.05 && Math.abs((pane.activeLight.color_b || 0) - modelData.b) < 0.05) ? 2 : 1
                        color: (pane.activeLight && Math.abs((pane.activeLight.color_r || 0) - modelData.r) < 0.05 && Math.abs((pane.activeLight.color_g || 0) - modelData.g) < 0.05 && Math.abs((pane.activeLight.color_b || 0) - modelData.b) < 0.05) ? Theme.interactive : Theme.lineStrong
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            pane.setLightVal("color_r", modelData.r)
                            pane.setLightVal("color_g", modelData.g)
                            pane.setLightVal("color_b", modelData.b)
                        }
                    }
                }
            }
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Color rojo"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "color_r"
            pdata: pane.insp.lightPropData("color_r")
            min: 0; max: 1; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Color verde"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "color_g"
            pdata: pane.insp.lightPropData("color_g")
            min: 0; max: 1; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Color azul"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "color_b"
            pdata: pane.insp.lightPropData("color_b")
            min: 0; max: 1; factor: 100; unit: " %"
        }
        RowLayout {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            Layout.fillWidth: true
            KeyDiamond { clipId: pane.activeLightClipId; fxIndex: -3; prop: "casts_shadows"; pdata: pane.insp.lightPropData("casts_shadows") }
            Text {
                Layout.fillWidth: true
                text: qsTr("Proyectar sombras 3D")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: !!(pane.activeLight && pane.activeLight.casts_shadows !== false)
                onToggled: pane.setLightVal("casts_shadows", checked ? 1.0 : 0.0)
                Accessible.name: qsTr("Proyectar sombras 3D")
            }
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled && pane.activeLight.casts_shadows !== false)
            label: qsTr("Sombra"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "shadow_darkness"
            pdata: pane.insp.lightPropData("shadow_darkness")
            min: 0; max: 100; factor: 1; unit: " %"
        }
        TextButton {
            Layout.fillWidth: true
            iconName: "plus"
            text: qsTr("Añadir capa de Luz 3D (Multi-Luz AE)")
            ToolTip.text: qsTr("Crea una nueva capa de Luz 3D independiente en la línea de tiempo (puedes tener varias luces simultáneas)")
            onClicked: Studio.addLightLayer({ light_type: 1, pos_x: 380, pos_y: -320, pos_z: -550, intensity: 1.5, casts_shadows: 1 })
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Luz X"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "pos_x"
            pdata: pane.insp.lightPropData("pos_x")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Luz Y"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "pos_y"
            pdata: pane.insp.lightPropData("pos_y")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Luz Z"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "pos_z"
            pdata: pane.insp.lightPropData("pos_z")
            min: -3000; max: 3000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled && (pane.activeLight.light_type === 1))
            label: qsTr("Mira X"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "poi_x"
            pdata: pane.insp.lightPropData("poi_x")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled && (pane.activeLight.light_type === 1))
            label: qsTr("Mira Y"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "poi_y"
            pdata: pane.insp.lightPropData("poi_y")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled && (pane.activeLight.light_type === 1))
            label: qsTr("Mira Z"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "poi_z"
            pdata: pane.insp.lightPropData("poi_z")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Intensidad"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "intensity"
            pdata: pane.insp.lightPropData("intensity")
            min: 0; max: 3; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Ambiente"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "ambient"
            pdata: pane.insp.lightPropData("ambient")
            min: 0; max: 1; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Especular"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "specular"
            pdata: pane.insp.lightPropData("specular")
            min: 0; max: 2; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(pane.activeLight && pane.activeLight.enabled)
            label: qsTr("Relleno 2"); clipId: pane.activeLightClipId; fxIndex: -3; prop: "fill_intensity"
            pdata: pane.insp.lightPropData("fill_intensity")
            min: 0; max: 2; factor: 100; unit: " %"
        }
    }

    Text {
        visible: pane.isCamLayer
        Layout.fillWidth: true
        Layout.topMargin: Theme.s3
        wrapMode: Text.WordWrap
        text: qsTr("Esta capa ES la cámara: anima sus filas de Cámara y de Profundidad de campo con las herramientas de cualquier capa (◆ para claves, la gráfica, las curvas). Se emparenta con «Seguir a» y entra en las precomposiciones como las demás.")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
    Text {
        visible: !!pane.insp.clipData && !pane.insp.clipData.is3D && !pane.isCamLayer && ((!!pane.cam && pane.cam.enabled) || (!!pane.light && pane.light.enabled))
        Layout.fillWidth: true
        Layout.topMargin: Theme.s3
        wrapMode: Text.WordWrap
        text: qsTr("La cámara y la luz solo afectan a las capas 3D: esta capa es 2D.")
        color: Theme.snap
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
}
