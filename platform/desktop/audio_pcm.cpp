#include "audio_pcm.h"
#include "audio_decoder.h"
#include <algorithm>
#include <cstring>
#include <limits>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace dcore::desktop {

// La tasa de los modelos de voz (Vosk y compañía ✓): 16 kHz.
constexpr int kVoiceRate = 16000;

std::vector<int16_t> decodePcm16kMono(const std::string& path, std::string* error) {
    std::vector<int16_t> out;
    AudioDecoder dec;
    if (!dec.open(path.c_str())) {
        if (error) *error = "No se pudo abrir el archivo (o no tiene pista de audio).";
        return out;
    }
    const int32_t rate = dec.sampleRate() > 0 ? dec.sampleRate() : 48000;
    const int32_t channels = std::max(1, dec.channelCount());

    // El decodificador entrega el audio a la tasa y los canales de la fuente
    // ✓; aquí se mezcla a mono y se baja a 16 kHz (lo que espera el
    // reconocedor ✓).
    SwrContext* swr = nullptr;
    AVChannelLayout mono, entrada;
    av_channel_layout_default(&mono, 1);
    av_channel_layout_default(&entrada, channels);
    if (swr_alloc_set_opts2(&swr, &mono, AV_SAMPLE_FMT_S16, kVoiceRate,
                            &entrada, AV_SAMPLE_FMT_S16, rate, 0, nullptr) < 0 || swr_init(swr) < 0) {
        if (swr) swr_free(&swr);
        if (error) *error = "No se pudo preparar la conversión del audio.";
        return out;
    }
    std::vector<int16_t> nativo;
    int64_t muestrasTotales = 0;      // las muestras de la fuente ✓
    const int64_t fin = dec.durationUs() > 0 ? dec.durationUs() : 0;
    // El decodificador entrega el audio ANTES del plazo pedido y avisa con
    // false cuando se acabó ✓: las muestras del último tramo también valen ✓
    // (el bucle las procesa igual ✓).
    for (;;) {
        const bool mas = dec.decodeUpTo(fin > 0 ? fin : (std::numeric_limits<int64_t>::max)() / 2, nativo);
        if (!nativo.empty()) {
            const int muestras = int(nativo.size() / size_t(channels));
            muestrasTotales += muestras;
            const uint8_t* in = reinterpret_cast<const uint8_t*>(nativo.data());
            const int inBytes = int(nativo.size() * sizeof(int16_t));
            const int outCap = int(av_rescale_rnd(muestras, kVoiceRate, rate, AV_ROUND_UP)) + 64;
            std::vector<int16_t> buf(size_t(outCap), 0);   // con el valor: sin la declaración más confusa ✗
            // El remuestreador puede guardar muestras en su búfer (el retraso
            // del filtro ✓): se vacía hasta que devuelva 0 ✓.
            int hechos = 0;
            for (;;) {
                const int quedan = outCap - hechos;
                if (quedan <= 0) break;
                uint8_t* dst = reinterpret_cast<uint8_t*>(buf.data()) + size_t(hechos) * sizeof(int16_t);
                const int n = swr_convert(swr, &dst, quedan, &in, inBytes);
                if (n <= 0) break;
                hechos += n;
            }
            if (hechos > 0) out.insert(out.end(), buf.begin(), buf.begin() + hechos);
            nativo.clear();
        }
        if (!mas) break;
        if (fin <= 0) break;   // sin duración conocida: un tramo y ya
    }
    swr_free(&swr);
    // El remuestreador deja la COLA de su filtro (unas muestras de más ✓):
    // se recorta al tamaño que corresponde a la duración real ✓.
    const int64_t esperado = muestrasTotales * kVoiceRate / std::max(1, rate);
    if (esperado > 0 && int64_t(out.size()) > esperado) out.resize(size_t(esperado));
    if (out.empty() && error) *error = "El archivo no tiene audio.";
    return out;
}

} // namespace dcore::desktop
