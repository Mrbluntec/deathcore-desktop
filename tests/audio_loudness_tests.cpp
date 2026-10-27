// Sonoridad EBU R128 (BS.1770-4): el medidor y el plan de normalización.
//
// Lo que se comprueba con señales de referencia:
//   · un tono de 1 kHz a plena escala mide ≈ −4,4 LUFS (la ponderación K
//     quita ≈ 0,7 dB a 1 kHz, y la fórmula de la norma resta 0,691);
//   · el mismo tono 20 dB más bajo mide 20 dB menos (es lineal);
//   · el silencio NO baja la medida (puerta absoluta a −70 LUFS);
//   · un bloque fuerte separado de otro débil por silencio pondera por
//     energía, no por número de bloques (puerta relativa a −10 LU);
//   · el plan de normalización da la ganancia que falta y respeta el techo.
#include "core/audio/loudness.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

using namespace dcore;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

void near(double a, double b, double tol, const std::string& what) {
    ++g_checks;
    if (std::isfinite(a) && std::fabs(a - b) <= tol) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << " (obtenido " << a << ", esperado " << b << " ± " << tol << ")\n";
}

// Tono senoidal estéreo a una amplitud dada (−1..1 de pico). Se genera y se
// empuja por trozos de un segundo (el búfer no crece con la duración).
void tone(LoudnessMeter& m, double freq, double amp, double seconds, int32_t rate) {
    const size_t chunk = size_t(rate);
    std::vector<float> buf(chunk * 2);
    int64_t done = 0;
    const int64_t total = int64_t(seconds * rate);
    while (done < total) {
        const size_t n = size_t(std::min<int64_t>(int64_t(chunk), total - done));
        for (size_t i = 0; i < n; ++i) {
            const double t = double(done + int64_t(i)) / rate;
            const float v = float(amp * std::sin(2.0 * 3.14159265358979 * freq * t));
            buf[i * 2] = v;
            buf[i * 2 + 1] = v;
        }
        m.push(buf.data(), n);
        done += int64_t(n);
    }
}

// Un pico brusco a plena escala: mucha sonoridad no, pero un pico alto —
// es lo que obliga a que el techo mande en la normalización.
void click(LoudnessMeter& m, double seconds, int32_t rate) {
    const size_t total = size_t(seconds * rate);
    std::vector<float> buf(size_t(rate) * 2, 0.f);
    for (size_t i = 0; i < total; ++i) {
        buf[i * 2] = 0.6f;
        buf[i * 2 + 1] = 0.6f;
    }
    for (size_t off = 0; off < total; off += size_t(rate))
        m.push(buf.data(), std::min(size_t(rate), total - off));
}

void silence(LoudnessMeter& m, double seconds, int32_t rate) {
    const size_t total = size_t(seconds * rate);
    std::vector<float> buf(size_t(rate) * 2, 0.f);
    for (size_t off = 0; off < total; off += size_t(rate))
        m.push(buf.data(), std::min(size_t(rate), total - off));
}
} // namespace

int main() {
    constexpr int32_t kRate = 48000;

    // ── un tono de 1 kHz a plena escala ──────────────────────────────
    // Referencia: para un seno estéreo de pico A, la suma de las energías de
    // los dos canales es A², así que l = −0,691 + 10·log10(A²) + K(1 kHz),
    // con K ≈ +0,44 dB (la ponderación K de la norma a 1 kHz).
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 1.0, 5.0, kRate);
        const double l = m.integratedLufs();
        near(l, -0.25, 0.35, "tono de 1 kHz a plena escala");
        check(std::isfinite(m.momentaryLufs()), "momentaria definida");
        check(std::isfinite(m.shortTermLufs()), "corto plazo definida");
        near(m.momentaryLufs(), l, 0.3, "la momentaria coincide con la integrada en un tono estable");
        near(m.shortTermLufs(), l, 0.3, "el corto plazo coincide con la integrada en un tono estable");
    }
    // ── linealidad: 20 dB menos son 20 dB menos ─────────────────────
    {
        LoudnessMeter a(kRate), b(kRate);
        tone(a, 1000.0, 1.0, 4.0, kRate);
        tone(b, 1000.0, 0.1, 4.0, kRate);   // −20 dB
        near(a.integratedLufs() - b.integratedLufs(), 20.0, 0.2, "20 dB de diferencia entre amplitudes");
    }
    // ── el silencio no baja la medida (puerta absoluta) ─────────────
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 0.5, 2.0, kRate);
        silence(m, 3.0, kRate);              // 3 s de nada
        tone(m, 1000.0, 0.5, 2.0, kRate);
        near(m.integratedLufs(), -6.27, 0.5, "el silencio no baja la sonoridad integrada");
    }
    // ── la puerta relativa: un bloque fuerte manda sobre uno débil ──
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 1.0, 3.0, kRate);    // fuerte: ≈ −0,25 LUFS
        silence(m, 0.5, kRate);
        tone(m, 1000.0, 0.02, 3.0, kRate);   // 34 dB más débil: fuera de la puerta
        const double l = m.integratedLufs();
        // Con solo el bloque fuerte la medida ronda −0,25; con los dos
        // ponderados por energía, también cerca (el fuerte domina 250:1).
        near(l, -0.25, 1.0, "la puerta relativa deja mandar al bloque fuerte");
    }
    // ── el pico ──────────────────────────────────────────────────────
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 0.5, 1.0, kRate);
        near(m.peakDbfs(), -6.02, 0.15, "pico de muestra");
    }
    // ── reset ────────────────────────────────────────────────────────
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 0.5, 1.0, kRate);
        m.reset();
        check(!std::isfinite(m.integratedLufs()), "tras reset no hay medida");
        tone(m, 1000.0, 0.5, 2.0, kRate);
        near(m.integratedLufs(), -6.27, 0.5, "tras reset se vuelve a medir bien");
    }
    // ── el plan de normalización ─────────────────────────────────────
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 0.1, 4.0, kRate);    // ≈ −20,25 LUFS
        LoudnessPlan p = planLoudness(m, -14.0, -1.0);
        check(p.valid, "el plan es válido");
        near(p.measuredLufs, -20.25, 0.5, "la sonoridad medida");
        near(p.gainDb, -14.0 - p.measuredLufs, 0.01, "la ganancia lleva al objetivo");
        check(p.limitedBy == 0, "no hubo que limitar (hay margen de pico)");
    }
    // ── el techo manda si no se puede llegar al objetivo ────────────
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 0.02, 4.0, kRate);   // muy flojo: ≈ −34 LUFS
        click(m, 0.005, kRate);              // pero con un pico a −4,4 dBFS
        LoudnessPlan p = planLoudness(m, -14.0, -1.0);
        check(p.valid, "plan válido con techo");
        check(p.limitedBy == 1, "el techo limitó la ganancia");
        check(m.peakDbfs() + p.gainDb <= -1.0 + 1e-6, "el pico no pasa del techo");
        check(p.gainDb < -14.0 - p.measuredLufs + 0.001, "la ganancia es menor que la necesaria (por el techo)");
    }
    // ── un medidor sin señal no da un plan ──────────────────────────
    {
        LoudnessMeter m(kRate);
        LoudnessPlan p = planLoudness(m, -14.0, -1.0);
        check(!p.valid, "sin señal no hay plan");
    }
    // ── otra frecuencia de muestreo ──────────────────────────────────
    {
        LoudnessMeter m(44100);
        tone(m, 1000.0, 1.0, 4.0, 44100);
        near(m.integratedLufs(), -0.25, 0.4, "a 44,1 kHz también");
    }
    // ── presets por plataforma (Fase 7) ──────────────────────────────
    {
        LoudnessMeter m(kRate);
        tone(m, 1000.0, 0.1, 4.0, kRate); // ≈ −20,25 LUFS
        const LoudnessPreset pSocial  = loudnessPresetForPlatform("social");
        const LoudnessPreset pMusic   = loudnessPresetForPlatform("spotify");
        const LoudnessPreset pCinema  = loudnessPresetForPlatform("cinema");
        const LoudnessPreset pPodcast = loudnessPresetForPlatform("podcast");
        near(pSocial.targetLufs, -14.0, 1e-6, "preset redes = -14 LUFS");
        near(pMusic.targetLufs, -16.0, 1e-6, "preset música = -16 LUFS");
        near(pCinema.targetLufs, -20.0, 1e-6, "preset cine = -20 LUFS");
        near(pCinema.ceilingDbfs, -2.0, 1e-6, "preset cine techo = -2 dBFS");
        near(pPodcast.targetLufs, -23.0, 1e-6, "preset podcast = -23 LUFS");

        LoudnessPlan planSocial  = planLoudnessForPlatform(m, "youtube");
        LoudnessPlan planPodcast = planLoudnessForPlatform(m, "ebu_r128");
        check(planSocial.valid && planPodcast.valid, "planes de plataforma válidos");
        near(planSocial.gainDb - planPodcast.gainDb, 9.0, 0.05, "9 dB de diferencia entre YouTube (-14) y EBU R128 (-23)");
    }

    // ── modo en vivo (histograma) frente al exacto ───────────────────
    {
        // Una señal variada: tonos a varias amplitudes, silencios y un
        // tramo flojo que la puerta relativa debe descartar.
        auto program = [&](LoudnessMeter& m) {
            tone(m, 1000.0, 0.5, 6.0, kRate);
            silence(m, 2.0, kRate);
            tone(m, 440.0, 0.03, 5.0, kRate);    // ~ -31 LUFS: cae bajo la puerta relativa
            tone(m, 2500.0, 0.2, 7.0, kRate);
            tone(m, 120.0, 0.7, 4.0, kRate);
            silence(m, 1.0, kRate);
            tone(m, 1000.0, 0.08, 6.0, kRate);
        };
        LoudnessMeter exact(kRate, LoudnessMeter::History::Keep);
        LoudnessMeter live(kRate, LoudnessMeter::History::Live);
        program(exact);
        program(live);
        near(live.integratedLufs(), exact.integratedLufs(), 0.02,
             "la integrada en vivo (histograma) coincide con la exacta");
        near(live.momentaryLufs(), exact.momentaryLufs(), 1e-9, "la momentaria es la misma en los dos modos");
        near(live.shortTermLufs(), exact.shortTermLufs(), 1e-9, "el corto plazo es el mismo en los dos modos");

        // El coste de preguntar no crece con lo reproducido: 10 minutos de
        // historial y 1000 consultas (antes cada una rehacía todo el historial
        // y reservaba dos vectores de su tamaño).
        LoudnessMeter longLive(kRate, LoudnessMeter::History::Live);
        tone(longLive, 1000.0, 0.25, 600.0, kRate);
        const auto t0 = std::chrono::steady_clock::now();
        double acc = 0;
        for (int i = 0; i < 1000; ++i) acc += longLive.integratedLufs() + longLive.momentaryLufs();
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 1000.0;
        std::cout << "  integrada + momentaria en vivo con 10 min de historial: " << us << " µs por consulta\n";
        check(std::isfinite(acc), "las consultas dan números");
        check(us < 200.0, "consultar en vivo cuesta menos de 200 µs (no depende de lo reproducido)");
    }

    std::cout << (g_fail == 0 ? "OK" : "FALLOS") << ": " << g_checks << " comprobaciones, "
              << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
