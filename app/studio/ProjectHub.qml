import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio

// Pantalla de inicio de Deathcore Studio: creación de proyecto nuevo con selector de formato
// y lista de proyectos creados (.dcproj) con búsqueda, abrir en Finder y eliminar del historial.
Rectangle {
    id: hub
    color: Theme.ink

    signal newProjectRequested(int w, int h)
    signal openProjectDialogRequested()
    signal openRecentRequested(string path)
    signal dismissed()
    signal preferencesRequested()
    signal tourRequested()

    property string searchQuery: ""
    property int selectedFormatIdx: 0

    readonly property var formats: [
        { label: "16:9", w: 1280, h: 720,  desc: qsTr("Estándar · 1920×1080") },
        { label: "9:16", w: 720,  h: 1280, desc: qsTr("Vertical · 1080×1920") },
        { label: "1:1",  w: 960,  h: 960,  desc: qsTr("Cuadrado · 1080×1080") },
        { label: "4:5",  w: 864,  h: 1080, desc: qsTr("Feed · 1080×1350") },
        { label: "21:9", w: 2520, h: 1080, desc: qsTr("Ultrawide · 2520×1080") }
    ]

    readonly property var filteredProjects: {
        const list = Studio.recentProjects || []
        const q = hub.searchQuery.trim().toLowerCase()
        if (!q.length) return list
        return list.filter(p => (p.name || "").toLowerCase().includes(q) || (p.dir || "").toLowerCase().includes(q))
    }

    // Absorbe clics y rueda para que no atraviesen al editor de fondo.
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        onWheel: (w) => { w.accepted = true }
    }

    // Resplandores ambientales Glassmorphism (violeta + esmeralda)
    Rectangle {
        width: 580; height: 580; radius: 290
        x: -120; y: -140
        color: Theme.accent
        opacity: 0.14
    }
    Rectangle {
        width: 500; height: 500; radius: 250
        x: parent.width - 360; y: parent.height - 340
        color: Theme.interactive
        opacity: 0.10
    }

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(980, parent.width - 64)
        height: Math.min(640, parent.height - 64)
        radius: 20
        color: Theme.glassBgStrong
        border.color: Theme.glassBorderStrong
        border.width: 1
        // Reflejo especular superior de cristal
        Rectangle {
            anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 24; rightMargin: 24; topMargin: 1 }
            height: 1
            color: Theme.glassSpecular
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 28
            spacing: 22

            // Cabecera con icono de la aplicación
            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                Image {
                    Layout.preferredWidth: 52
                    Layout.preferredHeight: 52
                    source: "icons/app_icon.png"
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        text: "Deathcore Studio"
                        color: Theme.text1
                        font { family: Theme.sans; pixelSize: 22; weight: Font.Bold }
                    }
                    Text {
                        text: qsTr("Elige un proyecto creado o comienza uno nuevo con el lienzo vacío")
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: Theme.fontSmall }
                    }
                }
                AbstractButton {
                    id: homeCloseBtn
                    hoverEnabled: true
                    implicitHeight: 36
                    leftPadding: 14; rightPadding: 14
                    focusPolicy: Qt.StrongFocus
                    Accessible.name: qsTr("Ir al editor")
                    onClicked: hub.dismissed()
                    contentItem: Row {
                        spacing: 6
                        IconImage {
                            anchors.verticalCenter: parent.verticalCenter
                            source: "icons/play.svg"
                            sourceSize: Qt.size(13, 13)
                            color: homeCloseBtn.hovered ? Theme.accentLight : Theme.text2
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Ir al editor")
                            color: homeCloseBtn.hovered ? Theme.text1 : Theme.text2
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                        }
                    }
                    background: Rectangle {
                        radius: Theme.radiusButton
                        color: homeCloseBtn.hovered ? Theme.accentTint : Theme.surface1
                        border.width: homeCloseBtn.visualFocus ? 2 : 1
                        border.color: homeCloseBtn.hovered || homeCloseBtn.visualFocus ? Theme.accent : Theme.lineStrong
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

            // Cuerpo en dos columnas: acciones rápidas + lista de proyectos creados
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 24

                // Columna izquierda: Crear / Abrir / Ajustes
                ColumnLayout {
                    Layout.preferredWidth: 288
                    Layout.fillHeight: true
                    spacing: 12

                    AbstractButton {
                        id: newProjBtn
                        Layout.fillWidth: true
                        implicitHeight: 46
                        hoverEnabled: true
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: qsTr("Nuevo proyecto")
                        onClicked: {
                            const f = hub.formats[hub.selectedFormatIdx] || hub.formats[0]
                            hub.newProjectRequested(f.w, f.h)
                        }
                        contentItem: Row {
                            anchors.centerIn: parent
                            spacing: 8
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "+"
                                color: Theme.ink
                                font { family: Theme.sans; pixelSize: 18; weight: Font.ExtraBold }
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("Nuevo proyecto")
                                color: Theme.ink
                                font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
                            }
                        }
                        background: Rectangle {
                            radius: Theme.radiusButton
                            color: newProjBtn.hovered ? "#22e3b0" : Theme.interactive
                            border.width: newProjBtn.visualFocus ? 2 : 0
                            border.color: Theme.text1
                        }
                    }

                    Text {
                        text: qsTr("PROPORCIÓN DEL LIENZO")
                        color: Theme.text3
                        font { family: Theme.sans; pixelSize: 12; weight: Font.Bold }
                        Layout.topMargin: 4
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: hub.formats
                            delegate: AbstractButton {
                                id: fmtOptBtn
                                required property var modelData
                                required property int index
                                readonly property bool cur: hub.selectedFormatIdx === index
                                hoverEnabled: true
                                implicitHeight: 30
                                leftPadding: 11; rightPadding: 11
                                onClicked: hub.selectedFormatIdx = index
                                ToolTip.visible: hovered
                                ToolTip.delay: 400
                                ToolTip.text: modelData.desc
                                contentItem: Text {
                                    text: fmtOptBtn.modelData.label
                                    color: fmtOptBtn.cur ? Theme.text1 : Theme.text2
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    font { family: Theme.mono; pixelSize: Theme.fontMeta; weight: fmtOptBtn.cur ? Font.Bold : Font.Normal }
                                }
                                background: Rectangle {
                                    radius: Theme.radiusControl
                                    color: fmtOptBtn.cur ? Theme.accentTint : (fmtOptBtn.hovered ? Theme.surface2 : Theme.surface1)
                                    border.color: fmtOptBtn.cur ? Theme.accent : Theme.line
                                }
                            }
                        }
                    }

                    Text {
                        text: (hub.formats[hub.selectedFormatIdx] || hub.formats[0]).desc
                        color: Theme.text3
                        font { family: Theme.mono; pixelSize: Theme.fontMeta }
                    }

                    AbstractButton {
                        id: openProjBtn
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        implicitHeight: 40
                        hoverEnabled: true
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: qsTr("Abrir proyecto")
                        onClicked: hub.openProjectDialogRequested()
                        contentItem: Text {
                            text: qsTr("Abrir proyecto (.dcproj)…")
                            color: openProjBtn.hovered ? Theme.text1 : Theme.text2
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                        }
                        background: Rectangle {
                            radius: Theme.radiusButton
                            color: openProjBtn.hovered ? Theme.surface2 : Theme.surface1
                            border.width: openProjBtn.visualFocus ? 2 : 1
                            border.color: openProjBtn.visualFocus ? Theme.interactive : Theme.lineStrong
                        }
                    }

                    Item { Layout.fillHeight: true }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        AbstractButton {
                            id: prefLinkBtn
                            Layout.fillWidth: true
                            implicitHeight: 32
                            hoverEnabled: true
                            onClicked: hub.preferencesRequested()
                            contentItem: Text {
                                text: qsTr("Preferencias")
                                color: prefLinkBtn.hovered ? Theme.text1 : Theme.text3
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                            background: Rectangle {
                                radius: Theme.radiusControl
                                color: prefLinkBtn.hovered ? Theme.surface2 : "transparent"
                                border.color: Theme.line
                            }
                        }
                        AbstractButton {
                            id: tourLinkBtn
                            Layout.fillWidth: true
                            implicitHeight: 32
                            hoverEnabled: true
                            onClicked: hub.tourRequested()
                            contentItem: Text {
                                text: qsTr("Recorrido guiado")
                                color: tourLinkBtn.hovered ? Theme.text1 : Theme.text3
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            }
                            background: Rectangle {
                                radius: Theme.radiusControl
                                color: tourLinkBtn.hovered ? Theme.surface2 : "transparent"
                                border.color: Theme.line
                            }
                        }
                    }
                }

                Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.line }

                // Columna derecha: Proyectos creados
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Proyectos creados (%1)").arg(hub.filteredProjects.length)
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
                        }
                        TextField {
                            id: projSearchField
                            visible: (Studio.recentProjects || []).length > 0
                            Layout.preferredWidth: 210
                            placeholderText: qsTr("Buscar proyecto…")
                            placeholderTextColor: Theme.text3
                            color: Theme.text1
                            font { family: Theme.sans; pixelSize: Theme.fontMeta }
                            leftPadding: 28; rightPadding: 10
                            onTextChanged: hub.searchQuery = text
                            background: Rectangle {
                                implicitHeight: 30
                                radius: Theme.radiusControl
                                color: Theme.ink
                                border { width: projSearchField.activeFocus ? 1.5 : 1; color: projSearchField.activeFocus ? Theme.accent : Theme.lineStrong }
                                IconImage {
                                    x: 8; anchors.verticalCenter: parent.verticalCenter
                                    source: "icons/search.svg"; sourceSize: Qt.size(13, 13); color: Theme.text3
                                }
                            }
                        }
                    }

                    // Lista de proyectos guardados
                    ListView {
                        id: recentList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: hub.filteredProjects.length > 0
                        clip: true
                        spacing: 8
                        model: hub.filteredProjects
                        delegate: Rectangle {
                            id: rowCard
                            required property var modelData
                            width: ListView.view.width
                            height: 64
                            radius: Theme.radiusButton
                            color: rowArea.containsMouse ? Theme.surface2 : Theme.surface1
                            border.color: rowArea.containsMouse ? Theme.accent : Theme.line

                            MouseArea {
                                id: rowArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: modelData.exists ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: if (modelData.exists) hub.openRecentRequested(modelData.path)
                            }

                            RowLayout {
                                anchors { fill: parent; leftMargin: 14; rightMargin: 10 }
                                spacing: 12
                                Rectangle {
                                    Layout.preferredWidth: 38
                                    Layout.preferredHeight: 38
                                    radius: 8
                                    color: modelData.exists ? Theme.accentTint : Theme.surface2
                                    border.color: modelData.exists ? Theme.accent : Theme.line
                                    Image {
                                        anchors.fill: parent
                                        anchors.margins: 6
                                        source: "icons/film.svg"
                                        fillMode: Image.PreserveAspectFit
                                        opacity: modelData.exists ? 0.9 : 0.35
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    RowLayout {
                                        spacing: 8
                                        Text {
                                            text: rowCard.modelData.name || ""
                                            color: rowCard.modelData.exists ? Theme.text1 : Theme.text3
                                            elide: Text.ElideRight
                                            font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.Bold }
                                        }
                                        Rectangle {
                                            visible: !rowCard.modelData.exists
                                            radius: 4
                                            color: Theme.warnTint
                                            implicitHeight: 18
                                            implicitWidth: missLbl.implicitWidth + 10
                                            Text {
                                                id: missLbl
                                                anchors.centerIn: parent
                                                text: qsTr("No encontrado")
                                                color: Theme.snap
                                                font { family: Theme.sans; pixelSize: 12; weight: Font.Bold }
                                            }
                                        }
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: rowCard.modelData.dir || ""
                                        elide: Text.ElideMiddle
                                        color: Theme.text3
                                        font { family: Theme.mono; pixelSize: Theme.fontMeta }
                                    }
                                }
                                Text {
                                    visible: rowCard.modelData.modifiedMs > 0
                                    text: new Date(rowCard.modelData.modifiedMs).toLocaleDateString(Qt.locale(), Locale.ShortFormat)
                                    color: Theme.text3
                                    font { family: Theme.mono; pixelSize: Theme.fontMeta }
                                }
                                AbstractButton {
                                    id: revealBtn
                                    visible: rowCard.modelData.exists
                                    hoverEnabled: true
                                    implicitWidth: 28; implicitHeight: 28
                                    ToolTip.visible: hovered
                                    ToolTip.delay: 400
                                    ToolTip.text: qsTr("Mostrar en el Finder")
                                    onClicked: Studio.revealInFinder(rowCard.modelData.path)
                                    contentItem: Text {
                                        text: "↗"
                                        color: revealBtn.hovered ? Theme.text1 : Theme.text3
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        font.pixelSize: 13
                                    }
                                    background: Rectangle {
                                        radius: 5
                                        color: revealBtn.hovered ? Theme.surface3 : "transparent"
                                    }
                                }
                                AbstractButton {
                                    id: removeRecentBtn
                                    hoverEnabled: true
                                    implicitWidth: 28; implicitHeight: 28
                                    ToolTip.visible: hovered
                                    ToolTip.delay: 400
                                    ToolTip.text: qsTr("Quitar de la lista")
                                    onClicked: Studio.removeRecentProject(rowCard.modelData.path)
                                    contentItem: IconImage {
                                        source: "icons/close.svg"
                                        sourceSize: Qt.size(12, 12)
                                        color: removeRecentBtn.hovered ? Theme.danger : Theme.text3
                                    }
                                    background: Rectangle {
                                        radius: 5
                                        color: removeRecentBtn.hovered ? Theme.surface3 : "transparent"
                                    }
                                }
                            }
                        }
                    }

                    // Estado vacío cuando aún no se ha guardado ningún proyecto
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: hub.filteredProjects.length === 0
                        radius: Theme.radiusButton
                        color: Theme.surface1
                        border.color: Theme.line

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 8
                            width: Math.min(340, parent.width - 40)
                            Image {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 40
                                Layout.preferredHeight: 40
                                source: "icons/film.svg"
                                opacity: 0.35
                            }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: hub.searchQuery.trim().length > 0
                                      ? qsTr("Ningún proyecto coincide con «%1»").arg(hub.searchQuery.trim())
                                      : qsTr("Aún no hay proyectos creados")
                                color: Theme.text2
                                font { family: Theme.sans; pixelSize: Theme.fontBase; weight: Font.Bold }
                            }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                text: hub.searchQuery.trim().length > 0
                                      ? qsTr("Prueba con otro nombre o abre un archivo .dcproj manualmente.")
                                      : qsTr("Pulsa «Nuevo proyecto» para entrar con el editor vacío o abre un archivo .dcproj existente. Al guardar, aparecerán aquí.")
                                color: Theme.text3
                                font { family: Theme.sans; pixelSize: Theme.fontSmall }
                            }
                        }
                    }
                }
            }
        }
    }
}
