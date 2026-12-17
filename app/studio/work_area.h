// ESCRITORIO · Estudio: el área de trabajo (In/Out) en UNA sola regla.
//
// El área de trabajo tiene tres consumidores que antes tenían reglas
// distintas (y se contradecían):
//
//   · el lienzo de la línea de tiempo (arrastrar el tirador),
//   · el panel de la interfaz (I / O / Shift+I / Ctrl+Shift+I),
//   · el motor (PreviewWorker::setWorkArea, que VALIDABA el rango).
//
// El mínimo del rango es SIEMPRE un fotograma DEL PROYECTO. Con 30 fps un
// fotograma son 33,3 ms: el motor no puede.apply un suelo de 40 ms «a mano»
// (eso ampliaba en silencio un rango que el lienzo daba por bueno).
//
// Todo aquí es puro (sin Qt, sin GPU, sin plataforma): se puede probar en
// cualquier capa, y las tres capas llaman a la MISMA función.
#pragma once
#include <algorithm>
#include <cmath>
#include <utility>

namespace dcore::studio {

// El área de trabajo: un par (inicio, fin) en µs.
// `empty` = no hay rango: la composición entera es área de trabajo (0, 0).
struct WorkRange {
    double startUs = 0.0;
    double endUs = 0.0;
    bool empty = true;

    bool valid() const { return !empty && endUs > startUs; }
    double spanUs() const { return valid() ? endUs - startUs : 0.0; }
};

// Un fotograma del proyecto, en µs. (fps ≤ 0 = 30 fps, como en el resto.)
inline double workFrameUs(double fps) { return 1e6 / std::max(1.0, fps); }

// ¿El rango cubre la composición entera? Entonces el área de trabajo se
// vacía (0, 0 = todo), que es como se guarda en el proyecto.
inline bool workCoversComposition(double startUs, double endUs, double durationUs) {
    return durationUs > 0.0 && startUs <= 0.5 && endUs >= durationUs - 1.0;
}

// Aplica un rango pedido por la interfaz:
//   · lo acota a la composición,
//   · exige un fotograma mínimo (si no, NO se cambia nada),
//   · si cubre la composición entera, lo deja vacío (0, 0).
// Devuelve false si el rango es inválido (más corto que un fotograma): en ese
// caso el llamador no debe tocar nada.
inline bool applyWorkRange(double startUs, double endUs, double durationUs, double fps, WorkRange& out) {
    const double dur = std::max(0.0, durationUs);
    double a = std::clamp(startUs, 0.0, dur);
    double b = std::clamp(endUs, 0.0, dur);
    if (b < a) std::swap(a, b);
    // Un fotograma de margen: el redondeo a fotogramas deja decimales.
    if (b - a < workFrameUs(fps) - 1.0) return false;
    if (workCoversComposition(a, b, dur)) {
        out = WorkRange{0.0, 0.0, true};
        return true;
    }
    out = WorkRange{a, b, false};
    return true;
}

// El tirador que se arrastra: el borde que se mueve empuja al otro si lo
// rebasa (los dos nunca se cruzan) y el rango mínimo es un fotograma.
// Si el resultado sería más corto que un fotograma, NO se mueve (devuelve
// `false`): el rango se queda como estaba.
inline bool dragWorkRange(
    double handleUs, bool isIn, double curStartUs, double curEndUs, double durationUs, double fps, WorkRange& out) {
    const double dur = std::max(0.0, durationUs);
    const double f = workFrameUs(fps);
    const double t = std::clamp(handleUs, 0.0, dur);
    double s = curStartUs;
    double e = curEndUs;
    if (isIn) {
        if (t >= e) e = std::min(dur, t + f); // el In empuja el Out
        s = std::clamp(std::min(t, e - f), 0.0, dur);
    } else {
        if (t <= s) s = std::max(0.0, t - f); // el Out empuja el In
        e = std::clamp(std::max(t, s + f), 0.0, dur);
    }
    if (e - s < f - 1.0) return false; // rango mínimo: un fotograma
    out = WorkRange{s, e, false};
    return true;
}

// El rango que se está VIENDO ahora: durante el arrastre, el del tirador en
// movimiento; si no, el confirmado. Es lo que pintan la regla, las pistas y
// el hit-test: UNA sola fuente de verdad (si la regla leyera los valores
// confirmados, la bandera se quedaba clavada mientras se arrastraba).
inline WorkRange currentWorkRange(
    double committedStartUs, double committedEndUs, double dragStartUs, double dragEndUs, bool dragging) {
    if (dragging) return WorkRange{dragStartUs, dragEndUs, false};
    return WorkRange{committedStartUs, committedEndUs, committedEndUs <= 0.0};
}

// El suelo del motor: si el rango que llega es más corto que un fotograma,
// se amplía a un fotograma (nunca a un valor escrito a mano).
// `long long` = qint64 en Qt 6 (tipos de ancho fijo), sin depender de Qt.
inline long long workAreaFloorEnd(long long startUs, long long endUs, double fps) {
    if (endUs <= 0) return endUs;
    const double f = workFrameUs(fps);
    if (double(endUs - startUs) >= f - 1.0) return endUs;
    return startUs + static_cast<long long>(std::ceil(f));
}

} // namespace dcore::studio
