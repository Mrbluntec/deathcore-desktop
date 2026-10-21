#pragma once
// ESCRITORIO · Interfaz del decodificador de audio (en el núcleo).
//
// El mezclador de audio (core/audio/audio_mixer.h) necesita DECODIFICAR audio,
// pero decodificar es cosa de la plataforma (FFmpeg en el escritorio,
// MediaCodec en Android). Aquí está solo el CONTRATO; la implementación real
// vive en platform/desktop/audio_decoder.h.
//
// Antes, el núcleo incluía directamente el decodificador de la plataforma
// (media/android/audio_decoder.h → platform/desktop/audio_decoder.h): el
// núcleo dependedía de la plataforma. Ahora la crea una fábrica que instala
// el lado del dibujo, igual que los efectos (core/timeline/effect_factory.h).
#include "../time/time.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace dcore {

class IAudioDecoder {
public:
    virtual ~IAudioDecoder() = default;

    // false si el archivo no abre o no tiene pista de audio (video mudo).
    virtual bool open(const char* path) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    // Reposiciona en `t` (µs de la FUENTE). Lo siguiente que entregue
    // decodeUpTo empieza exactamente ahí (se descarta lo anterior del paquete).
    virtual void seek(TimeUs t) = 0;

    virtual int64_t durationUs() const = 0;
    virtual int32_t sampleRate() const = 0;
    virtual int32_t channelCount() const = 0;

    // ACUMULA en `out` (PCM 16 bits intercalado, tasa y canales nativos)
    // todo lo decodificado que empieza antes de `targetUs`. false = fin.
    virtual bool decodeUpTo(TimeUs targetUs, std::vector<int16_t>& out) = 0;
};

// Crea decodificadores (lo instala el lado de la plataforma).
using AudioDecoderFactory = std::function<std::unique_ptr<IAudioDecoder>()>;
void setAudioDecoderFactory(AudioDecoderFactory factory);
AudioDecoderFactory audioDecoderFactory();

} // namespace dcore
