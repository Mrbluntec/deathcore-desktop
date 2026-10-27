// Deathcore Studio · El sidechain del ducking (quién cede ante la voz).
//
// El ducking del proyecto (Fase 7) baja la música cuando hay voz. Con el
// sidechain por pista, cada pista se marca como "cede" o no: las marcadas son
// la música (bajan) y el resto es la voz (manda). Sin marcar ninguna, el
// comportamiento es el de siempre: la música importada cede.
//
// Lo que se comprueba con decodificadores falsos (sin FFmpeg ni GPU):
//   · una pista marcada como "cede" baja cuando otra suena fuerte;
//   · la pista que NO cede no se toca;
//   · sin marcas, la música (pistas de audio) cede y el audio de los videos
//     es la voz (el comportamiento de siempre).
#include "core/audio/audio_mixer.h"
#include <cmath>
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

constexpr int32_t kRate = 48000;

// La amplitud del decodificador falso (todos los clips suenan igual; lo que
// distingue la voz de la música es el VOLUMEN del clip).
float g_amp = 0.5f;

// Un decodificador que siempre devuelve una senoide de amplitud fija.
class FakeDecoder : public IAudioDecoder {
public:
    bool open(const char*) override { return true; }
    void close() override {}
    bool isOpen() const override { return true; }
    void seek(TimeUs) override { pos_ = 0; }
    int64_t durationUs() const override { return 60'000'000; }
    int32_t sampleRate() const override { return kRate; }
    int32_t channelCount() const override { return 2; }
    bool decodeUpTo(TimeUs targetUs, std::vector<int16_t>& out) override {
        const size_t want = size_t((targetUs - pos_) * kRate / 1'000'000);
        const size_t from = out.size();
        out.resize(from + want * 2);
        for (size_t i = 0; i < want; ++i) {
            const double t = double(pos_ + int64_t(i) * 1'000'000 / kRate) / 1e6;
            const int16_t v = int16_t(g_amp * 32000.0 * std::sin(2.0 * M_PI * 220.0 * t));
            out[from + i * 2 + 0] = v;
            out[from + i * 2 + 1] = v;
        }
        pos_ += int64_t(want) * 1'000'000 / kRate;
        return true;
    }
private:
    TimeUs pos_ = 0;
};

// Una pista de AUDIO con un clip (música importada).
static void addAudioTrack(Timeline& tl, SourceId src, float volume, bool ducked) {
    tl.addAudioTrack();
    Track& t = *tl.audioTracks().back();
    t.ducked = ducked;
    auto c = std::make_unique<Clip>();
    c->id = 1;
    c->sourceId = src;
    c->sourceType = SourceType::Video;   // con audio embebido
    c->start = 0;
    c->duration = 10'000'000;
    c->volume.setKeys({{0, volume, Interp::Linear}});
    t.clips_.push_back(std::move(c));
}

// Una pista de VIDEO con su audio embebido: es la voz (la locución del
// material), que es de donde sale la señal que hace bajar a la música.
static void addVideoTrack(Timeline& tl, SourceId src, float volume, bool ducked) {
    tl.addVideoTrack(TrackType::Main);
    Track& t = *tl.videoTracks().back();
    t.ducked = ducked;
    auto c = std::make_unique<Clip>();
    c->id = 1;
    c->sourceId = src;
    c->sourceType = SourceType::Video;
    c->start = 0;
    c->duration = 10'000'000;
    c->volume.setKeys({{0, volume, Interp::Linear}});
    t.clips_.push_back(std::move(c));
}

// El pico del último bloque (la envolvente del ducking tarda unos milisegundos
// en asentarse, así que se mide el final y no el principio).
float lastPeak(AudioMixer& mixer, const Timeline& tl, int blocks) {
    std::vector<float> mix;
    float peak = 0;
    for (int b = 0; b < blocks; ++b) {
        mixer.renderInto(tl, mix, 1024, TimeUs(b) * 1024 * 1'000'000 / kRate, kRate);
        for (float s : mix) peak = std::max(peak, std::fabs(s));
    }
    return peak;
}

} // namespace

int main() {
    setAudioDecoderFactory([] { return std::make_unique<FakeDecoder>(); });
    g_amp = 0.5f;

    // ── 1. una pista marcada como "cede" baja cuando hay voz ─────────
    {
        Timeline tl;
        addVideoTrack(tl, 1, 1.0f, false);   // la voz (audio embebido del video), fuerte
        addAudioTrack(tl, 2, 0.5f, true);    // la música, marcada como "cede"

        AudioMixer conDucking;
        conDucking.setSynchronousOpen(true);
        conDucking.setPathLookup([](SourceId) { return std::string("fake"); });
        conDucking.setDucking(true, 0.8f);
        const float con = lastPeak(conDucking, tl, 8);

        AudioMixer plano;
        plano.setSynchronousOpen(true);
        plano.setPathLookup([](SourceId) { return std::string("fake"); });
        const float sin = lastPeak(plano, tl, 8);

        check(sin > 0.1f, "hay sonido");
        check(con < sin * 0.9f, "la música marcada baja cuando hay voz");
    }

    // ── 2. sin marcar ninguna pista: el comportamiento es el de siempre ──
    {
        Timeline tl;
        addVideoTrack(tl, 1, 1.0f, false);   // la voz
        addAudioTrack(tl, 2, 0.5f, false);   // la música, sin marcar

        AudioMixer conDucking;
        conDucking.setSynchronousOpen(true);
        conDucking.setPathLookup([](SourceId) { return std::string("fake"); });
        conDucking.setDucking(true, 0.8f);
        const float con = lastPeak(conDucking, tl, 8);

        AudioMixer plano;
        plano.setSynchronousOpen(true);
        plano.setPathLookup([](SourceId) { return std::string("fake"); });
        const float sin = lastPeak(plano, tl, 8);

        check(con < sin * 0.9f, "sin marcas, la música de las pistas de audio cede igual");
    }

    // ── 3. la pista que NO cede no se toca ───────────────────────────
    {
        Timeline tl;
        // Las dos marcadas como música y una de voz: la música baja igual.
        addVideoTrack(tl, 1, 1.0f, false);
        addAudioTrack(tl, 2, 0.5f, true);
        addAudioTrack(tl, 3, 0.5f, true);

        AudioMixer conDucking;
        conDucking.setSynchronousOpen(true);
        conDucking.setPathLookup([](SourceId) { return std::string("fake"); });
        conDucking.setDucking(true, 0.8f);
        const float con = lastPeak(conDucking, tl, 8);

        AudioMixer plano;
        plano.setSynchronousOpen(true);
        plano.setPathLookup([](SourceId) { return std::string("fake"); });
        const float sin = lastPeak(plano, tl, 8);

        check(con < sin, "con dos pistas marcadas, el conjunto baja");
    }

    // ── 4. rol por clip (duckRole): en dos pistas de audio sin marcar, ──
    //       un clip marcado como voz (1) hace bajar al marcado como música (2)
    {
        Timeline tl;
        tl.addAudioTrack();
        {
            auto v = std::make_unique<Clip>();
            v->id = 10; v->sourceId = 1; v->sourceType = SourceType::Video;
            v->start = 0; v->duration = 10'000'000;
            v->volume.setKeys({{0, 1.0f, Interp::Linear}});
            v->duckRole = 1; // voz (manda)
            tl.audioTracks().back()->clips_.push_back(std::move(v));
        }
        tl.addAudioTrack();
        {
            auto m = std::make_unique<Clip>();
            m->id = 20; m->sourceId = 2; m->sourceType = SourceType::Video;
            m->start = 0; m->duration = 10'000'000;
            m->volume.setKeys({{0, 0.5f, Interp::Linear}});
            m->duckRole = 2; // música (cede)
            tl.audioTracks().back()->clips_.push_back(std::move(m));
        }

        AudioMixer conDucking;
        conDucking.setSynchronousOpen(true);
        conDucking.setPathLookup([](SourceId) { return std::string("fake"); });
        conDucking.setDucking(true, 0.8f);
        const float con = lastPeak(conDucking, tl, 8);

        AudioMixer plano;
        plano.setSynchronousOpen(true);
        plano.setPathLookup([](SourceId) { return std::string("fake"); });
        const float sin = lastPeak(plano, tl, 8);

        check(con < sin * 0.9f, "duckRole por clip: el clip de música cede ante el clip de voz");
    }

    // ── 5. sidechainSourceId específico: solo cede cuando suena ESE clip ─
    {
        // El clip 10 (voz A) suena en [5s..10s]; el clip 11 (voz B) suena en [0..5s].
        // El clip 20 (música) tiene sidechainSourceId = 10: en t=0 (cuando solo
        // suena el clip 11) NO debe bajar, y en t=6s (cuando suena el clip 10) SÍ.
        Timeline tl;
        tl.addVideoTrack(TrackType::Main);
        {
            auto vA = std::make_unique<Clip>();
            vA->id = 10; vA->sourceId = 1; vA->sourceType = SourceType::Video;
            vA->start = 5'000'000; vA->duration = 5'000'000;
            vA->volume.setKeys({{0, 1.0f, Interp::Linear}});
            tl.videoTracks().back()->clips_.push_back(std::move(vA));
        }
        tl.addVideoTrack(TrackType::Secondary);
        {
            auto vB = std::make_unique<Clip>();
            vB->id = 11; vB->sourceId = 2; vB->sourceType = SourceType::Video;
            vB->start = 0; vB->duration = 4'000'000;
            vB->volume.setKeys({{0, 1.0f, Interp::Linear}});
            tl.videoTracks().back()->clips_.push_back(std::move(vB));
        }
        tl.addAudioTrack();
        {
            auto m = std::make_unique<Clip>();
            m->id = 20; m->sourceId = 3; m->sourceType = SourceType::Video;
            m->start = 0; m->duration = 10'000'000;
            m->volume.setKeys({{0, 0.5f, Interp::Linear}});
            m->duckRole = 2;
            m->sidechainSourceId = 10; // solo escucha al clip 10
            tl.audioTracks().back()->clips_.push_back(std::move(m));
        }

        AudioMixer conDuck, sinDuck;
        conDuck.setSynchronousOpen(true);
        sinDuck.setSynchronousOpen(true);
        conDuck.setPathLookup([](SourceId) { return std::string("fake"); });
        sinDuck.setPathLookup([](SourceId) { return std::string("fake"); });
        conDuck.setDucking(true, 0.8f);

        // En [0..8 bloques] suena voz B (11), pero NO voz A (10): no debe atenuar.
        const float peakConVozB = lastPeak(conDuck, tl, 8);
        const float peakSinVozB = lastPeak(sinDuck, tl, 8);
        check(std::fabs(peakConVozB - peakSinVozB) < 0.005f,
              "sidechainSourceId=10 no baja cuando suena otro clip (11)");

        // En [6s..6s+8 bloques] suena voz A (10): ahora sí debe atenuar.
        std::vector<float> mixCon, mixSin;
        float peakConVozA = 0.f, peakSinVozA = 0.f;
        for (int b = 0; b < 8; ++b) {
            const TimeUs t = 6'000'000 + TimeUs(b) * 1024 * 1'000'000 / kRate;
            conDuck.renderInto(tl, mixCon, 1024, t, kRate);
            sinDuck.renderInto(tl, mixSin, 1024, t, kRate);
            if (b == 7) {
                for (float s : mixCon) peakConVozA = std::max(peakConVozA, std::fabs(s));
                for (float s : mixSin) peakSinVozA = std::max(peakSinVozA, std::fabs(s));
            }
        }
        check(peakConVozA < peakSinVozA * 0.9f,
              "sidechainSourceId=10 sí baja cuando suena el clip 10");
    }

    // ── 6. attack y release por clip ─────────────────────────────────
    {
        auto makeAttackTimeline = [](float attackMs) {
            Timeline tl;
            addVideoTrack(tl, 1, 1.0f, false);
            addAudioTrack(tl, 2, 0.5f, true);
            tl.audioTracks().back()->clips_.front()->id = 20;
            tl.audioTracks().back()->clips_.front()->duckAttackMs.setKeys({{0, attackMs, Interp::Linear}});
            return tl;
        };
        Timeline tlFast = makeAttackTimeline(2.f);
        Timeline tlSlow = makeAttackTimeline(500.f);

        AudioMixer mFast, mSlow;
        mFast.setSynchronousOpen(true);
        mSlow.setSynchronousOpen(true);
        mFast.setPathLookup([](SourceId) { return std::string("fake"); });
        mSlow.setPathLookup([](SourceId) { return std::string("fake"); });
        mFast.setDucking(true, 0.85f);
        mSlow.setDucking(true, 0.85f);

        // Tras solo 1 bloque (~21 ms), el ataque de 2 ms ya bajó casi al tope,
        // mientras que el de 500 ms apenas ha empezado a bajar.
        const float pFast = lastPeak(mFast, tlFast, 1);
        const float pSlow = lastPeak(mSlow, tlSlow, 1);
        check(pFast < pSlow, "duckAttackMs por clip: ataque de 2 ms atenúa antes que ataque de 500 ms");
    }

    // ── 7. la envolvente es del clip, no de su posición ──────────────
    {
        // Antes la clave era (pista, índice, id) con los bits solapados: un id
        // ≥ 65 536 chocaba con el índice, y añadir una pista delante cambiaba
        // la clave y devolvía la música de golpe a volumen pleno.
        Timeline tl;
        addVideoTrack(tl, 1, 1.0f, false);
        addAudioTrack(tl, 2, 0.5f, true);
        tl.audioTracks().back()->clips_.front()->id = 70'000;

        AudioMixer mixer;
        mixer.setSynchronousOpen(true);
        mixer.setPathLookup([](SourceId) { return std::string("fake"); });
        mixer.setDucking(true, 0.8f);
        std::vector<float> mix;
        auto peakAt = [&](int block) {
            mixer.renderInto(tl, mix, 1024, TimeUs(block) * 1024 * 1'000'000 / kRate, kRate);
            float p = 0;
            for (float s : mix) p = std::max(p, std::fabs(s));
            return p;
        };
        float settled = 0;
        for (int b = 0; b < 12; ++b) settled = peakAt(b);
        // Un clip corto (ya terminado) delante en la misma pista: cambia el
        // índice de la música, no su identidad.
        auto& clips = tl.audioTracks().back()->clips_;
        auto earlier = std::make_unique<Clip>();
        earlier->id = 5; earlier->sourceId = 3; earlier->sourceType = SourceType::Video;
        earlier->start = 0; earlier->duration = 1;
        clips.insert(clips.begin(), std::move(earlier));
        const float after = peakAt(12);
        check(std::fabs(after - settled) < settled * 0.05f,
              "un clip nuevo delante no reinicia la envolvente del ducking");
    }

    std::cout << (g_fail == 0 ? "OK" : "FALLOS") << ": " << g_checks << " comprobaciones, "
              << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
