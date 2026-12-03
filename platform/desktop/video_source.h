// ESCRITORIO: lector de video sobre FFmpeg. Sustituye a media/android
// (MediaCodec) para la parte de imagen. Dado un instante de la fuente,
// entrega el fotograma visible en ese instante como RGBA.
//
// Decodifica con aceleración por hardware cuando el sistema la ofrece
// (VideoToolbox en macOS, D3D11 en Windows) y cae a software si no.
//
// El fotograma se entrega de dos formas:
//  · Nv12: los planos de luz y color tal como salen del decodificador (video
//    de 8 bits 4:2:0, que es casi todo). La conversión a RGB la hace la GPU.
//  · Rgba: ya convertido en CPU con libswscale. Es la vía lenta pero vale
//    para cualquier formato (10 bits, 4:2:2, tamaños impares...).
#pragma once
#include "../../core/time/time.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

namespace dcore::desktop {

struct VideoInfo {
    uint32_t width = 0, height = 0;   // tamaño codificado (sin aplicar rotación)
    int32_t sarNum = 1, sarDen = 1;   // relación de aspecto de píxel (sample_aspect_ratio)
    int32_t rotationDeg = 0;          // giro horario a aplicar al mostrar: 0/90/180/270

    uint32_t displayWidth() const {
        if (sarNum > 0 && sarDen > 0 && sarNum != sarDen)
            return std::max<uint32_t>(1u, uint32_t(std::lround(double(width) * double(sarNum) / double(sarDen))));
        return width;
    }
    uint32_t displayHeight() const { return height; }
    TimeUs durationUs = 0;
    double fps = 0;
    std::string codec;
    bool hardware = false;            // true si se está decodificando por hardware
    // Curva de transferencia: 1 = BT.709/sRGB · 16 = PQ (SMPTE ST 2084) ·
    // 18 = HLG (BT.2100). Con PQ o HLG hay que deshacer la curva antes de
    // mostrar el fotograma (si no, se ve lavado).
    int colorTrc = 1;
};

// Vista de un fotograma decodificado. Los punteros son válidos hasta la
// siguiente llamada a frameAt()/close().
struct VideoFrame {
    // Rgba: 4 bytes por píxel (8 bits). Rgba16: 8 bytes por píxel (16 bits
    // por canal): con él, una fuente de 10 bits no se recorta por el camino
    // (swscale no sabe convertir a float, pero sí a 16 bits ✓).
    enum class Layout { Rgba, Nv12, Rgba16 };
    Layout layout = Layout::Rgba;
    const uint8_t* plane0 = nullptr; int stride0 = 0; // RGBA, RGBAF o plano de luz (Y)
    const uint8_t* plane1 = nullptr; int stride1 = 0; // color intercalado UV (solo Nv12)
    int colorMatrix = 709;    // 601, 709 o 2020 (solo informa en Nv12; Rgba ya viene convertido)
    bool fullRange = false;   // rango completo 0-255 en vez del de video 16-235
};

class VideoSource {
public:
    VideoSource();
    ~VideoSource();
    VideoSource(const VideoSource&) = delete;
    VideoSource& operator=(const VideoSource&) = delete;

    bool open(const std::string& path, bool allowHardware, std::string* error);
    // false = entregar siempre Rgba (GPU sin conversión YCbCr, o pruebas). Por defecto true.
    void setYuvOutput(bool enabled);
    // Salida en 16 bits por canal: el espacio de trabajo con margen.
    void setWideOutput(bool enabled);
    bool wideOutput() const;
    // Antes de open(): decodificador por software de latencia mínima (hilos por
    // porciones, no por fotogramas): entrega el primer fotograma tras un salto
    // sin esperar a llenar la tubería. Para el arrastre del cabezal.
    void setLowDelay(bool enabled);
    void close();
    bool isOpen() const;
    const VideoInfo& info() const;

    enum class Result { Same, New, Error };
    // Fotograma visible en `pts` (microsegundos desde el inicio del archivo).
    //  New   → *rgba apunta a un fotograma distinto del anterior pedido
    //  Same  → el instante cae en el mismo fotograma que ya se entregó
    //  Error → no hay fotograma que entregar
    // No es seguro llamar desde dos hilos a la vez.
    Result frameAt(TimeUs pts, VideoFrame* out);

    // Igual, pero entrega a `sink` CADA fotograma que decodifica por el camino
    // (los intermedios desde el fotograma clave y el pedido), con su intervalo
    // [inicio, fin) en microsegundos de la fuente. Los planos solo valen dentro
    // de la llamada: hay que copiarlos. Lo usa la caché de escritorio, que así
    // aprovecha todo lo decodificado en vez de tirarlo.
    using FrameSink = std::function<void(const VideoFrame&, TimeUs startUs, TimeUs endUs)>;
    Result frameAt(TimeUs pts, VideoFrame* out, const FrameSink& sink);

    // Rápido para arrastrar el cabezal: salta al fotograma CLAVE anterior a
    // `pts` y entrega ése (uno solo decodificado), con su intervalo real. El
    // lector queda ahí: el pedido exacto siguiente avanza sin volver a saltar.
    Result keyframeAt(TimeUs pts, VideoFrame* out, const FrameSink& sink);

    // Fin del último fotograma decodificado, en µs de la fuente (-1 si aún no
    // hay). Sirve para elegir el lector que menos tiene que avanzar.
    TimeUs positionUs() const;
    TimeUs currentStartUs() const;   // inicio de ese fotograma (-1 si no hay)

    // Contadores para diagnóstico y pruebas.
    uint64_t decodedFrames() const;
    uint64_t seeks() const;

private:
    // Un pedido sin recuperación; frameAt/keyframeAt lo envuelven y, si el
    // decodificador de hardware falla (perfiles que VideoToolbox no admite:
    // H.264 4:2:2 o 10 bits de cámara, -12909), reabren por software y repiten.
    Result decodeAt(TimeUs pts, VideoFrame* out, const FrameSink& sink);
    Result decodeKeyframeAt(TimeUs pts, VideoFrame* out, const FrameSink& sink);
    bool fallbackToSoftware();
    struct Impl;
    Impl* d_;
};

} // namespace dcore::desktop
