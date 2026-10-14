import QtQuick
import QtQuick.Layouts
import DeathcoreStudio

// Ruedas de color (efecto «color_wheels»): sombras (lift), medios (gamma) y
// luces (gain). El disco empuja el color sin cambiar el brillo; la barra de
// debajo sube o baja el brillo de ese rango. Doble clic en el disco = centro.
ColumnLayout {
    id: cw
    property int clipId: 0
    property int fxIndex: 0
    property var params: []               // los del efecto (name, def, keys…)
    spacing: 8
    function val(name) {
        for (const p of cw.params) if (p.name === name) return Project.evaluate(p, Studio.position)
        return name === "saturation" ? 1 : 0
    }
    // rueda → (r, g, b) de media cero (no cambia el brillo): ejes de color YUV
    function raw(x, y) {                  // x = +azul/−amarillo, y = +rojo/−cian (−1..1)
        const r = 1.140 * y, g = -0.395 * x - 0.581 * y, b = 2.032 * x
        const m = (r + g + b) / 3
        return [(r - m) * 0.6, (g - m) * 0.6, (b - m) * 0.6]
    }
    function toRgb(x, y) { return raw(x, y).map(v => Math.max(-1, Math.min(1, v))) }
    // inversa exacta (mínimos cuadrados sobre los dos ejes) para dibujar el punto
    readonly property var bu: raw(1, 0)
    readonly property var bv: raw(0, 1)
    function fromRgb(r, g, b) {
        const c = [r, g, b], u = cw.bu, v = cw.bv
        const uu = u[0]*u[0] + u[1]*u[1] + u[2]*u[2], vv = v[0]*v[0] + v[1]*v[1] + v[2]*v[2], uv = u[0]*v[0] + u[1]*v[1] + u[2]*v[2]
        const cu = c[0]*u[0] + c[1]*u[1] + c[2]*u[2], cv = c[0]*v[0] + c[1]*v[1] + c[2]*v[2]
        const det = uu * vv - uv * uv
        if (Math.abs(det) < 1e-9) return [0, 0]
        return [Math.max(-1, Math.min(1, (cu * vv - cv * uv) / det)), Math.max(-1, Math.min(1, (cv * uu - cu * uv) / det))]
    }
    function setWheel(prefix, x, y) {
        const c = toRgb(x, y)
        Studio.setProperty(cw.clipId, cw.fxIndex, prefix + "_r", c[0])
        Studio.setProperty(cw.clipId, cw.fxIndex, prefix + "_g", c[1])
        Studio.setProperty(cw.clipId, cw.fxIndex, prefix + "_b", c[2])
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: [{ p: "lift", t: qsTr("Sombras") }, { p: "gamma", t: qsTr("Medios") }, { p: "gain", t: qsTr("Luces") }]
            delegate: ColumnLayout {
                id: wheel
                required property var modelData
                readonly property var pos: cw.fromRgb(cw.val(modelData.p + "_r"), cw.val(modelData.p + "_g"), cw.val(modelData.p + "_b"))
                Layout.fillWidth: true
                Layout.preferredWidth: 1             // tres columnas IGUALES (antes el ancho del rótulo descuadraba los discos)
                Layout.alignment: Qt.AlignTop
                spacing: 4
                Text { Layout.alignment: Qt.AlignHCenter; text: wheel.modelData.t; color: Theme.text2; font { family: Theme.sans; pixelSize: Theme.fontMeta; weight: Font.DemiBold } }
                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: width
                    Rectangle {
                        id: disc
                        anchors.fill: parent
                        radius: width / 2
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0; color: "#6b6a2a" }   // amarillo (−azul)
                            GradientStop { position: 0.5; color: "#3a3d46" }
                            GradientStop { position: 1; color: "#2a3f7a" }   // azul
                        }
                        border.color: Theme.lineStrong
                        Rectangle { anchors.fill: parent; radius: width / 2; color: "transparent"; border.width: 0
                            gradient: Gradient {
                                GradientStop { position: 0; color: Qt.rgba(0.8, 0.25, 0.25, 0.45) }   // rojo arriba
                                GradientStop { position: 0.5; color: "transparent" }
                                GradientStop { position: 1; color: Qt.rgba(0.2, 0.7, 0.7, 0.45) }     // cian abajo
                            }
                        }
                        Rectangle { width: 1; height: parent.height * 0.8; anchors.centerIn: parent; color: Qt.rgba(1, 1, 1, 0.15) }
                        Rectangle { height: 1; width: parent.width * 0.8; anchors.centerIn: parent; color: Qt.rgba(1, 1, 1, 0.15) }
                        Rectangle {
                            width: 12; height: 12; radius: 6
                            color: "white"; border.color: Theme.ink; border.width: 2
                            x: (wheel.pos[0] * 0.5 + 0.5) * disc.width - 6
                            y: (0.5 - wheel.pos[1] * 0.5) * disc.height - 6
                        }
                        MouseArea {
                            anchors.fill: parent
                            preventStealing: true
                            function apply(m) {
                                let x = (m.x / width - 0.5) * 2, y = (0.5 - m.y / height) * 2
                                const d = Math.hypot(x, y); if (d > 1) { x /= d; y /= d }
                                cw.setWheel(wheel.modelData.p, x * (m.modifiers & Qt.ShiftModifier ? 0.3 : 1), y * (m.modifiers & Qt.ShiftModifier ? 0.3 : 1))
                            }
                            onPressed: (m) => { Studio.beginGesture(); apply(m) }
                            onPositionChanged: (m) => apply(m)
                            onReleased: Studio.endGesture(true)
                            onDoubleClicked: { Studio.beginGesture(); cw.setWheel(wheel.modelData.p, 0, 0); Studio.endGesture(true) }
                        }
                    }
                }
                // brillo del rango
                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 16
                    readonly property real v: cw.val(wheel.modelData.p + "_y")
                    Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: Theme.surface3 }
                    Rectangle { x: (parent.v * 0.5 + 0.5) * (parent.width - 10); anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; radius: 5; color: Theme.text1 }
                    MouseArea {
                        anchors.fill: parent
                        preventStealing: true
                        function apply(m) { Studio.setProperty(cw.clipId, cw.fxIndex, wheel.modelData.p + "_y", Math.max(-1, Math.min(1, (m.x / width - 0.5) * 2))) }
                        onPressed: (m) => { Studio.beginGesture(); apply(m) }
                        onPositionChanged: (m) => apply(m)
                        onReleased: Studio.endGesture(true)
                        onDoubleClicked: Studio.setProperty(cw.clipId, cw.fxIndex, wheel.modelData.p + "_y", 0)
                    }
                }
            }
        }
    }
    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Disco: color · barra: brillo · ⇧ = fino · doble clic = neutro"); color: Theme.text3; font { family: Theme.sans; pixelSize: Theme.fontMeta } }
}
