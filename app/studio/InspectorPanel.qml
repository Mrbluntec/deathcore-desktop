import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Inspector: TODO lo que se ajusta de la selección, en pestañas reales.
//
//   ┌───────────────────────────┬────┐
//   │ cabecera (clip o pista)   │ ⊹  │  riel de pestañas: cada una muestra
//   ├───────────────────────────┤ T  │  SOLO lo suyo; las que no aplican a
//   │ título de la pestaña      │ ◐  │  la selección no aparecen (un audio
//   │ grupos plegables          │ ✦  │  no tiene Máscaras ni 3D)
//   │ (InspSection)             │ …  │
//   └───────────────────────────┴────┘
//
// Antes era un solo desplazamiento de quince secciones con saltos; Color,
// Audio y Subtítulos sustituían el panel entero desde la barra superior. Ahora
// son pestañas de aquí y la barra superior solo las abre (Main.qml).
//
// Cada pestaña se crea al abrirla y se suelta al salir (Loader): lo que no se
// ve no cuesta (la de Animación, por ejemplo, lleva un reloj de vista previa).
Rectangle {
    id: ip
    objectName: "inspector"
    property int clipId: 0
    // La pista elegida (sin clip): su cabecera en la línea de tiempo.
    property int trackIndex: -1
    property bool trackIsAudio: false
    // La máscara cuyo camino se edita en el visor; el inspector la cambia.
    property int activeMask: 0
    signal maskActivated(int index)
    signal selectClip(int id)

    readonly property var info: { Studio.tracks; return Project.find(clipId) }
    readonly property var clipData: info && info.clip ? info.clip : null
    readonly property var track: info && info.track ? info.track : null
    readonly property bool trackMode: !clipData && trackIndex >= 0
    // En la vista de CAPAS, el transform es de la CAPA (la pista): los
    // valores que se ven y se editan son los de la pista, no los del clip.
    readonly property bool layerEdit: Studio.layerMode && !!clipData && !!track && !track.isAudio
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
        // «scale» es la escala uniforme: el motor la publica como scale_x
        // (antes se pedía «scale», que no existe, y la fila marcaba 0 %).
        return clipData ? clipData.props[name === "scale" ? "scale_x" : name] : null
    }
    function camPropData(name) {
        return (Studio.composition && Studio.composition.camera && Studio.composition.camera.props) ? Studio.composition.camera.props[name] : null
    }
    function lightPropData(name) {
        return (Studio.composition && Studio.composition.light && Studio.composition.light.props) ? Studio.composition.light.props[name] : null
    }
    readonly property bool isText: !!clipData && clipData.kind === "text"
    readonly property int curve: { Studio.position; return Project.curveAt(clipData, Studio.position) }

    // ── pestañas ─────────────────────────────────────────────────────
    // La pestaña pedida; la que se ve es `current` (si la pedida no aplica a
    // la selección, la primera que sí).
    property string tab: InspectorState.lastTab
    readonly property string kind: clipData ? clipData.kind : ""
    readonly property bool visual: !!clipData && kind !== "audio"
    readonly property var tabs: {
        const n = (v) => v > 0 ? String(v) : ""
        if (trackMode) return [
            { id: "track", icon: "track", label: qsTr("Pista"), sub: qsTr("Estado, capa y clips de la pista") },
            { id: "subs", icon: "captions", label: qsTr("Subtítulos"), sub: qsTr("Todos los títulos del proyecto") }
        ]
        const out = []
        if (visual) out.push({ id: "transform", icon: "move", label: qsTr("Transformar"), sub: qsTr("Posición, escala, giro y composición") })
        if (kind === "text") out.push({ id: "text", icon: "text", label: qsTr("Texto"), sub: qsTr("Contenido, tipografía y estilo") })
        if (kind === "shape") out.push({ id: "text", icon: "shape", label: qsTr("Forma"), sub: qsTr("Geometría, relleno y trazo") })
        if (kind === "video" || kind === "image" || kind === "comp")
            out.push({ id: "color", icon: "color", label: qsTr("Color"), sub: qsTr("Ruedas, curvas y LUT") })
        if (visual) {
            out.push({ id: "effects", icon: "sparkle", label: qsTr("Efectos"), sub: qsTr("La pila de efectos, en orden"), badge: n(clipData.fx.length) })
            out.push({ id: "animation", icon: "anim", label: qsTr("Animación"), sub: qsTr("Presets, keyframes y comportamientos"), badge: n(clipData.keyframes.length), accent: "#b9a0ff" })
            out.push({ id: "masks", icon: "mask", label: qsTr("Máscaras"), sub: qsTr("Caminos que recortan la capa"), badge: n(clipData.masks ? clipData.masks.length : 0) })
            out.push({ id: "3d", icon: "cube", label: qsTr("3D"), sub: qsTr("Profundidad, cámara, enfoque y luz"), dot: !!clipData.is3D })
        }
        if (kind === "video")
            out.push({ id: "tracking", icon: "target", label: qsTr("Seguimiento"), sub: qsTr("Seguir un rasgo o estabilizar la cámara") })
        if (kind === "video" || kind === "audio" || kind === "comp")
            out.push({ id: "audio", icon: "volume", label: qsTr("Audio"), sub: qsTr("Volumen, panorama, efectos y sidechain"), dot: !!clipData.muted })
        if (clipData) out.push({ id: "clip", icon: "clock", label: qsTr("Clip"), sub: qsTr("Tiempo, velocidad y acciones") })
        out.push({ id: "subs", icon: "captions", label: qsTr("Subtítulos"), sub: qsTr("Todos los títulos del proyecto") })
        return out
    }
    readonly property var currentTab: {
        for (const t of tabs) if (t.id === tab) return t
        // La pedida no aplica (p. ej. Máscaras en un audio): la de Transformar
        // si la hay; si no, la primera. No se olvida la pedida: al volver a un
        // clip que la tiene, se abre otra vez.
        return tabs.length ? tabs[0] : null
    }
    readonly property string current: currentTab ? currentTab.id : ""
    // El riel se rehace SOLO si cambia qué pestañas hay (no en cada
    // publicación del motor: el foco y el ratón no saltan durante un arrastre).
    ListModel { id: railModel }
    function tabInfo(id) {
        for (const t of tabs) if (t.id === id) return t
        return null
    }
    function syncRail() {
        const ids = tabs.map(t => t.id)
        let same = ids.length === railModel.count
        for (let i = 0; same && i < ids.length; ++i) same = railModel.get(i).tid === ids[i]
        if (same) return
        railModel.clear()
        for (const id of ids) railModel.append({ tid: id })
    }
    onTabsChanged: syncRail()
    Component.onCompleted: syncRail()
    function showTab(id) {
        tab = id
        if (id !== "track" && id !== "subs") InspectorState.lastTab = id
    }
    // Editar un texto: abre su pestaña y le da el foco al cuadro.
    function editText() {
        if (!isText) return
        showTab("text")
        Qt.callLater(() => { if (content.item && content.item.focusText) content.item.focusText() })
    }
    function focusSubtitles() {
        showTab("subs")
        Qt.callLater(() => { if (subsLoader.item) subsLoader.item.focusEditor() })
    }

    color: Theme.surface0
    Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

    RowLayout {
        anchors { fill: parent; leftMargin: 1 }
        spacing: 0

        // ── columna de contenido ───────────────────────────────────
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Cabecera: qué está elegido
            Item {
                visible: !!ip.clipData || ip.trackMode
                Layout.fillWidth: true
                Layout.preferredHeight: 58
                ColumnLayout {
                    anchors { fill: parent; leftMargin: Theme.s4; rightMargin: Theme.s3; topMargin: 10; bottomMargin: 8 }
                    spacing: 3
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.s2
                        Rectangle {
                            Layout.preferredWidth: 8; Layout.preferredHeight: 8; radius: 2
                            color: ip.track ? Theme.trackColor(ip.track.kind)
                                 : ip.trackMode && headTrack.data ? Theme.trackColor(headTrack.data.kind) : Theme.text3
                        }
                        Text {
                            Layout.fillWidth: true
                            text: ip.clipData ? (ip.isText && ip.clipData.text ? "“" + ip.clipData.text.text.split("\n")[0] + "”" : ip.clipData.name)
                                 : headTrack.data ? headTrack.data.label + " · " + headTrack.data.name : ""
                            elide: Text.ElideMiddle
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
                        }
                        Rectangle {
                            Layout.preferredHeight: 18
                            Layout.preferredWidth: kindLbl.implicitWidth + 12
                            radius: 4
                            color: Theme.surface2
                            border.color: Theme.line
                            Text {
                                id: kindLbl
                                anchors.centerIn: parent
                                text: ip.trackMode ? (ip.trackIsAudio ? qsTr("PISTA DE AUDIO") : qsTr("PISTA"))
                                    : ({ video: qsTr("VIDEO"), image: qsTr("IMAGEN"), text: qsTr("TÍTULO"), shape: qsTr("FORMA"),
                                         audio: qsTr("AUDIO"), comp: qsTr("PRECOMP") })[ip.kind] || ip.kind.toUpperCase()
                                color: Theme.text2
                                font { family: Theme.mono; pixelSize: 9; weight: Font.Medium; letterSpacing: 0.6 }
                            }
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: ip.clipData
                              ? qsTr("%1 · %2 → %3").arg(ip.track ? ip.track.label : "")
                                    .arg(Studio.timecode(ip.clipData.start)).arg(Studio.timecode(ip.clipData.start + ip.clipData.duration))
                              : headTrack.data ? qsTr("%n clip(s)", "", (headTrack.data.clips || []).length) : ""
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: Theme.fontMeta }
                    }
                }
                Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
                // Los datos de la pista elegida, para la cabecera.
                QtObject {
                    id: headTrack
                    readonly property var data: {
                        if (!ip.trackMode) return null
                        for (const t of Studio.tracks)
                            if (t.index === ip.trackIndex && !!t.isAudio === ip.trackIsAudio) return t
                        return null
                    }
                }
            }

            // Título de la pestaña
            ColumnLayout {
                visible: !!ip.currentTab && (!!ip.clipData || ip.trackMode || ip.current === "subs")
                Layout.fillWidth: true
                Layout.leftMargin: Theme.s4
                Layout.rightMargin: Theme.s3
                Layout.topMargin: Theme.s3
                Layout.bottomMargin: Theme.s1
                spacing: 1
                Text {
                    text: ip.currentTab ? ip.currentTab.label : ""
                    color: Theme.text1
                    font { family: Theme.sans; pixelSize: Theme.fontTitle; weight: Font.ExtraBold }
                }
                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: ip.currentTab ? ip.currentTab.sub : ""
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
            }

            // Sin selección: explica qué hacer en lugar de un panel vacío.
            Item {
                visible: !ip.clipData && !ip.trackMode && ip.current !== "subs"
                Layout.fillWidth: true
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.centerIn: parent
                    width: parent.width - 48
                    spacing: Theme.s3
                    IconImage { Layout.alignment: Qt.AlignHCenter; source: "icons/select.svg"; sourceSize: Qt.size(24, 24); color: Theme.text3 }
                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: qsTr("Elija un clip en la línea de tiempo para ajustarlo, o la cabecera de una pista para ver la pista entera.")
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: qsTr("Los subtítulos del proyecto están siempre en su pestaña del riel.")
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                }
            }

            // Subtítulos: la lista lleva su propio desplazamiento.
            Loader {
                id: subsLoader
                active: ip.current === "subs"
                visible: active
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: Theme.s4
                Layout.rightMargin: Theme.s3
                Layout.bottomMargin: Theme.s2
                sourceComponent: SubtitlesPanel {
                    clipId: ip.clipId
                    onSelectClip: (id) => ip.selectClip(id)
                }
            }

            // El resto de pestañas, con desplazamiento
            Flickable {
                id: scroll
                objectName: "inspectorScroll"
                visible: (!!ip.clipData || ip.trackMode) && ip.current !== "subs"
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: content.implicitHeight + Theme.s5
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: scroll.contentHeight > scroll.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
                Loader {
                    id: content
                    x: Theme.s4
                    y: Theme.s2
                    width: scroll.width - Theme.s4 - Theme.s3 - 6
                    height: implicitHeight
                    active: scroll.visible
                    sourceComponent: {
                        switch (ip.current) {
                        case "transform": return transformTab
                        case "text": return textTab
                        case "color": return colorTab
                        case "effects": return effectsTab
                        case "animation": return animationTab
                        case "masks": return masksTab
                        case "tracking": return motionTab
                        case "3d": return threeDTab
                        case "audio": return audioTab
                        case "clip": return clipTab
                        case "track": return trackTab
                        }
                        return null
                    }
                    // Otra pestaña u otro clip: arriba del todo.
                    onSourceComponentChanged: scroll.contentY = 0
                }
            }
        }

        // ── riel de pestañas ────────────────────────────────────────
        Rectangle {
            Layout.preferredWidth: 48
            Layout.fillHeight: true
            color: Theme.surface1
            Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }
            Column {
                anchors { top: parent.top; topMargin: Theme.s2; horizontalCenter: parent.horizontalCenter }
                spacing: 4
                Repeater {
                    model: railModel
                    delegate: AbstractButton {
                        id: rb
                        required property string tid
                        readonly property var d: ip.tabInfo(tid) || ({ id: tid, icon: "select", label: "" })
                        readonly property bool here: ip.current === d.id
                        // Subtítulos va aparte (es del proyecto): una raya lo separa.
                        readonly property bool projectLevel: d.id === "subs"
                        width: 40
                        height: projectLevel ? 48 : 40
                        focusPolicy: Qt.StrongFocus
                        hoverEnabled: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: d.label
                        Accessible.checked: here
                        ToolTip.visible: hovered
                        ToolTip.delay: 300
                        ToolTip.text: d.label + (d.badge ? " · " + d.badge : "")
                        onClicked: ip.showTab(d.id)
                        Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
                        Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
                        background: Item {
                            Rectangle {
                                visible: rb.projectLevel
                                anchors { top: parent.top; horizontalCenter: parent.horizontalCenter }
                                width: 24; height: 1; color: Theme.lineStrong
                            }
                            Rectangle {
                                anchors { fill: parent; topMargin: rb.projectLevel ? 8 : 0 }
                                radius: Theme.radiusButton
                                color: rb.here ? Theme.surface3 : (rb.hovered ? Theme.surface2 : "transparent")
                                border { width: rb.visualFocus ? 2 : 0; color: Theme.interactive }
                                Behavior on color { ColorAnimation { duration: Theme.quick } }
                            }
                            // marca de la pestaña abierta (no solo color: también forma)
                            Rectangle {
                                visible: rb.here
                                x: -4
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.verticalCenterOffset: rb.projectLevel ? 4 : 0
                                width: 3; height: 18; radius: 1.5
                                color: rb.d.accent || Theme.interactive
                            }
                        }
                        contentItem: Item {
                            IconImage {
                                anchors.centerIn: parent
                                anchors.verticalCenterOffset: rb.projectLevel ? 4 : 0
                                source: "icons/" + rb.d.icon + ".svg"
                                sourceSize: Qt.size(18, 18)
                                color: rb.here ? (rb.d.accent || Theme.interactive) : (rb.hovered ? Theme.text1 : Theme.text3)
                            }
                            // cuántos (efectos, máscaras, keyframes) o un punto (3D, silencio)
                            Rectangle {
                                visible: !!rb.d.badge || !!rb.d.dot
                                anchors { right: parent.right; top: parent.top; rightMargin: 3; topMargin: rb.projectLevel ? 11 : 3 }
                                height: rb.d.badge ? 14 : 7
                                width: rb.d.badge ? Math.max(14, bl.implicitWidth + 6) : 7
                                radius: height / 2
                                color: rb.d.badge ? Theme.surface3 : Theme.interactive
                                border { width: rb.d.badge ? 1 : 0; color: Theme.lineStrong }
                                Text {
                                    id: bl
                                    anchors.centerIn: parent
                                    visible: !!rb.d.badge
                                    text: rb.d.badge || ""
                                    color: Theme.text1
                                    font { family: Theme.mono; pixelSize: 9; weight: Font.Medium }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ── las pestañas (se crean al abrirlas) ──────────────────────────
    Component { id: transformTab; InspTransformTab { insp: ip } }
    Component { id: textTab; InspTextTab { insp: ip } }
    Component { id: colorTab; ColorPanel { clipId: ip.clipId; showHeader: false } }
    Component { id: effectsTab; InspEffectsTab { insp: ip } }
    Component { id: animationTab; InspAnimationTab { insp: ip } }
    Component { id: masksTab; InspMasksTab { insp: ip } }
    Component { id: motionTab; InspTrackTab { insp: ip } }
    Component { id: threeDTab; Insp3DTab { insp: ip } }
    Component { id: audioTab; AudioPanel { clipId: ip.clipId; showHeader: false } }
    Component { id: clipTab; InspClipTab { insp: ip } }
    Component {
        id: trackTab
        TrackInspector {
            trackIndex: ip.trackIndex
            isAudio: ip.trackIsAudio
            onSelectClip: (id) => ip.selectClip(id)
        }
    }
}
