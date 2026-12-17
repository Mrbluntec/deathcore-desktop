// Deathcore Studio · El área de trabajo (In/Out) y la línea de tiempo.
//
// Estas pruebas cubren lo que una CAPTURA ESTÁTICA no enseña: qué pasa
// CUANDO se hace clic, CUANDO se arrastra y CUANDO el rango es más corto de
// lo que el mínimo permite. Los defectos que se colaron (la bandera clavada
// durante el arrastre, la franja del tirador que se comía los clics de los
// clips, el mínimo duplicado con 40 ms escritos a mano) sólo se ven aquí.
//
// El núcleo de estas reglas es PURO (work_area.h, timeline_hit.cpp): sin QML,
// sin motor, sin GPU. Por eso la prueba corre en cualquier máquina.
#include "gpu_skip.h"
#include "../app/studio/timeline_hit.h"
#include "../app/studio/timeline_layout.h"
#include "../app/studio/text_editing.h"
#include "../app/studio/work_area.h"
#include <QCoreApplication>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

using namespace dcore::studio;

namespace {

int g_checks = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

void near(double a, double b, const std::string& what, double tol = 0.5) {
    check(std::abs(a - b) <= tol, what + " (obtenido " + std::to_string(a) + ", esperado " + std::to_string(b) + ")");
}

// Una pista con un clip. El layout se construye con la misma forma que usa
// la interfaz (Studio.tracks → TimelineLayout::rebuild).
QVariantList pistaConClip(int id, double startUs, double durUs) {
    QVariantMap clip;
    clip.insert(QStringLiteral("id"), id);
    clip.insert(QStringLiteral("start"), startUs);
    clip.insert(QStringLiteral("duration"), durUs);
    clip.insert(QStringLiteral("kind"), QStringLiteral("video"));
    QVariantMap row;
    row.insert(QStringLiteral("index"), 0);
    row.insert(QStringLiteral("label"), QStringLiteral("V1"));
    row.insert(QStringLiteral("isAudio"), false);
    row.insert(QStringLiteral("clips"), QVariantList{clip});
    return QVariantList{row};
}

// ── 1. El tirador NO puede tapar los clips (A-2) ────────────────────────
// El tirador vive SÓLO en la regla. En las pistas, el área de trabajo es
// sólo el apagado: si no, sus 12 px eran una banda muerta por la que no se
// podía seleccionar ni recortar un clip cuyo borde caía bajo el In.
void pruebaTiradorNoTapaClips() {
    TimelineLayout layout;
    layout.rebuild(pistaConClip(7, 500'000.0, 2'000'000.0), 64.0);

    TimelineHitScene scene;
    scene.layout = &layout;
    scene.pps = 100.0; // 100 px por segundo
    scene.scrollX = 0.0;
    scene.scrollY = 0.0;
    scene.workStartUs = 1'000'000.0; // el In: a los 100 px + el margen
    scene.workEndUs = 2'000'000.0;

    const double inX = TimelineLayout::xOf(scene.workStartUs, scene.pps, scene.scrollX);
    const double outX = TimelineLayout::xOf(scene.workEndUs, scene.pps, scene.scrollX);

    // En las PISTAS: el borde del In cae dentro del clip (el clip va de 0,5 s
    // a 2,5 s) → el clic es del CLIP, no del tirador.
    const double yPista = TimelineLayout::kRulerHeight + 20.0;
    const TimelineHit hIn = timelineHitTest(scene, QPointF(inX, yPista));
    check(hIn.kind != TimelineHitKind::WorkIn && hIn.kind != TimelineHitKind::WorkOut,
        "el tirador NO se agarra en las pistas (el In)");
    check(hIn.kind == TimelineHitKind::ClipBody || hIn.kind == TimelineHitKind::TrimLeft ||
              hIn.kind == TimelineHitKind::TrimRight || hIn.kind == TimelineHitKind::RollEdge,
        "el clic bajo el In devuelve el clip, no el tirador");
    check(hIn.clipId == 7, "el clip bajo el In es el que se elige");

    const TimelineHit hOut = timelineHitTest(scene, QPointF(outX, yPista));
    check(hOut.kind != TimelineHitKind::WorkIn && hOut.kind != TimelineHitKind::WorkOut,
        "el tirador NO se agarra en las pistas (el Out)");
    check(hOut.clipId == 7, "el clip bajo el Out es el que se elige");

    // En la REGLA: el tirador SÍ se reconoce (es donde se dibuja la bandera).
    const TimelineHit rIn = timelineHitTest(scene, QPointF(inX, 20.0));
    check(rIn.kind == TimelineHitKind::WorkIn, "en la regla, el In se agarra");
    const TimelineHit rOut = timelineHitTest(scene, QPointF(outX, 20.0));
    check(rOut.kind == TimelineHitKind::WorkOut, "en la regla, el Out se agarra");

    // Y el marcador de la regla sigue vivo (lejos del tirador).
    scene.markers =
        QVariantList{QVariantMap{{QStringLiteral("t"), 3'000'000.0}, {QStringLiteral("name"), QStringLiteral("m")}}};
    const double mx = TimelineLayout::xOf(3'000'000.0, scene.pps, scene.scrollX);
    const TimelineHit hm = timelineHitTest(scene, QPointF(mx, 8.0));
    check(hm.kind == TimelineHitKind::Marker && hm.markerIndex == 0, "el marcador de la regla se sigue reconociendo");
}

// ── 2. El mínimo del rango: UN fotograma del proyecto, en las dos capas ──
// El lienzo y el motor tenían reglas distintas: el lienzo, un fotograma; el
// motor, 40 ms escritos a mano (que a 30 fps ampliaba el rango en silencio).
void pruebaMinimoUnico() {
    const double fps = 30.0;
    const double frame = workFrameUs(fps);
    near(frame, 1'000'000.0 / 30.0, "un fotograma a 30 fps son 33,3 ms");
    check(std::abs(frame - 40'000.0) > 1.0, "el mínimo NO es el 40 ms escrito a mano");

    // El motor: el suelo es el MISMO fotograma.
    const long long fin = workAreaFloorEnd(0, 10'000, fps);
    near(double(fin), std::ceil(frame), "el suelo del motor es un fotograma del proyecto");
    check(fin > 10'000, "un rango de 10 ms se amplía (no se queda corto)");
    // Un rango que ya es largo no se toca.
    check(workAreaFloorEnd(0, 1'000'000, fps) == 1'000'000, "un rango largo no se toca");

    // El lienzo: la misma regla, con el mismo mínimo.
    WorkRange r;
    check(!dragWorkRange(0.0, true, 0.0, 10'000.0, 10'000'000.0, fps, r),
        "el lienzo NO admite un rango más corto que un fotograma");
    check(!applyWorkRange(0.0, 10'000.0, 10'000'000.0, fps, r),
        "la interfaz NO admite un rango más corto que un fotograma");

    // Un fotograma entero: se acepta (con el margen del redondeo).
    check(applyWorkRange(1'000'000.0, 1'000'000.0 + frame, 10'000'000.0, fps, r),
        "un fotograma entero es un rango válido");

    // La misma regla con OTRO fps: el mínimo cambia con el proyecto.
    near(workFrameUs(60.0), 1'000'000.0 / 60.0, "a 60 fps el mínimo es un fotograma de 60");
    near(double(workAreaFloorEnd(0, 10'000, 60.0)), std::ceil(workFrameUs(60.0)),
        "el suelo del motor sigue al fps del proyecto");
}

// ── 3. La bandera sigue al tirador durante el arrastre (A-1) ─────────────
// Lo que se pinta (la regla) y lo que se comprueba (el hit-test) leen el
// MISMO par: durante el arrastre, el del tirador en movimiento.
void pruebaElRangoSigueAlArrastre() {
    // Sin arrastre: el rango confirmado.
    WorkRange quieto = currentWorkRange(1'000'000.0, 2'000'000.0, 0.0, 0.0, false);
    near(quieto.startUs, 1'000'000.0, "sin arrastre, el In es el confirmado");
    near(quieto.endUs, 2'000'000.0, "sin arrastre, el Out es el confirmado");

    // Con arrastre: el rango del tirador en movimiento (es lo que se pinta).
    WorkRange movido = currentWorkRange(1'000'000.0, 2'000'000.0, 1'500'000.0, 2'000'000.0, true);
    near(movido.startUs, 1'500'000.0, "arrastrando, el In es el del tirador");
    near(movido.endUs, 2'000'000.0, "arrastrando, el Out es el del tirador");

    // El arrastre cambia el valor pintado (y no se queda clavado).
    check(movido.startUs != quieto.startUs, "el arrastre cambia el valor que se pinta");

    // El tirador que empuja al otro: el In rebasa al Out y el Out cede.
    WorkRange empujado;
    check(dragWorkRange(2'500'000.0, true, 1'000'000.0, 2'000'000.0, 10'000'000.0, 30.0, empujado),
        "el In puede rebasar al Out");
    near(empujado.endUs - empujado.startUs, workFrameUs(30.0), "el rango empujado conserva el mínimo", 1.0);
    check(empujado.startUs >= 2'000'000.0 - 1.0, "el In empujado no queda antes del Out");

    // El rango nunca sale de la composición.
    WorkRange fuera;
    check(dragWorkRange(-500'000.0, true, 1'000'000.0, 2'000'000.0, 10'000'000.0, 30.0, fuera),
        "arrastrar el In fuera de la cabeza sigue siendo un rango válido");
    check(fuera.startUs >= 0.0, "el In no puede quedar antes del principio");
}

// ── 4. El guardián de la edición de texto (B-1) ──────────────────────────
// Con un campo de texto enfocado, los atajos de la línea de tiempo se
// apartan: si no, «Ctrl+Shift+I» limpiaba el área de trabajo en silencio
// mientras la persona escribía.
namespace {
// Un objeto con una clase que se parece a un campo de texto (la detección
// es por nombre de clase, que es como funciona en Qt).
class FakeTextInput : public QObject {
    Q_OBJECT
};
} // namespace

void pruebaDeteccionDeTexto() {
    check(isTextEditingClass("QQuickTextInput"), "TextInput es edición de texto");
    check(isTextEditingClass("QQuickTextEdit"), "TextEdit es edición de texto");
    check(isTextEditingClass("QQuickTextField"), "TextField es edición de texto");
    check(!isTextEditingClass("QQuickItem"), "un item normal no es edición de texto");
    check(!isTextEditingClass("QQuickRectangle"), "un rectángulo no es edición de texto");
    check(!isTextEditingObject(nullptr), "sin foco no hay edición de texto");
    QObject normal;
    check(!isTextEditingObject(&normal), "un objeto normal no es edición de texto");
    FakeTextInput fake;
    check(isTextEditingObject(&fake), "un campo de texto (por clase) SÍ es edición de texto");
}

// ── 5. La regla pinta el rango que se está VIENDO (A-1, guardián) ───────
// La bandera se quedaba clavada durante el arrastre porque la regla leía los
// valores CONFIRMADOS (que sólo cambian al soltar) en vez del rango que se
// está viendo. Aquí se vigila el código: la regla tiene que leer el par del
// arrastre (workRangeNow) y no los valores confirmados.
void pruebaLaReglaPintaElRangoQueSeVe() {
    std::ifstream f("app/studio/timeline_canvas.cpp", std::ios::binary);
    if (!f) {
        check(false, "no se encuentra app/studio/timeline_canvas.cpp (¿directorio de trabajo?)");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const size_t a = src.find("void TimelineCanvas::paintRuler(");
    const size_t b = src.find("void TimelineCanvas::paintTracks(", a);
    if (a == std::string::npos || b == std::string::npos) {
        check(false, "no se encuentra paintRuler en timeline_canvas.cpp");
        return;
    }
    const std::string cuerpo = src.substr(a, b - a);
    check(cuerpo.find("workRangeNow()") != std::string::npos,
        "la regla pinta el rango que se está viendo (workRangeNow())");
    check(cuerpo.find("workStartUs_") == std::string::npos,
        "la regla NO lee el In confirmado (workStartUs_): se quedaría clavada al arrastrar");
    check(cuerpo.find("workEndUs_") == std::string::npos,
        "la regla NO lee el Out confirmado (workEndUs_): se quedaría clavado al arrastrar");
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    pruebaTiradorNoTapaClips();
    pruebaMinimoUnico();
    pruebaElRangoSigueAlArrastre();
    pruebaDeteccionDeTexto();
    pruebaLaReglaPintaElRangoQueSeVe();
    if (g_fail) {
        std::cerr << "dcore_timeline_work_tests: " << g_fail << " fallo(s) de " << g_checks << " comprobaciones.\n";
        return 1;
    }
    std::cout << "dcore_timeline_work_tests: " << g_checks << " comprobaciones correctas.\n";
    return 0;
}

#include "timeline_work_tests.moc"
