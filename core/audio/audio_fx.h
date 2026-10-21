#pragma once
// Fase W ("EQ Audio" de AuraPlay — AudioEffectsSheet.kt): DSP real aplicado
// a la contribución PCM float de UN CLIP antes de sumarla al buffer de
// mezcla (ver AudioMixer::mixTrack). Estado persistente por-clip (filtros
// necesitan muestras anteriores, el gate necesita su envolvente, el reverb
// su línea de delay) — vive en AudioMixer::ActiveDecoder, mismo ciclo de
// vida que el AudioDecoder del clip (se resetea si el clip se re-crea).
//
// Alcance de esta primera pasada, documentado sin adornos:
//   - EQ de 3 bandas: biquads RBJ estándar (low-shelf/peaking/high-shelf),
//     fórmulas del "Audio EQ Cookbook" de Robert Bristow-Johnson — la
//     referencia de facto para este tipo de filtro, no una invención propia.
//   - Noise gate: envolvente + umbral + atenuación suave. NO es reducción
//     de ruido espectral real (no separa ruido de voz superpuestos) — mismo
//     alcance limitado que admite la propia AuraPlay en su UI.
//   - Reverb: un único delay con feedback (controla "tamaño de sala") +
//     mezcla húmedo/seco, deliberadamente simple (no la red completa de 4
//     combs + 2 allpass de un Schroeder/Freeverb clásico) — feedback
//     siempre clampeado <1 para garantizar estabilidad sin haber podido
//     escuchar/afinar el resultado en un dispositivo real.
//   - Pitch (semitonos): granular simple con overlap-add (2 "granos" con
//     ventana Hann solapados 50%, ver GranularPitchState/applyPitchShift
//     abajo) — no es PSOLA/phase-vocoder de calidad estudio, pero produce
//     un corrimiento de tono audible y razonable para un editor móvil.
//     Se usa tanto para Clip::pitchSemitones manual como para la
//     corrección automática de "ardilla" cuando el clip corre a una
//     velocidad distinta de 1x (ver AudioMixer::mixTrack).
#include <vector>
#include "../util/pi.h"
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace dcore {

struct BiquadState {
    float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f; // coeficientes (normalizados, a0=1)
    float x1 = 0.f, x2 = 0.f, y1 = 0.f, y2 = 0.f;           // estado (историa de entrada/salida)

    float process(float in) {
        float out = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = in;
        y2 = y1; y1 = out;
        return out;
    }

    // RBJ cookbook: low-shelf / high-shelf con Q=0.707 (Butterworth, sin pico).
    void setLowShelf(float freqHz, float gainDb, float sampleRate) {
        float A = std::pow(10.f, gainDb / 40.f);
        float w0 = 2.f * float(M_PI) * freqHz / sampleRate;
        float cosw0 = std::cos(w0), sinw0 = std::sin(w0);
        float alpha = sinw0 / 2.f * std::sqrt((A + 1.f/A) * (1.f/0.707f - 1.f) + 2.f);
        float sqrtA2alpha = 2.f * std::sqrt(A) * alpha;
        float a0 = (A+1.f) + (A-1.f)*cosw0 + sqrtA2alpha;
        b0 = (A*((A+1.f) - (A-1.f)*cosw0 + sqrtA2alpha)) / a0;
        b1 = (2.f*A*((A-1.f) - (A+1.f)*cosw0)) / a0;
        b2 = (A*((A+1.f) - (A-1.f)*cosw0 - sqrtA2alpha)) / a0;
        a1 = (-2.f*((A-1.f) + (A+1.f)*cosw0)) / a0;
        a2 = ((A+1.f) + (A-1.f)*cosw0 - sqrtA2alpha) / a0;
    }
    void setHighShelf(float freqHz, float gainDb, float sampleRate) {
        float A = std::pow(10.f, gainDb / 40.f);
        float w0 = 2.f * float(M_PI) * freqHz / sampleRate;
        float cosw0 = std::cos(w0), sinw0 = std::sin(w0);
        float alpha = sinw0 / 2.f * std::sqrt((A + 1.f/A) * (1.f/0.707f - 1.f) + 2.f);
        float sqrtA2alpha = 2.f * std::sqrt(A) * alpha;
        float a0 = (A+1.f) - (A-1.f)*cosw0 + sqrtA2alpha;
        b0 = (A*((A+1.f) + (A-1.f)*cosw0 + sqrtA2alpha)) / a0;
        b1 = (-2.f*A*((A-1.f) + (A+1.f)*cosw0)) / a0;
        b2 = (A*((A+1.f) + (A-1.f)*cosw0 - sqrtA2alpha)) / a0;
        a1 = (2.f*((A-1.f) - (A+1.f)*cosw0)) / a0;
        a2 = ((A+1.f) - (A-1.f)*cosw0 - sqrtA2alpha) / a0;
    }
    void setPeaking(float freqHz, float gainDb, float q, float sampleRate) {
        float A = std::pow(10.f, gainDb / 40.f);
        float w0 = 2.f * float(M_PI) * freqHz / sampleRate;
        float cosw0 = std::cos(w0), sinw0 = std::sin(w0);
        float alpha = sinw0 / (2.f * q);
        float a0 = 1.f + alpha/A;
        b0 = (1.f + alpha*A) / a0;
        b1 = (-2.f*cosw0) / a0;
        b2 = (1.f - alpha*A) / a0;
        a1 = (-2.f*cosw0) / a0;
        a2 = (1.f - alpha/A) / a0;
    }
};

// Un delay simple con feedback (línea circular) — la "sala" del reverb.
// roomSize (0..1) controla cuánto feedback (más = cola más larga), siempre
// clampeado por debajo de la unidad para que nunca pueda divergir.
struct SimpleDelay {
    std::vector<float> buf;
    size_t pos = 0;

    void ensureSize(size_t samples) {
        if (buf.size() != samples) { buf.assign(samples, 0.f); pos = 0; }
    }
    float process(float in, float feedback) {
        if (buf.empty()) return in;
        float delayed = buf[pos];
        buf[pos] = in + delayed * feedback;
        pos = (pos + 1) % buf.size();
        return delayed;
    }
};

struct NoiseGateState {
    float envelope = 0.f;
};

// Pitch shifter granular simple (overlap-add, 2 granos con ventana Hann
// solapados 50%) — UN canal (mono) por instancia; el clip usa una para L y
// otra para R (ver ClipPitchState) para no mezclar fase entre canales.
// Técnica estándar de "granular pitch shift" en tiempo real: se escribe la
// señal entrante a un ring buffer en tiempo real (1 muestra por muestra de
// salida) y se lee con DOS punteros desfasados medio grano, cada uno
// avanzando a `rate` muestras del ring por muestra de salida (rate =
// 2^(semitonos/12)) — eso es lo que corre el tono. Cada puntero se
// re-sincroniza justo detrás del puntero de escritura cada `grainSamples`
// muestras (nunca cruza el punto de escritura), y su contribución se pesa
// por una ventana Hann de longitud `grainSamples`; con 50% de solape la
// suma de las dos ventanas Hann reconstruye una envolvente ~constante
// (propiedad estándar de OLA con Hann), lo que oculta el salto de cada
// resync como un crossfade en vez de un click.
struct GranularPitchState {
    std::vector<float> ring;
    size_t ringSize = 0;
    size_t wpos = 0;
    // Fase de cada cabeza dentro de la ventana de mezcla (0..1). Las dos
    // cabezas están desfasadas media ventana: sus ventanas de Hann suman 1.
    float phase[2] = {0.f, 0.5f};
    size_t grainSamples = 0;
    int32_t lastSampleRate = 0;

    // (Re)dimensiona el ring buffer y el tamaño de grano solo cuando cambia
    // la tasa de muestreo — mismo patrón que SimpleDelay::ensureSize: no se
    // realoca en el hilo de audio real-time salvo en ese cambio puntual
    // (arranque o cambio real de outSampleRate).
    void ensureSize(int32_t sampleRate) {
        if (sampleRate == lastSampleRate) return;
        lastSampleRate = sampleRate;
        grainSamples = std::max<size_t>(64, (size_t)(sampleRate * 0.03)); // ~30ms de grano
        ringSize = grainSamples * 8; // margen generoso para rate en, digamos, [0.5, 2.0]
        ring.assign(ringSize, 0.f);
        wpos = 0;
        phase[0] = 0.f;
        phase[1] = 0.5f;
    }

    // Desplazador de tono por línea de retardo (Dattorro): dos cabezas leen
    // el retardo con un sierra y se mezclan con dos ventanas de Hann
    // solapadas al 50 %.
    //
    // La cabeza de lectura avanza a `rate` muestras por salida (por eso
    // cambia el tono) mientras el retardo barre su rango en un periodo; al
    // final del periodo el retardo salta hacia atrás y la fuente AVANZA una
    // longitud de grano (por eso la duración no cambia).
    //
    // La versión anterior (granos independientes con reinicio por cabeza)
    // deshacía ese avance: el avance neto de la fuente era 1×, así que el
    // tono casi no cambiaba. Lo detectó la prueba de DSP.
    float process(float in, float rate) {
        if (ring.empty()) return in;
        ring[wpos] = in;
        const size_t wposNow = wpos;
        wpos = (wpos + 1) % ringSize;

        const float delta = rate - 1.f;
        // Recorrido del retardo en una ventana: |rate-1|·grano.
        const float dHi = std::fabs(delta) * float(grainSamples);

        float outp = 0.f;
        for (int j = 0; j < 2; ++j) {
            const float p = phase[j];
            const float win = 0.5f - 0.5f * std::cos(2.f * float(M_PI) * p);
            // El retardo baja (tono arriba) o sube (tono abajo) según el signo.
            const float d = (delta >= 0.f) ? (dHi * (1.f - p)) : (dHi * p);

            double rp = double(wposNow) - double(d);
            while (rp < 0.0) rp += double(ringSize);
            while (rp >= double(ringSize)) rp -= double(ringSize);
            const size_t i0 = (size_t)rp % ringSize;
            const size_t i1 = (i0 + 1) % ringSize;
            const float f = float(rp - std::floor(rp));
            const float s = ring[i0] * (1.f - f) + ring[i1] * f;
            outp += s * win;

            phase[j] += 1.f / float(grainSamples);
            if (phase[j] >= 1.f) phase[j] -= 1.f;
        }
        return outp;
    }
};

// Un GranularPitchState por canal — evita mezclar la fase de L y R, que
// sonaría "flanger"/desalineado si compartieran un único puntero de grano.
struct ClipPitchState {
    GranularPitchState left, right;
};

// Estado DSP completo de UN clip de audio — vive junto al AudioDecoder del
// clip en AudioMixer (mismo ciclo de vida: se crea/destruye con el decoder).
struct ClipAudioFxState {
    BiquadState lowL, lowR, midL, midR, highL, highR;
    SimpleDelay delayL, delayR;
    NoiseGateState gateL, gateR;
    ClipPitchState pitch; // granular pitch shift (manual + corrección de velocidad), ver GranularPitchState
    int32_t lastSampleRate = 0; // para saber si hay que recalcular coeficientes
    float lastLowDb = -9999.f;
    float lastMidDb = -9999.f;
    float lastHighDb = -9999.f;
    bool eqActive = false;
};

// Aplica el pitch shifter granular a un bloque estéreo intercalado in-place.
// `semitones` ya viene sumado (pitch manual del clip + corrección de
// velocidad si aplica, ver AudioMixer::mixTrack) — esta función es DSP
// puro, no sabe de dónde salió el número. Atajo: si es ~0 no toca nada (no
// paga el costo del ring buffer/ventaneo en el caso común de un clip sin
// pitch ni cambio de velocidad).
inline void applyPitchShift(std::vector<float>& stereoBlock, ClipPitchState& st,
                             int32_t sampleRate, float semitones) {
    if (std::fabs(semitones) < 0.01f) return;
    st.left.ensureSize(sampleRate);
    st.right.ensureSize(sampleRate);
    float rate = std::pow(2.f, semitones / 12.f);
    size_t numFrames = stereoBlock.size() / 2;
    for (size_t i = 0; i < numFrames; ++i) {
        stereoBlock[i*2 + 0] = st.left.process(stereoBlock[i*2 + 0], rate);
        stereoBlock[i*2 + 1] = st.right.process(stereoBlock[i*2 + 1], rate);
    }
}

// Aplica EQ (3 bandas) + noise gate + reverb, EN ESE ORDEN, sobre un bloque
// estéreo intercalado in-place. Todos los parámetros ya evaluados (Property
// resuelto a un float concreto por el caller, ver AudioMixer::mixTrack) —
// esta función es DSP puro, sin conocer Property<float>/TimeUs.
inline void applyClipAudioFx(
    std::vector<float>& stereoBlock, // intercalado L,R,L,R...
    ClipAudioFxState& st,
    int32_t sampleRate,
    float eqLowDb, float eqMidDb, float eqHighDb,
    bool noiseGateEnabled, float noiseGateAmount,
    bool reverbEnabled, float reverbRoomSize, float reverbWetDry
) {
    if (sampleRate != st.lastSampleRate) {
        st.lastSampleRate = sampleRate;
        // Delay de reverb: hasta 400ms de "sala" en el extremo (roomSize=1).
        st.delayL.ensureSize((size_t)(sampleRate * 0.4));
        st.delayR.ensureSize((size_t)(sampleRate * 0.4));
        // Forzar recalculo de EQ con la nueva tasa
        st.lastLowDb = -9999.f;
        st.lastMidDb = -9999.f;
        st.lastHighDb = -9999.f;
    }

    // Caching de coeficientes: solo recalcular RBJ biquads si los decibeles cambiaron
    // (elimina 6 llamadas a pow/sin/cos/sqrt por cada bloque de 20ms en el hilo RT).
    if (eqLowDb != st.lastLowDb || eqMidDb != st.lastMidDb || eqHighDb != st.lastHighDb) {
        st.lastLowDb = eqLowDb;
        st.lastMidDb = eqMidDb;
        st.lastHighDb = eqHighDb;
        st.eqActive = (std::fabs(eqLowDb) > 0.01f || std::fabs(eqMidDb) > 0.01f || std::fabs(eqHighDb) > 0.01f);

        if (st.eqActive) {
            st.lowL.setLowShelf(250.f, eqLowDb, (float)sampleRate);
            st.lowR.setLowShelf(250.f, eqLowDb, (float)sampleRate);
            st.midL.setPeaking(1500.f, eqMidDb, 0.9f, (float)sampleRate);
            st.midR.setPeaking(1500.f, eqMidDb, 0.9f, (float)sampleRate);
            st.highL.setHighShelf(6000.f, eqHighDb, (float)sampleRate);
            st.highR.setHighShelf(6000.f, eqHighDb, (float)sampleRate);
        }
    }

    // Atajo rápido: si EQ está apagado, noiseGate apagado y reverb apagado, no-op total
    if (!st.eqActive && !noiseGateEnabled && !reverbEnabled) {
        return;
    }

    // Umbral fijo de gate: -40dB (~0.01 lineal) — igual de razonable que
    // cualquier otro valor sin poder afinar de oído; noiseGateAmount (0..1)
    // controla la VELOCIDAD/fuerza de la atenuación, no el umbral en sí.
    constexpr float kGateThreshold = 0.01f;
    const float gateAttack = 0.3f, gateRelease = 0.05f + (1.f - noiseGateAmount) * 0.2f;

    size_t numFrames = stereoBlock.size() / 2;
    for (size_t i = 0; i < numFrames; i++) {
        float l = stereoBlock[i*2 + 0];
        float r = stereoBlock[i*2 + 1];

        // EQ: 3 bandas en cascada (solo si eqActive)
        if (st.eqActive) {
            l = st.highL.process(st.midL.process(st.lowL.process(l)));
            r = st.highR.process(st.midR.process(st.lowR.process(r)));
        }

        if (noiseGateEnabled) {
            float mag = std::max(std::fabs(l), std::fabs(r));
            float target = mag > kGateThreshold ? 1.f : 0.f;
            float rate = target > st.gateL.envelope ? gateAttack : gateRelease;
            st.gateL.envelope += (target - st.gateL.envelope) * rate;
            l *= st.gateL.envelope;
            r *= st.gateL.envelope; // misma envolvente para ambos canales (gate estéreo-linkeado, sin "ping-pong")
        }

        if (reverbEnabled) {
            float fb = std::clamp(reverbRoomSize, 0.f, 0.95f); // <1 siempre: garantiza estabilidad
            float wet = std::clamp(reverbWetDry, 0.f, 1.f);
            float wetL = st.delayL.process(l, fb);
            float wetR = st.delayR.process(r, fb);
            l = l * (1.f - wet) + wetL * wet;
            r = r * (1.f - wet) + wetR * wet;
        }

        stereoBlock[i*2 + 0] = l;
        stereoBlock[i*2 + 1] = r;
    }
}

} // namespace dcore
