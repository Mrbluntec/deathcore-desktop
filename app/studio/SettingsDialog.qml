import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import DeathcoreStudio

// Preferencias: los ajustes de la persona, no del proyecto.
//
// Cada cambio se guarda al instante (QSettings), así que no hay botón
// «Guardar» que se pueda olvidar. Lo que pertenece al PROYECTO (el lienzo,
// el espacio de trabajo flotante, las pistas) no está aquí: eso vive dentro
// del archivo .dcproj y se guarda con el proyecto.
Popup {
    id: dlg
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: 560
    modal: true
    focus: true
    padding: 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle { color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.6) }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.medium; easing.type: Easing.InCubic } }
    background: Rectangle { radius: 14; color: Theme.surface1; border.color: Theme.lineStrong }

    FolderDialog {
        id: folderDialog
        title: qsTr("Carpeta de exportación")
        onAccepted: Studio.setExportFolder(Studio.urlToPath(selectedFolder))
    }

    contentItem: ColumnLayout {
        spacing: Theme.s2

        Text {
            text: qsTr("PREFERENCIAS")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }

        // ── idioma ────────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.preferredWidth: 150
                text: qsTr("Idioma")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            ComboBox {
                id: langBox
                Layout.fillWidth: true
                model: [{ label: qsTr("Del sistema"), code: "system" },
                        { label: qsTr("Español"), code: "es" },
                        { label: "English", code: "en" }]
                textRole: "label"
                valueRole: "code"
                currentIndex: Math.max(0, model.findIndex(m => m.code === Studio.language))
                onActivated: (i) => Studio.setLanguage(model[i].code)
                Accessible.name: qsTr("Idioma de la interfaz")
            }
        }

        // ── carpeta de exportación ────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.preferredWidth: 150
                text: qsTr("Carpeta de exportación")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            Text {
                Layout.fillWidth: true
                text: Studio.exportFolder
                elide: Text.ElideMiddle
                color: Theme.text2
                font { family: Theme.mono; pixelSize: Theme.fontSmall }
            }
            TextButton {
                text: qsTr("Elegir…")
                onClicked: folderDialog.open()
            }
        }

        // ── calidad por defecto ───────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.preferredWidth: 150
                text: qsTr("Calidad de exportación")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            ComboBox {
                id: qualityBox
                Layout.fillWidth: true
                model: [{ label: qsTr("Normal"), q: 0 }, { label: qsTr("Alta"), q: 1 }, { label: qsTr("Máxima"), q: 2 }]
                textRole: "label"
                valueRole: "q"
                currentIndex: Math.max(0, model.findIndex(m => m.q === Studio.exportQuality))
                onActivated: (i) => Studio.setExportQuality(model[i].q)
                Accessible.name: qsTr("Calidad por defecto al exportar")
            }
        }

        // ── sonoridad por defecto ─────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.preferredWidth: 150
                text: qsTr("Sonoridad al exportar")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                id: loudSwitch
                checked: Studio.exportLoudness
                onToggled: Studio.setExportLoudness(checked)
                Accessible.name: qsTr("Normalizar la sonoridad al exportar")
            }
            Text {
                text: qsTr("Normalizar a")
                color: Theme.text3
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            ComboBox {
                id: loudBox
                Layout.preferredWidth: 200
                enabled: Studio.exportLoudness
                model: [{ label: qsTr("Redes (TikTok, YouTube)"), lufs: -14 },
                        { label: qsTr("Música (Spotify, Apple Music)"), lufs: -16 },
                        { label: qsTr("Cine"), lufs: -20 },
                        { label: qsTr("Podcast"), lufs: -23 }]
                textRole: "label"
                valueRole: "lufs"
                currentIndex: Math.max(0, model.findIndex(m => Math.abs(m.lufs - Studio.loudnessTarget) < 0.01))
                onActivated: (i) => Studio.setLoudnessTarget(model[i].lufs)
                Accessible.name: qsTr("Objetivo de sonoridad")
            }
        }

        // ── proyectos nuevos ──────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: qsTr("Espacio de trabajo flotante en los proyectos nuevos (RGBA16F, con margen para el HDR)")
                wrapMode: Text.WordWrap
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            AppSwitch {
                checked: Studio.floatWorkspaceDefault
                onToggled: Studio.setFloatWorkspaceDefault(checked)
                Accessible.name: qsTr("Espacio de trabajo flotante por defecto")
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line; Layout.topMargin: 6; Layout.bottomMargin: 6 }

        // ── información ───────────────────────────────────────────────
        Text {
            Layout.fillWidth: true
            text: qsTr("Motor de dibujo")
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold }
        }
        Text {
            Layout.fillWidth: true
            text: Studio.gpuName ? qsTr("Vulkan · %1").arg(Studio.gpuName) : qsTr("Vulkan (preparando…)")
            wrapMode: Text.WordWrap
            color: Theme.text3
            font { family: Theme.mono; pixelSize: Theme.fontSmall }
        }
        // La GPU: automática (la mejor de la máquina) o una concreta, útil en
        // equipos con gráfica integrada y dedicada. Se aplica al reiniciar.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                text: qsTr("GPU")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            ComboBox {
                id: gpuBox
                Layout.fillWidth: true
                readonly property var options: [qsTr("Automática (la mejor de la máquina)")].concat(Studio.gpus)
                model: options
                enabled: Studio.gpus.length > 0
                currentIndex: Studio.preferredGpu === "" ? 0 : Math.max(0, Studio.gpus.indexOf(Studio.preferredGpu) + 1)
                onActivated: (i) => Studio.setPreferredGpu(i === 0 ? "" : Studio.gpus[i - 1])
                Accessible.name: qsTr("GPU que usa el motor")
            }
        }
        Text {
            Layout.fillWidth: true
            visible: Studio.preferredGpu !== "" && Studio.gpus.indexOf(Studio.preferredGpu) < 0
            text: qsTr("La GPU elegida (%1) no está en esta máquina: se usa la mejor.").arg(Studio.preferredGpu)
            wrapMode: Text.WordWrap
            color: Theme.snap
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }

        // ── proxies ─────────────────────────────────────────────────────
        // Con material pesado (4K) la edición y la vista previa pueden leer
        // una copia ligera ✓; la exportación, siempre el original ✓.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
                Layout.preferredWidth: 150
                text: qsTr("Proxies")
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontSmall }
            }
            ComboBox {
                id: proxyBox
                Layout.fillWidth: true
                model: [{ label: qsTr("Nunca"), mode: 0 },
                        { label: qsTr("Automáticos (si el material es grande)"), mode: 1 },
                        { label: qsTr("Siempre"), mode: 2 }]
                textRole: "label"
                valueRole: "mode"
                currentIndex: Math.max(0, model.findIndex(m => m.mode === Studio.proxyMode))
                onActivated: (i) => Studio.setProxyMode(model[i].mode)
                Accessible.name: qsTr("Cuándo se usa la copia ligera del material")
            }
        }
        Text {
            Layout.fillWidth: true
            visible: Boolean(Studio.proxyStatus)
            text: Studio.proxyStatus || ""
            wrapMode: Text.WordWrap
            color: Theme.text3
            font { family: Theme.sans; pixelSize: Theme.fontMeta }
        }

        Item { Layout.fillWidth: true; Layout.preferredHeight: 8 }
    }
}
