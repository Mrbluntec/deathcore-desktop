import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Controls.impl
import DeathcoreStudio
import QtQuick.Dialogs

// Pestaña EFECTOS: pila de efectos aplicada al clip y selector rápido integrado
// (+ Añadir efecto / Pack Animador EffectCraft) para aplicar sin salir del inspector.
ColumnLayout {
    id: pane
    property InspectorPanel insp
    property bool pickerOpen: false
    property string fxSearch: ""
    property string fxCat: pane.insp && pane.insp.workspace === 2 ? "color" : "anim"
    readonly property int fxCount: (pane.insp && pane.insp.clipData && pane.insp.clipData.fx) ? pane.insp.clipData.fx.length : 0
    readonly property bool showPicker: pickerOpen || (!!pane.insp && !!pane.insp.clipData && fxCount === 0)
    spacing: Theme.s3

    readonly property var animPresets: [
        { id: "deep_glow",          label: qsTr("Deep Glow 2"),             desc: qsTr("Resplandor físico con caída inversa y umbral suave") },
        { id: "cc_light_burst",     label: qsTr("Estallido de luz (AE)"),   desc: qsTr("CC Light Burst 2.5 con rayos volumétricos desde el sujeto") },
        { id: "cc_glass",           label: qsTr("Vidrio líquido (CC Glass)"), desc: qsTr("Refracción 3D especular y relieve de cristal sobre capa") },
        { id: "cc_toner",           label: qsTr("Tritono (CC Toner)"),      desc: qsTr("Gradación de 3 tonos cinematográficos sombras/medios/luces") },
        { id: "cc_page_turn",       label: qsTr("Doblez de página 3D"),     desc: qsTr("CC Page Turn en cilindro 3D animable con sombreado") },
        { id: "cel_toon",           label: qsTr("Cartoon / Cómic"),         desc: qsTr("Cuantización cel-shading y contorno de tinta AE") },
        { id: "lens_flare",         label: qsTr("Destello óptico"),         desc: qsTr("Lens Flare anamórfico con iris cromático y rayos solares") },
        { id: "light_wrap",         label: qsTr("Envoltura de luz"),        desc: qsTr("Integra bordes alfa con luz ambiental (estilo AE/Nuke)") },
        { id: "bevel_alpha",        label: qsTr("Bisel Alfa 3D"),           desc: qsTr("Bisel especular iluminado sobre los bordes de logos y textos") },
        { id: "corner_pin",         label: qsTr("Perspectiva 4 esquinas"),  desc: qsTr("Corner Pin para encajar pantallas y rótulos en perspectiva") },
        { id: "radial_blur",        label: qsTr("Desenfoque radial"),       desc: qsTr("CC Radial Fast Blur con zoom y giro de alto impacto") },
        { id: "light_sweep",        label: qsTr("Barrido de luz"),          desc: qsTr("Haz especular orientable con brillo en bordes") },
        { id: "directional_blur",   label: qsTr("Desenfoque direccional"),  desc: qsTr("Motion blur lineal para entradas rápidas") },
        { id: "drop_shadow",        label: qsTr("Sombra paralela"),         desc: qsTr("Sombra suave sobre el canal alfa de la capa") },
        { id: "linear_wipe",        label: qsTr("Barrido lineal"),          desc: qsTr("Revelado direccional animado con borde suave") },
        { id: "venetian_blinds",    label: qsTr("Persianas venecianas"),    desc: qsTr("Cierre o revelado en lamas paralelas") },
        { id: "bend_it",            label: qsTr("Curvar capa"),             desc: qsTr("Deformación elástica en arco entre dos anclas") },
        { id: "motion_tile",        label: qsTr("Mosaico en movimiento"),   desc: qsTr("Repetición en espejo para transiciones dinámicas") },
        { id: "glow",               label: qsTr("Resplandor"),              desc: qsTr("Halo luminoso en altas luces") },
        { id: "particles",          label: qsTr("Partículas"),              desc: qsTr("Emisor GPU con herencia de color de capa") },
        { id: "turbulent_displace", label: qsTr("Desplazamiento turbulento"), desc: qsTr("Distorsión orgánica animada por ruido") },
        { id: "echo",               label: qsTr("Eco temporal"),            desc: qsTr("Estela multiplicada de fotogramas previos") },
        { id: "brush_strokes",      label: qsTr("Pinceladas animadas"),     desc: qsTr("Trazo pictórico estilizado por fotograma") }
    ]

    function catOf(id) {
        if (/blur|glow|vignette|light_sweep|light_wrap|lens_flare|bevel_alpha|light_burst|dof/.test(id)) return "light_blur"
        if (/warp|twirl|bulge|displace|tile|fisheye|linear_wipe|venetian_blinds|bend_it|corner_pin|page_turn|glass|ripple|mirror|kaleidoscope/.test(id)) return "distort"
        if (/color|sepia|black_white|wheel|curve|lut|hsl|day_night|teal|cinematic|invert|toner|toon|look_|filter_|duo_tone/.test(id)) return "color"
        return "other"
    }

    readonly property var filteredCatalog: {
        const q = pane.fxSearch.trim().toLowerCase()
        const avail = Studio.effectNames || []
        if (q.length === 0 && pane.fxCat === "anim") {
            return pane.animPresets.filter(p => avail.length === 0 || avail.indexOf(p.id) >= 0)
        }
        const out = []
        for (let i = 0; i < avail.length; ++i) {
            const id = avail[i]
            if (pane.fxCat === "anim") {
                if (!pane.animPresets.some(p => p.id === id) && q.length === 0) continue
            } else if (pane.fxCat !== "all" && pane.catOf(id) !== pane.fxCat) {
                continue
            }
            const lbl = Theme.effectLabel(id)
            if (q.length > 0 && !id.toLowerCase().includes(q) && !lbl.toLowerCase().includes(q)) continue
            const preset = pane.animPresets.find(p => p.id === id)
            out.push({ id: id, label: lbl, desc: preset ? preset.desc : "" })
            if (q.length === 0 && out.length >= 40) break
        }
        return out
    }

    FileDialog {
        id: lutDialog
        property int fxIndex: 0
        title: qsTr("Cargar LUT")
        nameFilters: [qsTr("LUT (*.cube *.png *.tif *.tiff)"), qsTr("Todos (*)")]
        onAccepted: Studio.loadLut(pane.insp.clipId, fxIndex, selectedFile)
    }

    // Cabecera de la pila + botón para mostrar/ocultar el selector de efectos
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.s2
        Text {
            Layout.fillWidth: true
            text: qsTr("Pila de efectos (%1)").arg(pane.fxCount)
            color: Theme.text2
            font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
        }
        AbstractButton {
            id: addFxBtn
            visible: pane.fxCount > 0 && !!pane.insp && !!pane.insp.clipData
            hoverEnabled: true
            implicitHeight: 28
            leftPadding: 12; rightPadding: 12
            onClicked: pane.pickerOpen = !pane.pickerOpen
            contentItem: Text {
                text: pane.pickerOpen ? qsTr("Ocultar catálogo") : qsTr("+ Añadir efecto")
                color: pane.pickerOpen ? Theme.text2 : "#d8cbff"
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
            }
            background: Rectangle {
                radius: 5
                color: addFxBtn.hovered ? "#342460" : (pane.pickerOpen ? Theme.surface2 : Theme.accentTint)
                border.color: pane.pickerOpen ? Theme.lineStrong : Theme.accent
            }
        }
    }

    // Pila activa del clip: modelo por CUENTA para no reconstruir deslizadores durante un arrastre
    Repeater {
        model: pane.fxCount
        delegate: Rectangle {
            id: fxCard
            required property int index
            readonly property var modelData: pane.insp.clipData && pane.insp.clipData.fx[index] ? pane.insp.clipData.fx[index] : ({ name: "", params: [] })
            Layout.fillWidth: true
            Layout.preferredHeight: fxCol.implicitHeight + 16
            radius: Theme.radiusButton
            color: Theme.glassBgSoft
            border.width: 0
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
                    IconButton { name: "trash"; tip: qsTr("Quitar efecto"); size: 26; onClicked: Studio.removeEffect(pane.insp.clipId, fxCard.index) }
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
                    clipId: pane.insp.clipId
                    fxIndex: fxCard.index
                    curves: fxCard.modelData.curves || []
                }
                ColorWheels {
                    visible: fxCard.modelData.name === "color_wheels"
                    Layout.fillWidth: true
                    clipId: pane.insp.clipId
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
                        clipId: pane.insp.clipId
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

    // Selector rápido de efectos integrado (abierto automáticamente si el clip no tiene efectos)
    Rectangle {
        visible: pane.showPicker && !!pane.insp && !!pane.insp.clipData
        Layout.fillWidth: true
        Layout.preferredHeight: pickerCol.implicitHeight + 24
        radius: Theme.radiusButton
        color: Theme.glassBgSoft
        border.width: 0

        ColumnLayout {
            id: pickerCol
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
            spacing: Theme.s2

            Text {
                Layout.fillWidth: true
                text: pane.fxCount === 0
                    ? qsTr("Añadir efecto al clip (clic para aplicar)")
                    : qsTr("Añadir otro efecto")
                color: Theme.text2
                font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.Bold }
            }

            TextField {
                id: fxSearchField
                Layout.fillWidth: true
                placeholderText: qsTr("Buscar en %1 efectos…").arg((Studio.effectNames || []).length)
                placeholderTextColor: Theme.text3
                color: Theme.text1
                font { family: Theme.sans; pixelSize: Theme.fontMeta }
                leftPadding: 30
                rightPadding: 10
                onTextChanged: pane.fxSearch = text
                background: Rectangle {
                    implicitHeight: 32
                    radius: Theme.radiusControl
                    color: Theme.ink
                    border { width: fxSearchField.activeFocus ? 1.5 : 1; color: fxSearchField.activeFocus ? Theme.accent : Theme.lineStrong }
                    IconImage {
                        x: 9; anchors.verticalCenter: parent.verticalCenter
                        source: "icons/search.svg"; sourceSize: Qt.size(13, 13); color: Theme.text3
                    }
                }
            }

            // Filtros rápidos por familia
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: [
                        { k: "anim",       t: qsTr("Animador") },
                        { k: "light_blur", t: qsTr("Luz/Blur") },
                        { k: "distort",    t: qsTr("Distorsión") },
                        { k: "color",      t: qsTr("Color") },
                        { k: "all",        t: qsTr("Todos") }
                    ]
                    delegate: AbstractButton {
                        id: catChip
                        required property var modelData
                        readonly property bool cur: pane.fxCat === modelData.k
                        hoverEnabled: true
                        implicitHeight: 26
                        leftPadding: 10; rightPadding: 10
                        onClicked: pane.fxCat = modelData.k
                        contentItem: Text {
                            text: modelData.t
                            color: cur ? Theme.text1 : Theme.text3
                            font { family: Theme.sans; pixelSize: 10; weight: cur ? Font.Bold : Font.Normal }
                        }
                        background: Rectangle {
                            radius: 4
                            color: cur ? "#241c3d" : (catChip.hovered ? Theme.surface3 : Theme.surface2)
                            border.color: cur ? Theme.accent : Theme.line
                        }
                    }
                }
            }

            // Lista de efectos aplicables en 1 clic
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: pane.filteredCatalog
                    delegate: AbstractButton {
                        id: fxRowBtn
                        required property var modelData
                        Layout.fillWidth: true
                        hoverEnabled: true
                        implicitHeight: modelData.desc !== "" ? 50 : 34
                        leftPadding: 12; rightPadding: 12
                        onClicked: {
                            Studio.addEffect(pane.insp.clipId, modelData.id)
                            pane.pickerOpen = false
                        }
                        contentItem: RowLayout {
                            spacing: 8
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.label
                                    elide: Text.ElideRight
                                    color: fxRowBtn.hovered ? Theme.text1 : Theme.text2
                                    font { family: Theme.sans; pixelSize: Theme.fontSmall; weight: Font.DemiBold }
                                }
                                Text {
                                    visible: modelData.desc !== ""
                                    Layout.fillWidth: true
                                    text: modelData.desc
                                    elide: Text.ElideRight
                                    color: Theme.text3
                                    font { family: Theme.sans; pixelSize: 10 }
                                }
                            }
                            Text {
                                text: "+"
                                color: fxRowBtn.hovered ? Theme.interactive : Theme.accentLight
                                font { family: Theme.mono; pixelSize: 14; weight: Font.Bold }
                            }
                        }
                        background: Rectangle {
                            radius: Theme.radiusControl
                            color: fxRowBtn.hovered ? Theme.surface3 : Theme.surface2
                            border.color: fxRowBtn.hovered ? Theme.accent : Theme.line
                        }
                    }
                }
                Text {
                    visible: pane.filteredCatalog.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    Layout.bottomMargin: 4
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No hay efectos que coincidan con «%1».").arg(pane.fxSearch)
                    color: Theme.text3
                    font { family: Theme.sans; pixelSize: Theme.fontMeta }
                }
            }
        }
    }
}
