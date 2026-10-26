#include "audio_mixer.h"
#include <algorithm>
#include <cmath>

namespace dcore {

namespace {
// Umbral de "cerca del playhead" para decidir qué decoders siguen vivos —
// mismo orden de magnitud que kSeekWindowUs en Engine para HwDecoder.
constexpr TimeUs kAudioKeepAliveWindowUs = 3'000'000;
// ¿Hay alguna pista de audio marcada como "cede" (Track::ducked)? Si no, el
// ducking funciona como antes: toda pista de audio es música y el audio de
// los videos es la voz.
bool anyDuckedAudio(const Timeline& tl) {
    for (const auto& t : tl.audioTracks()) if (t->ducked) return true;
    return false;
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

void AudioMixer::mixTrack(const Track& track, std::vector<float>& out, size_t numFrames,
                           TimeUs atUs, int32_t outSampleRate) {
    if (track.muted) return;
    if (track.type() == TrackType::Effects || track.type() == TrackType::Text) return;

    const TimeUs blockDurUs = (TimeUs)((double)numFrames * 1'000'000.0 / outSampleRate);
    const TimeUs endUs = atUs + blockDurUs;

    for (auto& c : track.clips_) {
        if (c->muted) continue;
        if (c->end() <= atUs || c->start >= endUs) continue; // no toca este bloque

        ActiveDecoder* ad = getOrCreateDecoder(*c);
        if (!ad) continue; // sin pista de audio (video mudo) o fuente no disponible
        if (!ad->ready.load(std::memory_order_acquire)) continue; // decoder abriendo aún — silencio temporal, no bloquear el hilo de audio
        if (ad->openFailed.load(std::memory_order_relaxed)) continue; // abrió pero sin pista de audio real / error

        double speed = c->timeMap.speedAt(std::max(atUs, c->start));
        // `speed` alimenta la corrección automática de pitch más abajo (ver
        // aplicación de applyPitchShift tras el EQ/gate/reverb): cuando el
        // clip corre más rápido/lento que 1x, el resample de velocidad ya
        // sube/baja el tono como efecto secundario ("ardilla"); se compensa
        // con semitonos = -12*log2(speed) para que el tono quede como el
        // original, tipo "mantener tono" de un editor de escritorio. No hay
        // ningún flag de "preservar pitch" en Clip/TimeMap en este
        // codebase (se buscó en clip.h y time_map.h) así que esto se aplica
        // siempre que speed != 1, que es el comportamiento por defecto
        // esperado.

        float vol = c->volume.evaluate(std::max(atUs, c->start));

        // Fades de audio en los bordes del clip (port de MogaFilmora, ver
        // Clip::audioFadeInMs/OutMs en clip.h), curva de potencia constante
        // (equal-power: gain = sin(t * PI/2), t = progreso 0..1 del fade) en
        // vez de lineal — estándar en editores de audio/video porque una
        // rampa lineal sobre amplitud suena más fuerte en el medio del fade
        // de lo esperado (la potencia percibida no es lineal con la
        // amplitud). Mismo rango de entrada/duración que antes, solo cambia
        // la forma de la curva. Se multiplica sobre `vol` ANTES del chequeo
        // de silencio de abajo, para que un clip con fade-in desde 0 no se
        // salte el arranque del decoder cuando aún vale ~0. Granularidad de
        // bloque (~21ms): inaudible como escalera en fades >= 100ms.
        {
            TimeUs relStartUs = std::max(atUs, c->start) - c->start;
            TimeUs untilEndUs = c->end() - std::max(atUs, c->start);
            float fadeInMs = c->audioFadeInMs.evaluate(atUs);
            float fadeOutMs = c->audioFadeOutMs.evaluate(atUs);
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
        if (vol <= 0.0001f) continue;

        // Ventana de la FUENTE que corresponde a este bloque de timeline.
        TimeUs localStart = std::max(atUs, c->start) - c->start;
        TimeUs srcStartUs = c->in + c->timeMap.toSource(localStart);
        TimeUs localEnd = std::min(endUs, c->end()) - c->start;
        TimeUs srcEndUs = c->in + c->timeMap.toSource(localEnd);

        // Reseek si el decoder no está posicionado donde este bloque necesita
        // (salto de playhead, primera vez, o drift acumulado > 200ms).
        if (ad->lastReadSrcUs < 0 || std::llabs(ad->lastReadSrcUs - srcStartUs) > 200'000) {
            ad->decoder->seek(srcStartUs);
            // El pendingPcm que traíamos ya no es contiguo con lo que viene
            // después de un seek (salto de playhead) — descartarlo, si no
            // se pegaría audio de un punto del archivo con audio de otro.
            ad->pendingPcm.clear();
        }

        // BUGFIX #2 (crackling): antes, el excedente decodificado de más
        // que sobraba tras recortar a `expectedFrames` (ver bugfix de pitch
        // abajo) se tiraba directamente. Pero ese excedente NUNCA vuelve:
        // decodeUpTo() no puede "rebobinar" el decoder AAC a mitad de un
        // frame de códec, así que perderlo es perder señal real -> hueco en
        // el PCM en cada borde de bloque (~cada 20ms) = crackle. Fix:
        // arrancamos el buffer de este bloque con el `pendingPcm` que dejó
        // el bloque anterior (la señal contigua que le sobró), y al final
        // guardamos el nuevo excedente para el próximo bloque en vez de
        // descartarlo.
        std::vector<int16_t> pcm = std::move(ad->pendingPcm);
        ad->pendingPcm.clear();
        ad->decoder->decodeUpTo(srcEndUs, pcm);
        ad->lastReadSrcUs = srcEndUs;
        if (pcm.empty()) continue;

        int32_t srcRate = ad->decoder->sampleRate();
        int32_t srcCh = std::max(1, ad->decoder->channelCount());
        size_t srcFrames = pcm.size() / srcCh;
        if (srcFrames == 0) continue;

        // BUGFIX (chipmunk de pitch en el preview en vivo): decodeUpTo()
        // acumula el buffer de salida COMPLETO del codec antes de revisar si
        // ya alcanzó `srcEndUs` (ver audio_decoder.cpp), así que casi siempre
        // entrega un poco MÁS de audio del que corresponde a esta ventana de
        // tiempo (típicamente un frame AAC entero de más, ~21-23ms, contra
        // una ventana pedida de ~20ms). Como el ratio de resample de abajo es
        // srcFrames/numFrames, ese excedente se estira igual dentro del mismo
        // bloque de `numFrames` (que SIEMPRE dura outSampleRate-real-time fijo
        // en AudioTrack), comprimiendo más audio real en el mismo tiempo de
        // salida => sube el pitch en cada bloque. El reseek por drift
        // (>200ms) evita que esto acumule y se note como aceleración de
        // tempo/duración total, pero el pitch queda audiblemente alto todo
        // el tiempo — exactamente el síntoma reportado ("ardilla, no
        // acelerado"). Fix: recortar el bloque decodificado a los frames que
        // realmente caen dentro de [srcStartUs, srcEndUs) según srcRate,
        // antes de calcular el ratio de resample — y (bugfix #2 de arriba)
        // guardar el excedente recortado en `pendingPcm` en vez de tirarlo,
        // para que el próximo bloque lo use como inicio de su propio PCM y
        // la señal quede continua sin huecos.
        TimeUs windowUs = srcEndUs - srcStartUs;
        if (windowUs > 0) {
            size_t expectedFrames = (size_t)(((double)windowUs * srcRate) / 1'000'000.0 + 0.5);
            if (expectedFrames > 0 && expectedFrames < srcFrames) {
                ad->pendingPcm.assign(
                    pcm.begin() + (ptrdiff_t)(expectedFrames * srcCh), pcm.end());
                srcFrames = expectedFrames;
            }
        }

        // Fase W: el bloque de este clip se arma en un buffer TEMPORAL
        // propio (no directo en `out`) para poder aplicarle EQ/gate/reverb
        // (que necesitan procesar la señal completa de ESTE clip, no la
        // mezcla ya sumada de todos) antes de acumularlo en la salida.
        // Scratch miembro reutilizado: zero-alloc en el hilo real-time.
        std::vector<float>& clipBlock = clipScratch_;
        clipBlock.assign(numFrames * 2, 0.f);

        // Resample lineal simple (source frames -> numFrames de salida
        // estéreo) + downmix/upmix de canales por duplicación/promedio. No
        // es sinc-quality, pero es correcto para preview/mezcla en vivo.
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

        // EQ/gate/reverb operan sobre el bloque YA resampleado a
        // outSampleRate (no sobre srcRate) — sus coeficientes están
        // calculados en función de outSampleRate acá abajo.
        TimeUs paramT = std::max(atUs, c->start);
        applyClipAudioFx(
            clipBlock, ad->fx, outSampleRate,
            c->eqLowDb.evaluate(paramT), c->eqMidDb.evaluate(paramT), c->eqHighDb.evaluate(paramT),
            c->noiseGateEnabled, c->noiseGateAmount.evaluate(paramT),
            c->reverbEnabled, c->reverbRoomSize.evaluate(paramT), c->reverbWetDry.evaluate(paramT)
        );
        // Pitch (c->pitchSemitones) + corrección automática de velocidad (ver
        // nota junto a `speed` arriba): se suman ambos corrimientos en
        // semitonos y se aplican en una sola pasada del shifter granular
        // (audio_fx.h) sobre el bloque YA resampleado a outSampleRate.
        float manualSemitones = c->pitchSemitones.evaluate(paramT);
        float speedSemitones = 0.f;
        // speed > 0 excluye reproducción en reversa (TimeMap documenta que
        // no tiene inversa única ahí) — log2 de negativo/cero no tiene
        // sentido, así que en ese caso no se aplica corrección alguna.
        if (speed > 0.0 && std::fabs(speed - 1.0) > 1e-6) {
            speedSemitones = (float)(-12.0 * std::log2(speed));
        }
        // Tope de seguridad: 2 octavas en cualquier dirección. Nada en la UI
        // pide más que esto y protege al shifter granular de rates extremos
        // (velocidades de reproducción muy bajas/altas producirían, si no,
        // un corrimiento de compensación desproporcionado).
        float totalSemitones = std::clamp(manualSemitones + speedSemitones, -24.f, 24.f);
        applyPitchShift(clipBlock, ad->fx.pitch, outSampleRate, totalSemitones);

        for (size_t i = 0; i < clipBlock.size(); ++i) out[i] += clipBlock[i] * vol;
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

    // Fase W (Ducking): se necesita la "voz" por separado de la "música" para
    // poder atenuar la segunda según la actividad de la primera EN ESTE MISMO
    // BLOQUE — sidechain simplificado sin lookahead.
    //   · la VOZ es el audio de los tracks de video (el de la locución del
    //     material) y el de las pistas de audio que NO están marcadas como
    //     "ceden" (Track::ducked): quien habla manda.
    //   · la MÚSICA son las pistas marcadas como "ceden": bajan cuando hay
    //     voz. Sin marcar ninguna, el comportamiento es el de siempre (la
    //     música importada, que son las pistas de audio, cede).
    std::vector<float>& voiceBuf = voiceScratch_;
    std::vector<float>& musicBuf = musicScratch_;
    voiceBuf.assign(numFrames * 2, 0.f);
    musicBuf.assign(numFrames * 2, 0.f);
    for (auto& t : tl.videoTracks()) {
        // Un video también puede ser "música" (un clip con música de fondo
        // marcado): entonces su audio cede en vez de ser la voz.
        if (t->ducked) mixTrack(*t, musicBuf, numFrames, atUs, outSampleRate);
        else mixTrack(*t, voiceBuf, numFrames, atUs, outSampleRate);
    }
    for (auto& t : tl.audioTracks()) {
        // Una pista de audio marcada como "cede" es música; si no hay ninguna
        // marcada, las de audio cuentan como música (comportamiento previo).
        const bool marked = t->ducked;
        const bool anyMarked = anyDuckedAudio(tl);
        if (marked || !anyMarked) mixTrack(*t, musicBuf, numFrames, atUs, outSampleRate);
        else mixTrack(*t, voiceBuf, numFrames, atUs, outSampleRate);
    }

    double sumSq = 0.0;
    for (float s : voiceBuf) sumSq += double(s) * s;
    float rms = float(std::sqrt(sumSq / std::max<size_t>(1, voiceBuf.size())));
    // *6: sensibilidad heurística simple (RMS de voz "normal" suele rondar
    // 0.05-0.2 en esta escala) — sin poder afinar de oído en este entorno,
    // se documenta como aproximación razonable, no una constante medida.
    // Se deja como está: el problema reportado es la falta de suavizado
    // temporal de la ganancia resultante, no esta detección.
    float voiceActivity = std::clamp(rms * 6.f, 0.f, 1.f);
    float duckGainTarget = 1.f - duckingAmount() * voiceActivity;

    // Suavizado attack/release (envelope follower de dos tasas, patrón
    // estándar de compresor/ducker): antes la ganancia de ducking se
    // aplicaba de golpe bloque a bloque (~20ms), lo que se oye como un
    // "bombeo"/artefacto audible en cada transición de actividad de voz.
    // Ahora se interpola con un filtro de primer orden hacia el target,
    // con una constante de tiempo distinta para bajar rápido el volumen de
    // música cuando entra voz (attack, ~12ms) y subirlo de vuelta más
    // despacio cuando la voz cesa (release, ~400ms). El coeficiente se
    // calcula a partir de la duración real de este bloque (dt), no de un
    // valor fijo, para no depender de que numFrames sea siempre ~20ms.
    constexpr float kDuckAttackMs = 12.f;
    constexpr float kDuckReleaseMs = 400.f;
    float dtMs = (float)numFrames / (float)outSampleRate * 1000.f;
    float tauMs = duckGainTarget < duckGainSmoothed_ ? kDuckAttackMs : kDuckReleaseMs;
    float coeff = 1.f - std::exp(-dtMs / tauMs);
    duckGainSmoothed_ += (duckGainTarget - duckGainSmoothed_) * coeff;

    for (size_t i = 0; i < out.size(); ++i)
        out[i] = std::clamp(softLimit(voiceBuf[i] + musicBuf[i] * duckGainSmoothed_), -1.f, 1.f);
}

// ── la fábrica de decodificadores (la instala la plataforma) ─────────────
namespace {
AudioDecoderFactory g_decoderFactory;
} // namespace

void setAudioDecoderFactory(AudioDecoderFactory factory) { g_decoderFactory = std::move(factory); }
AudioDecoderFactory audioDecoderFactory() { return g_decoderFactory; }

} // namespace dcore
