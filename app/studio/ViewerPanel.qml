import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Visor contextual: barra de composición superior, escenario (con guías de
// seguridad, tarjeta de curva de easing en Animar, o analizador EQ multibanda
// en Audio), transporte y barra de herramientas contextual por espacio.
Rectangle {
    id: viewer
    property bool zoomTool: false            // la lupa (tecla Z) está activa
    color: Theme.glassBg
    radius: Theme.radiusPanel
    border.width: 0
    clip: true
    property int workspace: 0
    property int selectedClipId: 0
    property int activeMask: 0
    property bool scopesOpen: false
    property bool safeGuides: false
    property bool easingCardOpen: true
    property int easingMode: 2          // 2 = Easy Ease por defecto
    property int eqSubTab: 0            // 0 EQ multibanda · 1 Espectro · 2 Loudness
    property bool orbitMode: false
    property string activeMotionTool: "select"

    signal selectClip(int id)
    signal editTextRequested(int id)
    signal openGraphRequested()
    signal importRequested()
    readonly property bool isEmptyComp: Studio.engineReady && Studio.duration <= 0

    readonly property var selInfo: { Studio.tracks; return selectedClipId > 0 ? Project.find(selectedClipId) : null }
    readonly property var selClip: selInfo ? selInfo.clip : null
    readonly property bool selHasAudio: !!selClip && (selClip.kind === "video" || selClip.kind === "audio" || selClip.kind === "comp")
    readonly property real eqLow: selHasAudio ? Project.evaluate(selClip.props.eq_low, Studio.position) : 0
    readonly property real eqMid: selHasAudio ? Project.evaluate(selClip.props.eq_mid, Studio.position) : 0
    readonly property real eqHigh: selHasAudio ? Project.evaluate(selClip.props.eq_high, Studio.position) : 0

    // Cuando cambia la curva del clip bajo el cabezal, la tarjeta de easing la refleja
    readonly property int detectedCurve: { Studio.position; return selClip ? Project.curveAt(selClip, Studio.position) : -1 }
    onDetectedCurveChanged: if (detectedCurve >= 0) easingMode = detectedCurve

    // Mueve el subtítulo o clip seleccionado Δs segundos
    function nudgeTime(deltaSec) {
        if (!selClip) return
        const nextStart = Math.max(0, selClip.start + deltaSec * 1e6)
        Studio.beginGesture()
        Studio.moveClip(selClip.id, nextStart)
        Studio.endGesture(true)
    }

    // Estima ganancia en dB de la curva paramétrica de 3 bandas a frecuencia normalizada u in [0..1] (20 Hz..20 kHz)
    function eqCurveAt(u, low, mid, high) {
        const wLow = Math.exp(-Math.pow((u - 0.16) / 0.16, 2))
        const wMid = Math.exp(-Math.pow((u - 0.50) / 0.22, 2))
        const wHigh = Math.exp(-Math.pow((u - 0.84) / 0.16, 2))
        return low * wLow + mid * wMid + high * wHigh
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── barra superior del visor (composición / origen / zoom / guías) ──
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
            RowLayout {
                anchors { fill: parent; leftMargin: Theme.s3; rightMargin: Theme.s3 }
                spacing: 6

                Rectangle {
                    implicitHeight: 24
                    implicitWidth: compRow.implicitWidth + 16
                    radius: 5
                    color: "#241c3d"
                    border.color: Theme.accent
                    Row {
                        id: compRow
                        anchors.centerIn: parent
                        spacing: 6
                        Text { text: "▣"; color: "#c9b2ff"; font.pixelSize: 13 }
                        Text {
                            text: Studio.compPath.length > 1
                                  ? qsTr("Precomp: %1").arg(Studio.compPath[Studio.compPath.length - 1].name)
                                  : qsTr("Composición: %1").arg(Studio.projectName)
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: if (Studio.compPath.length > 1) Studio.closeComp(1)
                    }
                }

                Rectangle {
                    visible: !!viewer.selClip
                    implicitHeight: 24
                    implicitWidth: Math.min(200, clipBadgeTxt.implicitWidth + 16)
                    radius: 5
                    color: Theme.surface1
                    border.color: Theme.lineStrong
                    Text {
                        id: clipBadgeTxt
                        anchors.centerIn: parent
                        width: parent.width - 10
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        text: !viewer.selClip ? ""
                            : viewer.workspace === 3 ? qsTr("Audio: %1").arg(viewer.selClip.name)
                            : viewer.workspace === 4 ? qsTr("Subtítulo: %1").arg(viewer.selClip.name)
                            : qsTr("Capa: %1").arg(viewer.selClip.name)
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontMeta }
                    }
                }

                Item { Layout.fillWidth: true }

                ChoiceChip {
                    visible: viewer.workspace === 0 || viewer.workspace === 1
                    Layout.fillWidth: false
                    text: qsTr("Órbita 3D")
                    current: viewer.orbitMode
                    onClicked: {
                        viewer.orbitMode = !viewer.orbitMode
                        if (viewer.orbitMode) Studio.setCameraEnabled(true)
                    }
                    ToolTip.text: qsTr("Órbita de Cámara 3D: arrastra para orbitar · ⇧+arrastra para panear · rueda para acercar/alejar")
                }
                ChoiceChip {
                    visible: viewer.workspace === 0 || viewer.workspace === 1 || viewer.workspace === 4
                    Layout.fillWidth: false
                    text: qsTr("Márgenes")
                    current: viewer.safeGuides || viewer.workspace === 4
                    onClicked: viewer.safeGuides = !viewer.safeGuides
                    ToolTip.text: qsTr("Guías de márgenes de seguridad (título y acción)")
                }
                ChoiceChip {
                    visible: viewer.workspace === 0 || viewer.workspace === 1
                    Layout.fillWidth: false
                    text: qsTr("Controles")
                    current: Studio.showLayerControls
                    onClicked: Studio.setShowLayerControls(!Studio.showLayerControls)
                    ToolTip.text: qsTr("Mostrar u ocultar caja, manijas y ejes de transformación en el visor")
                }
                ChoiceChip {
                    visible: viewer.workspace === 0 || viewer.workspace === 1
                    Layout.fillWidth: false
                    text: qsTr("Transp.")
                    current: Studio.showTransparencyGrid
                    onClicked: Studio.setShowTransparencyGrid(!Studio.showTransparencyGrid)
                    ToolTip.text: qsTr("Cuadrícula de transparencia alfa (After Effects Toggle Transparency Grid)")
                }
                ChoiceChip {
                    visible: viewer.workspace === 2
                    Layout.fillWidth: false
                    text: qsTr("Scopes")
                    current: viewer.scopesOpen
                    onClicked: viewer.scopesOpen = !viewer.scopesOpen
                    ToolTip.text: qsTr("Forma de onda, RGB, vectorscopio e histograma")
                }
                AbstractButton {
                    id: previewResBtn
                    implicitHeight: 22
                    implicitWidth: previewResLbl.implicitWidth + 14
                    hoverEnabled: true
                    onClicked: previewResMenu.open()
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Resolución de previsualización (solo visor; la exportación siempre sale completa)")
                    background: Rectangle {
                        radius: 4
                        color: previewResBtn.hovered ? Theme.surface2 : Theme.surface1
                        border.color: (Studio.composition && Studio.composition.preview > 0) ? Theme.accent : Theme.line
                    }
                    contentItem: Text {
                        id: previewResLbl
                        anchors.centerIn: parent
                        readonly property int pIdx: (Studio.composition && Studio.composition.preview !== undefined) ? Studio.composition.preview : 0
                        readonly property var pTag: ["Auto", "Completa", "1/2", "1/3", "1/4"]
                        text: pTag[Math.max(0, Math.min(4, pIdx))]
                        color: pIdx > 0 ? Theme.accentLight : Theme.text2
                        font { family: Theme.mono; pixelSize: 12; weight: Font.Medium }
                    }
                    Menu {
                        id: previewResMenu
                        y: previewResBtn.height + 4
                        Repeater {
                            model: [qsTr("Auto (≤ 1280)"), qsTr("Completa (Full)"), qsTr("Mitad (Half 1/2)"), qsTr("Tercio (Third 1/3)"), qsTr("Cuarto (Quarter 1/4)")]
                            MenuItem {
                                required property int index
                                required property string modelData
                                text: modelData
                                checkable: true
                                checked: ((Studio.composition && Studio.composition.preview !== undefined) ? Studio.composition.preview : 0) === index
                                onTriggered: Studio.setComposition({ "preview": index })
                            }
                        }
                    }
                }
                Rectangle {
                    // la barra de estado ya dice la resolución: aquí cede el sitio
                    visible: viewer.width >= 900
                    implicitHeight: 22
                    implicitWidth: resTxt.implicitWidth + 12
                    radius: 4
                    color: Theme.surface1
                    border.color: Theme.line
                    Text {
                        id: resTxt
                        anchors.centerIn: parent
                        text: Studio.frameWidth + "×" + Studio.frameHeight
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: 12 }
                    }
                }
            }
        }

        // ── escenario principal (preview o preview + EQ en Audio) ───────────
        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Contenedor izquierdo (ocupa 100% normalmente, o 42% en Audio split view)
            Item {
                id: previewWrap
                anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                width: viewer.workspace === 3 ? Math.max(260, parent.width * 0.42) : parent.width

                // Tablero de transparencia AE bajo el lienzo (solo visible si Transp. está activo)
                Canvas {
                    id: transparencyChecker
                    visible: Studio.showTransparencyGrid && preview.frameRect.width > 0
                    x: preview.x + preview.frameRect.x
                    y: preview.y + preview.frameRect.y
                    width: preview.frameRect.width
                    height: preview.frameRect.height
                    onVisibleChanged: if (visible) requestPaint()
                    onWidthChanged: if (visible) requestPaint()
                    onHeightChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        const cell = 12
                        ctx.fillStyle = "#191c26"
                        ctx.fillRect(0, 0, width, height)
                        ctx.fillStyle = "#252a38"
                        for (let y = 0; y < height; y += cell) {
                            const row = Math.floor(y / cell)
                            for (let x = (row % 2) * cell; x < width; x += cell * 2) {
                                ctx.fillRect(x, y, Math.min(cell, width - x), Math.min(cell, height - y))
                            }
                        }
                    }
                }

                PreviewItem {
                    id: preview
                    anchors { fill: parent; margins: Theme.s4 }
                    clip: true                       // con zoom, el fotograma no se sale del lienzo
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("Vista previa del fotograma %1").arg(Studio.timecode(Studio.position))
                }

                // Borde del lienzo activo
                Rectangle {
                    x: preview.x + preview.frameRect.x - 1
                    y: preview.y + preview.frameRect.y - 1
                    width: preview.frameRect.width + 2
                    height: preview.frameRect.height + 2
                    color: "transparent"
                    border.color: Theme.lineStrong
                    visible: preview.frameRect.width > 0
                }

                // Guías de seguridad (90% acción / 80% título)
                Item {
                    visible: (viewer.safeGuides || viewer.workspace === 4) && preview.frameRect.width > 40
                    x: preview.x + preview.frameRect.x
                    y: preview.y + preview.frameRect.y
                    width: preview.frameRect.width
                    height: preview.frameRect.height
                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width * 0.90; height: parent.height * 0.90
                        color: "transparent"
                        border { width: 1; color: Qt.rgba(1, 1, 1, 0.22) }
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width * 0.80; height: parent.height * 0.80
                        color: "transparent"
                        border { width: 1; color: Qt.rgba(185/255, 160/255, 1, 0.35) }
                    }
                }

                // Estado vacío guiado del Visor (exacto a Referencia 1)
                // Control interactivo de Cámara 3D (Órbita / Paneo / Dolly) + Gizmo de ejes XYZ
                MouseArea {
                    id: orbitArea
                    anchors.fill: parent
                    visible: viewer.orbitMode
                    z: 28
                    acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                    property real lastX: 0
                    property real lastY: 0
                    onPressed: (mouse) => {
                        lastX = mouse.x
                        lastY = mouse.y
                        Studio.beginGesture()
                    }
                    onPositionChanged: (mouse) => {
                        if (!pressed) return
                        const dx = mouse.x - lastX
                        const dy = mouse.y - lastY
                        lastX = mouse.x
                        lastY = mouse.y
                        if (mouse.buttons & Qt.MiddleButton || (mouse.modifiers & Qt.ShiftModifier)) {
                            Studio.panCamera(dx * 1.4, dy * 1.4)
                        } else if (mouse.buttons & Qt.RightButton) {
                            Studio.dollyCamera(dy * 4.0)
                        } else {
                            Studio.orbitCamera(dx * 0.4, -dy * 0.4)
                        }
                    }
                    onReleased: Studio.endGesture(true)
                    onWheel: (wheel) => {
                        Studio.dollyCamera(-wheel.angleDelta.y * 1.2)
                        wheel.accepted = true
                    }
                }
                // Rotación 3D directa sobre el modelo o capa 3D con botón derecho/central (sin salir de Edición)
                MouseArea {
                    id: model3DRotateArea
                    anchors.fill: parent
                    visible: !viewer.orbitMode && !!viewer.selClip && (viewer.selClip.kind === "model3d" || viewer.selClip.is3D)
                    z: 5
                    acceptedButtons: Qt.RightButton | Qt.MiddleButton
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.ArrowCursor
                    property real lastX: 0
                    property real lastY: 0
                    property real baseRx: 0
                    property real baseRy: 0
                    property bool moved: false
                    function curProp(prop, fallback) {
                        const c = viewer.selClip
                        if (!c || !c.props || !c.props[prop]) return fallback
                        return Project.evaluate(c.props[prop], Studio.position)
                    }
                    onPressed: (mouse) => {
                        lastX = mouse.x; lastY = mouse.y; moved = false
                        const isM3d = viewer.selClip && viewer.selClip.kind === "model3d"
                        baseRx = curProp(isM3d ? "m3d_rot_x" : "rot_x", isM3d ? 12 : 0)
                        baseRy = curProp(isM3d ? "m3d_rot_y" : "rot_y", isM3d ? -25 : 0)
                        Studio.beginGesture()
                    }
                    onPositionChanged: (mouse) => {
                        if (!pressed || !viewer.selClip) return
                        const dx = mouse.x - lastX, dy = mouse.y - lastY
                        if (Math.abs(dx) > 1 || Math.abs(dy) > 1) moved = true
                        const isM3d = viewer.selClip.kind === "model3d"
                        baseRy = Math.max(-360, Math.min(360, baseRy + dx * 0.45))
                        baseRx = Math.max(-360, Math.min(360, baseRx + dy * 0.45))
                        lastX = mouse.x; lastY = mouse.y
                        Studio.setProperty(viewer.selClip.id, -1, isM3d ? "m3d_rot_y" : "rot_y", baseRy)
                        Studio.setProperty(viewer.selClip.id, -1, isM3d ? "m3d_rot_x" : "rot_x", baseRx)
                    }
                    onReleased: Studio.endGesture(moved)
                }
                Canvas {
                    id: gizmo3D
                    width: 84; height: 84
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 12
                    z: 29
                    visible: viewer.orbitMode || (!!viewer.selClip && (viewer.selClip.is3D || viewer.selClip.kind === "model3d" || viewer.selClip.kind === "camera" || viewer.selClip.kind === "light"))
                    property var camRef: Studio.composition ? Studio.composition.camera : null
                    property real posTracker: Studio.position
                    onCamRefChanged: requestPaint()
                    onPosTrackerChanged: if (visible) requestPaint()
                    onVisibleChanged: if (visible) requestPaint()
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            // Restablecer vista frontal 3D estilo After Effects
                            Studio.setCameraProperty("pos_x", 0)
                            Studio.setCameraProperty("pos_y", 0)
                            Studio.setCameraProperty("pos_z", -1158)
                            Studio.setCameraProperty("poi_x", 0)
                            Studio.setCameraProperty("poi_y", 0)
                            Studio.setCameraProperty("poi_z", 0)
                        }
                        ToolTip.visible: containsMouse
                        ToolTip.text: qsTr("Clic para restablecer vista frontal de cámara 3D")
                        hoverEnabled: true
                    }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        const cx = width * 0.5, cy = height * 0.5, len = 28
                        ctx.fillStyle = "rgba(11, 14, 23, 0.72)"
                        ctx.beginPath()
                        ctx.arc(cx, cy, 36, 0, Math.PI * 2)
                        ctx.fill()
                        ctx.strokeStyle = "rgba(255, 255, 255, 0.14)"
                        ctx.lineWidth = 1
                        ctx.stroke()
                        // Proyección aproximada de los ejes X/Y/Z según posición de cámara
                        let px = 0, py = 0, pz = -1158
                        if (camRef && camRef.enabled) {
                            px = camRef.pos_x || 0; py = camRef.pos_y || 0; pz = (camRef.pos_z !== undefined ? camRef.pos_z : -1158)
                        }
                        const yaw = Math.atan2(px, -pz)
                        const dist = Math.max(1, Math.hypot(px, py, pz))
                        const pitch = Math.asin(Math.max(-0.98, Math.min(0.98, py / dist)))
                        const cyw = Math.cos(yaw), syw = Math.sin(yaw)
                        const cp = Math.cos(pitch), sp = Math.sin(pitch)
                        function proj(x, y, z) {
                            const x1 = x * cyw + z * syw
                            const z1 = -x * syw + z * cyw
                            const y2 = y * cp - z1 * sp
                            return [cx + x1 * len, cy - y2 * len]
                        }
                        const axes = [
                            { p: proj(1, 0, 0), col: "#ef4444", lbl: "X" },
                            { p: proj(0, 1, 0), col: "#10b981", lbl: "Y" },
                            { p: proj(0, 0, 1), col: "#3b82f6", lbl: "Z" }
                        ]
                        ctx.font = "bold 12px sans-serif"
                        ctx.textAlign = "center"
                        ctx.textBaseline = "middle"
                        for (let i = 0; i < axes.length; ++i) {
                            const a = axes[i]
                            ctx.strokeStyle = a.col
                            ctx.lineWidth = 2
                            ctx.beginPath()
                            ctx.moveTo(cx, cy)
                            ctx.lineTo(a.p[0], a.p[1])
                            ctx.stroke()
                            ctx.fillStyle = a.col
                            ctx.beginPath()
                            ctx.arc(a.p[0], a.p[1], 7, 0, Math.PI * 2)
                            ctx.fill()
                            ctx.fillStyle = "#ffffff"
                            ctx.fillText(a.lbl, a.p[0], a.p[1])
                        }
                    }
                }
                Item {
                    anchors.fill: parent
                    visible: viewer.isEmptyComp
                    z: 22
                    Column {
                        anchors.centerIn: parent
                        spacing: 14
                        IconImage {
                            anchors.horizontalCenter: parent.horizontalCenter
                            source: "icons/film.svg"
                            sourceSize: Qt.size(46, 46)
                            color: Theme.accentLight
                            opacity: 0.78
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: qsTr("Tu composición comienza aquí")
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: 22; weight: Font.Bold }
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: qsTr("Importa medios o crea un título para empezar a editar.")
                            color: Theme.text3
                            font { family: Theme.sans; pixelSize: Theme.fontBase }
                        }
                        Row {
                            anchors.horizontalCenter: parent.horizontalCenter
                            spacing: 12
                            AbstractButton {
                                id: emptyImportBtn
                                implicitHeight: 38
                                leftPadding: 18; rightPadding: 18
                                hoverEnabled: true
                                onClicked: viewer.importRequested()
                                contentItem: Row {
                                    spacing: 7
                                    IconImage { anchors.verticalCenter: parent.verticalCenter; source: "icons/import.svg"; sourceSize: Qt.size(15, 15); color: Theme.ink }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Importar medios"); color: Theme.ink; font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold } }
                                }
                                background: Rectangle { radius: Theme.radiusButton; color: emptyImportBtn.hovered ? "#48f0b4" : Theme.interactive }
                            }
                            AbstractButton {
                                id: emptyTitleBtn
                                implicitHeight: 38
                                leftPadding: 18; rightPadding: 18
                                hoverEnabled: true
                                onClicked: Studio.addText()
                                contentItem: Row {
                                    spacing: 7
                                    IconImage { anchors.verticalCenter: parent.verticalCenter; source: "icons/text.svg"; sourceSize: Qt.size(15, 15); color: Theme.accentLight }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Crear título"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold } }
                                }
                                background: Rectangle { radius: Theme.radiusButton; color: emptyTitleBtn.hovered ? Theme.glassAccentBg : Theme.glassBgSoft; border.color: Theme.accent }
                            }
                        }
                    }
                }

                Rectangle {
                    anchors.centerIn: parent
                    visible: !Studio.engineReady && !Studio.error
                    width: busyText.implicitWidth + 32
                    height: 36
                    radius: Theme.radiusButton
                    color: Theme.surface2
                    border.color: Theme.lineStrong
                    Text {
                        id: busyText
                        anchors.centerIn: parent
                        text: qsTr("Iniciando Vulkan…")
                        color: Theme.text2
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                    }
                }
            }

            // ── panel derecho dividido en AUDIO: EQ multibanda + L/R Meter ──
            Rectangle {
                visible: viewer.workspace === 3
                z: 15
                anchors { left: previewWrap.right; right: parent.right; top: parent.top; bottom: parent.bottom }
                color: Theme.surface0
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    onPressed: (m) => m.accepted = true
                    onWheel: (w) => w.accepted = true
                }
                Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

                ColumnLayout {
                    anchors { fill: parent; margins: Theme.s3 }
                    spacing: Theme.s2

                    // Cabecera subpestañas del analizador + preset EQ
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Repeater {
                            model: [qsTr("EQ multibanda"), qsTr("Espectro"), qsTr("Loudness")]
                            delegate: AbstractButton {
                                required property string modelData
                                required property int index
                                readonly property bool cur: viewer.eqSubTab === index
                                implicitHeight: 26
                                leftPadding: 10; rightPadding: 10
                                onClicked: viewer.eqSubTab = index
                                contentItem: Text { text: modelData; color: cur ? Theme.text1 : Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: cur ? Font.Bold : Font.Normal } }
                                background: Rectangle { radius: 5; color: cur ? "#241c3d" : Theme.surface1; border.color: cur ? Theme.accent : Theme.line }
                            }
                        }
                        Item { Layout.fillWidth: true }
                        ComboBox {
                            id: eqPresetBox
                            implicitHeight: 26
                            implicitWidth: 148
                            model: [qsTr("Ajuste: Voz comercial"), qsTr("Claridad de voz"), qsTr("Refuerzo graves"), qsTr("Plano (0 dB)")]
                            font { family: Theme.sans; pixelSize: 12 }
                            onActivated: (i) => {
                                if (!viewer.selHasAudio) return
                                const p = [[2.5, 3.0, 2.0], [-2.0, 4.0, 3.0], [5.0, -1.0, 1.5], [0, 0, 0]][i]
                                Studio.beginGesture()
                                Studio.setProperty(viewer.selectedClipId, -1, "eq_low", p[0])
                                Studio.setProperty(viewer.selectedClipId, -1, "eq_mid", p[1])
                                Studio.setProperty(viewer.selectedClipId, -1, "eq_high", p[2])
                                Studio.endGesture(true)
                            }
                        }
                    }

                    // Gráfica EQ interactiva + medidor estéreo L / R
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: Theme.s2

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            radius: Theme.radiusControl
                            color: Theme.ink
                            border.color: Theme.line

                            Canvas {
                                id: eqCv
                                anchors { fill: parent; margins: 10 }
                                property real lo: viewer.eqLow
                                property real mi: viewer.eqMid
                                property real hi: viewer.eqHigh
                                property int sub: viewer.eqSubTab
                                property double pos: Studio.position
                                onLoChanged: requestPaint()
                                onMiChanged: requestPaint()
                                onHiChanged: requestPaint()
                                onSubChanged: requestPaint()
                                onPosChanged: if (Studio.playing || sub === 1) requestPaint()
                                onWidthChanged: requestPaint()
                                onHeightChanged: requestPaint()
                                onPaint: {
                                    const g = getContext("2d"); g.reset()
                                    if (width <= 10 || height <= 10) return
                                    // Cuadrícula dB (-15..+15) y frecuencias
                                    g.strokeStyle = "rgba(255,255,255,0.06)"; g.lineWidth = 1
                                    for (let r = 0; r <= 4; ++r) {
                                        const y = r * height / 4
                                        g.beginPath(); g.moveTo(0, y); g.lineTo(width, y); g.stroke()
                                    }
                                    for (let c = 1; c < 6; ++c) {
                                        const x = c * width / 6
                                        g.beginPath(); g.moveTo(x, 0); g.lineTo(x, height); g.stroke()
                                    }
                                    // Línea 0 dB
                                    g.strokeStyle = "rgba(255,255,255,0.16)"
                                    g.beginPath(); g.moveTo(0, height / 2); g.lineTo(width, height / 2); g.stroke()

                                    // Relleno espectral estilizado cuando hay audio
                                    if (viewer.selHasAudio) {
                                        g.beginPath()
                                        g.moveTo(0, height)
                                        const phase = (Studio.position / 1e6) * 4.0
                                        for (let i = 0; i <= 60; ++i) {
                                            const u = i / 60
                                            const db = viewer.eqCurveAt(u, eqCv.lo, eqCv.mi, eqCv.hi)
                                            const env = 0.25 + 0.55 * Math.sin(u * 3.14159) + 0.12 * Math.sin(u * 19 + phase)
                                            const yBase = height * (1 - Math.max(0.08, Math.min(0.95, env))) - db * 2.2
                                            g.lineTo(u * width, Math.max(4, Math.min(height, yBase)))
                                        }
                                        g.lineTo(width, height); g.closePath()
                                        g.fillStyle = "rgba(52, 229, 160, 0.16)"; g.fill()
                                    }

                                    // Curva paramétrica principal (3 bandas combinadas)
                                    g.beginPath()
                                    const N = 80
                                    for (let i = 0; i <= N; ++i) {
                                        const u = i / N
                                        const db = Math.max(-15, Math.min(15, viewer.eqCurveAt(u, eqCv.lo, eqCv.mi, eqCv.hi)))
                                        const x = u * width
                                        const y = (0.5 - db / 30.0) * height
                                        if (i === 0) g.moveTo(x, y); else g.lineTo(x, y)
                                    }
                                    g.strokeStyle = "#b9a0ff"; g.lineWidth = 2.5; g.stroke()
                                }
                            }

                            // 3 Nodos arrastrables: Graves (u=0.16), Medios (u=0.50), Agudos (u=0.84)
                            Repeater {
                                model: [
                                    { u: 0.16, prop: "eq_low",  label: qsTr("Graves"), val: viewer.eqLow },
                                    { u: 0.50, prop: "eq_mid",  label: qsTr("Medios"), val: viewer.eqMid },
                                    { u: 0.84, prop: "eq_high", label: qsTr("Agudos"), val: viewer.eqHigh }
                                ]
                                delegate: Rectangle {
                                    required property var modelData
                                    visible: viewer.selHasAudio
                                    readonly property real px: 10 + modelData.u * Math.max(10, eqCv.width)
                                    readonly property real py: 10 + (0.5 - Math.max(-15, Math.min(15, modelData.val)) / 30.0) * Math.max(10, eqCv.height)
                                    x: px - 7; y: py - 7
                                    width: 14; height: 14; radius: 7
                                    color: eqNodeMa.containsMouse || eqNodeMa.pressed ? Theme.interactive : "#b9a0ff"
                                    border { width: 2; color: Theme.ink }
                                    MouseArea {
                                        id: eqNodeMa
                                        anchors.fill: parent
                                        anchors.margins: -6
                                        hoverEnabled: true
                                        cursorShape: Qt.SizeVerCursor
                                        onPressed: Studio.beginGesture()
                                        onPositionChanged: (m) => {
                                            if (!pressed || eqCv.height <= 0) return
                                            const pt = mapToItem(eqCv, m.x, m.y)
                                            const norm = Math.max(0, Math.min(1, pt.y / eqCv.height))
                                            const db = Math.round(((0.5 - norm) * 30.0) * 10) / 10
                                            Studio.setProperty(viewer.selectedClipId, -1, modelData.prop, Math.max(-15, Math.min(15, db)))
                                        }
                                        onReleased: Studio.endGesture(true)
                                    }
                                    ToolTip.visible: eqNodeMa.containsMouse
                                    ToolTip.text: modelData.label + ": " + (modelData.val >= 0 ? "+" : "") + modelData.val.toFixed(1) + " dB"
                                }
                            }

                            // Etiquetas de frecuencia al pie
                            RowLayout {
                                anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 8 }
                                Repeater {
                                    model: ["20 Hz", "80 Hz", "250 Hz", "1 kHz", "4 kHz", "10 kHz", "20 kHz"]
                                    delegate: Text { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: modelData; color: Theme.text4; font { family: Theme.mono; pixelSize: 12 } }
                                }
                            }
                        }

                        // Medidor estéreo L / R en dB / LUFS
                        Rectangle {
                            Layout.preferredWidth: 54
                            Layout.fillHeight: true
                            radius: Theme.radiusControl
                            color: Theme.ink
                            border.color: Theme.line
                            readonly property real normLevel: isNaN(Studio.loudnessLufs)
                                ? 0.0 : Math.max(0, Math.min(1, (Studio.loudnessLufs + 60) / 60))
                            ColumnLayout {
                                anchors { fill: parent; margins: 6 }
                                spacing: 4
                                Row {
                                    Layout.alignment: Qt.AlignHCenter
                                    spacing: 10
                                    Text { text: "L"; color: Theme.text3; font { family: Theme.mono; pixelSize: 12; weight: Font.Bold } }
                                    Text { text: "R"; color: Theme.text3; font { family: Theme.mono; pixelSize: 12; weight: Font.Bold } }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    spacing: 6
                                    Repeater {
                                        model: [0, 1]
                                        delegate: Rectangle {
                                            required property int index
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            radius: 3
                                            color: Theme.surface2
                                            clip: true
                                            Rectangle {
                                                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                                                height: parent.height * Math.max(0.02, Math.min(1, parent.parent.parent.normLevel * (index === 0 ? 1.0 : 0.96)))
                                                gradient: Gradient {
                                                    GradientStop { position: 0.0; color: "#ff5a6e" }
                                                    GradientStop { position: 0.25; color: "#ffb547" }
                                                    GradientStop { position: 1.0; color: Theme.interactive }
                                                }
                                            }
                                        }
                                    }
                                }
                                Text {
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    text: isNaN(Studio.loudnessLufs) ? "-∞" : Studio.loudnessLufs.toFixed(0)
                                    color: Theme.text2
                                    font { family: Theme.mono; pixelSize: 12 }
                                }
                            }
                        }
                    }

                    // Tarjetas inferiores por banda
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: [
                                { idx: 1, kind: qsTr("Graves (Shelf)"), freq: "80 Hz", val: viewer.eqLow, prop: "eq_low" },
                                { idx: 2, kind: qsTr("Medios (Camp.)"), freq: "1,0 kHz", val: viewer.eqMid, prop: "eq_mid" },
                                { idx: 3, kind: qsTr("Agudos (Shelf)"), freq: "10 kHz", val: viewer.eqHigh, prop: "eq_high" }
                            ]
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.preferredHeight: 46
                                radius: 5
                                color: Theme.surface1
                                border.color: Math.abs(modelData.val) > 0.05 ? Theme.accent : Theme.line
                                ColumnLayout {
                                    anchors { fill: parent; margins: 6 }
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: modelData.idx + " · " + modelData.kind; elide: Text.ElideRight; color: Theme.text2; font { family: Theme.sans; pixelSize: 12; weight: Font.DemiBold } }
                                    RowLayout {
                                        Text { Layout.fillWidth: true; text: modelData.freq; elide: Text.ElideRight; color: Theme.text3; font { family: Theme.mono; pixelSize: 12 } }
                                        Text {
                                            text: (modelData.val >= 0 ? "+" : "") + modelData.val.toFixed(1) + " dB"
                                            color: Math.abs(modelData.val) > 0.05 ? "#c9b2ff" : Theme.text1
                                            font { family: Theme.mono; pixelSize: 13; weight: Font.Bold }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ── Lupa (tecla Z) ──────────────────────────────────────────────
            // Clic acerca, ⌥clic aleja, arrastrar mueve el encuadre, doble clic
            // ajusta y la rueda acerca o aleja bajo el cursor. El zoom vive en
            // PreviewItem: manijas, guías y tablero salen de su frameRect.
            MouseArea {
                id: zoomArea
                visible: viewer.zoomTool
                z: 40
                x: previewWrap.x + preview.x
                y: previewWrap.y + preview.y
                width: preview.width
                height: preview.height
                cursorShape: pressed && moved ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                property point last: Qt.point(0, 0)
                property bool moved: false
                onPressed: (m) => { last = Qt.point(m.x, m.y); moved = false }
                onPositionChanged: (m) => {
                    if (!pressed) return
                    if (!moved && Math.abs(m.x - last.x) + Math.abs(m.y - last.y) < 4) return
                    moved = true
                    preview.panBy(Qt.point(m.x - last.x, m.y - last.y))
                    last = Qt.point(m.x, m.y)
                }
                onReleased: (m) => { if (!moved) preview.zoomAt((m.modifiers & Qt.AltModifier) ? 0.5 : 2.0, Qt.point(m.x, m.y)) }
                onDoubleClicked: preview.resetView()
                onWheel: (w) => { preview.zoomAt(w.angleDelta.y > 0 ? 1.25 : 0.8, Qt.point(w.x, w.y)); w.accepted = true }
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Lupa del visor")
            }
            Rectangle {
                visible: viewer.zoomTool || preview.viewZoom > 1.001
                z: 41
                anchors { left: parent.left; top: parent.top; margins: Theme.s3 }
                width: zoomBadge.implicitWidth + 20
                height: 24
                radius: 6
                color: Theme.surface2
                border { width: 1; color: viewer.zoomTool ? Theme.interactive : Theme.lineStrong }
                Text {
                    id: zoomBadge
                    anchors.centerIn: parent
                    text: viewer.zoomTool
                          ? qsTr("Lupa · %1 %  ·  clic +  ·  ⌥clic −  ·  doble clic ajusta").arg(Math.round(preview.viewZoom * 100))
                          : qsTr("Zoom %1 %  ·  clic para ajustar").arg(Math.round(preview.viewZoom * 100))
                    color: Theme.text1
                    font { family: Theme.mono; pixelSize: Theme.fontSmall }
                }
                MouseArea { anchors.fill: parent; enabled: !viewer.zoomTool; onClicked: preview.resetView() }
            }

            ScopesPanel {
                visible: viewer.scopesOpen
                z: 20
                anchors { right: parent.right; top: parent.top; margins: Theme.s3 }
            }

            // Herramienta Pluma vectorial (crear figuras Bézier, máscaras y shaders en el visor)
            ShapePenOverlay {
                anchors.fill: parent
                z: 8
                active: viewer.activeMotionTool === "pen"
                clipId: viewer.selectedClipId
                frame: Qt.rect(previewWrap.x + preview.x + preview.frameRect.x,
                               previewWrap.y + preview.y + preview.frameRect.y,
                               preview.frameRect.width, preview.frameRect.height)
                onFinished: viewer.activeMotionTool = "select"
            }

            // Manijas de transformación (mapeadas sobre previewWrap)
            TransformOverlay {
                anchors.fill: parent
                z: 4
                clipId: {
                    const sel = viewer.selectedClipId
                    if (!Studio.layerMode || !(sel > 0)) return sel
                    const f = Project.find(sel)
                    if (!f) return sel
                    const enCabeza = Project.clipAt(f.track.index, Studio.position)
                    return enCabeza ? enCabeza.id : sel
                }
                frame: Qt.rect(previewWrap.x + preview.x + preview.frameRect.x,
                               previewWrap.y + preview.y + preview.frameRect.y,
                               preview.frameRect.width, preview.frameRect.height)
                maskIndex: viewer.activeMask
                visible: Studio.engineReady && Studio.showLayerControls
                onSelectRequested: (id) => viewer.selectClip(id)
                onEditTextRequested: (id) => viewer.editTextRequested(id)
                onEmptyClicked: viewer.selectClip(0)
            }

            // Herramienta de seguimiento (mantiene objectName: "trackerOverlay" intacto)
            TrackerOverlay {
                id: trackerOverlay
                objectName: "trackerOverlay"
                anchors.fill: parent
                frame: Qt.rect(previewWrap.x + preview.x + preview.frameRect.x,
                               previewWrap.y + preview.y + preview.frameRect.y,
                               preview.frameRect.width, preview.frameRect.height)
                visible: Studio.showLayerControls || TrackerState.mode
                z: 6
            }

            // Tarjeta flotante "Curva de easing" en Animar (workspace === 1):
            // vive sobre los overlays del lienzo (z: 25) y bloquea clics pasantes.
            Rectangle {
                id: easingCard
                visible: viewer.workspace === 1 && viewer.easingCardOpen && preview.frameRect.width > 240
                z: 25
                anchors { right: previewWrap.right; bottom: previewWrap.bottom; rightMargin: Theme.s4; bottomMargin: Theme.s4 }
                width: 268
                height: 174
                radius: Theme.radiusButton
                color: Qt.rgba(11/255, 14/255, 23/255, 0.96)
                border.color: Theme.lineStrong

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    onPressed: (m) => m.accepted = true
                    onWheel: (w) => w.accepted = true
                }

                ColumnLayout {
                    anchors { fill: parent; margins: 12 }
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Curva de easing")
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                        }
                        AbstractButton {
                            id: closeEaseBtn
                            width: 18; height: 18
                            hoverEnabled: true
                            onClicked: viewer.easingCardOpen = false
                            contentItem: Text { text: "✕"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: Theme.text3; font.pixelSize: 12 }
                            background: Rectangle { radius: 4; color: closeEaseBtn.hovered ? Theme.surface3 : "transparent" }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 8
                        // Gráfica real con Studio.easeCurve
                        Rectangle {
                            Layout.preferredWidth: 102
                            Layout.fillHeight: true
                            radius: 5
                            color: Theme.ink
                            border.color: Theme.line
                            Canvas {
                                id: easeCv
                                anchors { fill: parent; margins: 6 }
                                property int m: viewer.easingMode
                                onMChanged: requestPaint()
                                onPaint: {
                                    const g = getContext("2d"); g.reset()
                                    g.strokeStyle = "rgba(255,255,255,0.08)"; g.lineWidth = 1
                                    g.beginPath()
                                    g.moveTo(0, height / 2); g.lineTo(width, height / 2)
                                    g.moveTo(width / 2, 0); g.lineTo(width / 2, height)
                                    g.stroke()
                                    g.beginPath()
                                    const N = 40
                                    for (let i = 0; i <= N; ++i) {
                                        const f = i / N
                                        const v = Studio.easeCurve(viewer.easingMode, f)
                                        const x = f * width
                                        const y = (1 - Math.max(-0.15, Math.min(1.15, v))) * height
                                        if (i === 0) g.moveTo(x, y); else g.lineTo(x, y)
                                    }
                                    g.strokeStyle = "#b9a0ff"; g.lineWidth = 2; g.stroke()
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 4
                            Text {
                                Layout.fillWidth: true
                                text: [qsTr("Lineal"), qsTr("Mantener"), qsTr("Easy Ease"), qsTr("Acelerar"),
                                       qsTr("Frenar"), qsTr("Pasarse"), qsTr("Muelle"), qsTr("Rebote")][viewer.easingMode] || qsTr("Suave")
                                elide: Text.ElideRight
                                color: Theme.accentLight
                                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
                            }
                            Text {
                                text: viewer.selClip ? qsTr("Clip: %1").arg(viewer.selClip.name) : qsTr("Sin clip")
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                color: Theme.text3
                                font { family: Theme.sans; pixelSize: 12 }
                            }
                            Item { Layout.fillHeight: true }
                            GridLayout {
                                Layout.fillWidth: true
                                columns: 2
                                columnSpacing: 4
                                rowSpacing: 4
                                Repeater {
                                    model: [[2, qsTr("Suave")], [0, qsTr("Lineal")], [3, qsTr("Acelerar")], [4, qsTr("Frenar")]]
                                    delegate: AbstractButton {
                                        required property var modelData
                                        readonly property bool act: viewer.easingMode === modelData[0]
                                        Layout.fillWidth: true
                                        implicitHeight: 26
                                        onClicked: {
                                            viewer.easingMode = modelData[0]
                                            if (viewer.selectedClipId > 0)
                                                Studio.setKeyInterp(viewer.selectedClipId, -1, "*", modelData[0], true)
                                        }
                                        contentItem: Text { text: modelData[1]; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: act ? Theme.text1 : Theme.text3; font { family: Theme.sans; pixelSize: 12; weight: act ? Font.Bold : Font.Normal } }
                                        background: Rectangle { radius: 4; color: act ? Theme.accentTint : Theme.surface2; border.color: act ? Theme.accent : Theme.line }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ── barra de transporte ──────────────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 42
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

            RowLayout {
                anchors { fill: parent; leftMargin: Theme.s4; rightMargin: Theme.s4 }
                spacing: Theme.s1

                Row {
                    Layout.preferredWidth: 210
                    spacing: 6
                    Accessible.role: Accessible.StaticText
                    Accessible.name: qsTr("Posición %1 de %2").arg(Studio.timecode(Studio.position)).arg(Studio.timecode(Studio.duration))
                    Text {
                        text: Studio.timecode(Studio.position)
                        color: Theme.interactive
                        font { family: Theme.mono; pixelSize: Theme.fontSmall; weight: Font.Bold }
                    }
                    Text {
                        text: "/  " + Studio.timecode(Studio.duration)
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: Theme.fontSmall }
                    }
                }
                Item { Layout.fillWidth: true }
                IconButton { name: "skip-start"; tip: qsTr("Ir al inicio (Inicio)"); onClicked: Studio.seek(0) }
                IconButton { name: "frame-prev"; tip: qsTr("Fotograma anterior (←)"); onClicked: Studio.stepFrames(-1) }
                IconButton {
                    id: playBtn
                    name: Studio.playing ? "pause" : "play"
                    tip: Studio.playing ? qsTr("Pausa (Espacio)") : qsTr("Reproducir (Espacio)")
                    size: 40
                    tint: Theme.ink
                    icon.color: Theme.ink
                    icon.width: 18
                    icon.height: 18
                    enabled: Studio.engineReady
                    onClicked: Studio.togglePlay()
                    background: Rectangle {
                        radius: 20
                        color: playBtn.down ? "#2bc98b" : (playBtn.hovered ? "#55ebb2" : Theme.interactive)
                        border.width: playBtn.visualFocus ? 2 : 0
                        border.color: Theme.text1
                    }
                }
                IconButton { name: "frame-next"; tip: qsTr("Fotograma siguiente (→)"); onClicked: Studio.stepFrames(1) }
                IconButton { name: "skip-end"; tip: qsTr("Ir al final (Fin)"); onClicked: Studio.seek(Studio.duration - 1) }
                Item { Layout.fillWidth: true }
                RowLayout {
                    spacing: 8
                    ChoiceChip {
                        visible: viewer.workspace === 0
                        iconName: "shape"
                        text: qsTr("Pluma")
                        current: viewer.activeMotionTool === "pen"
                        Layout.fillWidth: false
                        implicitHeight: 26
                        ToolTip.text: qsTr("Pluma Bézier: dibujar figuras, máscaras y shaders")
                        onClicked: viewer.activeMotionTool = viewer.activeMotionTool === "pen" ? "select" : "pen"
                    }
                    Text {
                        text: qsTr("%1 ms").arg(Studio.renderMs.toFixed(1))
                        color: Studio.renderMs > 1000 / Math.max(1, Studio.fps) ? Theme.snap : Theme.text3
                        font { family: Theme.mono; pixelSize: Theme.fontMeta }
                    }
                }
            }
        }

        // ── barra de herramientas contextual (solo en Animar / Color / Audio / Subtítulos; en Editar el visor queda limpio como en las referencias) ──
        Rectangle {
            visible: viewer.workspace !== 0
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(38, [editBar, motionBar, colorBar, audioBar, subsBar][viewer.workspace].implicitHeight + 10)
            color: Theme.glassBgSoft
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

            // 0: EDITAR — barra NLE In/Out/Recorte
            Flow {
                id: editBar
                visible: viewer.workspace === 0
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: Theme.s3; rightMargin: Theme.s3; topMargin: 5 }
                spacing: 6
                Text { text: "In " + Studio.timecode(Studio.workStart); color: Theme.text3; font { family: Theme.mono; pixelSize: 12 } height: 26; verticalAlignment: Text.AlignVCenter }
                Text { text: "Out " + Studio.timecode(Studio.workEnd > 0 ? Studio.workEnd : Studio.duration); color: Theme.text3; font { family: Theme.mono; pixelSize: 12 } height: 26; verticalAlignment: Text.AlignVCenter }
                Text { text: "Dur " + Studio.timecode(Math.max(0, (Studio.workEnd > 0 ? Studio.workEnd : Studio.duration) - Studio.workStart)); color: "#b9a0ff"; font { family: Theme.mono; pixelSize: 12 } height: 26; verticalAlignment: Text.AlignVCenter }
                ChoiceChip { text: qsTr("In"); current: false; Layout.fillWidth: false; onClicked: Studio.setWorkArea(Studio.position, Studio.workEnd > Studio.position ? Studio.workEnd : Studio.duration); ToolTip.text: qsTr("Marcar inicio de área de trabajo (In)") }
                ChoiceChip { text: qsTr("Out"); current: false; Layout.fillWidth: false; onClicked: Studio.setWorkArea(Studio.workStart, Studio.position); ToolTip.text: qsTr("Marcar fin de área de trabajo (Out)") }
                Item { Layout.fillWidth: true }
                ChoiceChip { iconName: "split"; text: qsTr("Dividir"); current: false; Layout.fillWidth: false; onClicked: Studio.split(viewer.selectedClipId); ToolTip.text: qsTr("Dividir clip en el cabezal (⌘K)") }
                ChoiceChip { iconName: "shape"; text: qsTr("Pluma"); current: viewer.activeMotionTool === "pen"; Layout.fillWidth: false; onClicked: viewer.activeMotionTool = viewer.activeMotionTool === "pen" ? "select" : "pen"; ToolTip.text: qsTr("Pluma Bézier: dibujar figuras, máscaras y shaders") }
                ChoiceChip { iconName: "cut"; text: qsTr("Recortar In"); current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; ToolTip.text: qsTr("Recortar entrada del clip hasta el cabezal (Q)"); onClicked: { Studio.beginGesture(); Studio.trimClip(viewer.selectedClipId, true, Studio.position); Studio.endGesture(true) } }
                ChoiceChip { iconName: "cut"; text: qsTr("Recortar Out"); current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; ToolTip.text: qsTr("Recortar salida del clip desde el cabezal (W)"); onClicked: { Studio.beginGesture(); Studio.trimClip(viewer.selectedClipId, false, Studio.position); Studio.endGesture(true) } }
            }

            // 1: ANIMAR — herramientas de moción, máscaras, tracking y curvas
            Flow {
                id: motionBar
                visible: viewer.workspace === 1
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: Theme.s3; rightMargin: Theme.s3; topMargin: 5 }
                spacing: 6
                IconButton { name: "select"; size: 28; tip: qsTr("Selección (V)"); checked: viewer.activeMotionTool === "select"; onClicked: viewer.activeMotionTool = "select" }
                IconButton { name: "move"; size: 28; tip: qsTr("Transformar posición"); checked: viewer.activeMotionTool === "move"; onClicked: viewer.activeMotionTool = "move" }
                IconButton { name: "text"; size: 28; tip: qsTr("Añadir título en el cabezal (T)"); onClicked: Studio.addText() }
                IconButton { name: "shape"; size: 28; tip: qsTr("Añadir forma rectángulo en el cabezal"); onClicked: Studio.addShape({ type: "rect", style: { w: 0.4, h: 0.25 } }) }
                ChoiceChip { iconName: "shape"; text: qsTr("Pluma"); current: viewer.activeMotionTool === "pen"; Layout.fillWidth: false; onClicked: viewer.activeMotionTool = viewer.activeMotionTool === "pen" ? "select" : "pen"; ToolTip.text: qsTr("Pluma Bézier: figuras, máscaras y shaders") }
                ChoiceChip { iconName: "camera"; text: qsTr("Cámara 3D"); current: !!(Studio.composition && Studio.composition.camera && Studio.composition.camera.enabled); Layout.fillWidth: false; ToolTip.text: qsTr("Añadir capa de Cámara 3D estilo After Effects"); onClicked: { Studio.addCamera({}); WorkspaceLayout.focusPanel("3d", "right") } }
                ChoiceChip { iconName: "sparkle"; text: qsTr("Luz 3D"); current: !!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled); Layout.fillWidth: false; ToolTip.text: qsTr("Activar / configurar Luz 3D de la composición"); onClicked: { Studio.setLightEnabled(!(Studio.composition && Studio.composition.light && Studio.composition.light.enabled)); WorkspaceLayout.focusPanel("3d", "right") } }
                Item { Layout.fillWidth: true }
                ChoiceChip { iconName: "layers"; text: qsTr("Capas"); current: Studio.layerMode; Layout.fillWidth: false; onClicked: Studio.setLayerMode(!Studio.layerMode); ToolTip.text: qsTr("Alternar vista de Capas estilo After Effects") }
                ChoiceChip { iconName: "mask"; text: qsTr("Máscara"); current: TrackerState.mode === false && viewer.activeMask >= 0 && !!viewer.selClip && (viewer.selClip.masks || []).length > 0; Layout.fillWidth: false; onClicked: if (viewer.selectedClipId > 0) Studio.addMask(viewer.selectedClipId); ToolTip.text: qsTr("Añadir máscara al clip seleccionado") }
                ChoiceChip { iconName: "target"; text: qsTr("Tracking"); current: TrackerState.mode; Layout.fillWidth: false; ToolTip.text: qsTr("Seguir movimiento de un punto en el video"); onClicked: { if (TrackerState.mode) TrackerState.end(); else if (viewer.selectedClipId > 0) { TrackerState.begin(); TrackerState.clipId = viewer.selectedClipId; TrackerState.cw = Studio.frameWidth; TrackerState.ch = Studio.frameHeight } } }
                ChoiceChip { iconName: "anim"; text: qsTr("Easing"); current: viewer.easingCardOpen; Layout.fillWidth: false; onClicked: viewer.easingCardOpen = !viewer.easingCardOpen; ToolTip.text: qsTr("Suavizado rápido de fotogramas clave") }
                ChoiceChip { iconName: "keyframe"; text: qsTr("Curvas"); current: false; Layout.fillWidth: false; onClicked: viewer.openGraphRequested(); ToolTip.text: qsTr("Abrir Editor de Gráficas de Animación") }
            }

            // 2: COLOR — utilidades rápidas de etalonaje
            Flow {
                id: colorBar
                visible: viewer.workspace === 2
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: Theme.s3; rightMargin: Theme.s3; topMargin: 5 }
                spacing: 6
                ChoiceChip { text: qsTr("+ Pila de color (Ruedas + Curvas + LUT)"); current: false; Layout.fillWidth: false; onClicked: Studio.ensureColorGrade(viewer.selectedClipId) }
                ChoiceChip { text: qsTr("RGBA16F HDR"); current: Studio.floatWorkspace; Layout.fillWidth: false; onClicked: Studio.setFloatWorkspace(!Studio.floatWorkspace) }
                Item { Layout.fillWidth: true }
                ChoiceChip { text: qsTr("Teal y naranja"); current: false; Layout.fillWidth: false; onClicked: Studio.addEffect(viewer.selectedClipId, "look_teal_orange") }
                ChoiceChip { text: qsTr("Cinemático"); current: false; Layout.fillWidth: false; onClicked: Studio.addEffect(viewer.selectedClipId, "cinematic") }
                ChoiceChip { text: qsTr("Scopes"); current: viewer.scopesOpen; Layout.fillWidth: false; onClicked: viewer.scopesOpen = !viewer.scopesOpen }
            }

            // 3: AUDIO — presets de sonoridad, ducking y limpieza
            Flow {
                id: audioBar
                visible: viewer.workspace === 3
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: Theme.s3; rightMargin: Theme.s3; topMargin: 5 }
                spacing: 6
                Text { text: qsTr("Objetivo:"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } height: 26; verticalAlignment: Text.AlignVCenter }
                Repeater {
                    model: [{ t: qsTr("Redes −14"), v: -14 }, { t: qsTr("Música −16"), v: -16 }, { t: qsTr("Cine −20"), v: -20 }, { t: qsTr("Podcast −23"), v: -23 }]
                    delegate: ChoiceChip { required property var modelData; Layout.fillWidth: false; text: modelData.t; current: Math.abs(Studio.loudnessTarget - modelData.v) < 0.1; onClicked: Studio.loudnessTarget = modelData.v }
                }
                Item { Layout.fillWidth: true }
                ChoiceChip { text: qsTr("Ducking automático"); current: Studio.ducking; Layout.fillWidth: false; onClicked: Studio.setDucking(!Studio.ducking, Studio.duckingAmount) }
                ChoiceChip { text: qsTr("Normalizar 100%"); current: false; Layout.fillWidth: false; enabled: viewer.selHasAudio; onClicked: Studio.setProperty(viewer.selectedClipId, -1, "volume", 1.0) }
                ChoiceChip { text: qsTr("Quitar silencios"); current: false; Layout.fillWidth: false; enabled: viewer.selHasAudio; onClicked: Studio.removeSilences(viewer.selectedClipId, 0.35, 0.12) }
            }

            // 4: SUBTÍTULOS — dividir, nuevo, eliminar y ajustar tiempo ±0.1s / ±1.0s
            Flow {
                id: subsBar
                visible: viewer.workspace === 4
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: Theme.s3; rightMargin: Theme.s3; topMargin: 5 }
                spacing: 6
                ChoiceChip { iconName: "split"; text: qsTr("Dividir"); current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; onClicked: Studio.split(viewer.selectedClipId) }
                ChoiceChip { iconName: "plus"; text: qsTr("Nuevo subtítulo"); current: false; Layout.fillWidth: false; onClicked: Studio.addText() }
                ChoiceChip { iconName: "trash"; text: qsTr("Eliminar"); current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; onClicked: Studio.removeClip(viewer.selectedClipId, false) }
                Item { Layout.fillWidth: true }
                Text { text: qsTr("Ajustar tiempo:"); color: Theme.text3; font { family: Theme.sans; pixelSize: 12 } height: 26; verticalAlignment: Text.AlignVCenter }
                ChoiceChip { text: "−1,0 s"; current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; onClicked: viewer.nudgeTime(-1.0) }
                ChoiceChip { text: "−0,1 s"; current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; onClicked: viewer.nudgeTime(-0.1) }
                ChoiceChip { text: "+0,1 s"; current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; onClicked: viewer.nudgeTime(0.1) }
                ChoiceChip { text: "+1,0 s"; current: false; Layout.fillWidth: false; enabled: !!viewer.selClip; onClicked: viewer.nudgeTime(1.0) }
            }
        }
    }
}
