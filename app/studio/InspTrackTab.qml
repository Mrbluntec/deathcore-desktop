import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pestaña SEGUIMIENTO del inspector (After Effects · Fase 4): el recuadro del
// rasgo a seguir (0..1 del fotograma ✓), el análisis (sigue el rasgo o
// estabiliza la cámara ✓) y las claves de posición que quedan aplicadas ✓.
// El análisis corre en el motor, aparte de la interfaz: con progreso ✓.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    spacing: Theme.s2

    readonly property var clip: pane.insp.clipData
    readonly property var track: clip && clip.track ? clip.track : ({ cx: 0.5, cy: 0.5, w: 0.15, h: 0.15 })
    readonly property string clipKind: clip ? clip.kind : ""
    readonly property bool usable: clipKind === "video"
    readonly property bool busy: Studio.tracking
    readonly property int maskCount: clip && clip.masks ? clip.masks.length : 0

    // La HERRAMIENTA del visor: el recuadro y el punto se marcan arrastrando
    // sobre la imagen (como en After Effects ✓). Esta pestaña la enciende y
    // le pasa el clip; el overlay escribe el recuadro en el motor ✓.
    function beginTool() {
        if (!pane.usable) return
        TrackerState.begin()
        TrackerState.clipId = pane.clip ? pane.clip.id : -1
        TrackerState.cw = Studio.frameWidth
        TrackerState.ch = Studio.frameHeight
    }
    // La región que el motor tiene ahora: al abrir la pestaña, el overlay
    // se pone en su sitio ✓.
    function syncToolRegion() {
        if (!pane.usable || !pane.clip) return
        const t = pane.track
        TrackerState.ndcX = t.cx * 2 - 1
        TrackerState.ndcY = 1 - t.cy * 2
        TrackerState.boxW = Math.max(16, Math.round(t.w * Studio.frameWidth))
        TrackerState.boxH = Math.max(16, Math.round(t.h * Studio.frameHeight))
        TrackerState.placed = true
    }
    Component.onCompleted: syncToolRegion()
    // A dónde se aplican las claves: -1 = la posición del clip (clavar el
    // rasgo ✓); 0.. = la máscara K de la capa (K desde 1 ✓): la máscara
    // persigue al rasgo sin mover el contenido ✓. Solo «Seguir rasgo» puede
    // apuntar a una máscara (el estabilizador mueve el contenido entero ✓).
    property int target: -1
    // El destino elegido sobrevive a cambios de clip: si la máscara ya no
    // existe (otro clip, máscara borrada ✓), vuelve a la posición ✓.
    onTargetChanged: if (target >= maskCount) target = -1
    onMaskCountChanged: if (target >= maskCount) target = -1

    // Un deslizador de la región (0..100 % ✓, como las máscaras ✓).
    component RegionRow: RowLayout {
        property string label
        property string field: "cx"
        property real maxVal: 100
        readonly property var bound: pane.track
        readonly property real val: bound[field] !== undefined ? bound[field] * maxVal : 0
        Layout.fillWidth: true
        spacing: 6
        Text { Layout.preferredWidth: 78; text: parent.label; color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
        Slider {
            id: sl
            readonly property real max: parent.maxVal
            readonly property string fld: parent.field
            Layout.fillWidth: true
            from: 0; to: max; stepSize: max > 100 ? 1 : 0.1
            value: parent.val
            // Al mover: el cambio de UNA propiedad (el motor combina el
            // resto del recuadro ✓); el encaje se aplica al soltar ✓.
            onMoved: {
                const r = {}
                r[fld] = value / max
                Studio.setTrackerRegion(pane.insp.clipId, r)
            }
            Accessible.name: parent.label
        }
        Text { Layout.preferredWidth: 44; horizontalAlignment: Text.AlignRight; text: Math.round(parent.val) + " %"; color: Theme.text1; font { family: Theme.mono; pixelSize: Theme.fontMeta } }
    }

    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: pane.usable
        text: qsTr("Marque el recuadro del rasgo que seguir (una esquina, una marca, una textura). «Seguir rasgo» clava el punto; «Estabilizar» suaviza el temblor de todo el encuadre. Al aplicar quedan claves de posición en el clip (un paso de deshacer).")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: pane.clip && !pane.usable
        text: qsTr("El seguimiento necesita un clip de vídeo (el que viene de un archivo).")
        color: Theme.text3
        font { family: Theme.sans; pixelSize: Theme.fontMeta }
    }

    // ── el recuadro (solo vídeos ✓) ──────────────────────────────────────
    ColumnLayout {
        visible: pane.usable
        Layout.fillWidth: true
        spacing: 6
        Text { text: qsTr("Recuadro del rasgo"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; bold: true } }

        // Marcar el recuadro EN EL VISOR: se enciende la herramienta y se
        // arrastra el punto sobre el rasgo (como en After Effects ✓).
        Button {
            text: TrackerState.mode ? qsTr("Marcar en el lienzo…") : qsTr("Marcar el recuadro en el lienzo")
            enabled: !pane.busy
            Layout.fillWidth: true
            onClicked: {
                if (TrackerState.mode) { TrackerState.end(); TrackerState.clipId = -1 }
                else pane.beginTool()
            }
        }

        RegionRow { label: qsTr("Centro X"); field: "cx" }
        RegionRow { label: qsTr("Centro Y"); field: "cy" }
        RegionRow { label: qsTr("Ancho");   field: "w" }
        RegionRow { label: qsTr("Alto");    field: "h" }
    }

    // ── el destino de las claves (solo vídeos con máscaras ✓) ───────────
    ColumnLayout {
        visible: pane.usable && pane.maskCount > 0
        Layout.fillWidth: true
        spacing: 4
        Text { text: qsTr("Aplicar a"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; bold: true } }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            ChoiceChip {
                text: qsTr("Posición del clip"); sub: qsTr("clava el rasgo")
                current: pane.target === -1
                onClicked: pane.target = -1
            }
            // Una ficha por máscara (K desde 1 ✓, como en la pestaña Máscaras ✓).
            Repeater {
                model: pane.maskCount
                ChoiceChip {
                    required property int index
                    text: qsTr("Máscara %1").arg(index + 1); sub: qsTr("persigue al rasgo")
                    current: pane.target === index
                    onClicked: pane.target = index
                }
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: pane.target >= 0
            text: qsTr("La máscara persigue al rasgo en el lienzo sin mover el contenido (un rostro velado, un ojo censurado ✓).")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }

    // ── el modo del estabilizador (solo vídeos ✓) ────────────────────────
    // Posición (como Warp Stabilizer básico ✓) o planar completo (homografía:
    // además el giro y el zoom de la cámara ✓). Un ChoiceChip por modo ✓.
    property bool planarMode: false
    ColumnLayout {
        visible: pane.usable
        Layout.fillWidth: true
        spacing: 4
        Text { text: qsTr("Modo de estabilización"); color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; bold: true } }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            ChoiceChip {
                text: qsTr("Posición"); sub: qsTr("solo temblor")
                current: !pane.planarMode
                onClicked: pane.planarMode = false
            }
            ChoiceChip {
                text: qsTr("Planar completo"); sub: qsTr("giro y zoom")
                current: pane.planarMode
                onClicked: pane.planarMode = true
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: pane.planarMode
            text: qsTr("El planar corrige también el giro y el zoom de la cámara; pide un vídeo sin rueda de escaneo y bien texturado (malla de parches ✓).")
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }
    }

    // ── los botones del análisis ─────────────────────────────────────────
    ColumnLayout {
        visible: pane.usable
        Layout.fillWidth: true
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextButton {
                enabled: !pane.busy
                text: qsTr("Seguir rasgo")
                onClicked: Studio.trackPoint(pane.insp.clipId, pane.target)
                Accessible.name: text
            }
            TextButton {
                enabled: !pane.busy
                text: qsTr("Estabilizar la cámara")
                onClicked: Studio.stabilizeMotion(pane.insp.clipId, pane.planarMode)
                Accessible.name: text
            }
            Item { Layout.fillWidth: true }
            TextButton {
                visible: pane.busy
                text: qsTr("Cancelar")
                onClicked: Studio.cancelTracking()
                Accessible.name: text
            }
        }

        // El progreso del análisis (como la exportación ✓).
        Rectangle {
            visible: pane.busy
            Layout.fillWidth: true
            Layout.preferredHeight: 8
            radius: 4
            color: Theme.surface3
            Accessible.role: Accessible.ProgressBar
            Accessible.name: qsTr("Progreso del seguimiento")
            Rectangle {
                width: parent.width * Studio.trackPercent / 100
                height: parent.height
                radius: 4
                color: Theme.interactive
                Behavior on width { NumberAnimation { duration: Theme.quick } }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: pane.busy ? qsTr("Analizando el movimiento…") : Studio.trackMessage
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }

        TextButton {
            enabled: !pane.busy
            text: qsTr("Quitar seguimiento")
            onClicked: Studio.clearTracking(pane.insp.clipId)
            Accessible.name: text
        }
    }
}
