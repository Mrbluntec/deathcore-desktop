import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import Qt.labs.platform as Platform
import DeathcoreStudio

// Biblioteca: medios importados y catálogo de efectos del motor.
Rectangle {
    id: lib
    signal importRequested()
    property int tab: 0
    property int selectedClipId: 0
    // Hay miniaturas si hay un clip seleccionado o uno bajo el cabezal.
    readonly property bool thumbsAvailable: { Studio.tracks; return selectedClipId > 0 || Studio.tracks.some(t => t.clips.some(c => c.start <= Studio.position && Studio.position < c.start + c.duration)) }

    // Las miniaturas muestran el efecto sobre el clip seleccionado, en el
    // instante del cabezal. Se piden de nuevo (con una pausa corta) al cambiar
    // de clip, de instante o de proyecto, y solo con la pestaña Efectos a la vista.
    function refreshThumbs() { if (tab === 1 && !Studio.playing) thumbTimer.restart() }
    // El medio elegido en la lista: el que se quita con Supr/Retroceso.
    function elegido() {
        if (tab !== 0) return null
        if (mediaList.currentIndex < 0 || mediaList.currentIndex >= Studio.media.length) return null
        return Studio.media[mediaList.currentIndex]
    }
    function quitarElegido() {
        const m = elegido()
        if (!m) return
        // El motor decide: si el medio está en uso, avisa y no lo quita.
        Studio.removeMedia(m.id)
    }
    onTabChanged: refreshThumbs()
    onSelectedClipIdChanged: refreshThumbs()
    Connections {
        target: Studio
        function onProjectChanged() { lib.refreshThumbs() }
        // Cada miniatura vuelve a dibujar el visor (y eso emite positionChanged
        // sin que el cabezal se mueva): solo cuenta un cambio real de instante.
        function onPositionChanged() { if (!Studio.playing && Math.abs(Studio.position - lib.thumbPos) > 1000) lib.refreshThumbs() }
        function onPlayingChanged() { lib.refreshThumbs() }
    }
    property real thumbPos: -1
    Timer { id: thumbTimer; interval: 350; onTriggered: { lib.thumbPos = Studio.position; Studio.requestFxThumbs(lib.selectedClipId) } }
    readonly property var selectedEffects: {
        Studio.tracks   // dependencia: se recalcula con cada cambio del proyecto
        const info = Project.find(selectedClipId)
        return info && info.clip ? info.clip.effects : []
    }

    color: Theme.surface0
    Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.line }

    ColumnLayout {
        anchors { fill: parent; rightMargin: 1 }
        spacing: 0

        // pestañas
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.line }
            Row {
                anchors { left: parent.left; leftMargin: Theme.s2; bottom: parent.bottom }
                spacing: 2
                Repeater {
                    model: [qsTr("Medios"), qsTr("Efectos")]
                    delegate: Item {
                        id: t
                        required property string modelData
                        required property int index
                        readonly property bool current: lib.tab === index
                        width: tl.implicitWidth + 20
                        height: 36
                        activeFocusOnTab: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData
                        Keys.onSpacePressed: lib.tab = index
                        Text {
                            id: tl
                            anchors.centerIn: parent
                            text: t.modelData
                            color: t.current ? Theme.text1 : Theme.text3
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: t.current ? Font.Bold : Font.DemiBold }
                        }
                        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; color: Theme.interactive; visible: t.current }
                        Rectangle { anchors.fill: parent; color: "transparent"; border { width: 2; color: Theme.interactive } radius: 4; visible: t.activeFocus }
                        MouseArea { anchors.fill: parent; onClicked: lib.tab = t.index }
                    }
                }
            }
        }

        // ── Medios ──────────────────────────────────────────────
        ColumnLayout {
            visible: lib.tab === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s3
            spacing: Theme.s3

            TextButton {
                Layout.fillWidth: true
                kind: "secondary"
                iconName: "import"
                text: qsTr("Importar medios…")
                onClicked: lib.importRequested()
            }

            ListView {
                id: mediaList
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: Theme.s2
                clip: true
                model: Studio.media
                keyNavigationEnabled: true
                Keys.onReturnPressed: if (currentIndex >= 0) Studio.addSourceToTimeline(Studio.media[currentIndex].id)
                // Supr (Delete) o Retroceso quitan el medio de la biblioteca,
                // como en cualquier explorador de archivos.
                Keys.onDeletePressed: lib.quitarElegido()
                Keys.onBackPressed: lib.quitarElegido()
                activeFocusOnTab: true
                delegate: Rectangle {
                    id: card
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 56
                    radius: Theme.radiusButton
                    color: ListView.isCurrentItem && mediaList.activeFocus ? Theme.surface3 : (hov.containsMouse ? Theme.surface2 : Theme.surface1)
                    border.color: Theme.line
                    Accessible.role: Accessible.ListItem
                    Accessible.name: modelData.name + ", " + modelData.detail
                    RowLayout {
                        anchors { fill: parent; leftMargin: Theme.s2; rightMargin: Theme.s3 }
                        spacing: Theme.s3
                        Rectangle {
                            Layout.preferredWidth: 64
                            Layout.preferredHeight: 40
                            radius: Theme.radiusControl
                            readonly property var look: ({
                                missing: [Theme.dangerTint, "icons/alert.svg", Theme.danger],
                                video:   ["#123a2c", "icons/film.svg", Theme.interactive],
                                audio:   ["#123049", "icons/volume.svg", "#5ab4ff"],
                                comp:    ["#3d2a66", "icons/film.svg", "#c9b2ff"],
                                image:   ["#2a2350", "icons/image.svg", "#b9a0ff"]
                            })[card.modelData.kind] || ["#2a2350", "icons/image.svg", "#b9a0ff"]
                            color: look[0]
                            IconImage {
                                anchors.centerIn: parent
                                source: parent.look[1]
                                sourceSize: Qt.size(18, 18)
                                color: parent.look[2]
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                Layout.fillWidth: true
                                text: card.modelData.name
                                elide: Text.ElideMiddle
                                color: Theme.text1
                                font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: card.modelData.detail
                                elide: Text.ElideRight
                                color: card.modelData.kind === "missing" ? Theme.danger : Theme.text3
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                        }
                        Rectangle {
                            visible: card.modelData.inTimeline
                            Layout.preferredWidth: 6
                            Layout.preferredHeight: 6
                            radius: 3
                            color: Theme.interactive
                            ToolTip.visible: dotHover.containsMouse
                            ToolTip.text: qsTr("En la línea de tiempo")
                            MouseArea { id: dotHover; anchors.fill: parent; anchors.margins: -6; hoverEnabled: true }
                        }
                    }
                    MouseArea {
                        id: hov
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (m) => {
                            mediaList.currentIndex = card.index
                            mediaList.forceActiveFocus()
                            if (m.button === Qt.RightButton) mediaMenu.openFor(card.modelData)
                        }
                        onDoubleClicked: (m) => { if (m.button === Qt.LeftButton) Studio.addSourceToTimeline(card.modelData.id) }
                    }
                    Keys.onMenuPressed: mediaMenu.openFor(card.modelData)
                    ToolTip.visible: hov.containsMouse
                    ToolTip.delay: 700
                    ToolTip.text: card.modelData.kind === "video" ? qsTr("Doble clic: añadir al final de la pista principal")
                                : card.modelData.kind === "audio" ? qsTr("Doble clic: añadir a la pista de música y voz en el cabezal")
                                : card.modelData.kind === "comp" ? qsTr("Precomposición · doble clic: añadirla como capa desde el cabezal")
                                : qsTr("Doble clic: añadir como capa desde el cabezal")
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 84
                radius: Theme.radiusButton
                color: drop.containsDrag ? Theme.interactiveTint : "transparent"
                border { width: 1; color: drop.containsDrag ? Theme.interactive : Theme.lineStrong }
                Text {
                    anchors { fill: parent; margins: Theme.s3 }
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.WordWrap
                    text: drop.containsDrag ? qsTr("Suelte para añadirlo al final de la pista principal") : qsTr("Arrastre aquí video, audio o imágenes")
                    color: drop.containsDrag ? Theme.interactive : Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontSmall }
                }
                DropArea {
                    id: drop
                    anchors.fill: parent
                    keys: ["text/uri-list"]
                    onDropped: (ev) => { if (ev.hasUrls) for (const u of ev.urls) Studio.importMedia(u) }
                }
            }
        }

        // ── Efectos ─────────────────────────────────────────────
        ColumnLayout {
            visible: lib.tab === 1
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.s3
            spacing: Theme.s3

            TextField {
                id: search
                Layout.fillWidth: true
                placeholderText: qsTr("Buscar %1 efectos").arg(Studio.effectNames.length)
                placeholderTextColor: Theme.text3
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
                leftPadding: 32
                background: Rectangle {
                    implicitHeight: 32
                    radius: Theme.radiusButton
                    color: Theme.surface1
                    border { width: search.activeFocus ? 2 : 1; color: search.activeFocus ? Theme.interactive : Theme.lineStrong }
                    IconImage {
                        x: 10; anchors.verticalCenter: parent.verticalCenter
                        source: "icons/search.svg"; sourceSize: Qt.size(14, 14); color: Theme.text3
                    }
                }
            }

            GridView {
                id: grid
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                cellWidth: Math.floor(width / 2)
                cellHeight: Math.round(cellWidth * 9 / 16) + 28
                activeFocusOnTab: true
                keyNavigationEnabled: true
                model: {
                    const q = search.text.trim().toLowerCase()
                    return q.length === 0 ? Studio.effectNames
                         : Studio.effectNames.filter(n => n.includes(q) || Theme.effectLabel(n).toLowerCase().includes(q))
                }
                Keys.onReturnPressed: if (currentIndex >= 0) Studio.addEffect(lib.selectedClipId, model[currentIndex])
                delegate: Item {
                    id: fx
                    required property string modelData
                    required property int index
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight
                    readonly property bool applied: lib.selectedEffects.includes(modelData)
                    readonly property int version: Studio.thumbVersions[modelData] || 0
                    Rectangle {
                        id: thumbFrame
                        x: 3; y: 3
                        width: parent.width - 6
                        height: Math.round(width * 9 / 16)
                        radius: Theme.radiusControl
                        color: Theme.surface2
                        clip: true
                        // marcador mientras el motor dibuja la miniatura
                        Rectangle {
                            anchors.fill: parent
                            visible: fx.version === 0
                            color: Theme.surface1
                            Text {
                                anchors.centerIn: parent
                                text: lib.thumbsAvailable ? qsTr("Dibujando…") : qsTr("Sin clip")
                                color: Theme.text4
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                        }
                        Image {
                            anchors.fill: parent
                            visible: fx.version > 0
                            source: fx.version > 0 ? "image://fx/" + fx.modelData + "?" + fx.version : ""
                            cache: false
                            asynchronous: true
                            fillMode: Image.PreserveAspectCrop
                            sourceSize: Qt.size(224, 126)
                        }
                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: "transparent"
                            border.width: (fx.GridView.isCurrentItem && grid.activeFocus) || fx.applied ? 2 : (fxHover.containsMouse ? 1 : 0)
                            border.color: fx.applied || grid.activeFocus ? Theme.interactive : Theme.lineStrong
                        }
                        Rectangle {
                            visible: fx.applied
                            anchors { right: parent.right; top: parent.top; margins: 4 }
                            width: 16; height: 16; radius: 8
                            color: Theme.interactive
                            Text { anchors.centerIn: parent; text: "✓"; color: Theme.ink; font { pixelSize: 10; weight: Font.Bold } }
                        }
                    }
                    Text {
                        anchors { left: parent.left; right: parent.right; top: thumbFrame.bottom; topMargin: 4; leftMargin: 4; rightMargin: 4 }
                        text: Theme.effectLabel(fx.modelData)
                        elide: Text.ElideRight
                        color: fx.applied ? Theme.interactive : Theme.text1
                        font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                    }
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Aplicar %1").arg(Theme.effectLabel(modelData))
                    ToolTip.visible: fxHover.containsMouse
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Doble clic para aplicar al clip seleccionado · %1").arg(modelData)
                    MouseArea {
                        id: fxHover
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: grid.currentIndex = fx.index
                        onDoubleClicked: Studio.addEffect(lib.selectedClipId, fx.modelData)
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: lib.selectedClipId > 0 ? qsTr("Doble clic o Intro aplica el efecto al clip seleccionado. Se apilan en orden; se quitan desde el inspector.") : qsTr("Sin clip seleccionado: el efecto va al clip que está bajo el cabezal.")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
            }
        }
    }

    // ── clic derecho sobre un medio (menú nativo del sistema) ─────
    Platform.Menu {
        id: mediaMenu
        property var item: null
        function openFor(it) { item = it; open() }
        readonly property string kind: item ? item.kind : ""
        Platform.MenuItem {
            text: mediaMenu.kind === "video" ? qsTr("Añadir al final de la pista principal") : mediaMenu.kind === "audio" ? qsTr("Añadir a música y voz en el cabezal") : qsTr("Añadir como capa en el cabezal")
            enabled: mediaMenu.kind !== "missing"
            onTriggered: Studio.addSourceToTimeline(mediaMenu.item.id)
        }
        Platform.MenuItem {
            visible: mediaMenu.kind === "video"
            text: qsTr("Añadir como capa en el cabezal")
            onTriggered: Studio.addSourceAsLayer(mediaMenu.item.id)
        }
        Platform.MenuItem {
            visible: mediaMenu.kind === "comp"
            text: qsTr("Abrir la precomposición")
            onTriggered: Studio.openComp(mediaMenu.item.id)
        }
        Platform.MenuSeparator {}
        Platform.MenuItem { text: qsTr("Renombrar…"); onTriggered: renamer.openFor(mediaMenu.item) }
        Platform.MenuItem {
            text: Qt.platform.os === "osx" ? qsTr("Mostrar en Finder") : qsTr("Mostrar en el explorador")
            enabled: !!mediaMenu.item && !!mediaMenu.item.path
            onTriggered: Studio.revealInFinder(mediaMenu.item.path)
        }
        Platform.MenuSeparator {}
        Platform.MenuItem {
            text: mediaMenu.item && mediaMenu.item.inTimeline ? qsTr("Quitar de la biblioteca (está en uso)") : qsTr("Quitar de la biblioteca (Supr)")
            enabled: !!mediaMenu.item && !mediaMenu.item.inTimeline
            onTriggered: Studio.removeMedia(mediaMenu.item.id)
        }
        Platform.MenuItem {
            text: qsTr("Borrar el archivo del disco…")
            enabled: !!mediaMenu.item && !mediaMenu.item.inTimeline && !!mediaMenu.item.path
            onTriggered: borrador.openFor(mediaMenu.item)
        }
    }
    // Borrar el archivo del disco: no se puede deshacer, así que se pregunta.
    Popup {
        id: borrador
        property var item: null
        function openFor(it) { item = it; open() }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        padding: 20
        background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }
        ColumnLayout {
            anchors.fill: parent
            spacing: Theme.s2
            Text {
                Layout.fillWidth: true
                text: qsTr("¿Borrar «%1» del disco?").arg(borrador.item ? borrador.item.name : "")
                wrapMode: Text.WordWrap
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("El archivo se borra de forma permanente. El proyecto no lo usa, así que no se rompe nada.")
                wrapMode: Text.WordWrap
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                TextButton { text: qsTr("Cancelar"); onClicked: borrador.close() }
                TextButton {
                    kind: "danger"
                    text: qsTr("Borrar del disco")
                    onClicked: { Studio.deleteMediaFile(borrador.item.id); borrador.close() }
                }
            }
        }
    }
    Popup {
        id: renamer
        property var item: null
        function openFor(it) { item = it; nameField.text = it ? it.name : ""; open(); nameField.forceActiveFocus(); nameField.selectAll() }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 360
        modal: true
        focus: true
        padding: Theme.s4
        background: Rectangle { radius: Theme.radiusCard; color: Theme.surface1; border.color: Theme.lineStrong }
        Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.5) }
        contentItem: ColumnLayout {
            spacing: Theme.s3
            Text { text: qsTr("Renombrar medio"); color: Theme.text1; font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold } }
            TextField {
                id: nameField
                Layout.fillWidth: true
                color: Theme.text1
                font { family: Theme.sans; pixelSize: 13 }
                background: Rectangle { radius: 6; color: Theme.surface2; border { width: nameField.activeFocus ? 2 : 1; color: nameField.activeFocus ? Theme.interactive : Theme.line } }
                onAccepted: { Studio.renameMedia(renamer.item.id, text); renamer.close() }
                Accessible.name: qsTr("Nombre nuevo")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                TextButton { text: qsTr("Cancelar"); onClicked: renamer.close() }
                TextButton { text: qsTr("Renombrar"); enabled: nameField.text.trim().length > 0; onClicked: { Studio.renameMedia(renamer.item.id, nameField.text); renamer.close() } }
            }
        }
    }
}
