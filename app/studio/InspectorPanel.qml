import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import QtQuick.Dialogs
import DeathcoreStudio

// Inspector del clip seleccionado: tiempo, velocidad, visibilidad, pila de
// efectos y acciones. Se reconstruye desde el proyecto publicado por el motor.
Rectangle {
    id: insp
    property int clipId: 0
    // La máscara cuyo camino se edita en el visor; el inspector la cambia.
    property int activeMask: 0
    signal maskActivated(int index)
    readonly property var info: { Studio.tracks; return Project.find(clipId) }
    readonly property var clip: info && info.clip ? info.clip : null
    readonly property var track: info && info.track ? info.track : null
    // En la vista de CAPAS, el transform es de la CAPA (la pista): los
    // valores que se ven y se editan son los de la pista, no los del clip.
    readonly property bool layerEdit: Studio.layerMode && !!clip && !!track && !track.isAudio
                                      && (track.clips || []).length > 1
    // La pista del clip elegido (con las claves de su transform de capa).
    readonly property var layerData: {
        Studio.tracks
        if (!track) return null
        for (const t of Studio.tracks) if (t.index === track.index && !t.isAudio) return t
        return null
    }
    // Los datos de una propiedad: de la capa si toca, del clip si no.
    function propData(name) {
        if (layerEdit && layerData) {
            const clave = name === "scale" ? "tsx" : (name === "pos_x" ? "tpx" : (name === "pos_y" ? "tpy" : (name === "rotation" ? "trot" : (name === "anchor_x" ? "tax" : (name === "anchor_y" ? "tay" : "topacity")))))
            return layerData[clave] || null
        }
        return clip ? clip.props[name] : null
    }
    function camPropData(name) {
        return (Studio.composition && Studio.composition.camera && Studio.composition.camera.props) ? Studio.composition.camera.props[name] : null
    }
    function lightPropData(name) {
        return (Studio.composition && Studio.composition.light && Studio.composition.light.props) ? Studio.composition.light.props[name] : null
    }
    readonly property bool isText: !!clip && clip.kind === "text"
    function editText() { if (isText) textPanel.focusText() }
    readonly property int curve: { Studio.position; return Project.curveAt(clip, Studio.position) }

    color: Theme.surface0
    Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }
    FileDialog {
        id: lutDialog
        property int fxIndex: 0
        title: qsTr("Cargar LUT")
        nameFilters: [qsTr("LUT (*.cube *.png *.tif *.tiff)"), qsTr("Todos (*)")]
        onAccepted: Studio.loadLut(insp.clipId, fxIndex, selectedFile)
    }

    component SectionTitle: Text {
        color: Theme.text1
        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
    }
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

    // Sin selección: explica qué hacer en lugar de un panel vacío.
    ColumnLayout {
        visible: !insp.clip
        anchors.centerIn: parent
        width: parent.width - 48
        spacing: Theme.s2
        IconImage { Layout.alignment: Qt.AlignHCenter; source: "icons/select.svg"; sourceSize: Qt.size(22, 22); color: Theme.text3 }
        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("Seleccione un clip en la línea de tiempo para ver y ajustar sus propiedades.")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontSmall }
        }
    }

    ColumnLayout {
        visible: !!insp.clip
        anchors { fill: parent; leftMargin: 1 }
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.s4
            spacing: Theme.s2
            Rectangle { Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 2; color: insp.track ? Theme.trackColor(insp.track.kind) : Theme.text3 }
            Text {
                Layout.fillWidth: true
                text: insp.clip ? insp.clip.name : ""
                elide: Text.ElideMiddle
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
            }
            Text { text: insp.track ? insp.track.label : ""; color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
        }
        // Saltos a las secciones (el inspector es largo): como las pestañas
        // de CapCut, pero sin esconder nada; marca la sección a la vista.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: Theme.surface0
            RowLayout {
                anchors { fill: parent; leftMargin: Theme.s3; rightMargin: Theme.s3; topMargin: 2; bottomMargin: 6 }
                spacing: 4
                Repeater {
                    model: [
                        { t: insp.isText ? qsTr("Texto") : qsTr("Ajustes"), y: () => 0 },
                        { t: qsTr("Animación"), y: () => secAnim.y, hide: !!insp.clip && insp.clip.kind === "audio" },
                        { t: qsTr("Efectos"), y: () => secFx.y }
                    ]
                    AbstractButton {
                        id: jb
                        required property var modelData
                        required property int index
                        visible: !modelData.hide
                        readonly property bool here: {
                            const cy = scroll.contentY + scroll.height * 0.35   // la sección que ocupa el tercio de arriba
                            const ys = [0, secAnim.y, secFx.y]
                            return cy >= ys[index] - 4 && (index === 2 || cy < ys[index + 1] - 4)
                        }
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 10
                        focusPolicy: Qt.StrongFocus
                        Accessible.role: Accessible.PageTab
                        Accessible.name: qsTr("Ir a %1").arg(modelData.t)
                        onClicked: scrollTo.go(Math.min(modelData.y() + Theme.s4 - 4, Math.max(0, scroll.contentHeight - scroll.height)))
                        contentItem: Text {
                            text: jb.modelData.t
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            color: jb.here ? Theme.text1 : (jb.hovered ? Theme.text2 : Theme.text3)
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: jb.here ? Font.Bold : Font.DemiBold }
                        }
                        background: Rectangle {
                            radius: Theme.radiusControl
                            color: jb.here ? Theme.surface3 : (jb.hovered ? Theme.surface2 : "transparent")
                            border { width: jb.visualFocus ? 2 : 0; color: Theme.interactive }
                            Rectangle {
                                visible: jb.here
                                anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
                                width: 18; height: 2; radius: 1
                                color: jb.index === 1 ? "#b9a0ff" : Theme.interactive
                            }
                        }
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

        NumberAnimation {
            id: scrollTo
            target: scroll; property: "contentY"
            duration: 260; easing.type: Easing.OutCubic
            function go(y) { stop(); to = y; start() }
        }
        Flickable {
            id: scroll
            objectName: "inspectorScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: body.implicitHeight + 32
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: body
                x: Theme.s4; y: Theme.s4
                width: parent.width - 2 * Theme.s4
                spacing: Theme.s3

                // ── Título (solo textos) ─────────────────────────
                SectionTitle { visible: insp.isText; text: qsTr("Texto") }
                TextPanel {
                    id: textPanel
                    visible: insp.isText
                    Layout.fillWidth: true
                    clipId: insp.clipId
                    style: insp.clip && insp.clip.text ? insp.clip.text : null
                }
                SectionTitle { visible: !!insp.clip && insp.clip.kind === "shape"; text: qsTr("Forma") }
                ShapePanel {
                    visible: !!insp.clip && insp.clip.kind === "shape"
                    Layout.fillWidth: true
                    clipId: insp.clipId
                    shape: insp.clip && insp.clip.shape ? insp.clip.shape : null
                }
                Rectangle { visible: !!insp.clip && insp.clip.kind === "shape"; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }
                SectionTitle { visible: insp.isText; text: qsTr("Animación por letra") }
                LettersPanel {
                    visible: insp.isText
                    Layout.fillWidth: true
                    clipId: insp.clipId
                    style: insp.clip && insp.clip.text ? insp.clip.text : null
                }
                Rectangle { visible: insp.isText; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                // ── Ajustes: transformación del clip ─────────────
                RowLayout {
                    id: secAjustes
                    Layout.fillWidth: true
                    SectionTitle { Layout.fillWidth: true; text: qsTr("Ajustes") }
                    // ◆ Todas: keyframe en todas las propiedades del clip a la vez
                    // (si ya las tienen todas en el cabezal, las quita). Un paso de deshacer.
                    AbstractButton {
                        id: allKeys
                        readonly property var props: [["pos_x", "pos_x"], ["pos_y", "pos_y"], ["scale", "scale_x"], ["rotation", "rotation"], ["opacity", "opacity"]]
                        readonly property bool allHere: {
                            Studio.position
                            if (!insp.clip) return false
                            for (const p of props) if (!Project.keyAt(insp.clip.props[p[1]], Studio.position)) return false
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
                                if (Project.keyAt(insp.clip.props[p[1]], Studio.position) !== adding) list.push(p[0])
                            Studio.toggleKeyframes(insp.clipId, list, adding)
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
                    Text {
                        text: qsTr("en %1").arg(Studio.timecode(Studio.position))
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: Theme.fontMeta }
                    }
                }
                PropertyRow {
                    label: qsTr("Posición X"); clipId: insp.clipId; prop: "pos_x"
                    pdata: insp.propData("pos_x")
                    min: -2; max: 2; factor: Studio.frameWidth / 2; unit: " px"
                }
                PropertyRow {
                    label: qsTr("Posición Y"); clipId: insp.clipId; prop: "pos_y"
                    pdata: insp.propData("pos_y")
                    min: -2; max: 2; factor: Studio.frameHeight / 2; unit: " px"
                }
                PropertyRow {
                    label: qsTr("Escala"); clipId: insp.clipId; prop: "scale"
                    pdata: insp.propData("scale")
                    min: 0; max: 4; factor: 100; unit: " %"
                }
                PropertyRow {
                    label: qsTr("Rotación"); clipId: insp.clipId; prop: "rotation"
                    pdata: insp.propData("rotation")
                    min: -2 * Math.PI; max: 2 * Math.PI; factor: 180 / Math.PI; unit: " °"
                }
                PropertyRow {
                    label: qsTr("Opacidad"); clipId: insp.clipId; prop: "opacity"
                    pdata: insp.propData("opacity")
                    min: 0; max: 1; factor: 100; unit: " %"
                }
                // Punto de anclaje: el pivote del giro y la escala (también se arrastra en el visor)
                PropertyRow {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    label: qsTr("Anclaje X"); clipId: insp.clipId; prop: "anchor_x"
                    pdata: insp.propData("anchor_x")
                    min: -1; max: 1; factor: Studio.frameWidth / 2; unit: " px"   // en px, como la posición y la línea de capas
                }
                PropertyRow {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    label: qsTr("Anclaje Y"); clipId: insp.clipId; prop: "anchor_y"
                    pdata: insp.propData("anchor_y")
                    min: -1; max: 1; factor: Studio.frameHeight / 2; unit: " px"   // en px, como la posición y la línea de capas
                }
                // ── Entrada y salida de la CAPA (vista de capas) ─────────
                // La capa entera entra al empezar su primer clip y sale al
                // terminar el último, por encima de los cortes entre clips.
                Repeater {
                    model: (Studio.layerMode && !!insp.clip && !!insp.track && !insp.track.isAudio && insp.layerData)
                           ? [{ which: true, label: qsTr("Entrada") }, { which: false, label: qsTr("Salida") }] : []
                    delegate: ColumnLayout {
                        id: lt
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 4
                        readonly property int kind: modelData.which ? (insp.layerData.layerIn || 0) : (insp.layerData.layerOut || 0)
                        readonly property real secs: modelData.which ? (insp.layerData.layerInS || 0.5) : (insp.layerData.layerOutS || 0.5)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Text {
                                Layout.preferredWidth: 70
                                text: lt.modelData.label
                                color: Theme.text2
                                font { family: Theme.sans; pixelSize: Theme.fontSmall }
                            }
                            ComboBox {
                                Layout.fillWidth: true
                                model: [qsTr("Ninguna"), qsTr("Fundido"), qsTr("Desde la izquierda"), qsTr("Desde la derecha"),
                                        qsTr("Desde arriba"), qsTr("Desde abajo"), qsTr("Zoom")]
                                currentIndex: lt.kind
                                onActivated: (i) => Studio.setLayerTransition(insp.track.index, lt.modelData.which, i, lt.secs)
                                Accessible.name: qsTr("%1 de la capa").arg(lt.modelData.label)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            visible: lt.kind !== 0
                            spacing: 6
                            Text {
                                Layout.preferredWidth: 70
                                text: qsTr("Duración")
                                color: Theme.text3
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                            SpinBox {
                                Layout.fillWidth: true
                                from: 5; to: 1000; stepSize: 5
                                value: Math.round(lt.secs * 100)
                                editable: true
                                textFromValue: (v) => (v / 100).toFixed(2) + " s"
                                valueFromText: (t) => Math.round(parseFloat(t.replace(",", ".")) * 100)
                                onValueModified: Studio.setLayerTransition(insp.track.index, lt.modelData.which, lt.kind, value / 100)
                                Accessible.name: qsTr("Duración de la %1 de la capa").arg(lt.modelData.label.toLowerCase())
                            }
                        }
                    }
                }
                // ── El 3D ───────────────────────────────────────────────
                // Una capa 3D tiene profundidad: se ordena por ella (las más
                // lejos, detrás ✓) y se puede orientar en los tres ejes.
                RowLayout {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    Text {
                        Layout.preferredWidth: 70
                        text: qsTr("Capa 3D")
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                    AppSwitch {
                        checked: !!(insp.clip && insp.clip.is3D)
                        onToggled: Studio.setLayer3D(insp.clipId, checked)
                        Accessible.name: qsTr("Capa 3D")
                    }
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D)
                    label: qsTr("Profundidad"); clipId: insp.clipId; prop: "pos_z"
                    pdata: insp.propData("pos_z")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D)
                    label: qsTr("Orientación X"); clipId: insp.clipId; prop: "rot_x"
                    pdata: insp.propData("rot_x")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D)
                    label: qsTr("Orientación Y"); clipId: insp.clipId; prop: "rot_y"
                    pdata: insp.propData("rot_y")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D)
                    label: qsTr("Orientación Z"); clipId: insp.clipId; prop: "rot_z"
                    pdata: insp.propData("rot_z")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D)
                    label: qsTr("Anclaje Z"); clipId: insp.clipId; prop: "anchor_z"
                    pdata: insp.propData("anchor_z")
                    min: -1000; max: 1000; factor: 1; unit: " px"
                }
                RowLayout {
                    visible: !!(insp.clip && insp.clip.is3D)
                    Layout.fillWidth: true
                    Text {
                        Layout.preferredWidth: 70
                        text: qsTr("Recibir luz")
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                    AppSwitch {
                        checked: !!(insp.clip && insp.clip.acceptLights !== false)
                        onToggled: Studio.setLayerAcceptLights(insp.clipId, checked)
                        Accessible.name: qsTr("Recibir luz 3D")
                    }
                }
                // La cámara 3D de la composición (visible cuando la capa es 3D)
                RowLayout {
                    visible: !!(insp.clip && insp.clip.is3D)
                    Layout.fillWidth: true
                    Text {
                        Layout.preferredWidth: 70
                        text: qsTr("Cámara 3D")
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
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Cám. X"); clipId: 0; fxIndex: -2; prop: "pos_x"
                    pdata: insp.camPropData("pos_x")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Cám. Y"); clipId: 0; fxIndex: -2; prop: "pos_y"
                    pdata: insp.camPropData("pos_y")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Cám. Z"); clipId: 0; fxIndex: -2; prop: "pos_z"
                    pdata: insp.camPropData("pos_z")
                    min: -3000; max: 3000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Mira X"); clipId: 0; fxIndex: -2; prop: "poi_x"
                    pdata: insp.camPropData("poi_x")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Mira Y"); clipId: 0; fxIndex: -2; prop: "poi_y"
                    pdata: insp.camPropData("poi_y")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Mira Z"); clipId: 0; fxIndex: -2; prop: "poi_z"
                    pdata: insp.camPropData("poi_z")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Cám. Gi X"); clipId: 0; fxIndex: -2; prop: "rot_x"
                    pdata: insp.camPropData("rot_x")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Cám. Gi Y"); clipId: 0; fxIndex: -2; prop: "rot_y"
                    pdata: insp.camPropData("rot_y")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("Cám. Gi Z"); clipId: 0; fxIndex: -2; prop: "rot_z"
                    pdata: insp.camPropData("rot_z")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    label: qsTr("FOV cámara"); clipId: 0; fxIndex: -2; prop: "fov"
                    pdata: insp.camPropData("fov")
                    min: 10; max: 140; factor: 1; unit: " °"
                }
                // Profundidad de campo (porte de EffectCraft): las capas 3D se
                // desenfocan según su distancia al plano de foco.
                RowLayout {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled)
                    Layout.fillWidth: true
                    Text {
                        Layout.preferredWidth: 70
                        text: qsTr("Prof. campo")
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
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
                    label: qsTr("Foco"); clipId: 0; fxIndex: -2; prop: "dof_focus"
                    pdata: insp.camPropData("dof_focus")
                    min: 1; max: 5000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
                    label: qsTr("Apertura"); clipId: 0; fxIndex: -2; prop: "dof_aperture"
                    pdata: insp.camPropData("dof_aperture")
                    min: 0; max: 500; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
                    label: qsTr("Desenfoque"); clipId: 0; fxIndex: -2; prop: "dof_blur"
                    pdata: insp.camPropData("dof_blur")
                    min: 0; max: 400; factor: 1; unit: " %"
                }
                RowLayout {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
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
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled && Studio.composition.camera.dof)
                    label: qsTr("Giro iris"); clipId: 0; fxIndex: -2; prop: "iris_rotation"
                    pdata: insp.camPropData("iris_rotation")
                    min: -180; max: 180; factor: 1; unit: " °"
                }
                // La luz 3D de la composición (visible cuando la capa es 3D)
                RowLayout {
                    visible: !!(insp.clip && insp.clip.is3D)
                    Layout.fillWidth: true
                    Text {
                        Layout.preferredWidth: 70
                        text: qsTr("Luz 3D")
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
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                    label: qsTr("Luz X"); clipId: 0; fxIndex: -3; prop: "pos_x"
                    pdata: insp.lightPropData("pos_x")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                    label: qsTr("Luz Y"); clipId: 0; fxIndex: -3; prop: "pos_y"
                    pdata: insp.lightPropData("pos_y")
                    min: -2000; max: 2000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                    label: qsTr("Luz Z"); clipId: 0; fxIndex: -3; prop: "pos_z"
                    pdata: insp.lightPropData("pos_z")
                    min: -3000; max: 3000; factor: 1; unit: " px"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                    label: qsTr("Intensidad"); clipId: 0; fxIndex: -3; prop: "intensity"
                    pdata: insp.lightPropData("intensity")
                    min: 0; max: 3; factor: 100; unit: " %"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                    label: qsTr("Ambiente"); clipId: 0; fxIndex: -3; prop: "ambient"
                    pdata: insp.lightPropData("ambient")
                    min: 0; max: 1; factor: 100; unit: " %"
                }
                PropertyRow {
                    visible: !!(insp.clip && insp.clip.is3D && Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                    label: qsTr("Especular"); clipId: 0; fxIndex: -3; prop: "specular"
                    pdata: insp.lightPropData("specular")
                    min: 0; max: 2; factor: 100; unit: " %"
                }
                // «Seguir a» (emparentar): hereda el movimiento de otra capa
                RowLayout {
                    id: parentRow
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    spacing: 4
                    readonly property var parentInfo: { Studio.tracks; return insp.clip && insp.clip.parent ? Project.find(insp.clip.parent) : null }
                    readonly property var candidates: {
                        const out = []
                        for (const t of Studio.tracks) {
                            if (t.isAudio) continue
                            for (const c of t.clips) if (insp.clip && c.id !== insp.clip.id) out.push({ id: c.id, name: (c.kind === "text" && c.text ? "“" + c.text.text.split("\n")[0] + "”" : c.name), track: t.label })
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
                            MenuItem { text: qsTr("Ninguna (movimiento propio)"); onTriggered: Studio.setParentClip(insp.clipId, 0) }
                            MenuSeparator {}
                            Repeater {
                                model: parentRow.candidates
                                MenuItem {
                                    required property var modelData
                                    text: modelData.name + "   " + modelData.track
                                    checkable: true
                                    checked: !!insp.clip && insp.clip.parent === modelData.id
                                    onTriggered: { checked = Qt.binding(() => !!insp.clip && insp.clip.parent === modelData.id); Studio.setParentClip(insp.clipId, modelData.id) }
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: qsTr("Desenfoque de movimiento"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    AppSwitch {
                        checked: !!insp.clip && !!insp.clip.motionBlur
                        onToggled: Studio.setMotionBlur(insp.clipId, checked)
                        Accessible.name: qsTr("Desenfoque de movimiento")
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                        ToolTip.text: qsTr("Estela natural cuando la capa se mueve, escala o gira (obturador de 180°). Al exportar se calcula con más calidad.")
                    }
                }
                // Encajar o cubrir el lienzo (clave al pasar 16:9 a vertical).
                RowLayout {
                    visible: !!insp.clip && !insp.isText && insp.clip.kind !== "audio" && Math.abs(insp.clip.fillScale - 1) > 0.01
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 70; text: qsTr("Encuadre"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    ChoiceChip {
                        text: qsTr("Ajustar"); sub: qsTr("todo visible")
                        current: !!insp.clip && Math.abs(Project.evaluate(insp.clip.props.scale_x, Studio.position) - 1) < 0.005
                        onClicked: Studio.setFitMode(insp.clipId, 0)
                    }
                    ChoiceChip {
                        text: qsTr("Rellenar"); sub: qsTr("sin bandas")
                        current: !!insp.clip && Math.abs(Project.evaluate(insp.clip.props.scale_x, Studio.position) - insp.clip.fillScale) < 0.005
                        onClicked: Studio.setFitMode(insp.clipId, 1)
                    }
                }
                // Modo de fusión con lo de debajo (Photoshop / After Effects)
                RowLayout {
                    id: blendRow
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    spacing: 4
                    readonly property int mode: insp.clip ? (insp.clip.blend || 0) : 0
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
                                    onTriggered: if (modelData >= 0) Studio.setBlendMode(insp.clipId, modelData)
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
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    spacing: 4
                    readonly property int mode: insp.clip && insp.clip.matte ? insp.clip.matte.mode : 0
                    readonly property var matteInfo: { Studio.tracks; return insp.clip && insp.clip.matte ? Project.find(insp.clip.matte.clip) : null }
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
                                enabled: modelData[0] === 0 || Project.layerAbove(insp.clipId) > 0
                                onClicked: Studio.setTrackMatte(insp.clipId, modelData[0], 0)
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: [qsTr("Sin máscara"), qsTr("Se ve solo dentro de la capa de arriba (texto, forma, logo)"),
                                               qsTr("Se ve todo menos lo que tapa la capa de arriba"), qsTr("Se ve donde la capa de arriba es clara"),
                                               qsTr("Se ve donde la capa de arriba es oscura")][modelData[0]]
                            }
                        }
                    }
                }
                // Curva de los keyframes en el cabezal (After Effects: Easy Ease = F9).
                ColumnLayout {
                    visible: !!insp.clip && insp.clip.keyframes.length > 0
                    Layout.fillWidth: true
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Curva del keyframe"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                            Text {
                                text: insp.curve >= 0 ? qsTr("◆ en el cabezal") : qsTr("sin ◆ en el cabezal: se aplica a todos")
                                color: insp.curve >= 0 ? Theme.interactive : Theme.text3
                                font { family: Theme.sans; pixelSize: 10 }
                            }
                        }
                        AbstractButton {
                            visible: insp.curve >= 0
                            implicitHeight: 22
                            text: qsTr("A todas")
                            onClicked: Studio.setKeyInterp(insp.clipId, -1, "*", insp.curve, true)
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
                                current: insp.curve === modelData[0]
                                onClicked: Studio.setKeyInterp(insp.clipId, -1, "*", modelData[0], insp.curve < 0)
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

                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                // ── Animación (presets de entrada, salida y continua) ─
                SectionTitle { id: secAnim; visible: !!insp.clip && insp.clip.kind !== "audio"; text: qsTr("Animación") }
                AnimationPanel {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    clipId: insp.clipId
                    clip: insp.clip
                    anim: insp.clip ? insp.clip.anim : null
                    isText: insp.isText
                }
                Rectangle { visible: !!insp.clip && insp.clip.kind !== "audio"; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                // ── Comportamientos (movimiento sin keyframes) ─────
                SectionTitle { visible: !!insp.clip && insp.clip.kind !== "audio"; text: qsTr("Gráfica de animación") }
                GraphEditor {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    clip: insp.clip
                }
                SectionTitle { visible: !!insp.clip && insp.clip.kind !== "audio"; text: qsTr("Comportamientos") }
                BehaviorsPanel {
                    visible: !!insp.clip && insp.clip.kind !== "audio"
                    Layout.fillWidth: true
                    clipId: insp.clipId
                    list: insp.clip && insp.clip.behaviors ? insp.clip.behaviors : []
                }
                Rectangle { visible: !!insp.clip && insp.clip.kind !== "audio"; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                // ── Máscaras vectoriales de la capa ───────────────
                RowLayout {
                    Layout.fillWidth: true
                    SectionTitle { Layout.fillWidth: true; text: qsTr("Máscaras") }
                    Text { text: insp.clip && insp.clip.masks ? insp.clip.masks.length : ""; color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                    IconButton {
                        name: "plus"; tip: qsTr("Añadir una máscara a la capa"); size: 22
                        visible: !!insp.clip && insp.clip.kind !== "audio"
                        // La nueva queda elegida para editar su camino en el visor.
                        onClicked: { insp.maskActivated(insp.clip && insp.clip.masks ? insp.clip.masks.length : 0); Studio.addMask(insp.clipId) }
                    }
                }
                Text {
                    visible: !!insp.clip && insp.clip.kind !== "audio" && (!insp.clip.masks || insp.clip.masks.length === 0)
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Sin máscaras. Una máscara recorta la capa con un camino (como en After Effects).")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                Repeater {
                    model: insp.clip && insp.clip.masks ? insp.clip.masks.length : 0
                    delegate: Rectangle {
                        id: maskCard
                        required property int index
                        readonly property var mask: insp.clip && insp.clip.masks && insp.clip.masks[index] ? insp.clip.masks[index] : ({})
                        Layout.fillWidth: true
                        Layout.preferredHeight: maskCol.implicitHeight + 16
                        readonly property bool active: index === insp.activeMask
                        radius: Theme.radiusButton
                        color: Theme.surface1
                        border.color: active ? Theme.interactive : Theme.line
                        border.width: active ? 2 : 1
                        // Clic en la tarjeta: su camino es el que se edita en el visor.
                        TapHandler { onTapped: insp.maskActivated(maskCard.index) }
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
                                    onClicked: insp.maskActivated(maskCard.index)
                                }
                                IconButton {
                                    name: "trash"; tip: qsTr("Quitar la máscara"); size: 22
                                    onClicked: {
                                        // La elegida sigue siendo la misma máscara: si estaba
                                        // detrás de la que se quita, baja un puesto; si era la
                                        // quitada y la última, pasa a la anterior.
                                        const n = insp.clip && insp.clip.masks ? insp.clip.masks.length : 0
                                        let a = insp.activeMask
                                        if (a > maskCard.index || (a === maskCard.index && a === n - 1)) a = Math.max(0, a - 1)
                                        insp.maskActivated(a)
                                        Studio.removeMask(insp.clipId, maskCard.index)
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
                                        onClicked: Studio.setMask(insp.clipId, maskCard.index, { "mode": modelData[0] })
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
                                    onMoved: Studio.setMask(insp.clipId, maskCard.index, { "feather": value })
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
                                    onMoved: Studio.setMask(insp.clipId, maskCard.index, { "expansion": value })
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
                                    onMoved: Studio.setMask(insp.clipId, maskCard.index, { "opacity": value })
                                    Accessible.name: qsTr("Opacidad de la máscara")
                                }
                                Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round((maskCard.mask.opacity !== undefined ? maskCard.mask.opacity : 1) * 100) + " %"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                Text { Layout.fillWidth: true; text: qsTr("Invertir"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                                AppSwitch {
                                    checked: !!maskCard.mask.inverted
                                    onToggled: Studio.setMask(insp.clipId, maskCard.index, { "inverted": checked })
                                    Accessible.name: qsTr("Invertir la máscara")
                                }
                            }
                        }
                    }
                }

                // ── Efectos y sus parámetros ──────────────────────
                RowLayout {
                    id: secFx
                    Layout.fillWidth: true
                    SectionTitle { Layout.fillWidth: true; text: qsTr("Efectos") }
                    Text { text: insp.clip ? insp.clip.fx.length : ""; color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                }
                Text {
                    visible: !!insp.clip && insp.clip.fx.length === 0
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Sin efectos. Abra la pestaña Efectos de la biblioteca y haga doble clic en uno.")
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
                // modelo por CUENTA (no la lista): cada paso de un arrastre publica
                // una lista nueva y recrearía las tarjetas a mitad del gesto
                Repeater {
                    model: insp.clip ? insp.clip.fx.length : 0
                    delegate: Rectangle {
                        id: fxCard
                        required property int index
                        readonly property var modelData: insp.clip && insp.clip.fx[index] ? insp.clip.fx[index] : ({ name: "", params: [] })
                        Layout.fillWidth: true
                        Layout.preferredHeight: fxCol.implicitHeight + 16
                        radius: Theme.radiusButton
                        color: Theme.surface1
                        border.color: Theme.line
                        ColumnLayout {
                            id: fxCol
                            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
                            spacing: 2
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.s2
                                Text { text: (fxCard.index + 1) + "."; color: Theme.text3; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
                                Text {
                                    Layout.fillWidth: true
                                    text: Theme.effectLabel(fxCard.modelData.name)
                                    elide: Text.ElideRight
                                    color: Theme.text1
                                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                                }
                                IconButton { name: "trash"; tip: qsTr("Quitar efecto"); size: 26; onClicked: Studio.removeEffect(insp.clipId, fxCard.index) }
                            }
                            Text {
                                visible: fxCard.modelData.params.length === 0
                                text: qsTr("Sin parámetros ajustables.")
                                color: Theme.text3
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                            // editores propios de etalonaje
                            CurvesEditor {
                                visible: fxCard.modelData.name === "curves"
                                Layout.fillWidth: true
                                clipId: insp.clipId
                                fxIndex: fxCard.index
                                curves: fxCard.modelData.curves || []
                            }
                            ColorWheels {
                                visible: fxCard.modelData.name === "color_wheels"
                                Layout.fillWidth: true
                                clipId: insp.clipId
                                fxIndex: fxCard.index
                                params: fxCard.modelData.params
                            }
                            RowLayout {
                                visible: fxCard.modelData.name === "lut"
                                Layout.fillWidth: true
                                Text {
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    text: fxCard.modelData.asset ? fxCard.modelData.asset.split("/").pop() : qsTr("Sin LUT cargada")
                                    color: fxCard.modelData.asset ? Theme.text1 : Theme.text3
                                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                                }
                                TextButton { text: qsTr("Cargar LUT…"); onClicked: { lutDialog.fxIndex = fxCard.index; lutDialog.open() } }
                            }
                            Repeater {
                                id: paramRep
                                // en las ruedas, solo la saturación y el desplazamiento quedan como deslizadores
                                readonly property var list: fxCard.modelData.name === "color_wheels"
                                       ? fxCard.modelData.params.filter(p => p.name === "saturation" || p.name.indexOf("offset_") === 0)
                                       : fxCard.modelData.params
                                model: list.length
                                delegate: PropertyRow {
                                    required property int index
                                    readonly property var modelData: paramRep.list[index] || ({ name: "", min: 0, max: 1, step: 0.01, keys: [], def: 0 })
                                    label: Theme.paramLabel(modelData.name)
                                    clipId: insp.clipId
                                    fxIndex: fxCard.index
                                    prop: modelData.name
                                    pdata: modelData
                                    min: modelData.min
                                    max: modelData.max
                                    factor: modelData.max <= 1 && modelData.min >= -1 && modelData.step < 1 ? 100 : 1
                                    unit: factor === 100 ? " %" : ""
                                }
                            }
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                SectionTitle { text: qsTr("Tiempo") }
                Field { label: qsTr("Entrada"); value: insp.clip ? Studio.timecode(insp.clip.start) : "" }
                Field { label: qsTr("Duración"); value: insp.clip ? Studio.timecode(insp.clip.duration) : "" }
                Field { visible: !!insp.clip && insp.clip.kind === "video"; label: qsTr("Desde la fuente"); value: insp.clip ? Studio.timecode(insp.clip.in) : "" }
                Field {
                    label: qsTr("Tipo")
                    value: !insp.clip ? "" : ({ video: qsTr("Video"), image: qsTr("Imagen"), text: qsTr("Título"), audio: qsTr("Audio"), comp: qsTr("Precomposición") })[insp.clip.kind] || insp.clip.kind
                }
                TextButton {
                    visible: !!insp.clip && insp.clip.kind === "comp"
                    Layout.fillWidth: true
                    text: qsTr("Abrir la precomposición")
                    onClicked: Studio.openComp(insp.clip.source)
                }
                Field { visible: !!insp.clip && insp.clip.keyframes.length > 0; label: qsTr("Keyframes"); value: insp.clip ? insp.clip.keyframes.length : "" }

                ColumnLayout {
                    visible: !!insp.clip && insp.clip.kind === "video"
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
                                current: !!insp.clip && Math.abs(insp.clip.speed - modelData) < 0.01
                                onActivated: Studio.setClipSpeed(insp.clipId, modelData)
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
                            onClicked: { Studio.setClipSpeed(insp.clipId, 0.5); Studio.setPosterizeFps(insp.clipId, 12) }
                            ToolTip.text: qsTr("Ralentizar a la mitad con la imagen congelada a 12 fps")
                        }
                        TextButton {
                            text: qsTr("¼×")
                            onClicked: { Studio.setClipSpeed(insp.clipId, 0.25); Studio.setPosterizeFps(insp.clipId, 12) }
                            ToolTip.text: qsTr("Ralentizar a un cuarto con la imagen congelada a 12 fps")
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
                                current: !!insp.clip && Math.abs((insp.clip.posterizeFps || 0) - modelData) < 0.01
                                onActivated: Studio.setPosterizeFps(insp.clipId, modelData)
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: qsTr("Visible"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    Switch {
                        id: vis
                        checked: !!insp.clip && !insp.clip.hidden
                        onToggled: Studio.setClipHidden(insp.clipId, !checked)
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

                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

                SectionTitle { text: qsTr("Acciones") }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: Theme.s2
                    rowSpacing: Theme.s2
                    TextButton { Layout.fillWidth: true; iconName: "split"; text: qsTr("Dividir"); onClicked: Studio.split(insp.clipId) }
                    TextButton { Layout.fillWidth: true; iconName: "plus"; text: qsTr("Duplicar"); onClicked: Studio.duplicateClip(insp.clipId) }
                    TextButton { Layout.fillWidth: true; kind: "danger"; iconName: "trash"; text: qsTr("Eliminar"); onClicked: Studio.removeClip(insp.clipId, false) }
                    TextButton { Layout.fillWidth: true; kind: "danger"; iconName: "close-gap"; text: qsTr("Y cerrar hueco"); onClicked: Studio.removeClip(insp.clipId, true) }
                }
            }
        }
    }
}
