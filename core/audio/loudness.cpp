#include "loudness.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace dcore {

namespace {
constexpr double kPi = 3.14159265358979323846;
// −0,691: la constante de la norma (BS.1770-4, tabla 2).
constexpr double kOffset = -0.691;
} // namespace

void Biquad::setHighShelf(double fs, double f0, double gainDb, double q) {
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * f0 / fs;
    const double cw = std::cos(w0), sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double beta = 2.0 * std::sqrt(A) * alpha;
    const double a0 = (A + 1.0) - (A - 1.0) * cw + beta;
    b0_ = A * ((A + 1.0) + (A - 1.0) * cw + beta) / a0;
    b1_ = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw) / a0;
    b2_ = A * ((A + 1.0) + (A - 1.0) * cw - beta) / a0;
    a1_ = 2.0 * ((A - 1.0) - (A + 1.0) * cw) / a0;
    a2_ = ((A + 1.0) - (A - 1.0) * cw - beta) / a0;
    reset();
}

void Biquad::setHighPass(double fs, double f0, double q) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const double cw = std::cos(w0), sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double a0 = 1.0 + alpha;
    b0_ = (1.0 + cw) / 2.0 / a0;
    b1_ = -(1.0 + cw) / a0;
    b2_ = (1.0 + cw) / 2.0 / a0;
    a1_ = -2.0 * cw / a0;
    a2_ = (1.0 - alpha) / a0;
    reset();
}

LoudnessMeter::LoudnessMeter(int32_t sampleRate)
    : sampleRate_(sampleRate > 0 ? sampleRate : 48000) {
    // Ponderación K de BS.1770-4: realce de agudos (pre-filtro) + paso alto
    // (RLB). Las frecuencias y Q son los de la norma, calculados para
    // cualquier frecuencia de muestreo. Un par por canal (ver la nota del
    // .h: los biquads tienen memoria).
    preFilterL_.setHighShelf(double(sampleRate_), 1681.974450955533, 3.999843853973347, 0.7071752369554196);
    preFilterR_.setHighShelf(double(sampleRate_), 1681.974450955533, 3.999843853973347, 0.7071752369554196);
    rlbL_.setHighPass(double(sampleRate_), 38.13547087602444, 0.5003270373238773);
    rlbR_.setHighPass(double(sampleRate_), 38.13547087602444, 0.5003270373238773);
    blockSamples_ = int64_t(sampleRate_) * kSubBlockMs / 1000;
    if (blockSamples_ < 1) blockSamples_ = 1;
}

void LoudnessMeter::reset() {
    preFilterL_.reset(); preFilterR_.reset();
    rlbL_.reset(); rlbR_.reset();
    sumSqL_ = sumSqR_ = 0;
    samplesInBlock_ = 0;
    energies_.clear();
    peak_ = 0;
    totalSamples_ = 0;
}

void LoudnessMeter::accumulate(const float* interleaved, size_t frames) {
    for (size_t i = 0; i < frames; ++i) {
        const double l = double(interleaved[i * 2]);
        const double r = double(interleaved[i * 2 + 1]);
        const double p = std::max(std::abs(l), std::abs(r));
        if (p > peak_) peak_ = p;
        // Ponderación K: los dos filtros en cascada, por canal.
        const double yl = rlbL_.process(preFilterL_.process(l));
        const double yr = rlbR_.process(preFilterR_.process(r));
        sumSqL_ += yl * yl;
        sumSqR_ += yr * yr;
        ++samplesInBlock_;
        ++totalSamples_;
        if (samplesInBlock_ >= blockSamples_) {
            // Fin del sub-bloque de 100 ms: su energía es el CUADRADO MEDIO
            // (no la suma) de los dos canales (pesos 1,0 cada uno), que es lo
            // que usa la fórmula de la norma.
            const double n = double(blockSamples_);
            energies_.push_back((sumSqL_ + sumSqR_) / n);
            sumSqL_ = sumSqR_ = 0;
            samplesInBlock_ = 0;
        }
    }
}

void LoudnessMeter::push(const float* interleaved, size_t frames) {
    if (!interleaved || frames == 0) return;
    accumulate(interleaved, frames);
}

double LoudnessMeter::lufsFromEnergy(double energy) const {
    if (energy <= 0) return -std::numeric_limits<double>::infinity();
    return kOffset + 10.0 * std::log10(energy);
}

double LoudnessMeter::gatedEnergy(const std::vector<double>& blockEnergies, double* usedBlocks) const {
    if (blockEnergies.empty()) return 0.0;
    // 1) Puerta absoluta: fuera los bloques por debajo de −70 LUFS.
    std::vector<double> kept;
    kept.reserve(blockEnergies.size());
    for (double e : blockEnergies) {
        if (lufsFromEnergy(e) > kAbsoluteGateLufs) kept.push_back(e);
    }
    if (kept.empty()) { if (usedBlocks) *usedBlocks = 0; return 0.0; }
    // 2) Puerta relativa: −10 LU por debajo de la media de los que pasaron
    //    la absoluta (en energía, no en dB).
    double sum = 0;
    for (double e : kept) sum += e;
    const double meanEnergy = sum / double(kept.size());
    const double relativeThreshold = meanEnergy / 10.0;   // −10 LU
    double sum2 = 0;
    size_t n = 0;
    for (double e : kept) {
        if (e >= relativeThreshold) { sum2 += e; ++n; }
    }
    if (n == 0) { if (usedBlocks) *usedBlocks = 0; return 0.0; }
    if (usedBlocks) *usedBlocks = double(n);
    return sum2 / double(n);
}

// La norma usa bloques de 400 ms con paso de 100 ms (solape del 75 %). Cada
// bloque de 400 ms es la media de cuatro sub-bloques de 100 ms consecutivos
// (todos tienen el mismo número de muestras, así que la media de las medias
// es la media del conjunto).
static std::vector<double> make400msBlocks(const std::vector<double>& subBlockMeanSquares) {
    std::vector<double> out;
    if (subBlockMeanSquares.size() < 4) return out;
    out.reserve(subBlockMeanSquares.size() - 3);
    for (size_t i = 0; i + 3 < subBlockMeanSquares.size(); ++i)
        out.push_back((subBlockMeanSquares[i] + subBlockMeanSquares[i + 1] +
                       subBlockMeanSquares[i + 2] + subBlockMeanSquares[i + 3]) / 4.0);
    return out;
}

double LoudnessMeter::momentaryLufs() const {
    const auto blocks = make400msBlocks(energies_);
    if (blocks.empty()) return -std::numeric_limits<double>::infinity();
    return lufsFromEnergy(blocks.back());
}

double LoudnessMeter::shortTermLufs() const {
    // 3 s = 30 sub-bloques de 100 ms.
    if (energies_.size() < 30) return -std::numeric_limits<double>::infinity();
    double sum = 0;
    for (size_t i = energies_.size() - 30; i < energies_.size(); ++i) sum += energies_[i];
    return lufsFromEnergy(sum / 30.0);
}

double LoudnessMeter::integratedLufs() const {
    const auto blocks = make400msBlocks(energies_);
    double used = 0;
    const double e = gatedEnergy(blocks, &used);
    if (e <= 0) return -std::numeric_limits<double>::infinity();
    return lufsFromEnergy(e);
}

double LoudnessMeter::peakDbfs() const {
    if (peak_ <= 0) return -std::numeric_limits<double>::infinity();
    return 20.0 * std::log10(peak_);
}

LoudnessPlan planLoudness(const LoudnessMeter& meter, double targetLufs, double ceilingDbfs) {
    LoudnessPlan plan;
    const double measured = meter.integratedLufs();
    if (!std::isfinite(measured)) return plan;
    plan.measuredLufs = measured;
    double gain = targetLufs - measured;
    // Techo: si con esa ganancia el pico se pasa, se recorta la ganancia.
    const double peak = meter.peakDbfs();
    if (std::isfinite(peak) && peak + gain > ceilingDbfs) {
        gain = ceilingDbfs - peak;
        plan.limitedBy = 1;
    }
    plan.gainDb = gain;
    plan.valid = true;
    return plan;
}

LoudnessPreset loudnessPresetForPlatform(const char* id) {
    const std::string s = id ? id : "";
    if (s == "music" || s == "spotify" || s == "apple_music")
        return {"music", -16.0, -1.0};
    if (s == "cinema" || s == "streaming")
        return {"cinema", -20.0, -2.0};
    if (s == "podcast" || s == "ebu_r128" || s == "broadcast")
        return {"podcast", -23.0, -1.0};
    return {"social", -14.0, -1.0};
}

LoudnessPlan planLoudnessForPlatform(const LoudnessMeter& meter, const char* id) {
    const LoudnessPreset p = loudnessPresetForPlatform(id);
    return planLoudness(meter, p.targetLufs, p.ceilingDbfs);
}

} // namespace dcore
