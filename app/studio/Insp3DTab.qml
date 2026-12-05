import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña 3D del inspector: la capa en el espacio, y la cámara, su
// profundidad de campo y la luz de la composición (son de la composición:
// afectan a todas las capas 3D).
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: 0
    readonly property var cam: Studio.composition && Studio.composition.camera ? Studio.composition.camera : null
    readonly property var light: Studio.composition && Studio.composition.light ? Studio.composition.light : null
    // Fase B1: la capa elegida ES la cámara de la composición.
    readonly property bool isCamLayer: !!pane.insp.clipData && pane.insp.clipData.kind === "camera"
    readonly property bool isModel3D: !!pane.insp.clipData && pane.insp.clipData.kind === "model3d" && !!pane.insp.clipData.model3d
    readonly property var m3d: isModel3D ? pane.insp.clipData.model3d : null
    function setM3D(k, v) { const o = {}; o[k] = v; Studio.setModel3DStyle(pane.insp.clipId, o) }

    InspSection {
        key: "3d.model"
        visible: pane.isModel3D
        title: qsTr("Modelo 3D (.obj / .glb)")
        accent: true

        component M3DSlider: RowLayout {
            property string label: ""
            property real val: 0
            property real from: 0
            property real to: 100
            property string unit: ""
            signal edited(real v)
            Layout.fillWidth: true
            spacing: 6
            Text {
                Layout.preferredWidth: 86
                text: label
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            Slider {
                Layout.fillWidth: true
                from: parent.from
                to: parent.to
                value: parent.val
                onMoved: parent.edited(value)
            }
            Text {
                Layout.preferredWidth: 46
                horizontalAlignment: Text.AlignRight
                text: Math.round(val * 10) / 10 + unit
                color: Theme.text3
                font { family: Theme.mono; pixelSize: 10 }
            }
        }

        M3DSlider { label: qsTr("Giro X"); from: -180; to: 180; unit: "°"; val: pane.m3d ? pane.m3d.rotX : 0; onEdited: (v) => pane.setM3D("rotX", v) }
        M3DSlider { label: qsTr("Giro Y"); from: -180; to: 180; unit: "°"; val: pane.m3d ? pane.m3d.rotY : 0; onEdited: (v) => pane.setM3D("rotY", v) }
        M3DSlider { label: qsTr("Giro Z"); from: -180; to: 180; unit: "°"; val: pane.m3d ? pane.m3d.rotZ : 0; onEdited: (v) => pane.setM3D("rotZ", v) }
        M3DSlider { label: qsTr("Rotación auto"); from: -180; to: 180; unit: "°/s"; val: pane.m3d ? pane.m3d.spinSpeed : 0; onEdited: (v) => pane.setM3D("spinSpeed", v) }
        M3DSlider { label: qsTr("Escala 3D"); from: 0.2; to: 3.0; unit: "×"; val: pane.m3d ? pane.m3d.scale : 1.0; onEdited: (v) => pane.setM3D("scale", v) }
        M3DSlider { label: qsTr("Luz ángulo"); from: -180; to: 180; unit: "°"; val: pane.m3d ? pane.m3d.lightAzimuth : 40; onEdited: (v) => pane.setM3D("lightAzimuth", v) }
        M3DSlider { label: qsTr("Luz altura"); from: -80; to: 80; unit: "°"; val: pane.m3d ? pane.m3d.lightElevation : 42; onEdited: (v) => pane.setM3D("lightElevation", v) }
        M3DSlider { label: qsTr("Intensidad luz"); from: 0.1; to: 3.0; unit: ""; val: pane.m3d ? pane.m3d.lightIntensity : 1.35; onEdited: (v) => pane.setM3D("lightIntensity", v) }
        M3DSlider { label: qsTr("Metálico"); from: 0.0; to: 1.0; unit: ""; val: pane.m3d && pane.m3d.metallic >= 0 ? pane.m3d.metallic : 0.2; onEdited: (v) => pane.setM3D("metallic", v) }
        M3DSlider { label: qsTr("Rugosidad"); from: 0.08; to: 1.0; unit: ""; val: pane.m3d && pane.m3d.roughness >= 0 ? pane.m3d.roughness : 0.4; onEdited: (v) => pane.setM3D("roughness", v) }
        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.preferredWidth: 86
                text: qsTr("Alambre")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
            AppSwitch {
                checked: !!(pane.m3d && pane.m3d.wireframe)
                onToggled: pane.setM3D("wireframe", checked)
                Accessible.name: qsTr("Modo alambre 3D")
            }
        }
    }

    InspSection {
        key: "3d.layer"
        visible: !pane.isCamLayer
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
        title: qsTr("Luz")
        accent: !!pane.light && !!pane.light.enabled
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
                checked: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                onToggled: Studio.setLightEnabled(checked)
                Accessible.name: qsTr("Luz 3D")
            }
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
            label: qsTr("Luz X"); clipId: 0; fxIndex: -3; prop: "pos_x"
            pdata: pane.insp.lightPropData("pos_x")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
            label: qsTr("Luz Y"); clipId: 0; fxIndex: -3; prop: "pos_y"
            pdata: pane.insp.lightPropData("pos_y")
            min: -2000; max: 2000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
            label: qsTr("Luz Z"); clipId: 0; fxIndex: -3; prop: "pos_z"
            pdata: pane.insp.lightPropData("pos_z")
            min: -3000; max: 3000; factor: 1; unit: " px"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
            label: qsTr("Intensidad"); clipId: 0; fxIndex: -3; prop: "intensity"
            pdata: pane.insp.lightPropData("intensity")
            min: 0; max: 3; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
            label: qsTr("Ambiente"); clipId: 0; fxIndex: -3; prop: "ambient"
            pdata: pane.insp.lightPropData("ambient")
            min: 0; max: 1; factor: 100; unit: " %"
        }
        PropertyRow {
            visible: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
            label: qsTr("Especular"); clipId: 0; fxIndex: -3; prop: "specular"
            pdata: pane.insp.lightPropData("specular")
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
