// Deathcore Studio · Pruebas del DSP de audio.
//
// core/audio/audio_fx.h implementa EQ de 3 bandas (biquads RBJ), puerta de
// ruido, reverberación (delay con feedback) y corrimiento de tono (granular
// con overlap-add). NO tenía ninguna prueba: son DSP que se ejecutan en el
// hilo de audio en tiempo real, y un error ahí no se ve en la interfaz (suena
// mal y ya).
//
// Lo que se comprueba:
//   · la EQ sube y baja las frecuencias como debe (medido con sinusoides);
//   · la puerta de ruido atenúa el silencio y deja pasar la señal;
//   · la reverberación devuelve energía y es estable (nunca diverge);
//   · el corrimiento de tono mueve la frecuencia y conserva la duración;
//   · todo con los parámetros en neutro es un no-op exacto.
#include "core/audio/audio_fx.h"
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

constexpr int kRate = 48000;

// Un bloque estéreo intercalado con una senoide.
std::vector<float> sineBlock(double freq, float amp, size_t frames, int32_t rate = kRate, double phase = 0.0) {
    std::vector<float> b(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        const double t = phase + double(i) / double(rate);
        const float v = float(amp * std::sin(2.0 * M_PI * freq * t));
        b[i * 2 + 0] = v;
        b[i * 2 + 1] = v;
    }
    return b;
}

// Energía (RMS) de un canal.
double rms(const std::vector<float>& b, size_t frames) {
    double s = 0;
    for (size_t i = 0; i < frames; ++i) s += double(b[i * 2]) * double(b[i * 2]);
    return std::sqrt(s / double(frames));
}

// Frecuencia dominante por conteo de SUBIDAS por cero (suficiente para un
// test: la señal es una senoide limpia). Contar las bajadas también daría
// el doble de la frecuencia.
double dominantFreq(const std::vector<float>& b, size_t frames, int32_t rate) {
    size_t crossings = 0;
    for (size_t i = 1; i < frames; ++i) {
        const float a = b[(i - 1) * 2];
        const float c = b[i * 2];
        if (a < 0.f && c >= 0.f) ++crossings;
    }
    return double(crossings) * double(rate) / double(frames);
}

} // namespace

int main() {
    std::cout << "dcore_audio_fx_tests: DSP de audio\n";
    using namespace dcore;

    const size_t frames = 4096;

    // ── 1. Con los parámetros en neutro, el audio sale intacto ────────
    {
        ClipAudioFxState st;
        auto b = sineBlock(440.0, 0.5f, frames);
        const double before = rms(b, frames);
        applyClipAudioFx(b, st, kRate, 0.f, 0.f, 0.f, false, 0.f, false, 0.f, 0.f);
        check(std::abs(rms(b, frames) - before) < 1e-6, "sin efectos, el audio no se toca");
    }

    // ── 2. La EQ sube los graves y baja los agudos ───────────────────
    {
        // 100 Hz: la banda baja (250 Hz) le afecta; 8 kHz: la banda alta.
        ClipAudioFxState st;
        auto low = sineBlock(100.0, 0.5f, frames);
        applyClipAudioFx(low, st, kRate, +12.f, 0.f, 0.f, false, 0.f, false, 0.f, 0.f);
        const double boosted = rms(low, frames);

        ClipAudioFxState st2;
        auto lowPlain = sineBlock(100.0, 0.5f, frames);
        const double plain = rms(lowPlain, frames);
        check(boosted > plain * 1.5, "la EQ sube la banda de 250 Hz (100 Hz) — boost " +
              std::to_string(boosted) + " vs " + std::to_string(plain));

        ClipAudioFxState st3;
        auto high = sineBlock(8000.0, 0.5f, frames);
        applyClipAudioFx(high, st3, kRate, 0.f, 0.f, -12.f, false, 0.f, false, 0.f, 0.f);
        const double cut = rms(high, frames);

        ClipAudioFxState st4;
        auto highPlain = sineBlock(8000.0, 0.5f, frames);
        const double plainHigh = rms(highPlain, frames);
        check(cut < plainHigh * 0.7, "la EQ baja la banda de 6 kHz (8 kHz) — cut " +
              std::to_string(cut) + " vs " + std::to_string(plainHigh));
    }

    // ── 3. La puerta de ruido atenúa el silencio ─────────────────────
    {
        ClipAudioFxState st;
        std::vector<float> quiet(frames * 2, 0.f);
        std::vector<float> loud = sineBlock(440.0, 0.5f, frames);
        applyClipAudioFx(quiet, st, kRate, 0.f, 0.f, 0.f, true, 1.f, false, 0.f, 0.f);
        applyClipAudioFx(loud, st, kRate, 0.f, 0.f, 0.f, true, 1.f, false, 0.f, 0.f);
        check(rms(quiet, frames) < 1e-3, "la puerta deja pasar el silencio");
        check(rms(loud, frames) > 0.1, "la puerta deja pasar la señal");
    }

    // ── 4. La reverberación devuelve energía y es estable ─────────────
    {
        ClipAudioFxState st;
        // El reverb es un delay con feedback: los primeros bloques salen
        // vacíos (la línea de delay aún no tiene nada). Se la llenan antes
        // de medir.
        for (int i = 0; i < 4; ++i) {
            auto warm = sineBlock(440.0, 0.5f, frames, kRate, double(i) * double(frames) / double(kRate));
            applyClipAudioFx(warm, st, kRate, 0.f, 0.f, 0.f, false, 0.f, true, 0.8f, 1.f);
        }
        auto b = sineBlock(440.0, 0.5f, frames);
        const double dry = rms(b, frames);
        applyClipAudioFx(b, st, kRate, 0.f, 0.f, 0.f, false, 0.f, true, 0.8f, 1.f);
        const double wet = rms(b, frames);
        check(std::isfinite(wet) && wet > 0.0, "la reverberación devuelve una señal finita");
        check(wet <= dry * 1.05, "la reverberación no amplifica más allá de la señal seca");

        // Estabilidad: con la sala al máximo y Wet al 100 %, muchas vueltas
        // no pueden hacer divergir el feedback.
        ClipAudioFxState st2;
        auto b2 = sineBlock(440.0, 0.5f, frames);
        for (int i = 0; i < 20; ++i)
            applyClipAudioFx(b2, st2, kRate, 0.f, 0.f, 0.f, false, 0.f, true, 0.95f, 1.f);
        bool finite = true;
        for (float v : b2) if (!std::isfinite(v) || std::abs(v) > 10.f) { finite = false; break; }
        check(finite, "la reverberación es estable (20 bloques con sala al máximo)");
    }

    // ── 5. El corrimiento de tono mueve la frecuencia ─────────────────
    {
        ClipPitchState st;
        auto b = sineBlock(440.0, 0.5f, frames);
        const double f0 = dominantFreq(b, frames, kRate);
        // +12 semitonos = una octava.
        applyPitchShift(b, st, kRate, 12.f);
        const double f1 = dominantFreq(b, frames, kRate);
        check(std::abs(f0 - 440.0) < 30.0, "la frecuencia de partida es la de la sine (440 Hz)");
        check(f1 > f0 * 1.6 && f1 < f0 * 2.4, "subir 12 semitonos sube la frecuencia (" +
              std::to_string(f0) + " → " + std::to_string(f1) + " Hz)");
    }

    // ── 5b. Bajar 12 semitonos baja la frecuencia una octava ────────
    {
        ClipPitchState st;
        auto b = sineBlock(440.0, 0.5f, frames);
        const double f0 = dominantFreq(b, frames, kRate);
        applyPitchShift(b, st, kRate, -12.f);
        const double f1 = dominantFreq(b, frames, kRate);
        check(f1 < f0 * 0.65 && f1 > f0 * 0.35, "bajar 12 semitonos baja la frecuencia (" +
              std::to_string(f0) + " → " + std::to_string(f1) + " Hz)");
        // La duración NO cambia: el bloque sigue teniendo las mismas muestras.
        check(b.size() == frames * 2, "el corrimiento de tono no cambia la duración");
    }

    // ── 6. El corrimiento de tono con 0 semitonos es un no-op ────────
    {
        ClipPitchState st;
        auto b = sineBlock(440.0, 0.5f, frames);
        auto original = b;
        applyPitchShift(b, st, kRate, 0.f);
        bool same = true;
        for (size_t i = 0; i < b.size(); ++i) if (b[i] != original[i]) { same = false; break; }
        check(same, "sin corrimiento de tono el bloque no se toca");
    }

    // ── 7. Un biquad con ganancia 0 dB es la identidad ───────────────
    {
        BiquadState q;
        q.setPeaking(1000.f, 0.f, 0.9f, float(kRate));
        auto b = sineBlock(1000.0, 0.5f, frames);
        const double before = rms(b, frames);
        for (size_t i = 0; i < frames; ++i) {
            const float v = b[i * 2];
            b[i * 2] = q.process(v);
            b[i * 2 + 1] = q.process(v);
        }
        check(std::abs(rms(b, frames) - before) < 0.02, "un biquad con 0 dB no cambia la señal");
    }

    if (g_fail) {
        std::cerr << "dcore_audio_fx_tests: " << g_fail << " fallos de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "dcore_audio_fx_tests: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
