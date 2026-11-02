import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import DeathcoreStudio

// Visor: fotograma del motor + transporte. El visor nunca se queda en blanco:
// mientras el motor arranca o reconstruye la escena muestra su estado.
Rectangle {
    id: viewer
    color: Theme.ink
    property int selectedClipId: 0
    property int activeMask: 0          // la máscara cuyo camino se edita (la elige el inspector)
    property bool scopesOpen: false
    signal selectClip(int id)
    signal editTextRequested(int id)

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true

            PreviewItem {
                id: preview
                anchors { fill: parent; margins: Theme.s5 }
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Vista previa del fotograma %1").arg(Studio.timecode(Studio.position))
            }
            // borde fino alrededor del lienzo
            Rectangle {
                x: preview.x + preview.frameRect.x - 1
                y: preview.y + preview.frameRect.y - 1
                width: preview.frameRect.width + 2
                height: preview.frameRect.height + 2
                color: "transparent"
                border.color: Theme.line
                visible: preview.frameRect.width > 0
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
            ScopesPanel {
                visible: viewer.scopesOpen
                z: 5
                anchors { right: parent.right; top: parent.top; margins: Theme.s3 }
            }
            // manijas: caja, anclaje, giro, escala y trayectoria (clic = seleccionar capa)
            TransformOverlay {
                anchors.fill: parent
                // En la vista de CAPAS, la capa es la pista: lo que se ve (y
                // lo que se maneja) es el clip de la pista bajo el cabezal.
                clipId: {
                    const sel = viewer.selectedClipId
                    if (!Studio.layerMode || !(sel > 0)) return sel
                    const f = Project.find(sel)
                    if (!f) return sel
                    const enCabeza = Project.clipAt(f.track.index, Studio.position)
                    return enCabeza ? enCabeza.id : sel
                }
                frame: Qt.rect(preview.x + preview.frameRect.x, preview.y + preview.frameRect.y, preview.frameRect.width, preview.frameRect.height)
                maskIndex: viewer.activeMask
                visible: Studio.engineReady
                onSelectRequested: (id) => viewer.selectClip(id)
                onEditTextRequested: (id) => viewer.editTextRequested(id)
                onEmptyClicked: Studio.togglePlay()
            }
            // La herramienta de SEGUIMIENTO (fase B4): el recuadro de la
            // plantilla y el punto sobre el rasgo. Encima de las manijas de la
            // transformación, que solo se ven cuando hay una capa elegida ✓.
            TrackerOverlay {
                id: trackerOverlay
                objectName: "trackerOverlay"
                anchors.fill: parent
                frame: Qt.rect(preview.x + preview.frameRect.x, preview.y + preview.frameRect.y, preview.frameRect.width, preview.frameRect.height)
                z: 6
            }
        }

        // transporte
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            color: Theme.surface0
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }

            RowLayout {
                anchors { fill: parent; leftMargin: Theme.s4; rightMargin: Theme.s4 }
                spacing: Theme.s1

                Text {
                    Layout.preferredWidth: 220
                    text: Studio.timecode(Studio.position) + "  /  " + Studio.timecode(Studio.duration)
                    color: Theme.text1
                    font { family: Theme.mono; pixelSize: Theme.fontSmall }
                    Accessible.name: qsTr("Posición %1 de %2").arg(Studio.timecode(Studio.position)).arg(Studio.timecode(Studio.duration))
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
                        radius: 19
                        color: playBtn.down ? "#2bc98b" : (playBtn.hovered ? "#55ebb2" : Theme.interactive)
                        border.width: playBtn.visualFocus ? 2 : 0
                        border.color: Theme.text1
                    }
                }
                IconButton { name: "frame-next"; tip: qsTr("Fotograma siguiente (→)"); onClicked: Studio.stepFrames(1) }
                IconButton { name: "skip-end"; tip: qsTr("Ir al final (Fin)"); onClicked: Studio.seek(Studio.duration - 1) }
                Item { Layout.fillWidth: true }
                ChoiceChip {
                    Layout.fillWidth: false
                    text: qsTr("Scopes")
                    current: viewer.scopesOpen
                    onClicked: viewer.scopesOpen = !viewer.scopesOpen
                    ToolTip.text: qsTr("Forma de onda, RGB, vectorscopio e histograma")
                }
                Text {
                    Layout.preferredWidth: 160
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("%1 ms por fotograma").arg(Studio.renderMs.toFixed(1))
                    color: Studio.renderMs > 1000 / Math.max(1, Studio.fps) ? Theme.snap : Theme.text3
                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                }
            }
        }
    }
}
