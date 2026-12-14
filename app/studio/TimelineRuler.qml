import QtQuick

// Regla de tiempo: las marcas con su tiempo, la línea de las horas.
//
// La usan las dos vistas de la línea de tiempo (la de pistas y la de capas,
// al estilo de After Effects). Antes cada una tenía su copia: el mismo
// cálculo del paso entre marcas, los mismos palos y el mismo formato de
// tiempo, con dos sitios donde tocar lo mismo.
Rectangle {
    id: ruler

    // Píxeles por segundo.
    property real pps: 50
    // Columna izquierda reservada (en la vista de capas hay una tabla de
    // propiedades a la izquierda: la regla empieza después).
    property real leftW: 0
    property real rulerH: 28
    color: Theme.surface0
    // El color de fondo y el de la línea inferior los fija quien la usa.
    property color lineColor: Theme.line
    // Cómo se escribe el tiempo: "mmss" (1:05) o "tc" (código de tiempo).
    property string timeFormat: "mmss"

    // El paso entre marcas: el más pequeño que deja 76 px entre ellas.
    readonly property real step: {
        const steps = [0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300]
        for (const s of steps) if (s * pps >= 76) return s
        return 600
    }
    readonly property real secondsWidth: Math.max(0, width - leftW)

    Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: ruler.lineColor }

    Repeater {
        model: Math.max(0, Math.floor(ruler.secondsWidth / ruler.pps / ruler.step) + 1)
        delegate: Item {
            id: tick
            required property int index
            readonly property real sec: index * ruler.step
            x: ruler.leftW + sec * ruler.pps
            height: ruler.height
            Rectangle { width: 1; height: 9; y: ruler.height - 9; color: Theme.lineStrong }
            Repeater {
                model: ruler.step * ruler.pps >= 60 ? 4 : 0
                delegate: Rectangle {
                    required property int index
                    x: (index + 1) * (ruler.step * ruler.pps / 5)
                    y: ruler.height - 4
                    width: 1; height: 4
                    color: Theme.lineStrong
                    opacity: 0.45
                }
            }
            Text {
                x: 4; y: 6
                text: {
                    if (ruler.timeFormat === "tc")
                        return ruler.step < 1 ? Studio.timecode(tick.sec * 1e6).slice(3, 11) : Studio.timecode(tick.sec * 1e6).slice(3, 8)
                    const s = Math.floor(tick.sec + 1e-6)
                    const fracMs = Math.round((tick.sec - s) * 100)
                    const frac = fracMs > 0 ? "." + (fracMs % 10 === 0 ? Math.floor(fracMs / 10) : (fracMs < 10 ? "0" + fracMs : fracMs)) : ""
                    const pad = n => (n < 10 ? "0" : "") + n
                    return pad(Math.floor(s / 60)) + ":" + pad(s % 60) + frac
                }
                color: Theme.text3
                font { family: Theme.mono; pixelSize: 12 }
            }
        }
    }
}
