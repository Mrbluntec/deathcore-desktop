pragma Singleton
import QtQuick
import QtCore

// El estado de la herramienta de SEGUIMIENTO (fase B4): la zona (el recuadro
// de la plantilla y su punto, en el lienzo), los ajustes del tracker y el
// estado de la marcha. Los leen la pestaña del inspector (InspTrackerTab) y
// el visor (TrackerOverlay) sin cablear propiedades a mano ✓.
//
// El punto en NDC (−1..1, y abajo positivo: como el resto de posiciones que
// circulan por la app ✓) y la plantilla en px del lienzo (la unidad en la que
// el tracker trabaja de verdad: 32 px a 1080 = el trozo de imagen que sigue).
QtObject {
    id: ts
    property bool mode: false                    // abierto (la pestaña de seguimiento)
    property double ndcX: 0                      // el punto: −1..1 (0 = el centro del lienzo)
    property double ndcY: 0
    property bool placed: false                  // ya se puso el punto en algún rasgo
    // Los ajustes que sobreviven a la sesión (ajustes de herramienta, no del
    // proyecto: el .dcproj no los lleva ✓).
    property int boxW: 32
    property int boxH: 32
    property bool circleMask: false
    property double searchRadius: 16
    property double minScore: 0.25
    // La marcha (el motor manda progreso y fin; lo anota el visor ✓).
    property bool running: false
    property double progress: 0                  // 0..1
    property string lastMessage: ""

    // Colocar el punto en el centro del lienzo al abrir la herramienta por
    // primera vez: mejor empezar de un sitio que de ninguno ✓.
    function begin() {
        mode = true
        if (!placed) { ndcX = 0; ndcY = 0; placed = true }
    }
    function end() { mode = false }
    // Arrastrar el punto (NDC, clampeado para que la plantilla siga en el lienzo).
    function movePoint(nx, ny, boxSizeW, boxSizeH, canvasW, canvasH) {
        const halfX = boxSizeW / canvasW, halfY = boxSizeH / canvasH
        ndcX = Math.max(-1 + halfX, Math.min(1 - halfX, nx))
        ndcY = Math.max(-1 + halfY, Math.min(1 - halfY, ny))
        placed = true
    }
    function reset() {
        running = false
        progress = 0
    }

    // El RECUADRO en la unidad del motor: la región va en PORCENTAJE del
    // lienzo (0..1 ✓, como las máscaras ✓), y el punto está en NDC. Aquí se
    // hace la conversión para que quien escribe en el motor no tenga que
    // saber de las dos unidades ✓.
    //
    // ndc −1..1 → 0..1 de percentage: x va de izquierda a derecha ✓ y la Y
    // va al revés (en NDC, abajo es positivo ✓; en el motor, arriba es 0 ✓).
    function regionPercent() {
        return {
            cx: (ndcX + 1) / 2,
            cy: (1 - ndcY) / 2,
            w: boxW / Math.max(1, cw),
            h: boxH / Math.max(1, ch)
        }
    }
    // El lienzo (en px) hace falta para convertir los px de la plantilla a
    // porcentaje ✓.
    property int cw: 1
    property int ch: 1
    // A quién se le escribe el recuadro: el clip que se está siguiendo ✓
    // (lo pone la pestaña del inspector al abrirse ✓).
    property int clipId: -1
    // Escribe el recuadro en el motor (UNA región, un paso de deshacer ✓).
    function commitRegion() {
        if (clipId <= 0) return
        const r = regionPercent()
        Studio.setTrackerRegion(clipId, { cx: r.cx, cy: r.cy, w: r.w, h: r.h })
    }

    property Settings store: Settings {
        category: "tracker"
        property int boxW: ts.boxW
        property int boxH: ts.boxH
        property bool circleMask: ts.circleMask
        property double searchRadius: ts.searchRadius
        property double minScore: ts.minScore
    }
    // Al arrancar: lo guardado arriba de los valores de fábrica ✓.
    Component.onCompleted: {
        boxW = store.boxW
        boxH = store.boxH
        circleMask = store.circleMask
        searchRadius = store.searchRadius
        minScore = store.minScore
    }
    onBoxWChanged: store.boxW = boxW
    onBoxHChanged: store.boxH = boxH
    onCircleMaskChanged: store.circleMask = circleMask
    onSearchRadiusChanged: store.searchRadius = searchRadius
    onMinScoreChanged: store.minScore = minScore
}