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
    property int workspace: 0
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
    // En la vista de CAPAS, el transform es de la CAPA (la pista): la pista V1
    // entera o cualquier pista con varios clips se anima como una sola capa.
    readonly property bool layerEdit: Studio.layerMode && !!clipData && !!track && !track.isAudio
                                      && (track.index === 0 || (track.clips || []).length > 1)
    // La pista del clip elegido (con las claves de su transform de capa).
    readonly property var layerData: {
        Studio.tracks
        if (!track) return null
        for (const t of Studio.tracks) if (t.index === track.index && !t.isAudio) return t
        return null
    }
    property bool reframeScaleLinked: true
    onClipIdChanged: Qt.callLater(() => {
        if (clipId <= 0) { reframeScaleLinked = true; return }
        const sx = propData("scale_x"), sy = propData("scale_y")
        reframeScaleLinked = (!sx || !sy) || Math.abs(Project.evaluate(sx, Studio.position) - Project.evaluate(sy, Studio.position)) < 0.005
    })
    // Los datos de una propiedad: de la capa si toca, del clip si no.
    function propData(name) {
        if (layerEdit && layerData) {
            const clave = (name === "scale" || name === "scale_x") ? "tsx"
                        : (name === "scale_y" ? "tsy"
                        : (name === "pos_x" ? "tpx"
                        : (name === "pos_y" ? "tpy"
                        : (name === "rotation" ? "trot"
                        : (name === "anchor_x" ? "tax"
                        : (name === "anchor_y" ? "tay"
                        : (name === "opacity" ? "topacity" : "")))))))
            if (clave) return layerData[clave] || null
        }
        // «scale» es la escala uniforme: el motor la publica como scale_x
        // (antes se pedía «scale», que no existe, y la fila marcaba 0 %).
        return clipData ? clipData.props[name === "scale" ? "scale_x" : name] : null
    }
    function camPropData(name) {
        return (Studio.composition && Studio.composition.camera && Studio.composition.camera.props) ? Studio.composition.camera.props[name] : null
    }
    function lightPropData(name) {
        if (clipData && clipData.kind === "light" && clipData.light && clipData.light.props)
            return clipData.light.props[name] || null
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
    // Las pestañas salen SOLO de las fuentes (clipData, trackIndex, workspace),
    // nunca de las derivadas kind/visual/trackMode: el orden en que QML
    // reevalúa bindings hermanos no está garantizado, y con Qt 6.10 `tabs` se
    // recalculaba con el `kind` nuevo y el `visual` VIEJO (una imagen recién
    // elegida daba «color,clip»). El Loader creaba un instante la pestaña de
    // Color, que aprovisiona la pila de etalonaje: un paso de deshacer sin
    // nombre que tapaba el de la orden (y un aviso de binding loop).
    readonly property var tabs: {
        const n = (v) => v > 0 ? String(v) : ""
        const kind = clipData ? clipData.kind : ""
        const visual = !!clipData && kind !== "audio"
        const trackMode = !clipData && ip.trackIndex >= 0
        if (trackMode) {
            const trk = [{ id: "track", icon: "track", label: qsTr("Pista"), sub: qsTr("Estado, capa y clips de la pista") }]
            if (ip.workspace === 4)
                trk.push({ id: "subs", icon: "captions", label: qsTr("Subtítulos"), sub: qsTr("Todos los títulos del proyecto") })
            return trk
        }
        const out = []
        // Todas las secciones aplicables al clip seleccionado están siempre accesibles
        // en orden lógico de producción (el workspace solo elige la pestaña prioritaria).
        if (kind === "camera") {
            out.push({ id: "3d", icon: "cube", label: qsTr("Cámara 3D"), sub: qsTr("Óptica, objetivo, enfoque y DoF"), dot: true, accent: Theme.accentLight })
            out.push({ id: "clip", icon: "clock", label: qsTr("Clip"), sub: qsTr("Tiempo y acciones"), accent: Theme.accentLight })
            return out
        }
        if (kind === "light") {
            out.push({ id: "3d", icon: "cube", label: qsTr("Luz 3D"), sub: qsTr("Tipo, intensidad, cono y sombras"), dot: true, accent: Theme.accentLight })
            out.push({ id: "animation", icon: "anim", label: qsTr("Animación"), sub: qsTr("Keyframes de luz 3D"), badge: n(clipData.keyframes.length), accent: Theme.accentLight })
            out.push({ id: "clip", icon: "clock", label: qsTr("Clip"), sub: qsTr("Tiempo y acciones"), accent: Theme.accentLight })
            return out
        }
        if (kind === "null") {
            out.push({ id: "transform", icon: "move", label: qsTr("Transformar"), sub: qsTr("Controlador nulo: posición, escala, giro y ancla"), accent: Theme.accentLight })
            out.push({ id: "animation", icon: "anim", label: qsTr("Animación"), sub: qsTr("Keyframes y comportamientos"), badge: n(clipData.keyframes.length), accent: Theme.accentLight })
            out.push({ id: "3d", icon: "cube", label: qsTr("3D"), sub: qsTr("Orientación y posición 3D"), dot: !!clipData.is3D, accent: Theme.accentLight })
            out.push({ id: "clip", icon: "clock", label: qsTr("Clip"), sub: qsTr("Tiempo y acciones"), accent: Theme.accentLight })
            return out
        }
        if (visual)
            out.push({ id: "transform", icon: "move", label: qsTr("Transformar"),
                       sub: qsTr("Posición, escala, giro, opacidad y composición"),
                       accent: Theme.accentLight })
        if (kind === "text")
            out.push({ id: "text", icon: "text", label: qsTr("Texto"), sub: qsTr("Contenido, tipografía y estilo"), accent: Theme.accentLight })
        if (kind === "shape")
            out.push({ id: "text", icon: "shape", label: qsTr("Forma"), sub: qsTr("Geometría, relleno y trazo"), accent: Theme.accentLight })
        if (visual)
            out.push({ id: "effects", icon: "sparkle", label: qsTr("Efectos"), sub: qsTr("Pila de efectos y parámetros animables"), badge: n(clipData.fx.length), accent: Theme.accentLight })
        if (kind === "video" || kind === "image" || kind === "comp")
            out.push({ id: "color", icon: "color", label: qsTr("Color"), sub: qsTr("Ruedas, curvas y LUT"), accent: Theme.accentLight })
        if (visual)
            out.push({ id: "animation", icon: "anim", label: qsTr("Animación"), sub: qsTr("Presets, keyframes y comportamientos"), badge: n(clipData.keyframes.length), accent: Theme.accentLight })
        if (visual)
            out.push({ id: "masks", icon: "mask", label: qsTr("Máscaras"), sub: qsTr("Caminos Bézier y propiedades animables"), badge: n(clipData.masks ? clipData.masks.length : 0), accent: Theme.accentLight })
        if (visual)
            out.push({ id: "3d", icon: "cube", label: kind === "light" ? qsTr("Luz 3D") : qsTr("3D"), sub: qsTr("Modelo 3D, profundidad, cámara y luz"), dot: !!clipData.is3D || kind === "model3d" || kind === "light", accent: Theme.accentLight })
        if (kind === "video")
            out.push({ id: "tracking", icon: "target", label: qsTr("Tracking"), sub: qsTr("Seguir un rasgo o estabilizar la cámara"), accent: Theme.accentLight })
        if (kind === "video" || kind === "audio" || kind === "comp")
            out.push({ id: "audio", icon: "volume", label: qsTr("Audio"), sub: qsTr("Mezclador, EQ, efectos y sonoridad"), dot: !!clipData.muted, accent: Theme.interactive })
        if (clipData)
            out.push({ id: "clip", icon: "clock", label: qsTr("Clip"), sub: qsTr("Tiempo, velocidad y acciones"), accent: Theme.accentLight })
        if (ip.workspace === 4 || kind === "text")
            out.push({ id: "subs", icon: "captions", label: qsTr("Subtítulos"), sub: qsTr("Estilo, posición, animación y SRT"), accent: Theme.accentLight })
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

    color: "transparent"

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // ── columna de contenido ───────────────────────────────────
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Barra única de secciones del Inspector con iconos SVG + etiqueta + contador (scroll suave)
            Rectangle {
                visible: ip.tabs.length > 0
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                color: Theme.glassBgSoft
                Flickable {
                    anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                    contentWidth: secRow.implicitWidth
                    contentHeight: height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    Row {
                        id: secRow
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        Repeater {
                            model: ip.tabs
                            delegate: AbstractButton {
                                id: subTabBtn
                                required property var modelData
                                readonly property bool on: ip.current === modelData.id
                                implicitHeight: 28; leftPadding: 9; rightPadding: 9
                                hoverEnabled: true
                                onClicked: ip.showTab(modelData.id)
                                ToolTip.visible: hovered
                                ToolTip.delay: 400
                                ToolTip.text: modelData.sub || modelData.label
                                contentItem: Row {
                                    spacing: 5
                                    IconImage {
                                        anchors.verticalCenter: parent.verticalCenter
                                        source: "icons/" + modelData.icon + ".svg"
                                        sourceSize: Qt.size(13, 13)
                                        color: subTabBtn.on ? (modelData.accent || Theme.accentLight) : (subTabBtn.hovered ? Theme.text1 : Theme.text3)
                                    }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: modelData.label
                                        color: subTabBtn.on ? Theme.text1 : (subTabBtn.hovered ? Theme.text2 : Theme.text3)
                                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: subTabBtn.on ? Font.Bold : Font.DemiBold }
                                    }
                                    Text {
                                        visible: !!(modelData.badge && modelData.badge.length > 0)
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: modelData.badge || ""
                                        color: Theme.interactive
                                        font { family: Theme.mono; pixelSize: 10; weight: Font.Bold }
                                    }
                                }
                                background: Rectangle {
                                    radius: 6
                                    color: subTabBtn.on ? Theme.accentTint : (subTabBtn.hovered ? Theme.surface2 : "transparent")
                                    border.color: subTabBtn.on ? Theme.accent : "transparent"
                                }
                            }
                        }
                    }
                }
            }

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
                        ChoiceChip {
                            visible: !!ip.clipData && ip.kind === "comp"
                            Layout.fillWidth: false
                            text: qsTr("Abrir")
                            current: true
                            onClicked: Studio.openComp(ip.clipData.source)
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
                                         model3d: qsTr("MODELO 3D"), audio: qsTr("AUDIO"), comp: qsTr("PRECOMP") })[ip.kind] || ip.kind.toUpperCase()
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

            // Sin selección: diseño limpio de Referencia 1 (puntero centrado + Accesos rápidos)
            Item {
                visible: !ip.clipData && !ip.trackMode && ip.current !== "subs"
                Layout.fillWidth: true
                Layout.fillHeight: true
                ColumnLayout {
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 18 }
                    spacing: 18

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 16
                        spacing: 10
                        IconImage {
                            Layout.alignment: Qt.AlignHCenter
                            source: "icons/select.svg"
                            sourceSize: Qt.size(28, 28)
                            color: Theme.text2
                        }
                        Text {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            text: qsTr("Selecciona un clip para ver\nsus propiedades.")
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.DemiBold }
                        }
                    }

                    Text {
                        text: qsTr("Accesos rápidos")
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                    }

                    // 3 tarjetas cuadradas limpias (Título · Forma · Letras 3D) como Referencia 1
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: [
                                { icon: "text",    label: qsTr("Título"),    run: () => Studio.addText() },
                                { icon: "shape",   label: qsTr("Forma"),     run: () => Studio.addShape({ type: "rect", style: { w: 0.36, h: 0.24 } }) },
                                { icon: "cube",    label: qsTr("Letras 3D"), run: () => Studio.addText3D("DEATHCORE") }
                            ]
                            delegate: AbstractButton {
                                id: qaCard
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.preferredHeight: 74
                                hoverEnabled: true
                                onClicked: modelData.run()
                                scale: down ? 0.97 : 1.0
                                Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
                                contentItem: Column {
                                    anchors.centerIn: parent
                                    spacing: 8
                                    IconImage {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        source: "icons/" + qaCard.modelData.icon + ".svg"
                                        sourceSize: Qt.size(20, 20)
                                        color: qaCard.hovered ? Theme.accentLight : Theme.text2
                                    }
                                    Text {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        text: qaCard.modelData.label
                                        color: qaCard.hovered ? Theme.text1 : Theme.text2
                                        font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
                                    }
                                }
                                background: Rectangle {
                                    radius: 10
                                    color: qaCard.hovered ? Theme.glassHover : Theme.glassBgSoft
                                    border.width: qaCard.hovered ? 1 : 0
                                    border.color: qaCard.hovered ? Theme.accentLight : "transparent"
                                    Behavior on color { ColorAnimation { duration: Theme.quick } }
                                }
                            }
                        }
                    }

                    // Acciones secundarias (Cámara 3D · Luz 3D · Cubo 3D · Shader)
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 8
                        rowSpacing: 8
                        ChoiceChip {
                            iconName: "camera"
                            text: qsTr("Cámara 3D")
                            onClicked: { Studio.addCamera({}); WorkspaceLayout.focusPanel("3d", "right") }
                        }
                        ChoiceChip {
                            iconName: "sparkle"
                            text: qsTr("Luz 3D")
                            current: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)
                            onClicked: { Studio.setLightEnabled(true); WorkspaceLayout.focusPanel("3d", "right") }
                        }
                        ChoiceChip { iconName: "cube"; text: qsTr("Cubo 3D"); onClicked: Studio.addModel3D("primitive:cube", {}) }
                        ChoiceChip { iconName: "sparkle"; text: qsTr("Shader Aurora"); onClicked: Studio.addShaderElement("aurora", {}) }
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
                    compactWorkspaceMode: ip.workspace === 4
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
                    x: 12
                    y: Theme.s2
                    width: Math.max(100, scroll.width - 24)
                    height: implicitHeight
                    active: scroll.visible
                    sourceComponent: {
                        switch (ip.current) {
                        case "transform": return ip.workspace === 0 ? editOverviewTab : (ip.workspace === 1 ? animOverviewTab : transformTab)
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

        // ── riel de pestañas (oculto: unificado en la barra superior con iconos + texto) ──
        Rectangle {
            visible: false
            Layout.preferredWidth: 0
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
    Component {
        id: editOverviewTab
        ColumnLayout {
            spacing: 4
            InspSection {
                key: "edit.speed"
                visible: !!ip.clipData && (ip.kind === "video" || ip.kind === "audio")
                title: qsTr("Velocidad y duración")
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 70; text: qsTr("Velocidad"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    Repeater {
                        model: [0.5, 1, 1.5, 2, 4]
                        delegate: ChoiceChip {
                            required property real modelData
                            text: modelData + "×"
                            current: !!ip.clipData && Math.abs(ip.clipData.speed - modelData) < 0.01
                            onClicked: Studio.setClipSpeed(ip.clipId, modelData)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { Layout.preferredWidth: 70; text: qsTr("Duración"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    Text { Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: ip.clipData ? Studio.timecode(ip.clipData.duration) : "00:00:00:00"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontSmall } }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 70; text: qsTr("Posterize"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    Repeater {
                        model: [{ v: 0, t: qsTr("Auto") }, { v: 12, t: "12 fps" }, { v: 24, t: "24 fps" }]
                        delegate: ChoiceChip {
                            required property var modelData
                            text: modelData.t
                            current: !!ip.clipData && Math.abs((ip.clipData.posterizeFps || 0) - modelData.v) < 0.1
                            onClicked: Studio.setPosterizeFps(ip.clipId, modelData.v)
                        }
                    }
                }
            }
            InspSection {
                key: "edit.reframe"
                title: qsTr("Reencuadre")
                RowLayout {
                    visible: !!ip.clipData && !ip.isText && ip.clipData.kind !== "audio"
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 70; text: qsTr("Modo"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    ChoiceChip {
                        text: qsTr("Ajustar")
                        current: !!ip.clipData && Math.abs(Project.evaluate(ip.clipData.props.scale_x, Studio.position) - 1) < 0.005
                        onClicked: Studio.setFitMode(ip.clipId, 0)
                    }
                    ChoiceChip {
                        text: qsTr("Rellenar")
                        current: !!ip.clipData && Math.abs(Project.evaluate(ip.clipData.props.scale_x, Studio.position) - ip.clipData.fillScale) < 0.005
                        onClicked: Studio.setFitMode(ip.clipId, 1)
                    }
                }
                AlignBar { insp: ip }
                PropertyRow { label: qsTr("Posición X"); clipId: ip.clipId; prop: "pos_x"; pdata: ip.propData("pos_x"); min: -2; max: 2; factor: Studio.frameWidth / 2; unit: " px" }
                PropertyRow { label: qsTr("Posición Y"); clipId: ip.clipId; prop: "pos_y"; pdata: ip.propData("pos_y"); min: -2; max: 2; factor: Studio.frameHeight / 2; unit: " px" }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        PropertyRow { visible: ip.reframeScaleLinked; label: qsTr("Escala"); clipId: ip.clipId; prop: "scale"; pdata: ip.propData("scale"); min: 0; max: 4; factor: 100; stepSize: 1; unit: " %" }
                        PropertyRow { visible: !ip.reframeScaleLinked; label: qsTr("Escala X"); clipId: ip.clipId; prop: "scale_x"; pdata: ip.propData("scale_x"); min: 0; max: 4; factor: 100; stepSize: 1; unit: " %" }
                        PropertyRow { visible: !ip.reframeScaleLinked; label: qsTr("Escala Y"); clipId: ip.clipId; prop: "scale_y"; pdata: ip.propData("scale_y"); min: 0; max: 4; factor: 100; stepSize: 1; unit: " %" }
                    }
                    AbstractButton {
                        id: reframeScaleLinkBtn
                        hoverEnabled: true
                        checkable: true
                        checked: ip.reframeScaleLinked
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: ip.reframeScaleLinked ? 30 : 62
                        Layout.alignment: Qt.AlignVCenter
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: ip.reframeScaleLinked ? qsTr("Desenlazar proporción X/Y") : qsTr("Enlazar proporción X/Y")
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: ip.reframeScaleLinked ? qsTr("Proporción bloqueada (clic para editar X e Y por unidad)")
                                                            : qsTr("Proporción libre (clic para enlazar X e Y)")
                        onClicked: {
                            const next = !ip.reframeScaleLinked
                            ip.reframeScaleLinked = next
                            if (next && ip.clipId > 0) {
                                const sx = Project.evaluate(ip.propData("scale_x"), Studio.position)
                                const sy = Project.evaluate(ip.propData("scale_y"), Studio.position)
                                if (Math.abs(sx - sy) > 0.005) {
                                    if (ip.layerEdit) Studio.setLayerTransform(ip.clipId, "scale", sx)
                                    else Studio.setProperty(ip.clipId, -1, "scale", sx)
                                }
                            }
                        }
                        contentItem: Column {
                            anchors.centerIn: parent
                            spacing: 2
                            IconImage {
                                anchors.horizontalCenter: parent.horizontalCenter
                                source: ip.reframeScaleLinked ? "icons/lock.svg" : "icons/unlock.svg"
                                sourceSize: Qt.size(13, 13)
                                color: ip.reframeScaleLinked ? Theme.accentLight : Theme.text3
                            }
                            Text {
                                visible: !ip.reframeScaleLinked
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: "X·Y"
                                color: Theme.text3
                                font { family: Theme.mono; pixelSize: 9 }
                            }
                        }
                        background: Rectangle {
                            radius: Theme.radiusControl
                            color: ip.reframeScaleLinked ? Theme.accentTint : (reframeScaleLinkBtn.hovered ? Theme.surface2 : Theme.surface1)
                            border.width: reframeScaleLinkBtn.visualFocus ? 2 : 1
                            border.color: reframeScaleLinkBtn.visualFocus || ip.reframeScaleLinked ? Theme.accent : Theme.line
                        }
                    }
                }
                PropertyRow { label: qsTr("Rotación"); clipId: ip.clipId; prop: "rotation"; pdata: ip.propData("rotation"); min: -2 * Math.PI; max: 2 * Math.PI; factor: 180 / Math.PI; unit: " °" }
            }
            InspSection {
                key: "edit.stabilize"
                visible: !!ip.clipData && ip.clipData.kind === "video"
                title: qsTr("Estabilización")
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    TextButton {
                        Layout.fillWidth: true
                        text: Studio.tracking ? qsTr("Analizando %1%").arg(Studio.trackPercent) : qsTr("Estabilizar cámara")
                        enabled: !Studio.tracking
                        onClicked: Studio.stabilizeMotion(ip.clipId, false)
                    }
                    TextButton {
                        Layout.fillWidth: true
                        text: qsTr("Planar")
                        enabled: !Studio.tracking
                        onClicked: Studio.stabilizeMotion(ip.clipId, true)
                    }
                }
            }
            InspSection {
                key: "edit.transitions"
                visible: !!ip.clipData && !!ip.track && !ip.track.isAudio
                title: qsTr("Transiciones")
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 58; text: qsTr("Entrada"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Repeater {
                        model: [{ t: qsTr("No"), v: 0 }, { t: qsTr("Fundido"), v: 1 }, { t: qsTr("Izq."), v: 2 }, { t: qsTr("Zoom"), v: 6 }]
                        delegate: ChoiceChip {
                            required property var modelData
                            text: modelData.t
                            current: !!ip.track && (ip.track.layerIn || 0) === modelData.v
                            onClicked: Studio.setLayerTransition(ip.track.index, true, modelData.v, 0.5)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 58; text: qsTr("Salida"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Repeater {
                        model: [{ t: qsTr("No"), v: 0 }, { t: qsTr("Fundido"), v: 1 }, { t: qsTr("Der."), v: 3 }, { t: qsTr("Zoom"), v: 6 }]
                        delegate: ChoiceChip {
                            required property var modelData
                            text: modelData.t
                            current: !!ip.track && (ip.track.layerOut || 0) === modelData.v
                            onClicked: Studio.setLayerTransition(ip.track.index, false, modelData.v, 0.5)
                        }
                    }
                }
            }
            InspSection {
                key: "edit.props"
                title: qsTr("Propiedades del clip")
                PropertyRow { label: qsTr("Opacidad"); clipId: ip.clipId; prop: "opacity"; pdata: ip.propData("opacity"); min: 0; max: 1; factor: 100; unit: " %" }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text { Layout.preferredWidth: 58; text: qsTr("Fusión"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
                    Repeater {
                        model: [{ t: qsTr("Normal"), v: 0 }, { t: qsTr("Sumar"), v: 1 }, { t: qsTr("Mult."), v: 2 }, { t: qsTr("Pant."), v: 3 }, { t: qsTr("Superp."), v: 6 }]
                        delegate: ChoiceChip {
                            required property var modelData
                            text: modelData.t
                            current: !!ip.clipData && (ip.clipData.blend || 0) === modelData.v
                            onClicked: Studio.setBlendMode(ip.clipId, modelData.v)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: qsTr("Visible en lienzo"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontSmall } }
                    AppSwitch {
                        checked: !!ip.clipData && !ip.clipData.hidden
                        onToggled: Studio.setClipHidden(ip.clipId, !checked)
                        Accessible.name: qsTr("Clip visible")
                    }
                }
            }
        }
    }
    Component {
        id: animOverviewTab
        ColumnLayout {
            spacing: 4
            InspTransformTab { insp: ip; Layout.fillWidth: true }
            InspSection {
                key: "anim.stackfx"
                title: qsTr("Efectos apilados")
                count: ip.clipData && ip.clipData.fx.length > 0 ? String(ip.clipData.fx.length) : ""
                accent: !!ip.clipData && ip.clipData.fx.length > 0
                InspEffectsTab { insp: ip; Layout.fillWidth: true }
            }
            InspTextTab {
                insp: ip
                visible: ip.isText || (!!ip.clipData && ip.clipData.kind === "shape")
                Layout.fillWidth: true
            }
            InspSection {
                key: "anim.quickkeys"
                title: qsTr("Fotogramas clave")
                count: ip.clipData && ip.clipData.keyframes.length > 0 ? String(ip.clipData.keyframes.length) : ""
                accent: !!ip.clipData && ip.clipData.keyframes.length > 0
                GridLayout {
                    Layout.fillWidth: true
                    columns: 4
                    columnSpacing: 4
                    rowSpacing: 4
                    Repeater {
                        model: [[0, qsTr("Lineal")], [2, qsTr("Suave (F9)")], [3, qsTr("Acelerar")], [4, qsTr("Frenar")]]
                        CurveChip {
                            required property var modelData
                            mode: modelData[0]
                            text: modelData[1]
                            current: ip.curve === modelData[0]
                            onClicked: Studio.setKeyInterp(ip.clipId, -1, "*", modelData[0], true)
                        }
                    }
                }
                TextButton {
                    Layout.fillWidth: true
                    text: qsTr("Abrir presets de entrada, continuo y comportamientos…")
                    onClicked: ip.showTab("animation")
                }
            }
        }
    }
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
