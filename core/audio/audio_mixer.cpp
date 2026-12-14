#include "audio_mixer.h"
#include "channels.h"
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
// Tope de decodificadores de audio abiertos a la vez. decoders_ solo se poda
// por cercanía al cabezal (updateActiveClips, ventana de 3 s): un proyecto con
// muchas pistas de audio solapadas podría abrir decodificadores sin límite.
// En Android eso agota el pool de AMediaCodec (compartido con el vídeo); en
// escritorio, memoria e hilos de FFmpeg. Mismo orden que el tope de vídeo.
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
    std::vector<ClipId>& alive = aliveScratch_;   // reutilizado: sin asignar por bloque
    alive.clear();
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
    // La envolvente de ducking de un clip que ya no suena se descarta con su
    // decodificador: sin esto el mapa crecía con cada clip tocado en la sesión.
    for (auto it = clipDuckGain_.begin(); it != clipDuckGain_.end(); ) {
        if (!std::binary_search(alive.begin(), alive.end(), it->first))
            it = clipDuckGain_.erase(it);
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
    // Pasado el tope, el clip que no entra aporta silencio (como un clip sin
    // pista de audio) en vez de competir por recursos con el vídeo.
    if (decoders_.size() >= kMaxAudioDecoders) return nullptr;

    // Esta función corre en el HILO DE AUDIO EN VIVO, y open() puede tardar
    // (en Android, MediaCodec bajo presión tardaba segundos; en escritorio,
    // un archivo en red o en un disco dormido): abrir aquí bloquearía el hilo
    // y cortaría el sonido. Por eso se abre en un hilo aparte y mixTrack()
    // salta este clip (silencio momentáneo) hasta que `ready` sea true. El
    // shared_ptr mantiene vivo el objeto para ese hilo aunque
    // updateActiveClips() ya haya expulsado el clip del mapa.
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

    // Dos búferes que se turnan y conservan su capacidad: pasado el primer
    // bloque, el hilo de audio no reserva ni libera memoria.
    std::vector<int16_t>& pcm = ad->pcm;
    pcm.swap(ad->pendingPcm);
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
    // Pliegue a estéreo según la disposición de la fuente (BS.775 para 5.1 y
    // 7.1; ver core/audio/channels.h). Antes se tomaban los canales 0 y 1 de
    // cualquier fuente: un 5.1 perdía el central (los diálogos), el LFE y
    // los envolventes.
    const StereoFold fold = stereoFold(srcCh);
    const int foldCh = fold.channels;   // ≤ kMaxFoldChannels (los de más se ignoran)
    double ratio = (double)srcFrames / (double)numFrames;
    float a[kMaxFoldChannels], b[kMaxFoldChannels];
    for (size_t i = 0; i < numFrames; ++i) {
        double srcPos = i * ratio;
        size_t i0 = (size_t)srcPos;
        size_t i1 = std::min(i0 + 1, srcFrames - 1);
        float frac = (float)(srcPos - (double)i0);
        for (int ch = 0; ch < foldCh; ++ch) {
            a[ch] = pcm[i0 * size_t(srcCh) + size_t(ch)] / 32768.f;
            b[ch] = pcm[i1 * size_t(srcCh) + size_t(ch)] / 32768.f;
        }
        float l0, r0, l1, r1;
        foldSample(fold, a, l0, r0);
        foldSample(fold, b, l1, r1);
        clipBlock[i * 2 + 0] = l0 + (l1 - l0) * frac;
        clipBlock[i * 2 + 1] = r0 + (r1 - r0) * frac;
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
    if (track.type() == TrackType::Camera) return;   // fase B1: una cámara no suena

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
            if (t->muted || t->type() == TrackType::Effects || t->type() == TrackType::Text ||
                t->type() == TrackType::Camera) continue;   // fase B1: una cámara no suena
            for (const auto& c : t->clips_) {
                if (isClipDucked(*t, isAudio, *c, anyAudioMarked)) continue;
                if (!renderClipBlock(*c, clipScratch_, numFrames, atUs, outSampleRate)) continue;
                clipRms_.emplace_back(c->id, blockRms(clipScratch_));
                for (size_t i = 0; i < clipScratch_.size(); ++i) voiceBuf[i] += clipScratch_[i];
            }
        }
    };
    mixVoiceFromTracks(tl.videoTracks(), false);
    mixVoiceFromTracks(tl.audioTracks(), true);

    const float voiceRms = blockRms(voiceBuf);
    const float dtMs = (float)numFrames / (float)outSampleRate * 1000.f;
    out = voiceBuf;

    auto mixMusicFromTracks = [&](const std::vector<std::unique_ptr<Track>>& tracks, bool isAudio) {
        for (const auto& t : tracks) {
            if (t->muted || t->type() == TrackType::Effects || t->type() == TrackType::Text ||
                t->type() == TrackType::Camera) continue;   // fase B1: una cámara no suena
            for (const auto& c : t->clips_) {
                if (!isClipDucked(*t, isAudio, *c, anyAudioMarked)) continue;
                const bool hasSignal = renderClipBlock(*c, clipScratch_, numFrames, atUs, outSampleRate);
                float triggerRms = voiceRms;
                if (c->sidechainSourceId != 0) {
                    triggerRms = 0.f;
                    for (const auto& [id, rms] : clipRms_)
                        if (id == c->sidechainSourceId) { triggerRms = rms; break; }
                }
                const float voiceActivity = std::clamp(triggerRms * 6.f, 0.f, 1.f);
                const float duckGainTarget = 1.f - duckingAmount() * voiceActivity;

                const TimeUs paramT = std::max(atUs, c->start);
                const float attackMs  = std::clamp(c->duckAttackMs.evaluate(paramT), 1.f, 2000.f);
                const float releaseMs = std::clamp(c->duckReleaseMs.evaluate(paramT), 5.f, 5000.f);
                // La envolvente es del CLIP (su id es único en la línea de
                // tiempo), no de su posición: insertar o reordenar clips no
                // debe pasarle el estado de uno a otro.
                auto [envIt, inserted] = clipDuckGain_.emplace(c->id, 1.f);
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
