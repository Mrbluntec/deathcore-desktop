#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// AudioMixer — recorre TODOS los tracks del Timeline (video Y audio: un clip
// de video con pista de audio embebida suena igual que un clip importado a
// un track de tipo Audio, el mezclador no distingue) y suma sus
// contribuciones activas en un instante dado, ponderadas por volumen,
// saltando lo silenciado (Track::muted o Clip::muted).
//
// Diseño explícitamente simple para esta primera pasada:
//   - Solo clips a velocidad normal (TimeMap sin speed != 1) se resamplean
//     correctamente; los acelerados/ralentizados se mezclan a su pitch
//     original (no hay time-stretch de audio todavía — es una pieza aparte,
//     ver ROADMAP.md, ya lo advertía el diseño original antes de esta sesión).
//   - Todo se resamplea a una tasa de salida común (linear resample, no
//     sinc) — suficiente para preview/mezcla en vivo, no para un exportador
//     de calidad de estudio.
//   - Un AudioDecoder por CLIP (no por fuente): dos clips del mismo archivo
//     en dos posiciones del timeline decodifican independiente, igual que
//     hace CodecManager con HwDecoder para timelines con el mismo source en
//     varios clips.
// ─────────────────────────────────────────────────────────────────────────────
#include "../timeline/timeline.h"
#include "audio_decoder_iface.h"
#include "audio_fx.h"
#include <utility>
#include <unordered_map>
#include <memory>
#include <string>
#include <vector>
#include <functional>
#include <mutex>
#include <atomic>
#include <thread>

namespace dcore {

class AudioMixer {
public:
    // path lookup: el mixer necesita el path real de cada SourceId para abrir
    // su propio AudioDecoder — se lo inyecta el caller (Engine ya tiene ese
    // mapeo dentro de CodecManager, pero CodecManager es dueño de decoders de
    // VIDEO con su propio LRU; el mixer usa su propio pool de AudioDecoder
    // independiente para no competir por los mismos kMaxDecoders slots de
    // video, que son el recurso más escaso).
    using PathLookup = std::function<std::string(SourceId)>;
    void setPathLookup(PathLookup fn) { pathLookup_ = std::move(fn); }

    // ESCRITORIO (exportar): abrir cada decodificador en el mismo hilo, antes
    // de mezclar su primer bloque. En vivo se abre aparte para no cortar el
    // audio; exportando se puede esperar, y así el principio de cada clip no
    // sale en silencio.
    void setSynchronousOpen(bool v) { syncOpen_ = v; }

    // Debe llamarse antes de cada renderInto() (o una vez por bloque de audio
    // real-time): cierra los AudioDecoder de clips que ya no están activos
    // cerca de `currentTimeUs`, para no acumular decoders indefinidamente en
    // una sesión larga.
    void updateActiveClips(const Timeline& tl, TimeUs currentTimeUs);

    // Mezcla `numFrames` (muestras POR CANAL) en `out` (PCM float 32-bit,
    // estéreo intercalado, ya normalizado -1..1 — float en vez de int16 para
    // sumar sin overflow/clipping intermedio antes de la conversión final que
    // haga el consumidor real, AAudio o el exportador). `atUs` es el instante
    // del timeline donde arranca este bloque.
    void renderInto(const Timeline& tl, std::vector<float>& out, size_t numFrames,
                     TimeUs atUs, int32_t outSampleRate);

    // Fase W ("Detección de beats"... no, esto es Ducking automático de
    // AudioVolumeSheet.kt): al activarlo, el audio de las pistas de tipo
    // Audio (música importada) se atenúa automáticamente cuando hay
    // actividad de voz en las pistas de VIDEO (audio embebido) en el mismo
    // bloque — compresor sidechain simplificado (energía RMS del bloque de
    // voz, sin lookahead ni attack/release separados: es del tamaño de un
    // bloque de render, ~lo que ya usa el resto del audio en vivo).
    // FIX: atomics — antes se escribía desde el hilo UI mientras el hilo
    // de audio real-time los leía (data race, UB).
    void setDucking(bool enabled, float amount) {
        duckingEnabled_.store(enabled, std::memory_order_relaxed);
        duckingAmount_.store(amount, std::memory_order_relaxed);
    }

private:
    struct ActiveDecoder {
        std::unique_ptr<IAudioDecoder> decoder;
        // FIX (robustez de audio con overlays simultáneos, ver
        // getOrCreateDecoder en el .cpp): decoder->open() es una llamada
        // potencialmente lenta (MediaCodec real) que ahora corre en un
        // hilo aparte en vez de bloquear el hilo de audio en vivo. `ready`
        // se pone en true (release) cuando esa apertura terminó (éxito o
        // fallo); mixTrack() la lee (acquire) y salta la contribución del
        // clip mientras siga en false, en vez de esperar. `openFailed`
        // distingue "todavía abriendo" de "abrió y no había pista de
        // audio real" para no reintentar por siempre.
        std::atomic<bool> ready{false};
        std::atomic<bool> openFailed{false};
        TimeUs lastReadSrcUs = -1; // -1 = nunca leído, forzar seek en el próximo uso
        ClipAudioFxState fx;       // EQ/gate/reverb — estado persistente por-clip, ver audio_fx.h
        // BUGFIX (crackling tras el fix de pitch): decodeUpTo() entrega
        // buffers de códec más largos que la ventana de bloque pedida, y el
        // recorte a `expectedFrames` en mixTrack() antes de este fix
        // simplemente TIRABA el excedente — pero ese excedente nunca vuelve:
        // el decoder ya avanzó su posición interna secuencial más allá de
        // esos samples, así que se perdían para siempre. Resultado: un
        // huequito real en la señal PCM en cada borde de bloque (~cada
        // 20ms) => se oye como crackle/distorsión. Fix: en vez de tirar el
        // excedente, se guarda acá y se antepone al PCM decodificado del
        // siguiente bloque, preservando continuidad exacta de la señal.
        std::vector<int16_t> pendingPcm;
        std::vector<int16_t> pcm;          // búfer de trabajo, reutilizado entre bloques
    };
    bool duckingEnabled() const { return duckingEnabled_.load(std::memory_order_relaxed); }
    float duckingAmount() const { return duckingAmount_.load(std::memory_order_relaxed); }

    std::atomic<bool> duckingEnabled_{false};
    std::atomic<float> duckingAmount_{0.6f};

    // clip->id -> decoder dedicado a ese clip (ver nota de diseño arriba).
    // shared_ptr (no por valor): getOrCreateDecoder() abre el decoder real
    // en un hilo aparte (ver .cpp) — si updateActiveClips() expulsa el clip
    // del mapa mientras esa apertura sigue en vuelo, el shared_ptr que el
    // hilo capturó mantiene el objeto vivo hasta que termine, en vez de un
    // use-after-free sobre un valor ya destruido.
    std::unordered_map<ClipId, std::shared_ptr<ActiveDecoder>> decoders_;
    PathLookup pathLookup_;
    bool syncOpen_ = false;
    // Protege decoders_ + pathLookup_: el hilo de audio en vivo (preview) y el
    // thread de export pueden invocar renderInto()/updateActiveClips()
    // concurrentemente. El export lo sostiene durante todo el mix (bloqueo
    // offline aceptable); el audio callback solo microsegundos por bloque.
    std::mutex mixMtx_;

    ActiveDecoder* getOrCreateDecoder(const Clip& clip);
    // Decodifica y procesa (fades, EQ, gate, reverb, pitch, volumen) un solo
    // clip activo en `clipOut` (tamaño numFrames * 2). Devuelve true si el clip
    // aportó señal en la ventana [atUs, atUs + numFrames/outSampleRate).
    bool renderClipBlock(const Clip& clip, std::vector<float>& clipOut, size_t numFrames,
                         TimeUs atUs, int32_t outSampleRate);
    // Mezcla las contribuciones de un solo Track (Video o Audio) en `out`.
    void mixTrack(const Track& track, std::vector<float>& out, size_t numFrames,
                   TimeUs atUs, int32_t outSampleRate);

    // Scratch buffers reutilizados (protegidos por mixMtx_, que cubre todo
    // renderInto): el hilo de audio real-time no debe alocar por bloque —
    // cada allocación puede provocar page faults/lock de arena y glitches.
    std::vector<float> clipScratch_;      // bloque estéreo por clip (mixTrack)
    std::vector<float> voiceScratch_;     // ducking: voz
    std::vector<float> musicScratch_;     // ducking: música
    std::unordered_map<ClipId, float> clipDuckGain_;   // envolvente attack/release por clip (se poda en updateActiveClips)
    std::vector<ClipId> aliveScratch_;                   // ids vivos (updateActiveClips), reutilizado
    // RMS de cada clip activo en el bloque actual. Vector plano (no un mapa):
    // clear() conserva la capacidad, así que tras el primer bloque no se
    // reserva nada en el hilo de audio; con ≤ kMaxAudioDecoders entradas, la
    // búsqueda lineal es más rápida que un hash.
    std::vector<std::pair<ClipId, float>> clipRms_;
};

} // namespace dcore
