#pragma once
// NÚCLEO · El historial de fotogramas y la matemática de los efectos de tiempo.
//
// POR QUÉ ESTA PIEZA EXISTE (fase 6 · efectos de tiempo):
//   Los efectos de tiempo (Timewarp, Time Difference, Echo) leen la capa en
//   OTROS instantes, no solo en el actual. El compositor solo exponía el
//   fotograma actual (`inputTex`), así que no se podían hacer: de ahí el
//   "falta historial de fotogramas" que el plan anotaba.
//
//   Aquí vive la parte de DATOS: qué instantes hay en el historial y qué
//   reglas siguen los efectos de tiempo para elegir sus instantes. Las
//   imágenes están en la GPU (render/frame_history.h): el núcleo no sabe
//   qué es una textura, y esta lógica se puede probar en cualquier máquina.
//
// PATRÓN EQUIVALENTE EN EFFECTCRAFT:
//   crates/effects/src/time_fx.rs — el `fetch()` pide al host la capa en
//   varios instantes (`host.self_at`) y `timewarp_source_time` decide cuáles.
//   Las mismas fórmulas están aquí, para que los números coincidan.
#include "../time/time.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace dcore {

// ── La rejilla de fotogramas de la fuente ────────────────────────────────────

// La duración de un fotograma, en microsegundos (0 si la cadencia no se sabe).
//
// OJO con el redondeo: la duración es ENTERA, y todo lo demás se deriva de
// ella con aritmética entera. La primera versión la calculaba en coma
// flotante (1e6/30 = 33333,333…) y el índice de fotograma salía mal por el
// redondeo: un segundo exacto caía en el fotograma 29 en vez del 30. Con
// coma flotante, floor(1e6 / (1e6/30)) = floor(29,999999999999996) = 29.
inline TimeUs frameDurationUs(double fps) {
    if (fps <= 0.0) return 0;
    return TimeUs(std::llround(1e6 / fps));
}

// El índice del fotograma de la fuente que contiene a `pts`.
// Con la rejilla en 0, 33 333, 66 666… el índice 0 es el primero.
inline int64_t frameIndexAt(TimeUs pts, double fps) {
    const TimeUs dur = frameDurationUs(fps);
    if (dur <= 0 || pts <= 0) return 0;
    return int64_t(pts / dur);
}

// El instante del inicio del fotograma que contiene a `pts`.
inline TimeUs frameStartAt(TimeUs pts, double fps) {
    const TimeUs dur = frameDurationUs(fps);
    if (dur <= 0) return pts;
    return frameIndexAt(pts, fps) * dur;
}

// La posición dentro del fotograma: 0 = justo en su comienzo, ~1 = en el
// final. Es la fracción que el Timewarp necesita para saber cuánto pesa
// cada uno de los dos fotogramas que mezcla.
inline double frameFractionAt(TimeUs pts, double fps) {
    const TimeUs dur = frameDurationUs(fps);
    if (dur <= 0) return 0.0;
    const TimeUs start = frameStartAt(pts, fps);
    const double f = double(pts - start) / double(dur);
    return std::clamp(f, 0.0, 0.999999);
}

// ── El historial ──────────────────────────────────────────────────────────────

// La cola circular de los instantes que ya se han dibujado.
//
// Es una estructura de datos, nada de GPU: el motor de dibujo la llena con
// los instantes de cada fotograma que compone, y los efectos de tiempo la
// consultan para saber qué fotogramas tiene alrededor.
//
// UNA REGLA IMPORTANTE: si el tiempo NO avanza (se rebobina, o se salta
// hacia atrás), el historial se vacía. Los fotogramas "pasados" ya no
// valen: entre el fotograma de hace un segundo y el actual puede haber un
// corte entero, y mixinglos daría una imagen que no existe en ningún
// momento de la película.
class FrameHistory {
public:
    explicit FrameHistory(int capacity = 4) { setCapacity(capacity); }

    void setCapacity(int n) {
        capacity_ = std::max(1, n);
        pts_.assign(size_t(capacity_), 0);
        count_ = 0;
        head_ = 0;
    }
    int capacity() const { return capacity_; }
    int count() const { return count_; }
    void clear() { count_ = 0; head_ = 0; }

    // Registra el fotograma actual. Si el instante no es posterior al último
    // (rebobinado o salto atrás), el historial se vacía antes.
    void push(TimeUs pts) {
        if (count_ > 0 && pts <= ptsAt(0)) clear();
        head_ = (head_ + 1) % capacity_;
        pts_[size_t(head_)] = pts;
        if (count_ < capacity_) ++count_;
    }

    // El instante de hace `back` fotogramas (0 = el actual, 1 = el anterior).
    // -1 si no hay tantos.
    TimeUs ptsAt(int back) const {
        if (back < 0 || back >= count_) return -1;
        int idx = head_ - back;
        while (idx < 0) idx += capacity_;
        return pts_[size_t(idx)];
    }
    TimeUs lastPts() const { return count_ > 0 ? ptsAt(0) : -1; }
    bool hasPrevious() const { return count_ >= 2; }
    TimeUs previousPts() const { return ptsAt(1); }

    // ¿El fotograma anterior está lo bastante cerca como para mezclarlo con
    // el actual? Es la condición que hace FALLO que el historial se cruzó
    // con un salto (un corte de escena) o con un retime muy rápido (donde el
    // anterior está a varios fotogramas de distancia y mezclarlo daría una
    // imagen que no existe).
    //
    // El margen es de un fotograma y medio: con un retime de 0,8× (el
    // anterior está a 0,8 fotogramas) sigue valiendo, que es el caso normal
    // de un Timewarp.
    bool contiguous(double fps) const {
        if (count_ < 2) return false;
        const TimeUs dur = frameDurationUs(fps);
        if (dur <= 0) return false;
        const TimeUs gap = ptsAt(0) - ptsAt(1);
        return gap > 0 && gap <= dur + dur / 2;
    }

private:
    int capacity_ = 4;
    int count_ = 0;
    int head_ = 0;
    std::vector<TimeUs> pts_;
};

// ── Los efectos de tiempo ────────────────────────────────────────────────────

namespace timewarp {

// Los métodos del Timewarp de After Effects (los mismos de EffectCraft:
// crates/effects/src/time_fx.rs, spec "ec.time.timewarp").
enum class Method : int {
    WholeFrames = 0,  // sin interpolación: el fotograma entero más cercano
    FrameMix = 1,     // mezcla (disolvencia) entre los dos fotogramas
    PixelMotion = 2,  // con compensación de movimiento (flujo óptico)
};

// El instante de la FUENTE que hay que ver, según el ajuste de After Effects:
// por VELOCIDAD (speed en %) o por FOTOGRAMO de origen.
//
// Idéntico a EffectCraft (timewarp_source_time): con "Speed" el tiempo de la
// fuente es t·speed/100; con "Source Frame" es el fotograma pedido dividido
// por la cadencia.
inline double sourceTime(double t, bool byFrame, double speedPct, double sourceFrame, double fps) {
    if (byFrame) return sourceFrame / fps;
    return t * speedPct / 100.0;
}

// Los dos fotogramas que rodean al instante pedido y la fracción entre ellos.
//
// El fotograma ANTERIOR (a) es el que ya se sabe; el SIGUIENTE (b) hay que
// pedirlo. La fracción (w) dice cuánto pesa cada uno: 0 = todo "a", 1 = todo
// "b".
struct Bracket {
    TimeUs a = 0;   // el fotograma anterior (el que ya está dibujado)
    TimeUs b = 0;   // el siguiente (hay que pedirlo al decodificador)
    float w = 0.f;  // la posición entre ambos (0..1)
    bool valid = false;
};

// Empareja el instante pedido con los dos fotogramas que lo rodean.
// `fps` es la cadencia de la FUENTE (no la de la línea de tiempo): es la que
// decide dónde caen los fotogramas.
inline Bracket bracket(TimeUs srcPts, double fps) {
    Bracket r;
    const TimeUs dur = frameDurationUs(fps);
    if (dur <= 0) { r.a = r.b = srcPts; r.w = 0.f; r.valid = true; return r; }
    const int64_t k = frameIndexAt(srcPts, fps);
    r.a = k * dur;
    r.b = (k + 1) * dur;
    r.w = float(frameFractionAt(srcPts, fps));
    r.valid = true;
    return r;
}

// ¿El método necesita el fotograma vecino? El de fotogramas enteros no
// (muestra el que hay); los otros dos sí (mezclan los dos).
inline bool needsNeighbour(Method m) { return m != Method::WholeFrames; }

// La mezcla de los dos fotogramas con el peso que le toca a cada uno.
// Es la fórmula de After Effects: el resultado es el fotograma "a" con el
// peso (1-w) y el "b" con el peso w… pero OJO: aquí "a" es el ANTERIOR, así
// que el peso w es del ANTERIOR. Se deja explícito para que no se confunda.
inline float mixWeight(float w) { return std::clamp(1.0f - w, 0.0f, 1.0f); }

} // namespace timewarp

// ── Echo (Time › Echo de After Effects / EffectCraft) ────────────────────────
namespace echo {

enum class Operator : int {
    Add = 0,             // suma las copias atenudas (estela luminosa)
    Maximum = 1,         // el máximo de cada canal
    Minimum = 2,         // el mínimo de cada canal
    Screen = 3,          // pantalla: 1 - (1 - a)*(1 - b)
    CompositeBack = 4,   // compone las copias detrás del fotograma actual
    CompositeFront = 5,  // compone las copias delante del fotograma actual
    Blend = 6,           // media ponderada entre todas las copias
};

// Instante de origen de la copia `echoIndex` (1..N) con retardo `echoTimeSec`
// (normalmente negativo para mirar al pasado, ej. -1/30 s).
inline TimeUs echoSourcePts(TimeUs currentPts, int echoIndex, double echoTimeSec) {
    if (echoIndex <= 0) return std::max<TimeUs>(0, currentPts);
    const TimeUs delta = TimeUs(std::llround(double(echoIndex) * echoTimeSec * 1e6));
    return std::max<TimeUs>(0, currentPts + delta);
}

// Peso de la copia `echoIndex` (0 = fotograma actual):
//   w(k) = startingIntensity · decay^k
inline float echoWeight(int echoIndex, float startingIntensity, float decay) {
    const float s = std::max(0.f, startingIntensity);
    const float d = std::clamp(decay, 0.f, 1.f);
    if (echoIndex <= 0) return s;
    return s * std::pow(d, float(echoIndex));
}

// Combina un canal acumulado `acc` con una muestra `sample` ya escalada por su
// peso `w`, según el operador del efecto Echo.
inline float combineChannel(float acc, float sampleScaled, Operator op, float blendWeight = 0.5f) {
    const float a = std::clamp(acc, 0.f, 1.f);
    const float b = std::clamp(sampleScaled, 0.f, 1.f);
    switch (op) {
    case Operator::Add:            return std::clamp(a + b, 0.f, 1.f);
    case Operator::Maximum:        return std::max(a, b);
    case Operator::Minimum:        return std::min(a, b);
    case Operator::Screen:         return 1.f - (1.f - a) * (1.f - b);
    case Operator::CompositeBack:  return std::clamp(a + (1.f - a) * b, 0.f, 1.f);
    case Operator::CompositeFront: return std::clamp(b + (1.f - b) * a, 0.f, 1.f);
    case Operator::Blend:          return std::clamp(a * (1.f - blendWeight) + b * blendWeight, 0.f, 1.f);
    }
    return a;
}

} // namespace echo

// ── Time Difference (Time › Time Difference de After Effects / EffectCraft) ─
namespace time_diff {

// Instante de referencia a `offsetFrames` fotogramas de distancia.
inline TimeUs targetPts(TimeUs currentPts, int offsetFrames, double fps) {
    const TimeUs dur = frameDurationUs(fps);
    if (dur <= 0) return std::max<TimeUs>(0, currentPts);
    const TimeUs target = currentPts + TimeUs(offsetFrames) * dur;
    return std::max<TimeUs>(0, target);
}

// Diferencia por canal entre el fotograma actual (`cur`) y el de referencia
// (`ref`), con ganancia `contrast`. Si `absolute` es true devuelve |cur - ref|·c;
// si es false devuelve la diferencia con signo centrada en gris 0,5.
inline float channelDiff(float cur, float ref, float contrast, bool absolute) {
    const float c = std::max(0.f, contrast);
    const float d = cur - ref;
    if (absolute) return std::clamp(std::fabs(d) * c, 0.f, 1.f);
    return std::clamp(0.5f + d * 0.5f * c, 0.f, 1.f);
}

} // namespace time_diff
} // namespace dcore
