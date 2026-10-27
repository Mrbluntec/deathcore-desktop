// Deathcore Studio · El plegado de canales a estéreo (5.1 y 7.1).
//
// El mezclador tomaba los canales 0 y 1 de cualquier fuente: un 5.1 perdía
// el canal CENTRAL (los diálogos de una película), el LFE y los envolventes.
// Ahora se pliega con ITU-R BS.775 (core/audio/channels.h, porte de
// FilmCraft). Se comprueba:
//   · los coeficientes del plegado (los de BS.775 y los de FilmCraft);
//   · de punta a punta en el mezclador, con un decodificador falso de 6
//     canales: el central suena por los dos lados a −3 dB, cada envolvente por
//     su lado, el LFE no entra en el plegado por defecto, y el estéreo y el
//     mono suenan igual que antes.
#include "core/audio/audio_mixer.h"
#include "core/audio/channels.h"
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace dcore;

namespace {

int g_fail = 0, g_checks = 0;
void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}
bool near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }

constexpr int32_t kRate = 48000;
constexpr float kK = 0.70710678f;

// Un decodificador de `channels` canales con una señal CONTINUA de amplitud
// `amp` solo en el canal `hot` (el resto en silencio): así la salida del
// mezclador en estado estable dice exactamente qué ganancia tiene ese canal.
class FakeMulti : public IAudioDecoder {
public:
    FakeMulti(int channels, int hot, float amp) : ch_(channels), hot_(hot), amp_(amp) {}
    bool open(const char*) override { return true; }
    void close() override {}
    bool isOpen() const override { return true; }
    void seek(TimeUs) override { pos_ = 0; }
    int64_t durationUs() const override { return 60'000'000; }
    int32_t sampleRate() const override { return kRate; }
    int32_t channelCount() const override { return ch_; }
    bool decodeUpTo(TimeUs targetUs, std::vector<int16_t>& out) override {
        const size_t want = size_t((targetUs - pos_) * kRate / 1'000'000);
        const size_t from = out.size();
        out.resize(from + want * size_t(ch_), 0);
        for (size_t i = 0; i < want; ++i) out[from + i * size_t(ch_) + size_t(hot_)] = int16_t(amp_ * 32767.f);
        pos_ += int64_t(want) * 1'000'000 / kRate;
        return true;
    }
private:
    int ch_, hot_;
    float amp_;
    TimeUs pos_ = 0;
};

int g_channels = 6, g_hot = 0;

// La salida (L, R) del mezclador en estado estable, con la fuente de `channels`
// canales y la señal en `hot`. Volumen 0,5 para no tocar el limitador suave.
std::pair<float, float> mixOne(int channels, int hot) {
    g_channels = channels; g_hot = hot;
    setAudioDecoderFactory([] { return std::make_unique<FakeMulti>(g_channels, g_hot, 1.0f); });
    Timeline tl;
    tl.addAudioTrack();
    auto c = std::make_unique<Clip>();
    c->id = 1; c->sourceId = 1; c->sourceType = SourceType::Video;
    c->start = 0; c->duration = 10'000'000;
    c->volume.setKeys({{0, 0.5f, Interp::Linear}});
    tl.audioTracks().back()->clips_.push_back(std::move(c));
    AudioMixer mixer;
    mixer.setSynchronousOpen(true);
    mixer.setPathLookup([](SourceId) { return std::string("fake"); });
    std::vector<float> mix;
    for (int b = 0; b < 6; ++b) mixer.renderInto(tl, mix, 1024, TimeUs(b) * 1024 * 1'000'000 / kRate, kRate);
    return {mix[2000], mix[2001]};   // una muestra cualquiera del último bloque
}

} // namespace

int main() {
    // ── los coeficientes ──────────────────────────────────────────────
    {
        const StereoFold f = stereoFold(6);
        check(f.channels == 6, "5.1: seis canales");
        check(near(f.l[0], 1) && near(f.r[1], 1) && near(f.l[1], 0) && near(f.r[0], 0), "5.1: L y R pasan tal cual");
        check(near(f.l[2], kK) && near(f.r[2], kK), "5.1: el central va a los dos lados a −3 dB");
        check(near(f.l[3], 0) && near(f.r[3], 0), "5.1: el LFE no entra en el plegado BS.775");
        check(near(f.l[4], kK) && near(f.r[4], 0) && near(f.r[5], kK) && near(f.l[5], 0), "5.1: cada envolvente a su lado, −3 dB");
        const StereoFold front = stereoFold(6, Mixdown::Front);
        check(near(front.l[4], 0) && near(front.r[5], 0), "plegado «solo delante»: sin envolventes");
        const StereoFold withLfe = stereoFold(6, Mixdown::FrontRearLfe);
        check(near(withLfe.l[3], kK) && near(withLfe.r[3], kK), "plegado con LFE: el LFE entra a −3 dB");
        const StereoFold m = stereoFold(1);
        check(near(m.l[0], 1) && near(m.r[0], 1), "mono: suena en los dos lados a ganancia unidad");
        const StereoFold s71 = stereoFold(8);
        check(near(s71.l[6], kK) && near(s71.r[7], kK) && near(s71.l[4], kK), "7.1: traseros y laterales a −3 dB");
    }

    // ── de punta a punta en el mezclador ─────────────────────────────
    {
        const auto [cl, cr] = mixOne(6, 2);   // solo el CENTRAL (los diálogos)
        check(std::fabs(cl) > 0.2f && std::fabs(cr) > 0.2f, "5.1 con señal solo en el central: SUENA (antes, silencio)");
        check(near(cl, cr, 1e-3f), "el central suena igual por los dos lados");
        const auto [ll, lr] = mixOne(6, 4);   // solo el envolvente izquierdo
        check(std::fabs(ll) > 0.2f && near(lr, 0, 1e-3f), "el envolvente izquierdo suena solo por la izquierda");
        const auto [fl, fr] = mixOne(6, 3);   // solo el LFE
        check(near(fl, 0, 1e-3f) && near(fr, 0, 1e-3f), "el LFE no se pliega por defecto (BS.775)");
        const auto [sl, sr] = mixOne(6, 0);   // solo L
        check(near(cl, sl * kK, 2e-3f), "el central está 3 dB por debajo de un canal frontal");
        (void)sr;
        const auto [ml, mr] = mixOne(1, 0);   // mono
        check(std::fabs(ml) > 0.2f && near(ml, mr, 1e-3f), "mono: igual que antes, por los dos lados");
        const auto [pl, pr] = mixOne(2, 1);   // estéreo, solo R
        check(near(pl, 0, 1e-3f) && std::fabs(pr) > 0.2f, "estéreo: igual que antes (R por la derecha)");
    }

    std::cout << (g_fail == 0 ? "OK" : "FALLOS") << ": " << g_checks << " comprobaciones, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
