// ESCRITORIO: decodificador de audio a PCM sobre FFmpeg. Misma interfaz que
// el de Android (media/android/audio_decoder.h, AMediaCodec), para que el
// mezclador del núcleo (core/audio/audio_mixer) funcione sin cambios.
#pragma once
#include "../../core/time/time.h"
#include "../../core/audio/audio_decoder_iface.h"
#include <cstdint>
#include <string>
#include <vector>

struct AVFormatContext; struct AVCodecContext; struct AVFrame; struct AVPacket; struct SwrContext;

namespace dcore {

class AudioDecoder : public IAudioDecoder {
public:
    AudioDecoder() = default;
    ~AudioDecoder() { close(); }
    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    // false si el archivo no abre o no tiene pista de audio (video mudo).
    bool open(const char* path) override;
    void close() override;
    bool isOpen() const override { return dec_ != nullptr; }

    // Reposiciona en `t` (µs de la FUENTE). Lo siguiente que entregue
    // decodeUpTo empieza exactamente ahí (se descarta lo anterior del paquete).
    void seek(TimeUs t) override;

    int64_t durationUs() const override { return durationUs_; }
    int32_t sampleRate() const override { return sampleRate_; }
    int32_t channelCount() const override { return channels_; }

    // ACUMULA en `out` (PCM 16 bits intercalado, tasa y canales nativos)
    // todo lo decodificado que empieza antes de `targetUs`. false = fin.
    bool decodeUpTo(TimeUs targetUs, std::vector<int16_t>& out) override;

private:
    int receive();                       // 0 = hay fotograma en frame_; <0 fin/error
    void appendFrame(std::vector<int16_t>& out);

    AVFormatContext* fmt_ = nullptr;
    AVCodecContext* dec_ = nullptr;
    AVFrame* frame_ = nullptr;
    AVPacket* pkt_ = nullptr;
    SwrContext* swr_ = nullptr;
    int stream_ = -1;
    int32_t sampleRate_ = 48000, channels_ = 2;
    int64_t durationUs_ = 0;
    bool held_ = false;                  // frame_ ya decodificado, aún sin entregar
    bool draining_ = false, eof_ = false;
    TimeUs skipUntilUs_ = -1;            // tras seek: descartar muestras anteriores
    std::vector<int16_t> conv_;
};

// Instala la fábrica que usa el mezclador del núcleo (ver
// core/audio/audio_decoder_iface.h): el núcleo no sabe decodificar.
void installAudioDecoderFactory();

} // namespace dcore
