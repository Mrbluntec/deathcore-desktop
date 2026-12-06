import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import DeathcoreStudio

// Fila de una propiedad animable: ‹ ◆ › · nombre · deslizador · valor.
// El valor mostrado es el del instante del cabezal. ◆ pone o quita un keyframe
// ahí; si la propiedad ya está animada, mover el deslizador escribe un keyframe
// (auto-clave). Doble clic en el nombre la devuelve a su valor de fábrica.
// Un arrastre del deslizador es UN paso de deshacer.
RowLayout {
    id: row
    property string label
    property int clipId: 0
    property int fxIndex: -1
    property string prop
    property var pdata: null                 // {def, keys}
    property real min: 0
    property real max: 1
    property real factor: 1                  // valor mostrado = valor del motor × factor
    property real stepSize: 0
    property int decimals: 0
    property string unit: ""
    // true: la propiedad es la del transform de la CAPA (la pista del clip),
    // aunque no se esté en la vista de capas (el inspector de pista).
    property bool asLayer: false

    readonly property real engineValue: Project.evaluate(pdata, Studio.position)
    readonly property bool animated: Project.animated(pdata)
    readonly property bool keyHere: Project.keyAt(pdata, Studio.position)
    readonly property real prevT: Project.prevKey(pdata, Studio.position)
    readonly property real nextT: Project.nextKey(pdata, Studio.position)

    function send(displayValue) {
        const v = Math.max(min, Math.min(max, displayValue / factor))
        // En la vista de CAPAS, el transform es de la CAPA (la pista): si la
        // pista del clip tiene más de un clip, la propiedad se aplica a todos
        // (la capa se anima como una unidad).
        if (fxIndex === -1 && row.layerTrack >= 0)
            Studio.setLayerTransform(clipId, prop, v)
        else
            Studio.setProperty(clipId, fxIndex, prop, v)
    }

    // La pista de la capa a la que pertenece este clip (-1 = el clip solo).
    readonly property int layerTrack: {
        if (fxIndex !== -1 || clipId <= 0 || (!Studio.layerMode && !asLayer)) return -1
        if (["pos_x", "pos_y", "scale", "scale_x", "scale_y", "rotation", "anchor_x", "anchor_y", "opacity"].indexOf(prop) < 0)
            return -1
        const f = Project.find(clipId)
        if (!f || f.track.isAudio) return -1
        return asLayer || f.track.index === 0 || (f.track.clips || []).length > 1 ? f.track.index : -1
    }

    Layout.fillWidth: true
    Layout.preferredHeight: 34
    spacing: 4

    component NavArrow: Text {
        id: na
        property real target: -1
        Layout.preferredWidth: 10
        horizontalAlignment: Text.AlignHCenter
        color: target >= 0 ? (nm.containsMouse ? Theme.text1 : Theme.text2) : Theme.text4
        font { family: Theme.mono; pixelSize: 12 }
        Accessible.role: Accessible.Button
        MouseArea { id: nm; anchors.fill: parent; anchors.margins: -4; hoverEnabled: true; enabled: na.target >= 0; onClicked: Studio.seek(na.target) }
    }

    // Cronómetro SVG estilo After Effects (activa/desactiva animación en el cabezal)
    Item {
        id: watchBtn
        Layout.preferredWidth: 18
        Layout.preferredHeight: 22
        Accessible.role: Accessible.Button
        Accessible.name: row.animated ? qsTr("Animación activa en %1").arg(row.label) : qsTr("Activar animación (cronómetro) en %1").arg(row.label)
        IconImage {
            anchors.centerIn: parent
            source: "icons/clock.svg"
            sourceSize: Qt.size(14, 14)
            color: row.animated ? Theme.interactive : (wm.containsMouse ? Theme.text1 : Theme.text3)
            opacity: row.animated ? 1.0 : (wm.containsMouse ? 0.95 : 0.65)
        }
        MouseArea {
            id: wm
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: row.layerTrack >= 0
                ? Studio.toggleLayerKeyframe(row.clipId, row.prop)
                : Studio.toggleKeyframe(row.clipId, row.fxIndex, row.prop)
        }
        ToolTip.visible: wm.containsMouse
        ToolTip.delay: 400
        ToolTip.text: row.animated
            ? qsTr("Propiedad animada (clic para añadir/quitar clave en el cabezal)")
            : qsTr("Activar cronómetro de animación en %1").arg(row.label)
    }

    NavArrow { text: "‹"; target: row.prevT; Accessible.name: qsTr("Keyframe anterior de %1").arg(row.label); visible: row.animated }

    // ◆ keyframe
    Item {
        id: keyBtn
        Layout.preferredWidth: 16
        Layout.preferredHeight: 22
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: row.keyHere ? qsTr("Quitar keyframe de %1").arg(row.label) : qsTr("Añadir keyframe de %1").arg(row.label)
        Keys.onSpacePressed: row.layerTrack >= 0
            ? Studio.toggleLayerKeyframe(row.clipId, row.prop)
            : Studio.toggleKeyframe(row.clipId, row.fxIndex, row.prop)
        Rectangle {
            anchors.centerIn: parent
            width: 9; height: 9; rotation: 45
            color: row.keyHere ? Theme.accent : "transparent"
            border { width: 1.5; color: row.animated ? Theme.accentLight : (km.containsMouse ? Theme.text1 : Theme.text3) }
        }
        Rectangle { anchors.fill: parent; radius: 4; color: "transparent"; border { width: 2; color: Theme.accent } visible: keyBtn.activeFocus }
        MouseArea { id: km; anchors.fill: parent; hoverEnabled: true; onClicked: row.layerTrack >= 0
            ? Studio.toggleLayerKeyframe(row.clipId, row.prop)
            : Studio.toggleKeyframe(row.clipId, row.fxIndex, row.prop) }
        ToolTip.visible: km.containsMouse
        ToolTip.delay: 500
        ToolTip.text: row.keyHere ? qsTr("Quitar keyframe") : qsTr("Añadir keyframe en el cabezal")
    }

    NavArrow { text: "›"; target: row.nextT; Accessible.name: qsTr("Keyframe siguiente de %1").arg(row.label); visible: row.animated }

    Text {
        Layout.preferredWidth: 68
        text: row.label
        elide: Text.ElideRight
        color: row.animated ? Theme.interactive : Theme.text2
        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: row.animated ? Font.DemiBold : Font.Normal }
        MouseArea {
            id: lm
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            property real startX: 0
            property real startVal: 0
            property bool scrubbed: false
            onPressed: (m) => {
                startX = m.x
                startVal = row.engineValue * row.factor
                scrubbed = false
                Studio.beginGesture()
            }
            onPositionChanged: (m) => {
                if (!pressed) return
                const dx = m.x - startX
                if (Math.abs(dx) > 2) scrubbed = true
                if (!scrubbed) return
                const span = (row.max - row.min) * row.factor
                const fine = (m.modifiers & Qt.ShiftModifier) ? 0.1 : 1.0
                row.send(startVal + dx * (span / 260.0) * fine)
            }
            onReleased: Studio.endGesture(scrubbed)
            onDoubleClicked: row.layerTrack >= 0
                ? Studio.resetLayerProperty(row.clipId, row.prop)
                : Studio.resetProperty(row.clipId, row.fxIndex, row.prop)
        }
        ToolTip.visible: lm.containsMouse && !lm.pressed
        ToolTip.delay: 700
        ToolTip.text: qsTr("Arrastra horizontalmente para ajustar (⇧ fino) · Doble clic: restablecer")
    }

    Slider {
        id: slider
        Layout.fillWidth: true
        Layout.minimumWidth: 56
        from: row.min * row.factor
        to: row.max * row.factor
        stepSize: row.stepSize
        Accessible.name: row.label
        onMoved: row.send(value)
        onPressedChanged: pressed ? Studio.beginGesture() : Studio.endGesture(true)
        Binding on value { value: row.engineValue * row.factor; when: !slider.pressed }
        background: Rectangle {
            x: slider.leftPadding; y: slider.topPadding + slider.availableHeight / 2 - 2
            width: slider.availableWidth; height: 4; radius: 2; color: Theme.surface3
            // relleno desde el cero (o desde el mínimo si el rango no lo cruza)
            readonly property real zeroPos: slider.from < 0 && slider.to > 0 ? -slider.from / (slider.to - slider.from) : 0
            Rectangle {
                x: Math.min(parent.zeroPos, slider.visualPosition) * parent.width
                width: Math.abs(slider.visualPosition - parent.zeroPos) * parent.width
                height: 4; radius: 2
                color: row.animated ? Theme.accent : "#7c5cf6"
            }
        }
        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight / 2 - 7
            width: 14; height: 14; radius: 7
            color: Theme.text1
            border { width: slider.visualFocus ? 2 : 0; color: Theme.accent }
        }
    }

    TextField {
        id: field
        Layout.preferredWidth: 50
        horizontalAlignment: Text.AlignRight
        color: Theme.text1
        font { family: Theme.mono; pixelSize: Theme.fontMeta }
        padding: 4
        selectByMouse: true
        Accessible.name: qsTr("Valor de %1").arg(row.label)
        validator: DoubleValidator { notation: DoubleValidator.StandardNotation }
        Binding on text { value: (slider.pressed ? slider.value : row.engineValue * row.factor).toFixed(row.decimals) + row.unit; when: !field.activeFocus }
        onActiveFocusChanged: if (activeFocus) { text = (row.engineValue * row.factor).toFixed(row.decimals); selectAll() }
        onEditingFinished: {
            const v = parseFloat(text.replace(",", "."))
            if (!isNaN(v)) row.send(v)
            focus = false
        }
        background: Rectangle {
            radius: 4
            color: field.activeFocus ? Theme.surface2 : Theme.ink
            border { width: 1; color: field.activeFocus ? Theme.accent : Theme.line }
        }
    }
}
