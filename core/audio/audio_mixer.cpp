#include "audio_mixer.h"
#include <algorithm>
#include <cmath>

namespace dcore {

namespace {
// Umbral de "cerca del playhead" para decidir qué decoders siguen vivos —
// mismo orden de magnitud que kSeekWindowUs en Engine para HwDecoder.
constexpr TimeUs kAudioKeepAliveWindowUs = 3'000'000;
// ¿Hay alguna pista de audio o clip marcado explícitamente como "cede" (Track::ducked,
// Clip::duckRole == 2 o Clip::sidechainSourceId != 0)? Si no, el ducking funciona
// como antes: toda pista de audio es música y el audio de los videos es la voz.
bool anyExplicitDuckedAudio(const Timeline& tl) {
    for (const auto& t : tl.audioTracks()) {
        if (t->ducked) return true;
        for (const auto& c : t->clips_)
            if (c->duckRole == 2 || c->sidechainSourceId != 0) return true;
    }
    return false;
}

bool isClipDucked(const Track& track, bool isAudioTrack, const Clip& clip, bool anyAudioMarked) {
    if (clip.duckRole == 1) return false; // explícitamente voz (manda)
    if (clip.duckRole == 2 || clip.sidechainSourceId != 0) return true; // explícitamente música (cede)
    if (!isAudioTrack) return track.ducked;
    return track.ducked || !anyAudioMarked;
}

float blockRms(const std::vector<float>& buf) {
    if (buf.empty()) return 0.f;
    double sumSq = 0.0;
    for (float s : buf) sumSq += double(s) * s;
    return float(std::sqrt(sumSq / double(buf.size())));
}
// FIX SIN TOPE DE DECODERS DE AUDIO CONCURRENTES (auditoría 2026-09-08,
// fase 1): a diferencia de CodecManager (video), que capa kMaxDecoders=10
// con eviction LRU explícito (ver codec_manager.h), decoders_ acá solo se
// poda por proximidad temporal al playhead (updateActiveClips, ventana de
// 3s) -- un proyecto con MUCHAS pistas de audio/clips con audio embebido
// solapados en el mismo instante (varias capas de overlay + música + voz
// en off, todos activos a la vez) puede intentar abrir más instancias de
// AMediaCodec de audio de las que el pool global del sistema permite
// (compartido con el video, cámara, y cualquier otra app). AMediaCodec_
// createDecoderByType ya devuelve null de forma segura en ese caso --
// IAudioDecoder::open() ya lo maneja (retorna false) -- así que esto no era
// un crash, pero SÍ era un intento de abrir codecs sin límite superior
// bajo un patrón de proyecto legítimo aunque extremo. Se agrega un tope
// conservador, mismo orden de magnitud que kMaxDecoders de video.
constexpr size_t kMaxAudioDecoders = 12;

// Limitador suave (soft-knee) aplicado a la MEZCLA FINAL (suma de todas las
// pistas), no por-pista — así no cambia el balance relativo entre pistas,
// solo evita el recorte duro cuando la suma se pasa de rango. Por debajo
// del umbral (0.8) es transparente (ganancia 1:1, no colorea señales
// normales); por encima comprime progresivamente hacia ±1 con una curva
// tanh en vez de recortar en seco contra el clamp(-1,1) que había antes.
// Barato: una tanh por muestra, nada de estado ni buffers — corre bien en
// el hilo de mezcla en tiempo real.
inline float softLimit(float x) {
    constexpr float kThreshold = 0.8f;
    float ax = std::fabs(x);
    if (ax <= kThreshold) return x;
    float sign = x < 0.f ? -1.f : 1.f;
    float excess = (ax - kThreshold) / (1.f - kThreshold);
    float compressed = kThreshold + (1.f - kThreshold) * std::tanh(excess);
    return sign * compressed;
}
}

void AudioMixer::updateActiveClips(const Timeline& tl, TimeUs currentTimeUs) {
    std::lock_guard lk(mixMtx_);
    auto isNearby = [&](TimeUs start, TimeUs dur) {
        return currentTimeUs >= start - kAudioKeepAliveWindowUs &&
               currentTimeUs <  start + dur + kAudioKeepAliveWindowUs;
    };

    // Recolectar ids de clips vivos ahora mismo (video + audio tracks).
    std::vector<ClipId> alive;
    for (auto& tracks : {&tl.videoTracks(), &tl.audioTracks()}) {
        for (auto& t : *tracks) {
            for (auto& c : t->clips_) {
                if (isNearby(c->start, c->duration)) alive.push_back(c->id);
            }
        }
    }
    std::sort(alive.begin(), alive.end());

    for (auto it = decoders_.begin(); it != decoders_.end(); ) {
        if (!std::binary_search(alive.begin(), alive.end(), it->first))
            it = decoders_.erase(it);
        else
            ++it;
    }
}

AudioMixer::ActiveDecoder* AudioMixer::getOrCreateDecoder(const Clip& clip) {
    auto it = decoders_.find(clip.id);
    if (it != decoders_.end()) return it->second.get();
    if (!pathLookup_) return nullptr;
    std::string path = pathLookup_(clip.sourceId);
    if (path.empty()) return nullptr;
    // Tope de decoders concurrentes (ver kMaxAudioDecoders arriba): negarse
    // a abrir uno más en vez de presionar el pool global de MediaCodec.
    // Degradación explícita y silenciosa (el clip que no entra se salta,
    // igual que "sin pista de audio real") en vez de competir por codecs
    // con el pipeline de VIDEO, que es el recurso más escaso y crítico.
    if (decoders_.size() >= kMaxAudioDecoders) return nullptr;

    // FIX (robustez de audio con overlays simultáneos): decoder->open() es
    // un MediaCodec real — el logcat mostró aperturas de varios segundos
    // bajo presión de codec (CCodecConfig CORRUPTED, pipelineFull) — y esta
    // función corre en el HILO DE AUDIO EN VIVO (LivePlaybackAudio.kt →
    // Engine::renderAudioBlock, JNI directo, sin pasar por la cola del
    // engine thread). Antes, ese open() bloqueaba ese hilo entero →
    // cortes/underruns audibles, riesgo que crece con varias capas de
    // overlay activando decoders al mismo tiempo (ver resolveOverlayTrack
    // en Kotlin). Ahora se abre en un hilo aparte; mixTrack() salta la
    // contribución de este clip (silencio momentáneo, no bloqueo) hasta
    // que `ready` esté en true. El shared_ptr mantiene vivo el objeto para
    // ese hilo aunque updateActiveClips() ya haya expulsado el clip del
    // mapa antes de que la apertura termine.
    auto ad = std::make_shared<ActiveDecoder>();
    // El decodificador lo crea la plataforma (fábrica): el núcleo no sabe
    // cómo se decodifica el audio, solo lo consume.
    auto factory = audioDecoderFactory();
    if (!factory) return nullptr;      // sin decodificador: el clip aporta silencio
    ad->decoder = factory();
    auto [ins, ok] = decoders_.emplace(clip.id, ad);

    std::string openPath = path;
    if (syncOpen_) {
        const bool opened = ad->decoder->open(openPath.c_str());
        ad->openFailed.store(!opened, std::memory_order_relaxed);
        ad->ready.store(true, std::memory_order_release);
        return ins->second.get();
    }
    std::thread([ad, openPath]{
        bool opened = ad->decoder->open(openPath.c_str());
        ad->openFailed.store(!opened, std::memory_order_relaxed);
        ad->ready.store(true, std::memory_order_release);
    }).detach();

    return ins->second.get();
}

bool AudioMixer::renderClipBlock(const Clip& c, std::vector<float>& clipBlock, size_t numFrames,
                                  TimeUs atUs, int32_t outSampleRate) {
    if (c.muted) return false;
    const TimeUs blockDurUs = (TimeUs)((double)numFrames * 1'000'000.0 / outSampleRate);
    const TimeUs endUs = atUs + blockDurUs;
    if (c.end() <= atUs || c.start >= endUs) return false;

    ActiveDecoder* ad = getOrCreateDecoder(c);
    if (!ad) return false;
    if (!ad->ready.load(std::memory_order_acquire)) return false;
    if (ad->openFailed.load(std::memory_order_relaxed)) return false;

    double speed = c.timeMap.speedAt(std::max(atUs, c.start));
    float vol = c.volume.evaluate(std::max(atUs, c.start));

    {
        TimeUs relStartUs = std::max(atUs, c.start) - c.start;
        TimeUs untilEndUs = c.end() - std::max(atUs, c.start);
        float fadeInMs = c.audioFadeInMs.evaluate(atUs);
        float fadeOutMs = c.audioFadeOutMs.evaluate(atUs);
        constexpr float kHalfPi = 1.5707963267948966f;
        if (fadeInMs > 0.f) {
            float msIn = (float)relStartUs / 1000.f;
            if (msIn < fadeInMs) {
                float t = std::clamp(msIn / fadeInMs, 0.f, 1.f);
                vol *= std::sin(t * kHalfPi);
            }
        }
        if (fadeOutMs > 0.f) {
            float msLeft = (float)untilEndUs / 1000.f;
            if (msLeft < fadeOutMs) {
                float t = std::clamp(msLeft / fadeOutMs, 0.f, 1.f);
                vol *= std::sin(t * kHalfPi);
            }
        }
    }
    if (vol <= 0.0001f) return false;

    TimeUs localStart = std::max(atUs, c.start) - c.start;
    TimeUs srcStartUs = c.in + c.timeMap.toSource(localStart);
    TimeUs localEnd = std::min(endUs, c.end()) - c.start;
    TimeUs srcEndUs = c.in + c.timeMap.toSource(localEnd);

    if (ad->lastReadSrcUs < 0 || std::llabs(ad->lastReadSrcUs - srcStartUs) > 200'000) {
        ad->decoder->seek(srcStartUs);
        ad->pendingPcm.clear();
    }

    std::vector<int16_t> pcm = std::move(ad->pendingPcm);
    ad->pendingPcm.clear();
    ad->decoder->decodeUpTo(srcEndUs, pcm);
    ad->lastReadSrcUs = srcEndUs;
    if (pcm.empty()) return false;

    int32_t srcRate = ad->decoder->sampleRate();
    int32_t srcCh = std::max(1, ad->decoder->channelCount());
    size_t srcFrames = pcm.size() / srcCh;
    if (srcFrames == 0) return false;

    TimeUs windowUs = srcEndUs - srcStartUs;
    if (windowUs > 0) {
        size_t expectedFrames = (size_t)(((double)windowUs * srcRate) / 1'000'000.0 + 0.5);
        if (expectedFrames > 0 && expectedFrames < srcFrames) {
            ad->pendingPcm.assign(
                pcm.begin() + (ptrdiff_t)(expectedFrames * srcCh), pcm.end());
            srcFrames = expectedFrames;
        }
    }

    clipBlock.assign(numFrames * 2, 0.f);
    double ratio = (double)srcFrames / (double)numFrames;
    for (size_t i = 0; i < numFrames; ++i) {
        double srcPos = i * ratio;
        size_t i0 = (size_t)srcPos;
        size_t i1 = std::min(i0 + 1, srcFrames - 1);
        float frac = (float)(srcPos - (double)i0);

        for (int ch = 0; ch < 2; ++ch) {
            int srcCh0 = srcCh == 1 ? 0 : ch;
            float s0 = pcm[i0 * srcCh + srcCh0] / 32768.f;
            float s1 = pcm[i1 * srcCh + srcCh0] / 32768.f;
            float s = s0 + (s1 - s0) * frac;
            clipBlock[i * 2 + ch] = s;
        }
    }

    TimeUs paramT = std::max(atUs, c.start);
    applyClipAudioFx(
        clipBlock, ad->fx, outSampleRate,
        c.eqLowDb.evaluate(paramT), c.eqMidDb.evaluate(paramT), c.eqHighDb.evaluate(paramT),
        c.noiseGateEnabled, c.noiseGateAmount.evaluate(paramT),
        c.reverbEnabled, c.reverbRoomSize.evaluate(paramT), c.reverbWetDry.evaluate(paramT)
    );
    float manualSemitones = c.pitchSemitones.evaluate(paramT);
    float speedSemitones = 0.f;
    if (speed > 0.0 && std::fabs(speed - 1.0) > 1e-6) {
        speedSemitones = (float)(-12.0 * std::log2(speed));
    }
    float totalSemitones = std::clamp(manualSemitones + speedSemitones, -24.f, 24.f);
    applyPitchShift(clipBlock, ad->fx.pitch, outSampleRate, totalSemitones);

    for (float& s : clipBlock) s *= vol;
    return true;
}

void AudioMixer::mixTrack(const Track& track, std::vector<float>& out, size_t numFrames,
                           TimeUs atUs, int32_t outSampleRate) {
    if (track.muted) return;
    if (track.type() == TrackType::Effects || track.type() == TrackType::Text) return;

    for (auto& c : track.clips_) {
        if (!renderClipBlock(*c, clipScratch_, numFrames, atUs, outSampleRate)) continue;
        for (size_t i = 0; i < clipScratch_.size(); ++i) out[i] += clipScratch_[i];
    }
}

void AudioMixer::renderInto(const Timeline& tl, std::vector<float>& out, size_t numFrames,
                             TimeUs atUs, int32_t outSampleRate) {
    std::lock_guard lk(mixMtx_);
    // C-2: reserve en la primera llamada (o si numFrames crece) para que el
    // assign() posterior no llame a malloc en el hilo de audio RT.
    const size_t stereoFrames = numFrames * 2;
    if (clipScratch_.capacity()  < stereoFrames) clipScratch_.reserve(stereoFrames);
    if (voiceScratch_.capacity() < stereoFrames) voiceScratch_.reserve(stereoFrames);
    if (musicScratch_.capacity() < stereoFrames) musicScratch_.reserve(stereoFrames);
    out.assign(numFrames * 2, 0.f); // estéreo, silencio de base

    if (!duckingEnabled()) {
        // Camino original, sin costo extra si ducking está apagado (caso
        // default): mezcla todo junto, ni separa voz de música.
        for (auto& t : tl.videoTracks()) mixTrack(*t, out, numFrames, atUs, outSampleRate);
        for (auto& t : tl.audioTracks()) mixTrack(*t, out, numFrames, atUs, outSampleRate);
        // Limitador suave ANTES del clamp final (ver softLimit arriba): sin
        // esto, sumar varias pistas simultáneas en volumen normal ya se
        // pasa de ±1 con facilidad y el clamp recorta en seco -> clipping
        // audible. clamp(-1,1) se mantiene como red de seguridad final
        // (softLimit ya deja el valor prácticamente dentro de rango, pero
        // no lo garantiza matemáticamente para entradas extremas).
        for (float& s : out) s = std::clamp(softLimit(s), -1.f, 1.f);
        return;
    }

    // Fase W + Fase 7 (Ducking + Sidechain por clip):
    //   · Paso 1 (Voz / Fuentes sidechain): mezcla todos los clips que NO ceden
    //     en `voiceBuf` y registra el RMS individual de cada clip en `clipRms_`
    //     para que cualquier clip con `sidechainSourceId != 0` pueda escuchar
    //     únicamente a ese clip de voz concreto.
    //   · Paso 2 (Música / Clips que ceden): cada clip que cede suaviza su
    //     propia envolvente con su `duckAttackMs` y `duckReleaseMs` frente al
    //     RMS de su fuente (`sidechainSourceId` o la mezcla general de voz).
    std::vector<float>& voiceBuf = voiceScratch_;
    voiceBuf.assign(numFrames * 2, 0.f);
    clipRms_.clear();
    const bool anyAudioMarked = anyExplicitDuckedAudio(tl);

    auto mixVoiceFromTracks = [&](const std::vector<std::unique_ptr<Track>>& tracks, bool isAudio) {
        for (const auto& t : tracks) {
            if (t->muted || t->type() == TrackType::Effects || t->type() == TrackType::Text) continue;
            for (const auto& c : t->clips_) {
                if (isClipDucked(*t, isAudio, *c, anyAudioMarked)) continue;
                if (!renderClipBlock(*c, clipScratch_, numFrames, atUs, outSampleRate)) continue;
                clipRms_[c->id] = blockRms(clipScratch_);
                for (size_t i = 0; i < clipScratch_.size(); ++i) voiceBuf[i] += clipScratch_[i];
            }
        }
    };
    mixVoiceFromTracks(tl.videoTracks(), false);
    mixVoiceFromTracks(tl.audioTracks(), true);

    const float voiceRms = blockRms(voiceBuf);
    const float dtMs = (float)numFrames / (float)outSampleRate * 1000.f;
    out = voiceBuf;

    uint32_t trackSlot = 0;
    auto mixMusicFromTracks = [&](const std::vector<std::unique_ptr<Track>>& tracks, bool isAudio) {
        for (const auto& t : tracks) {
            const uint32_t curTrack = trackSlot++;
            if (t->muted || t->type() == TrackType::Effects || t->type() == TrackType::Text) continue;
            uint32_t clipIdx = 0;
            for (const auto& c : t->clips_) {
                const uint32_t curClip = clipIdx++;
                if (!isClipDucked(*t, isAudio, *c, anyAudioMarked)) continue;
                const bool hasSignal = renderClipBlock(*c, clipScratch_, numFrames, atUs, outSampleRate);
                float triggerRms = voiceRms;
                if (c->sidechainSourceId != 0) {
                    auto it = clipRms_.find(c->sidechainSourceId);
                    triggerRms = (it != clipRms_.end()) ? it->second : 0.f;
                }
                const float voiceActivity = std::clamp(triggerRms * 6.f, 0.f, 1.f);
                const float duckGainTarget = 1.f - duckingAmount() * voiceActivity;

                const TimeUs paramT = std::max(atUs, c->start);
                const float attackMs  = std::clamp(c->duckAttackMs.evaluate(paramT), 1.f, 2000.f);
                const float releaseMs = std::clamp(c->duckReleaseMs.evaluate(paramT), 5.f, 5000.f);
                const uint64_t envKey = (uint64_t(curTrack) << 32) | (uint64_t(curClip) << 16) | uint32_t(c->id);
                auto [envIt, inserted] = clipDuckGain_.emplace(envKey, 1.f);
                float& gainSmoothed = envIt->second;
                const float tauMs = duckGainTarget < gainSmoothed ? attackMs : releaseMs;
                const float coeff = 1.f - std::exp(-dtMs / tauMs);
                gainSmoothed += (duckGainTarget - gainSmoothed) * coeff;

                if (hasSignal) {
                    for (size_t i = 0; i < clipScratch_.size(); ++i)
                        out[i] += clipScratch_[i] * gainSmoothed;
                }
            }
        }
    };
    mixMusicFromTracks(tl.videoTracks(), false);
    mixMusicFromTracks(tl.audioTracks(), true);

    for (size_t i = 0; i < out.size(); ++i)
        out[i] = std::clamp(softLimit(out[i]), -1.f, 1.f);
}

// ── la fábrica de decodificadores (la instala la plataforma) ─────────────
namespace {
AudioDecoderFactory g_decoderFactory;
} // namespace

void setAudioDecoderFactory(AudioDecoderFactory factory) { g_decoderFactory = std::move(factory); }
AudioDecoderFactory audioDecoderFactory() { return g_decoderFactory; }

} // namespace dcore
