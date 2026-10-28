// ESCRITORIO · Estudio: títulos. El estilo de un texto (contenido, fuente,
// color, contorno, sombra, caja y animación de entrada/salida) se guarda DENTRO
// del clip (Clip::text, con el estilo en JSON en text.bitmapPath con prefijo
// "style:"), así que deshacer, duplicar y guardar el proyecto lo llevan solos.
// La imagen la dibuja Qt (QPainter) a tamaño de lienzo y con transparencia; el
// motor la compone como cualquier capa.
#pragma once
#include "../../core/timeline/clip.h"
#include <QColor>
#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVariantMap>

namespace dcore {
// El contexto de Vulkan solo se usa como puntero (para crear el efecto de
// máscara); el núcleo ya no lo arrastra.
class VulkanContext;
}

namespace dcore::studio {

// Animación de un clip, al estilo de los "presets" de After Effects: entrada,
// salida y un movimiento continuo en medio. Vale para cualquier clip; en los
// textos va dentro del estilo, en los demás en Clip::text.bitmapPath con
// prefijo "anim:" (ese campo solo lo usa Android para otra cosa en textos).
struct AnimSpec {
    QString in = QStringLiteral("none"), out = QStringLiteral("none");
    double inDur = 0.6, outDur = 0.5;   // s
    QString loop = QStringLiteral("none");   // none · wiggle · pulse · kenburns · float · spin
    double loopAmt = 1.0;               // intensidad 0..3
    QVariantMap toMap() const;
    static AnimSpec fromMap(const QVariantMap& m, const AnimSpec& base);
    static AnimSpec fromMap(const QVariantMap& m);
    bool isNone() const { return in == QLatin1String("none") && out == QLatin1String("none") && loop == QLatin1String("none"); }
    std::string toClipString() const;                     // "anim:{json}"
    static bool fromClip(const Clip& c, AnimSpec* out);
};

// Animación POR LETRA, palabra o línea (como los animadores de texto de After
// Effects, escogidos desde presets). Cada grupo entra con su retardo
// ("stagger") y sale igual; un movimiento continuo opcional los recorre en ola.
// Con algo distinto de "none" el título deja de ser una imagen fija y se pinta
// en cada fotograma (fuente generada, text_letters.cpp).
struct LetterAnim {
    QString in = QStringLiteral("none");    // none · fade · rise · cascade · pop · drop · flip · spin · spread · scramble · typewriter
    QString out = QStringLiteral("none");   // los mismos, al revés
    QString by = QStringLiteral("letter");  // letter · word · line
    QString loop = QStringLiteral("none");  // none · wave · bounce · jitter
    double stagger = 0.05;                  // s entre un grupo y el siguiente
    double dur = 0.5;                       // s de la entrada de cada grupo
    double outDur = 0.35;                   // s de la salida de cada grupo
    double loopAmt = 1.0;
    // Rango de grupos (0..1) al que se aplica la animación, como el selector
    // de rango de After Effects. El retardo se cuenta dentro del rango, así
    // que animar solo la última palabra no deja medio segundo en blanco.
    double rangeStart = 0.0;
    double rangeEnd = 1.0;
    // Serie de pases apilados (como varios animadores de texto de AE). Cada
    // elemento es otro mapa con las mismas claves; se aplican en orden y sus
    // poses se suman (posición, giro), multiplican (escala, opacidad) o
    // combinan (descifrar). El primero es este mismo LetterAnim.
    QVariantList series;
    double clipDur = 3.0;                   // s; lo pone el motor (la salida se cuenta desde el final)
    bool isNone() const { return in == QLatin1String("none") && out == QLatin1String("none") && loop == QLatin1String("none") && series.isEmpty(); }
    QVariantMap toMap() const;
    static LetterAnim fromMap(const QVariantMap& m, const LetterAnim& base);
};

struct TextStyle {
    QString text = QStringLiteral("Escriba su texto");
    QString family = QStringLiteral("Manrope");
    double size = 96;                 // px sobre el lado corto de 1080 (se escala con el lienzo)
    int weight = 800;                 // 100..900
    QColor color = QColor(255, 255, 255);
    int align = 1;                    // 0 izquierda · 1 centro · 2 derecha
    double lineHeight = 1.1;
    double tracking = 0;              // px extra entre letras (a 1080)
    bool stroke = false;  QColor strokeColor = QColor(0, 0, 0);  double strokeWidth = 6;
    bool shadow = true;   QColor shadowColor = QColor(0, 0, 0, 150);  double shadowDist = 6;
    bool box = false;     QColor boxColor = QColor(10, 11, 15, 210);  double boxPad = 28;  double boxRadius = 14;
    // Texto sobre un camino (como la herramienta de After Effects): las
    // letras se colocan a lo largo del trazado, giradas con su tangente. El
    // camino vive en fracciones del lado corto del lienzo, con el origen en
    // el centro (el mismo espacio que las formas libres).
    bool onPath = false;
    dcore::Path path;
    double pathStart = 0.0;           // 0..1: dónde empieza el texto en el camino
    AnimSpec anim{QStringLiteral("pop"), QStringLiteral("fade"), 0.6, 0.4, QStringLiteral("none"), 1.0};
    LetterAnim letters;

    // ── Subtítulos ──────────────────────────────────────────────────────
    // El ancho máximo de una línea, en CARACTERES (0 = sin límite ✓) y el
    // número máximo de líneas (0 = sin límite ✓). Con un ancho, el texto se
    // reparte solo (partiendo por palabras ✓) en vez de depender de los
    // saltos que puso quien lo escribió ✓; con un máximo de líneas, lo que
    // sobra no se dibuja ✓.
    int maxCharsPerLine = 0;
    int maxLines = 0;
    // La VELOCIDAD DE LECTURA (caracteres por segundo ✓): avisa cuando un
    // subtítulo es demasiado rápido para leerse (0 = no se avisa ✓).
    double readingSpeed = 0.0;
    // La ANIMACIÓN del subtítulo (entrada y salida del bloque entero ✓):
    // los doce preajustes de subtitleAnimations() ✓. "none" = la imagen fija
    // de siempre ✓.
    QString subAnim = QStringLiteral("none");
    double subAnimDur = 0.35;      // s de la entrada y de la salida
    // La duración del clip, en segundos: la animación de entrada y de salida
    // se cuentan desde sus extremos ✓.
    double clipDur = 3.0;

    QVariantMap toMap() const;
    static TextStyle fromMap(const QVariantMap& m, const TextStyle& base);
    static TextStyle fromMap(const QVariantMap& m);
    std::string toClipString() const;                     // "style:{json}"
    static bool fromClip(const Clip& c, TextStyle* out);  // false si el clip no es un texto
};

// El camino por defecto al activar «Sobre un camino»: un arco abierto y
// suave, del ancho del lienzo. Se puede editar punto a punto en el visor.
dcore::Path defaultTextPath();

// Reparte el texto en líneas de un ancho máximo (en CARACTERES ✓) y las
// recorta al número máximo de líneas (0 = sin límite en ambos casos ✓).
// Partir por palabras es lo que espera un subtítulo ✓; si una palabra es más
// larga que el ancho, se parte donde toque ✓.
QStringList wrapByChars(const QString& text, int maxChars, int maxLines);

// Los DOCE preajustes de la animación de los subtítulos ✓ (moderados y
// creams ✓): fundido, subir, bajar, crecer, encoger, rebote, pop, escribir,
// palabra a palabra, barrido, lateral y vibración ✓.
//   · "none"    la imagen fija de siempre ✓
//   · "fade"    aparece fundido ✓
//   · "rise"    sube desde abajo ✓
//   · "sink"    baja desde arriba ✓
//   · "grow"    crece en su sitio ✓
//   · "shrink"  se encoge en su sitio ✓
//   · "bounce"  rebota y asienta ✓
//   · "pop"     aparece con un sobreimpulso ✓
//   · "typewriter"  se escribe letra a letra ✓
//   · "words"   aparece palabra a palabra ✓
//   · "wipe"    se revela de izquierda a derecha ✓
//   · "slide"   entra desde un lado ✓
//   · "shake"   una vibración corta al entrar ✓
QStringList subtitleAnimations();

// El estilo POR DEFECTO de los subtítulos: legible y discreto, abajo y
// centrado ✓, con un ancho de línea y una velocidad de lectura razonables ✓
// (los valores de la littered: 42 caracteres por línea y 17 por segundo ✓).
TextStyle defaultSubtitleStyle();

// El camino del texto ya en píxeles del lienzo w×h, y la longitud de la curva.
struct TextPathLayout {
    QPainterPath outline;
    double length = 0.0;
    bool closed = false;
    bool valid() const { return length > 0.5 && !outline.isEmpty(); }
    // Punto y ángulo (grados, sentido de la tangente) a `along` píxeles del
    // principio. En un camino cerrado da la vuelta; en uno abierto, fuera del
    // rango devuelve false (la letra no se dibuja).
    bool place(double along, QPointF* at, double* angleDeg) const;
};
TextPathLayout textPathLayout(const TextStyle& s, int w, int h);

struct RenderedText {
    QImage image;     // RGBA premultiplicado, proporción del lienzo
    QRectF uv;        // caja del texto en 0..1 de la imagen (para el efecto "Escribir")
};

// Lado largo de la imagen: nítida en 1080p y aceptable en 4K.
RenderedText renderText(const TextStyle& s, int canvasW, int canvasH, int longSide = 2560);
// Fotograma de un título animado por letra en el instante t (s desde el
// inicio del clip), a w×h, RGBA8 premultiplicado (rgba debe tener w*h*4).
// Reentrante: lo llaman varios hilos a la vez.
bool renderTextFrame(const TextStyle& s, double t, int w, int h, uint8_t* rgba);

// Rehace las claves de animación del clip: entrada, salida y movimiento
// continuo (opacidad, posición, escala, giro y, para "Escribir" en textos, una
// máscara que se revela letra a letra). Los valores base del clip se respetan.
// `letters` > 0 y `uv` solo para textos.
void applyAnimation(Clip& c, const AnimSpec& a, VulkanContext* ctx, const QRectF& uv = QRectF(), int letters = 0);

} // namespace dcore::studio
