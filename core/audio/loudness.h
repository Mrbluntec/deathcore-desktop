#pragma once
// Sonoridad (EBU R128 / ITU-R BS.1770-4).
//
// Qué es: la medida de "qué fuerte se oye" un programa. No es el pico (que
// solo dice si hay recorte) ni el RMS (que no pondera lo que el oído oye
// realmente). R128 define una sonoridad integrada en LUFS (Loudness Units
// relative to Full Scale) y, con ella, los niveles que exigen las plataformas
// (−14 LUFS para TikTok/YouTube/Instagram, −16 para Spotify/Apple Music,
// −23 LUFS para podcast, −16 LUFS para música en emisoras).
//
// Cómo se mide (BS.1770-4):
//   1. Ponderación K: dos filtros biquad (realce de agudos + paso alto) que
//      aproximan la curva de igualdad de sonoridad.
//   2. Bloques de 400 ms con solape del 75 %: cada bloque da una sonoridad.
//   3. Puerta absoluta a −70 LUFS y puerta relativa a −10 LU respecto a la
//      media de los bloques que pasan la absoluta: así el silencio no baja la
//      media.
//   4. La sonoridad integrada es la media de los bloques que pasan ambas
//      puertas.
//
// Es del núcleo (sin Qt, sin GPU) porque es DSP puro y se prueba con señales
// de referencia: un tono de 1 kHz a −20 dBFS tiene que dar −20 LUFS.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dcore {

// Filtro biquad en forma directa I (transpuesta): dos polos, ganancia unidad.
class Biquad {
public:
    void setHighShelf(double fs, double f0, double gainDb, double q);
    void setHighPass(double fs, double f0, double q);
    void reset() { z1_ = z2_ = 0.0; }
    double process(double x) {
        const double y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }
private:
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
    double z1_ = 0, z2_ = 0;
};

class LoudnessMeter {
public:
    explicit LoudnessMeter(int32_t sampleRate = 48000);

    // Bloque de muestras estéreo intercaladas (float −1..1). Se puede pasar
    // cualquier cantidad; el medidor agrupa en sub-bloques de 100 ms.
    void push(const float* interleaved, size_t frames);

    // Sonoridad del último segundo (momentaria, bloque de 400 ms).
    double momentaryLufs() const;
    // Sonoridad de los últimos 3 s (corto plazo).
    double shortTermLufs() const;
    // Sonoridad integrada de TODO lo que ha pasado por el medidor (con las
    // puertas de R128). -inf si no hay nada que medir.
    double integratedLufs() const;
    // Pico de muestra en dBFS (no es pico entre muestras: para eso haría
    // falta sobremuestrear; aquí basta como techo de seguridad).
    double peakDbfs() const;
    // Duración medida, en segundos.
    double measuredSeconds() const { return double(totalSamples_) / double(sampleRate_); }

    void reset();

    // Constantes de la norma.
    static constexpr double kAbsoluteGateLufs = -70.0;
    static constexpr double kRelativeGateLufs = -10.0;
    // Tamaño del sub-bloque de acumulación, en ms (la norma usa bloques de
    // 400 ms con paso de 100 ms: por eso el sub-bloque es de 100 ms).
    static constexpr int kSubBlockMs = 100;

private:
    // Suma de cuadrados (ponderada K) del sub-bloque en curso, por canal.
    void accumulate(const float* interleaved, size_t frames);
    double lufsFromEnergy(double energy) const;   // −0,691 + 10·log10(E)
    double gatedEnergy(const std::vector<double>& blockEnergies, double* usedBlocks) const;

    int32_t sampleRate_;
    // Un par de filtros por canal: los biquads tienen memoria, así que un
    // solo par para L y R entrelazaría los canales (el estado de uno se
    // comería la muestra del otro).
    Biquad preFilterL_, preFilterR_, rlbL_, rlbR_;
    // Acumuladores del sub-bloque en curso (suma de cuadrados por canal).
    double sumSqL_ = 0, sumSqR_ = 0;
    int64_t samplesInBlock_ = 0;
    int64_t blockSamples_ = 0;     // muestras por sub-bloque
    // Historial de energías por bloque de 100 ms (una entrada = un bloque de
    // la norma con solape, se reconstruye al final).
    std::vector<double> energies_;
    double peak_ = 0;
    double totalSamples_ = 0;
};

// El plan de normalización: qué ganancia hay que aplicar para llegar al
// objetivo sin pasarse del techo.
struct LoudnessPlan {
    bool valid = false;
    double gainDb = 0;        // ganancia a aplicar al programa
    double measuredLufs = 0;  // sonoridad medida antes de normalizar
    double limitedBy = 0;     // 0 = no hubo que limitar, 1 = el techo mandaba
};

// Calcula la ganancia para llegar a `targetLufs` sin que el pico pase de
// `ceilingDbfs`. Si el objetivo no se puede alcanzar sin pasarse del techo,
// manda el techo (se normaliza menos de lo pedido, que es lo correcto: mejor
// algo más bajo que saturar).
LoudnessPlan planLoudness(const LoudnessMeter& meter, double targetLufs, double ceilingDbfs);

// Presets estándar de sonoridad por plataforma / entrega (Fase 7):
//   · "social" / "youtube" / "tiktok" / "instagram" → −14 LUFS, techo −1 dBFS
//   · "music" / "spotify" / "apple_music"           → −16 LUFS, techo −1 dBFS
//   · "cinema" / "streaming"                        → −20 LUFS, techo −2 dBFS
//   · "podcast" / "ebu_r128" / "broadcast"          → −23 LUFS, techo −1 dBFS
struct LoudnessPreset {
    const char* id;
    double targetLufs;
    double ceilingDbfs;
};

LoudnessPreset loudnessPresetForPlatform(const char* id);
LoudnessPlan planLoudnessForPlatform(const LoudnessMeter& meter, const char* id);

} // namespace dcore
