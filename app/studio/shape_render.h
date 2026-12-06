// ESCRITORIO · Estudio: FORMAS animadas (capas de forma de After Effects, en
// fácil): rectángulo, elipse, línea, estrella, polígono y flecha, con relleno,
// contorno y "Dibujar trazo" (Trim Paths): el contorno se dibuja al entrar y
// se borra al salir. Se pintan en cada fotograma como fuente generada.
// El estilo va dentro del clip (Clip::text.bitmapPath = "shape:{json}"),
// igual que los títulos: deshacer, duplicar y guardar lo llevan solos.
//
// La GEOMETRÍA de las formas vive en el núcleo (core/graphics/path.h ✓, los
// mismos caminos que usan las máscaras ✓): aquí solo se decide el estilo y
// se translate al lienzo ✓. Así el dibujo en la GPU (el motor ✓) y el de la
// CPU (el plan B ✓) salen de la MISMA geometría ✓ (una sola verdad ✓).
#pragma once
#include "../../core/graphics/path.h"
#include "../../core/graphics/shape.h"
#include "../../core/interchange/lottie_shapes.h"
#include "text_render.h"
#include <QColor>
#include <QString>
#include <QVariantMap>
#include <vector>

namespace dcore::studio {

// El camino libre por defecto: un triángulo centrado (editable en el lienzo).
// Es lo que nace al elegir «Camino» y no hay trazado todavía.
dcore::Path defaultFreePath();

struct ShapeStyle {
    QString type = QStringLiteral("rect");   // rect · ellipse · line · star · polygon · arrow · path
    double w = 0.6, h = 0.35;                 // tamaño en fracciones del lado corto del lienzo
    double radius = 0.12;                     // esquinas redondeadas (fracción del lado menor)
    int points = 5;                           // estrella y polígono
    double inner = 0.45;                      // radio interior de la estrella
    bool fill = true;
    QColor fillColor = QColor(52, 229, 160);
    bool stroke = false;
    QColor strokeColor = QColor(255, 255, 255);
    double strokeWidth = 10;                  // px sobre el lado corto de 1080
    // Estilo AE del trazo (remates, uniones, guiones, Taper y Ondulación).
    QString strokeCap = QStringLiteral("round");   // round · butt · square
    QString strokeJoin = QStringLiteral("round");  // round · miter · bevel
    double miterLimit = 4.0;
    double dashLength = 0.0, dashGap = 0.0, dashOffset = 0.0;        // px sobre 1080
    double taperStartLength = 0.0, taperEndLength = 0.0;             // 0..100 %
    double taperStartWidth = 0.0, taperEndWidth = 0.0;               // 0..100 %
    double waveAmount = 0.0, waveLength = 60.0, wavePhase = 0.0;     // % · px · °
    QString draw = QStringLiteral("none");    // none · in · inout  (Dibujar trazo)
    double drawIn = 0.8, drawOut = 0.5;       // s
    // Recorte de trazados (como en After Effects): el trazo se recorta entre
    // el inicio y el fin (0..1 de la longitud del trazado) y el rango se
    // puede desplazar en GRADOS alrededor del trazado. El relleno NO se
    // recorta (igual que en After Effects).
    bool trim = false;
    double trimStart = 0.0, trimEnd = 1.0;
    double trimOffset = 0.0;                 // grados
    double clipDur = 3.0;                     // s; lo pone el motor
    // El degradado del RELLENO y del TRAZO (el del "gf"/"gs" de Lottie ✓): si
    // su tipo no es None SUSTITUYE al color plano. Los puntos viven aquí en
    // el MISMO espacio que `w`/`h`/`path`: fracciones del lado corto del
    // lienzo, con el origen en el centro ✓ (el radio del radial es la
    // distancia de p0 a p1 ✓).
    dcore::Gradient fillGradient;
    dcore::Gradient strokeGradient;
    // El booleano del grupo (el "mm" de Lottie ✓): CADA PARTE, en vez de
    // pintarse encima con su estilo, actúa sobre el relleno de lo que hay
    // debajo de ella en el grupo:
    //   · "subtract": la parte BORRA su cobertura (la resta: agujeros ✓);
    //   · "intersect": queda solo el solape de la parte con lo de debajo;
    //   · "none" (el de siempre): las partes se APILAN (que es la unión ✓
    //     para rellenos opacos ✓).
    // Actúa sobre el RELLENO de cada parte que pinta relleno (la geometría la
    // da su camino de relleno ✓); el TRAZO de cada parte sigue pintándose
    // encima, cada uno con su propio recorte ✓. Como en Lottie: modificador
    // del grupo al que pertenece ✓.
    QString merge = QStringLiteral("none");   // none · subtract · intersect
    // El camino libre (type == "path"): vértices con sus tangentes, en
    // fracciones del lado corto del lienzo y con el origen en el centro
    // (el mismo espacio que ShapeStyle::w/h).
    dcore::Path path;
    // Las PARTES del grupo: formas que se dibujan ENCIMA de la principal, cada
    // una con su propio estilo. Es recursivo (una parte puede ser un grupo),
    // como el árbol de formas de After Effects y de Lottie. Vacío = la forma
    // de arriba es la única.
    std::vector<ShapeStyle> parts;
    // Qué parte se está editando: −1 = la forma principal, 0.. = una parte.
    int partIndex = -1;
    AnimSpec anim{QStringLiteral("pop"), QStringLiteral("fade"), 0.5, 0.35, QStringLiteral("none"), 1.0};

    // El orden z del grupo: mueve una parte de su sitio a otro (la última
    // de la lista es la que se dibuja encima). La parte EDITADA sigue siendo
    // la misma, aunque cambie de posición. Devuelve false si el movimiento no
    // se puede hacer (índices fuera de rango).
    bool movePart(int from, int to);

    QVariantMap toMap() const;
    static ShapeStyle fromMap(const QVariantMap& m, const ShapeStyle& base);
    static ShapeStyle fromMap(const QVariantMap& m);
    std::string toClipString() const;                     // "shape:{json}"
    static bool fromClip(const Clip& c, ShapeStyle* out);

    // Convierte la forma paramétrica en un camino libre con sus curvas
    // («Convertir en trazado Bézier» de After Effects). Solo el primer
    // subtrazado: la flecha tiene dos y se queda con el cuerpo.
    bool toFreePath(dcore::Path* out) const;
};

// El contorno de la forma en el lienzo w×h (QPainter). Lo usa el exportador
// a Lottie para escribir vectores en vez de una imagen rasterizada.
// El centro por defecto es el del lienzo; para el exportador a Lottie se
// quiere el origen (0,0), porque la posición la pone la transformada de la
// capa.
QPainterPath shapeOutline(const ShapeStyle& s, int w, int h, double cx = -1.0, double cy = -1.0);

// Las formas de un grupo, con su geometría y su estilo, en el espacio del
// LIENZO (píxeles, con el origen arriba a la izquierda ✓): las dibuja el
// motor en la GPU ✓ (con el mismo rasterizador de caminos que las máscaras ✓)
// y, si no hay rasterizador, en la CPU ✓ (el plan B ✓).
//
// `t` es el instante dentro del clip (s): lo usa «Dibujar trazo» ✓.
std::vector<dcore::ShapeDraw> shapeDraws(const ShapeStyle& s, double t, int w, int h);

// Fotograma de la forma en t (s desde el inicio del clip), w×h, RGBA8 premultiplicado. Reentrante.
// (El plan B: sin rasterizador de caminos en la GPU, la forma se pinta aquí.)
bool renderShapeFrame(const ShapeStyle& s, double t, int w, int h, uint8_t* rgba);
// ¿La imagen de la forma cambia con el instante? Solo con «Dibujar trazo»
// (el contorno avanza y se recoge — de cada parte ✓): el resto de la
// animación de una forma es la transformación de su capa, que no cambia su
// imagen.
bool shapeDependsOnTime(const ShapeStyle& s);
// Caja de la forma en 0..1 del lienzo (para la máscara de "Escribir", que aquí no se usa).
QRectF shapeBounds(const ShapeStyle& s, int w, int h);

// ── La exportación a Lottie: el grupo ENTERO, como vectores ─────────────
// El árbol de la forma, tal cual: la forma como grupo de Lottie ("gr" ✓) y
// cada parte como su grupo de debajo ✓, cada una con su recorte (el "tm"
// aplicado a su trazado ✓), su estilo (relleno y trazo, con sus degradados ✓)
// y, si lleva fusión, su "mm" con los operandos ✓. El archivo reimportado se
// ve exactamente igual ✓.
void shapeStyleToLottieGroups(const ShapeStyle& s, double w, double h,
                              std::vector<dcore::lottie::ShapeGroup>& groups);

} // namespace dcore::studio
