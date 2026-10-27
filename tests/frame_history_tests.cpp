// Deathcore Studio · El historial de fotogramas y la matemática del Timewarp.
//
// Esto es la parte de DATOS de los efectos de tiempo (fase 6): qué instantes
// hay en el historial y qué instantes necesita el Timewarp para mezclar.
//
// Se prueba aparte porque es donde se esconden los errores silenciosos: un
// índice de fotograma mal calculado no da error, da una mezcla de dos
// fotogramas que no corresponden al instante pedido — y eso se ve como "el
// vídeo va a tirones" sin que nadie sepa por qué.
//
// Lo que se comprueba:
//   · la rejilla de fotogramas de la fuente (índice, inicio, fracción);
//   · el historial circular: avanza, se vacía al rebobinar, y avisa cuando
//     los dos últimos instantes no son contiguos;
//   · la matemática del Timewarp (los mismos números que EffectCraft).
#include "core/timeline/frame_history.h"
#include <cmath>
#include <cstdio>
#include <string>

using namespace dcore;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

void near(double got, double want, double tol, const char* what) {
    ++g_checks;
    if (std::fabs(got - want) <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.6f, esperado %.6f +- %.6f)\n", what, got, want, tol);
}
} // namespace

int main() {
    using namespace dcore::timewarp;

    // ── La rejilla de fotogramas ────────────────────────────────────────────
    {
        // 30 fps: un fotograma dura 33 333,33 µs. El índice se calcula con
        // floor, así que el fotograma 0 va de 0 a 33 333 µs.
        near(double(frameDurationUs(30.0)), 33333.0, 1.0, "a 30 fps el fotograma dura 1/30 s");
        check(frameIndexAt(0, 30.0) == 0, "el instante 0 está en el fotograma 0");
        check(frameIndexAt(33'332, 30.0) == 0, "justo antes del final sigue en el fotograma 0");
        check(frameIndexAt(33'334, 30.0) == 1, "pasado el final, en el fotograma 1");
        check(frameIndexAt(1'000'000, 30.0) == 30, "un segundo son 30 fotogramas a 30 fps");
        // El inicio del fotograma: el múltiplo exacto de la duración entera.
        check(frameStartAt(100'000, 30.0) == 99'999, "el inicio del fotograma es un múltiplo de la duración");
        check(frameStartAt(33'333, 30.0) == 33'333, "el segundo fotograma empieza en 33 333");
        check(frameStartAt(66'666, 30.0) == 66'666, "el tercero, en 66 666");
        // La fracción: la posición dentro del fotograma.
        near(frameFractionAt(0, 30.0), 0.0, 1e-9, "en el comienzo, la fracción es 0");
        near(frameFractionAt(16'666, 30.0), 0.5, 0.01, "a mitad de camino, la fracción es 0,5");
        near(frameFractionAt(33'332, 30.0), 0.99997, 0.001, "justo antes del final, la fracción roza 1");
        near(frameFractionAt(66'666, 30.0), 0.0, 1e-9, "en el comienzo del tercer fotograma, la fracción es 0");
        // Un instante negativo (el decoder a veces lo pide) no rompe nada.
        check(frameIndexAt(-1000, 30.0) == 0, "un instante negativo cae en el fotograma 0");
        // Sin cadencia conocida: todo degenera pero no hay división por cero.
        check(frameDurationUs(0.0) == 0, "sin cadencia, la duración es 0");
        check(frameIndexAt(123'456, 0.0) == 0, "sin cadencia, el índice es 0");
        near(frameFractionAt(123'456, 0.0), 0.0, 1e-9, "sin cadencia, la fracción es 0");
    }

    // ── El historial circular ───────────────────────────────────────────────
    {
        FrameHistory h(4);
        check(h.count() == 0, "un historial nuevo está vacío");
        check(h.lastPts() == -1, "un historial vacío no tiene último instante");
        check(!h.hasPrevious(), "un historial vacío no tiene anterior");

        h.push(0);
        check(h.count() == 1, "tras un push hay un fotograma");
        check(h.lastPts() == 0, "el último instante es el que se acaba de meter");
        check(!h.hasPrevious(), "con un solo fotograma no hay anterior");

        h.push(33'333);
        check(h.count() == 2, "tras dos push hay dos fotogramas");
        check(h.hasPrevious(), "con dos fotogramas hay anterior");
        check(h.previousPts() == 0, "el anterior es el primero");
        check(h.ptsAt(0) == 33'333, "ptsAt(0) es el actual");
        check(h.ptsAt(1) == 0, "ptsAt(1) es el anterior");
        check(h.ptsAt(2) == -1, "no hay un tercer fotograma todavía");

        // La cola circular: con capacidad 4, se pueden meter 5 y el primero
        // se recycling.
        h.push(66'666);
        h.push(99'999);
        check(h.count() == 4, "el historial se llena hasta su capacidad");
        h.push(133'332);
        check(h.count() == 4, "pasado el tope, el tamaño no crece");
        check(h.lastPts() == 133'332, "el último es el nuevo");
        check(h.ptsAt(3) == 33'333, "el más viejo se recicla: el cuarto es el que quedó");

        // Rebobinar: el historial se vacía, porque los fotogramas "pasados"
        // ya no valen (puede haber un corte entero entre medias).
        FrameHistory r(4);
        r.push(0);
        r.push(33'333);
        r.push(66'666);
        check(r.count() == 3, "el historial tiene tres fotogramas");
        r.push(33'333);   // hacia atrás
        check(r.count() == 1, "al rebobinar, el historial se vacía y solo queda el nuevo");
        check(r.lastPts() == 33'333, "y el único que queda es el nuevo");
        check(!r.hasPrevious(), "tras rebobinar no hay anterior");

        // Un salto adelante grande (un corte de escena): el historial guarda
        // los instantes, pero contiguity() avisa de que el anterior está
        // demasiado lejos para mezclarlo (hay un corte en medio).
        FrameHistory j(4);
        j.push(0);
        j.push(33'333);
        j.push(10'000'000);
        check(j.count() == 3, "el salto grande no borra el historial");
        check(!j.contiguous(30.0), "pero avisa de que ya no es contiguo");
        // Y el efecto no debe mezclar: eso lo decide quien lo consulta.

        // Contigüidad: los dos últimos instantes separados justo un fotograma.
        FrameHistory c(4);
        c.push(0);
        c.push(33'333);
        check(c.contiguous(30.0), "dos instantes a 30 fps seguidos son contiguos");
        c.push(66'666);
        check(c.contiguous(30.0), "y el siguiente también");
        // Un retime lento (0,8 fotogramas por fotograma dibujado): sigue
        // valiendo para mezclar, porque el anterior está cerca.
        FrameHistory slow(4);
        slow.push(0);
        slow.push(26'666);
        check(slow.contiguous(30.0), "con un retime de 0,8× los dos fotogramas siguen siendo vecinos");
        FrameHistory d(4);
        d.push(0);
        d.push(66'666);
        check(!d.contiguous(30.0), "dos instantes separados dos fotogramas NO son contiguos");
        check(!d.contiguous(0.0), "sin cadencia no se puede afirmar la contigüidad");
    }

    // ── La matemática del Timewarp ─────────────────────────────────────────
    {
        // El ajuste por VELOCIDAD (After Effects "Adjust Time By: Speed"):
        // el tiempo de la fuente es t · speed/100.
        near(sourceTime(2.0, false, 50.0, 0.0, 30.0), 1.0, 1e-9,
             "al 50 % de velocidad, 2 s de línea de tiempo son 1 s de fuente");
        near(sourceTime(2.0, false, 100.0, 0.0, 30.0), 2.0, 1e-9,
             "al 100 %, el tiempo de la fuente es el mismo");
        near(sourceTime(2.0, false, 200.0, 0.0, 30.0), 4.0, 1e-9,
             "al 200 % (acelerado), la fuente avanza el doble");
        // El ajuste por FOTOGRAMO de origen ("Source Frame"): el fotograma
        // pedido, dividido por la cadencia.
        near(sourceTime(2.0, true, 50.0, 90.0, 30.0), 3.0, 1e-9,
             "el fotograma 90 a 30 fps son 3 s de fuente");
        near(sourceTime(2.0, true, 50.0, 60.0, 24.0), 2.5, 1e-9,
             "el fotograma 60 a 24 fps son 2,5 s de fuente");

        // El emparejamiento: el instante pedido cae entre dos fotogramas.
        Bracket b = bracket(50'000, 30.0);
        check(b.valid, "el emparejamiento es válido");
        check(b.a == 33'333, "el fotograma anterior es el 1 (33 333 µs)");
        check(b.b == 66'666, "el siguiente es el 2 (66 666 µs)");
        near(b.w, 50'000.0 / 33'333.0 - 1.0, 0.01, "la fracción es la posición dentro del fotograma");
        check(b.w > 0.49 && b.w < 0.51, "a mitad de camino, la fracción es ~0,5");

        // Justo en el comienzo de un fotograma: la fracción es 0 (todo peso
        // para el fotograma entero).
        Bracket b0 = bracket(66'666, 30.0);
        near(b0.w, 0.0, 1e-6, "en el comienzo del fotograma, la fracción es 0");
        check(b0.a == 66'666, "y el anterior es ese mismo fotograma");

        // Sin cadencia: todo degenera a un único fotograma.
        Bracket bn = bracket(50'000, 0.0);
        check(bn.valid, "sin cadencia el emparejamiento sigue siendo válido");
        check(bn.a == bn.b, "pero los dos fotogramas son el mismo");
        near(bn.w, 0.0, 1e-9, "y la fracción es 0");

        // Qué métodos necesitan el fotograma vecino.
        check(!needsNeighbour(Method::WholeFrames), "los fotogramas enteros no necesitan vecino");
        check(needsNeighbour(Method::FrameMix), "la mezcla sí lo necesita");
        check(needsNeighbour(Method::PixelMotion), "el movimiento de píxeles también");

        // El peso de la mezcla: el peso w es del fotograma ANTERIOR, así que
        // el peso del actual es 1-w.
        near(mixWeight(0.0), 1.0, 1e-6, "con w=0 todo el peso es del actual");
        near(mixWeight(1.0), 0.0, 1e-6, "con w=1 todo el peso es del anterior");
        near(mixWeight(0.25), 0.75, 1e-6, "en medio, se reparten");
    }

    // ── La matemática de Echo y Time Difference ────────────────────────────
    {
        using namespace dcore::echo;
        check(echoSourcePts(100'000, 1, -0.033333) == 66'667, "Echo: primera copia un fotograma atrás");
        check(echoSourcePts(20'000, 2, -0.033333) == 0, "Echo: el instante de origen no baja de 0");
        near(echoWeight(0, 1.0f, 0.5f), 1.0, 1e-6, "Echo: peso inicial (k=0) = startingIntensity");
        near(echoWeight(1, 1.0f, 0.5f), 0.5, 1e-6, "Echo: peso k=1 = startingIntensity * decay");
        near(echoWeight(3, 1.0f, 0.5f), 0.125, 1e-6, "Echo: peso k=3 = startingIntensity * decay^3");
        near(combineChannel(0.4f, 0.3f, Operator::Add), 0.7, 1e-6, "Echo Add suma las intensidades");
        near(combineChannel(0.4f, 0.7f, Operator::Maximum), 0.7, 1e-6, "Echo Maximum toma el mayor");
        near(combineChannel(0.4f, 0.7f, Operator::Minimum), 0.4, 1e-6, "Echo Minimum toma el menor");
        near(combineChannel(0.5f, 0.5f, Operator::Screen), 0.75, 1e-6, "Echo Screen: 1 - (1-0.5)*(1-0.5) = 0.75");

        using namespace dcore::time_diff;
        check(targetPts(100'000, -1, 30.0) == 66'667, "Time Difference: -1 fotograma a 30 fps resta 33 333 µs");
        check(targetPts(10'000, -2, 30.0) == 0, "Time Difference: se sujeta en 0 µs si mira antes del inicio");
        near(channelDiff(0.6f, 0.6f, 2.0f, true), 0.0, 1e-6, "Time Difference absoluto: sin cambio = negro (0)");
        near(channelDiff(0.7f, 0.5f, 2.0f, true), 0.4, 1e-6, "Time Difference absoluto: |0.7 - 0.5| * 2 = 0.4");
        near(channelDiff(0.6f, 0.6f, 2.0f, false), 0.5, 1e-6, "Time Difference con signo: sin cambio = gris medio (0.5)");
        near(channelDiff(0.7f, 0.5f, 2.0f, false), 0.7, 1e-6, "Time Difference con signo: cambio positivo sube de 0.5");
    }

    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
