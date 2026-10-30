#pragma once
// ESCRITORIO · Caminos vectoriales (Bézier) del núcleo.
//
// Un camino es una lista de vértices con sus tangentes: cada vértice tiene la
// tangente de entrada (hacia el anterior) y la de salida (hacia el
// siguiente) ✓. Es el mismo modelo que usa el importador de Lottie ✓
// (`core/interchange/lottie_shapes.h` ✓): al compartirlo, el importador y
// el exportador no son dos verdades ✓ y las máscaras de las capas (que son
// caminos ✓) usan el mismo.
//
// Las coordenadas están en el espacio de la capa: el origen (0,0) es el
// centro del lienzo y la unidad es el píxel.
#include <cstdint>
#include <vector>

namespace dcore {

// Un vértice de un camino.
struct PathVertex {
    float x = 0, y = 0;          // el punto
    float inX = 0, inY = 0;      // tangente de entrada (relativa al punto)
    float outX = 0, outY = 0;    // tangente de salida (relativa al punto)
    bool closed = false;         // el camino cierra (el último punto une con el primero)
};

// Un camino: una lista de vértices (mínimo 3 para tener área ✓).
struct Path {
    std::vector<PathVertex> vertices;

    bool empty() const { return vertices.size() < 3; }
    // La caja que encierra los vértices (no las curvas ✓).
    void bounds(float& x0, float& y0, float& x1, float& y1) const;
};

// Un rectángulo con las esquinas redondeadas (la máscara por defecto ✓).
Path rectanglePath(float cx, float cy, float w, float h, float radius = 0.f);

// Una elipse (cuatro tramos de Bézier ✓, como la de Qt ✓).
Path ellipsePath(float cx, float cy, float w, float h);

// Una estrella (los vértices alternan entre el radio exterior y el interior
// ✓) o un polígono (con `inner` >= 1, todos al mismo radio ✓).
Path starPath(float cx, float cy, float w, float h, int points, float inner);

// Una línea horizontal (un camino abierto de dos puntos ✓).
Path linePath(float cx, float cy, float w);

// La flecha: el CUERPO (una línea) y la PUNTA (dos líneas) ✓. Son dos
// subtrazados: la flecha no tiene relleno (se dibuja solo con su trazo ✓).
void arrowPaths(float cx, float cy, float w, float h, Path* body, Path* head);

// La longitud del camino (la de la curva ✓, no la de la polilínea de
// control): hace falta para el recorte de trazados ✓.
float pathLength(const Path& p);

// Recorta el camino: deja visible el tramo que va del `startPct`% al
// `endPct`% de la longitud, desplazado `offsetDeg` grados alrededor del
// camino (el "escribir en" de After Effects ✓). Devuelve los trozos
// resultantes (uno, o dos si el rango da la vuelta ✓).
std::vector<Path> trimPath(const Path& p, double startPct, double endPct, double offsetDeg);

// Un punto de la polilínea en que se descompone un camino ✓.
struct PathPoint {
    float x = 0, y = 0;
};

// Descompone el camino en una polilínea (la curva de verdad, con los puntos
// de control ✓). `tolerance` es el error máximo admisible, en las mismas
// unidades del camino (píxeles del lienzo ✓): cuanto menor, más puntos y
// más fiel.
//
// Es el paso previo del renderizador de caminos en la GPU ✓: la GPU no sabe
// de Bézier ✓, así que hay que descomponerla en CPU ✓ y enviarle los
// triángulos ✓.
std::vector<PathPoint> tessellate(const Path& p, float tolerance = 0.5f);

// Un triángulo del relleno, en el espacio de la capa.
struct PathTriangle {
    PathPoint a, b, c;
};

// Triangula el RELLENO del camino (triangulación de oído). Es el paso que
// convierte la polilínea en triángulos para la GPU: no hace falta un
// rasterizador de caminos en el núcleo. Los caminos abiertos se cierran; los
// agujeros y los caminos que se cruzan no están soportados (devuelve lo que
// pueda triangular).
std::vector<PathTriangle> fillTriangles(const Path& p, float tolerance = 0.5f);

// Triangula el TRAZO de ancho `width` (centrado en el camino). Los tramos y
// las uniones se solapan a propósito: el renderizador los usa con el
// `stencil` (invertir la cobertura), así que el solape no suma alfa. Los
// extremos abiertos llevan tapa redonda.
std::vector<PathTriangle> strokeTriangles(const Path& p, float width, float tolerance = 0.5f);

// Los vértices que se suben a la GPU: una lista plana de triángulos (tres
// vértices por triángulo, sin índices). El relleno y el trazo van en listas
// separadas porque el trazo se dibuja con el `stencil`.
struct PathMeshVertex {
    float x = 0, y = 0;
};
struct PathMesh {
    std::vector<PathMeshVertex> fill;
    std::vector<PathMeshVertex> stroke;
};
PathMesh buildPathMesh(const Path& p, float strokeWidth, float tolerance = 0.5f);

// La malla de UNA FORMA: el relleno de un camino (si lo hay: `fill` puede ser
// nulo) y el trazo de uno o varios (la flecha tiene dos subtrazados ✓).
//
// El relleno va antes que el trazo en la lista de vértices ✓ (el trazo se
// dibuja con el stencil, y necesita su sitio después del relleno ✓).
PathMesh buildShapeMesh(const Path* fill, const std::vector<Path>& strokes,
                         float strokeWidth, float tolerance = 0.5f);

} // namespace dcore
