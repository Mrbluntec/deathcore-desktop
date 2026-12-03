#include "video_source.h"
#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "DeathCore", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DeathCore", __VA_ARGS__)

namespace dcore::desktop {

namespace {
std::string avError(int code) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(code, buf, sizeof(buf));
    return buf;
}
// Salto hacia delante a partir del cual compensa buscar en vez de decodificar
// todo lo intermedio. Un grupo de imágenes típico dura entre medio y dos segundos.
constexpr int64_t kForwardSeekUs = 1'500'000;

// Cotas de seguridad para los datos que vienen del archivo: un video
// corrupto puede declarar un tamaño enorme. Sin un tope, la reserva de
// memoria lanzaría std::bad_alloc y, como en render/, platform/ y tools/ no
// hay try/catch, la aplicación terminaría con std::terminate.
constexpr uint32_t kMaxDimension = 16384;          // por lado (16384² = 1 gigapíxel)
constexpr uint64_t kMaxPixels = 64ull * 1024 * 1024; // 64 megapíxeles (8K DCI)
} // namespace

struct VideoSource::Impl {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    AVBufferRef* hwDevice = nullptr;
    AVPixelFormat hwPixFmt = AV_PIX_FMT_NONE;
    AVFrame* frame = nullptr;      // salida del decodificador
    AVFrame* held = nullptr;       // último fotograma decodificado aún no convertido
    AVFrame* swFrame = nullptr;    // copia en memoria normal de un fotograma de hardware
    AVFrame* shown = nullptr;      // fotograma cuyos planos se están entregando (vía Nv12)
    bool yuvOutput = true;
    bool wideOutput = false;   // salida en 16 bits por canal
    bool loggedFormat = false;  // el formato de la fuente, una vez
    AVPixelFormat swsDst = AV_PIX_FMT_RGBA;   // el formato destino de la conversion
    bool lowDelay = false;
    VideoFrame view;               // lo último entregado
    std::vector<uint8_t> uv;       // color intercalado cuando el decodificador da U y V separados
    AVPacket* pkt = nullptr;
    SwsContext* sws = nullptr;
    int swsW = 0, swsH = 0; AVPixelFormat swsFmt = AV_PIX_FMT_NONE;
    int swsCsp = -1, swsRange = -1;
    int stream = -1;
    VideoInfo info;
    std::vector<uint8_t> rgba;
    bool haveCurrent = false;      // rgba contiene un fotograma válido
    int64_t curStart = 0, curEnd = 0; // intervalo [inicio, fin) del fotograma en rgba, en base de tiempo del flujo
    int64_t streamStart = 0;       // pts del primer fotograma
    int64_t frameDur = 1;          // duración nominal de un fotograma, en base de tiempo del flujo
    bool draining = false, eof = false;
    uint64_t decoded = 0, seekCount = 0;
    std::string path;              // para reabrir por software si el hardware falla
    int hwErrors = 0;              // errores seguidos del decodificador de hardware

    static AVPixelFormat pickFormat(AVCodecContext* ctx, const AVPixelFormat* fmts) {
        auto* self = static_cast<Impl*>(ctx->opaque);
        for (const AVPixelFormat* p = fmts; *p != AV_PIX_FMT_NONE; ++p)
            if (*p == self->hwPixFmt) return *p;
        // El hardware rechazó este flujo (perfil no admitido, etc.): software.
        self->info.hardware = false;
        return avcodec_default_get_format(ctx, fmts);
    }

    // Recibe el siguiente fotograma en `frame`. 0 = hay fotograma; <0 = fin o error.
    int nextFrame() {
        for (;;) {
            int r = avcodec_receive_frame(dec, frame);
            if (r == 0) { ++decoded; return 0; }
            if (r == AVERROR_EOF) { eof = true; return r; }
            if (r != AVERROR(EAGAIN)) return r;
            if (draining) { eof = true; return AVERROR_EOF; }
            // el decodificador pide más datos
            for (;;) {
                r = av_read_frame(fmt, pkt);
                if (r < 0) { // fin del archivo: vaciar lo que el decodificador retiene
                    draining = true;
                    avcodec_send_packet(dec, nullptr);
                    break;
                }
                if (pkt->stream_index != stream) { av_packet_unref(pkt); continue; }
                r = avcodec_send_packet(dec, pkt);
                av_packet_unref(pkt);
                if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_INVALIDDATA) return r;
                break;
            }
        }
    }

    int64_t ptsOf(const AVFrame* f) const {
        return f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    }
    int64_t durOf(const AVFrame* f) const { return f->duration > 0 ? f->duration : frameDur; }

    bool convert(AVFrame* src) {
        AVFrame* f = src;
        if (hwPixFmt != AV_PIX_FMT_NONE && src->format == hwPixFmt) {
            av_frame_unref(swFrame);
            if (av_hwframe_transfer_data(swFrame, src, 0) < 0) return false;
            av_frame_copy_props(swFrame, src);
            f = swFrame;
        }
        const AVPixelFormat pf = static_cast<AVPixelFormat>(f->format);
        // Matriz de color: la que declare el archivo; si no la declara, la
        // convención habitual (alta definición = BT.709, el resto = BT.601).
        // Se mira el lado MAYOR: un vertical de móvil de 720×1280 es HD
        // aunque su ancho no llegue a 720.
        int csp = SWS_CS_ITU709, matrix = 709;
        switch (f->colorspace) {
            case AVCOL_SPC_BT709: csp = SWS_CS_ITU709; matrix = 709; break;
            case AVCOL_SPC_BT470BG: case AVCOL_SPC_SMPTE170M: csp = SWS_CS_ITU601; matrix = 601; break;
            case AVCOL_SPC_BT2020_NCL: case AVCOL_SPC_BT2020_CL: csp = SWS_CS_BT2020; matrix = 2020; break;
            default:
                if (std::max(f->width, f->height) >= 1280 || std::min(f->width, f->height) >= 720) { csp = SWS_CS_ITU709; matrix = 709; }
                else { csp = SWS_CS_ITU601; matrix = 601; }
                break;
        }
        const bool jpegFmt = pf == AV_PIX_FMT_YUVJ420P;
        const int range = (f->color_range == AVCOL_RANGE_JPEG || jpegFmt) ? 1 : 0;

        // Vía rápida: 8 bits 4:2:0 de tamaño par → se entregan los planos sin convertir.
        const bool evenSize = (f->width % 2 == 0) && (f->height % 2 == 0);
        const bool planar420 = pf == AV_PIX_FMT_YUV420P || jpegFmt;
        if (yuvOutput && evenSize && (pf == AV_PIX_FMT_NV12 || planar420)) {
            av_frame_unref(shown);
            av_frame_move_ref(shown, f); // los punteros siguen vivos hasta el próximo fotograma
            view = VideoFrame{};
            view.layout = VideoFrame::Layout::Nv12;
            view.plane0 = shown->data[0]; view.stride0 = shown->linesize[0];
            if (pf == AV_PIX_FMT_NV12) {
                view.plane1 = shown->data[1]; view.stride1 = shown->linesize[1];
            } else { // U y V separados: se intercalan (UVUV...) como espera la GPU
                const int cw = shown->width / 2, ch = shown->height / 2;
                uv.resize(size_t(cw) * 2 * size_t(ch));
                for (int y = 0; y < ch; ++y) {
                    const uint8_t* u = shown->data[1] + size_t(y) * shown->linesize[1];
                    const uint8_t* v = shown->data[2] + size_t(y) * shown->linesize[2];
                    uint8_t* o = uv.data() + size_t(y) * cw * 2;
                    for (int x = 0; x < cw; ++x) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
                }
                view.plane1 = uv.data(); view.stride1 = cw * 2;
            }
            view.colorMatrix = matrix;
            view.fullRange = range == 1;
            // La curva de transferencia se lee del fotograma (puede cambiar
            // dentro del mismo archivo).
            if (f->color_trc == AVCOL_TRC_SMPTE2084 || f->color_trc == AVCOL_TRC_ARIB_STD_B67 ||
                f->color_trc == AVCOL_TRC_BT709 || f->color_trc == AVCOL_TRC_IEC61966_2_1 ||
                f->color_trc == AVCOL_TRC_BT2020_10)
                info.colorTrc = f->color_trc;
            return true;
        }
        // La conversion a RGBA. Con el espacio de trabajo con margen se hace
        // a 16 bits por canal (RGBA64LE): una fuente de 10 bits no se recorta
        // a 8 por el camino. (swscale no convierte a float, pero sí a 16 ✓.)
        if (!loggedFormat) {
            loggedFormat = true;
            LOGI("formato de la fuente: %s (a %s)", av_get_pix_fmt_name(pf),
                 wideOutput ? "16 bits por canal" : "8 bits por canal");
        }
        const AVPixelFormat dstFmt = wideOutput ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA;
        const int dstBytes = wideOutput ? 8 : 4;
        if (!sws || swsW != f->width || swsH != f->height || swsFmt != pf || swsCsp != csp ||
            swsRange != range || swsDst != dstFmt) {
            if (sws) sws_freeContext(sws);
            sws = sws_getContext(f->width, f->height, pf, f->width, f->height, dstFmt,
                                 SWS_BILINEAR | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr);
            if (!sws) return false;
            sws_setColorspaceDetails(sws, sws_getCoefficients(csp), range,
                                     sws_getCoefficients(SWS_CS_ITU709), 1, 0, 1 << 16, 1 << 16);
            swsW = f->width; swsH = f->height; swsFmt = pf; swsCsp = csp; swsRange = range; swsDst = dstFmt;
        }
        rgba.resize(size_t(f->width) * size_t(f->height) * dstBytes);
        uint8_t* dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
        int dstStride[4] = {f->width * dstBytes, 0, 0, 0};
        if (sws_scale(sws, f->data, f->linesize, 0, f->height, dst, dstStride) != f->height) return false;
        view = VideoFrame{};
        view.layout = wideOutput ? VideoFrame::Layout::Rgba16 : VideoFrame::Layout::Rgba;
        view.plane0 = rgba.data(); view.stride0 = f->width * dstBytes;
        view.colorMatrix = matrix; view.fullRange = range == 1;
        return true;
    }
};

VideoSource::VideoSource() : d_(new Impl) {}
VideoSource::~VideoSource() { close(); delete d_; }
bool VideoSource::isOpen() const { return d_->fmt != nullptr; }
void VideoSource::setYuvOutput(bool enabled) { d_->yuvOutput = enabled; d_->haveCurrent = false; }
void VideoSource::setWideOutput(bool enabled) { d_->wideOutput = enabled; d_->haveCurrent = false; }
bool VideoSource::wideOutput() const { return d_->wideOutput; }
const VideoInfo& VideoSource::info() const { return d_->info; }
uint64_t VideoSource::decodedFrames() const { return d_->decoded; }
uint64_t VideoSource::seeks() const { return d_->seekCount; }

void VideoSource::close() {
    Impl& d = *d_;
    if (d.sws) { sws_freeContext(d.sws); d.sws = nullptr; }
    av_frame_free(&d.frame); av_frame_free(&d.held); av_frame_free(&d.swFrame); av_frame_free(&d.shown);
    d.view = VideoFrame{};
    av_packet_free(&d.pkt);
    avcodec_free_context(&d.dec);
    av_buffer_unref(&d.hwDevice);
    if (d.fmt) avformat_close_input(&d.fmt);
    d.hwPixFmt = AV_PIX_FMT_NONE; d.stream = -1;
    d.haveCurrent = false; d.draining = d.eof = false;
    d.swsW = d.swsH = 0; d.swsFmt = AV_PIX_FMT_NONE; d.swsCsp = d.swsRange = -1;
    d.info = VideoInfo{};
}

bool VideoSource::open(const std::string& path, bool allowHardware, std::string* error) {
    close();
    Impl& d = *d_;
    d.path = path;
    d.hwErrors = 0;
    auto fail = [&](const std::string& why) { if (error) *error = why; close(); return false; };

    int r = avformat_open_input(&d.fmt, path.c_str(), nullptr, nullptr);
    if (r < 0) return fail("no se pudo abrir el archivo: " + avError(r));
    if ((r = avformat_find_stream_info(d.fmt, nullptr)) < 0) return fail("no se pudo leer el formato: " + avError(r));
    const AVCodec* codec = nullptr;
    d.stream = av_find_best_stream(d.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (d.stream < 0 || !codec) return fail("el archivo no contiene video que se pueda decodificar");
    AVStream* st = d.fmt->streams[d.stream];
    // Los demás flujos (audio, subtítulos) no se leen aquí: que el lector los descarte pronto.
    for (unsigned i = 0; i < d.fmt->nb_streams; ++i)
        if (int(i) != d.stream) d.fmt->streams[i]->discard = AVDISCARD_ALL;

    d.dec = avcodec_alloc_context3(codec);
    if (!d.dec) return fail("sin memoria para el decodificador");
    if ((r = avcodec_parameters_to_context(d.dec, st->codecpar)) < 0) return fail("parámetros de video inválidos: " + avError(r));
    d.dec->pkt_timebase = st->time_base;
    d.dec->opaque = &d;
    d.dec->thread_count = 0; // automático (solo aplica al decodificado por software)
    if (d.lowDelay) d.dec->thread_type = FF_THREAD_SLICE;

    // H.264 de cámara en High 10 / 4:2:2 / 4:4:4 (perfiles ≥ 110): VideoToolbox
    // lo rechaza a mitad de camino (-12909, "output image buffer is null") y se
    // quedaba en negro. Va directo por software.
    if (codec->id == AV_CODEC_ID_H264 && st->codecpar->profile >= 110) allowHardware = false;
    if (allowHardware) {
#if defined(__APPLE__)
        const AVHWDeviceType want = AV_HWDEVICE_TYPE_VIDEOTOOLBOX;
#elif defined(_WIN32)
        const AVHWDeviceType want = AV_HWDEVICE_TYPE_D3D11VA;
#else
        const AVHWDeviceType want = AV_HWDEVICE_TYPE_VAAPI;
#endif
        for (int i = 0;; ++i) {
            const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
            if (!cfg) break;
            if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && cfg->device_type == want) {
                if (av_hwdevice_ctx_create(&d.hwDevice, want, nullptr, nullptr, 0) == 0) {
                    d.dec->hw_device_ctx = av_buffer_ref(d.hwDevice);
                    d.hwPixFmt = cfg->pix_fmt;
                    d.dec->get_format = Impl::pickFormat;
                    d.info.hardware = true;
                }
                break;
            }
        }
    }
    if ((r = avcodec_open2(d.dec, codec, nullptr)) < 0) return fail("no se pudo iniciar el decodificador: " + avError(r));

    d.frame = av_frame_alloc(); d.held = av_frame_alloc(); d.swFrame = av_frame_alloc();
    d.shown = av_frame_alloc(); d.pkt = av_packet_alloc();
    if (!d.frame || !d.held || !d.swFrame || !d.shown || !d.pkt) return fail("sin memoria");

    d.info.width = uint32_t(d.dec->width);
    d.info.height = uint32_t(d.dec->height);
    const AVRational sar = av_guess_sample_aspect_ratio(d.fmt, st, nullptr);
    if (sar.num > 0 && sar.den > 0 && sar.num != sar.den) {
        d.info.sarNum = sar.num;
        d.info.sarDen = sar.den;
    }
    d.info.codec = codec->name;
    // La curva de transferencia, desde la propia pista (no desde un fotograma:
    // esto se consulta al ABRIR el archivo, antes del primer fotograma). Con
    // PQ o HLG hay que deshacer la curva antes de mostrar la imagen.
    if (d.dec->color_trc == AVCOL_TRC_SMPTE2084 || d.dec->color_trc == AVCOL_TRC_ARIB_STD_B67 ||
        d.dec->color_trc == AVCOL_TRC_BT709 || d.dec->color_trc == AVCOL_TRC_IEC61966_2_1 ||
        d.dec->color_trc == AVCOL_TRC_BT2020_10)
        d.info.colorTrc = d.dec->color_trc;
    const AVRational fr = av_guess_frame_rate(d.fmt, st, nullptr);
    d.info.fps = fr.num > 0 && fr.den > 0 ? av_q2d(fr) : 0;
    d.frameDur = fr.num > 0 && fr.den > 0 ? av_rescale_q(1, av_inv_q(fr), st->time_base) : 1;
    if (d.frameDur < 1) d.frameDur = 1;
    d.streamStart = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    if (st->duration != AV_NOPTS_VALUE && st->duration > 0)
        d.info.durationUs = av_rescale_q(st->duration, st->time_base, AVRational{1, 1'000'000});
    else if (d.fmt->duration != AV_NOPTS_VALUE && d.fmt->duration > 0)
        d.info.durationUs = d.fmt->duration; // ya está en microsegundos
    if (d.info.width == 0 || d.info.height == 0) return fail("el video no declara su tamaño");
    // Cota de tamaño: un archivo corrupto puede declarar 65536×65536 y las
    // reservas de memoria de abajo intentarían gigas de un golpe. En render/,
    // platform/ y tools/ no hay ningún try/catch, así que un bad_alloc
    // terminaría en std::terminate: la aplicación se muere sin diagnóstico.
    if (d.info.width > kMaxDimension || d.info.height > kMaxDimension)
        return fail("el video declara un tamaño absurdo (" + std::to_string(d.info.width) + "×" +
                    std::to_string(d.info.height) + ")");
    if (size_t(d.info.width) * size_t(d.info.height) > kMaxPixels)
        return fail("el video declara demasiados píxeles (" + std::to_string(d.info.width) + "×" +
                    std::to_string(d.info.height) + ")");

    // Giro declarado por el contenedor (videos de teléfono en vertical, etc.).
    if (const AVPacketSideData* sd = av_packet_side_data_get(st->codecpar->coded_side_data,
            st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX)) {
        if (sd->size >= 9 * sizeof(int32_t)) {
            const double ccw = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
            int deg = int(std::lround(-ccw)) % 360; // la matriz da giro antihorario; se guarda horario
            if (deg < 0) deg += 360;
            d.info.rotationDeg = ((deg + 45) / 90 % 4) * 90;
        }
    }
    LOGI("video abierto: %s %ux%u (display %ux%u, sar %d:%d), %.3f fps, %.2f s, giro %d, %s",
         d.info.codec.c_str(), d.info.width, d.info.height,
         d.info.displayWidth(), d.info.displayHeight(), d.info.sarNum, d.info.sarDen,
         d.info.fps, double(d.info.durationUs) / 1e6, d.info.rotationDeg, d.info.hardware ? "hardware" : "software");
    return true;
}

VideoSource::Result VideoSource::frameAt(TimeUs ptsUs, VideoFrame* out) { return frameAt(ptsUs, out, FrameSink{}); }

TimeUs VideoSource::positionUs() const {
    const Impl& d = *d_;
    if (!d.fmt || !d.haveCurrent) return -1;
    if (d.curEnd == INT64_MAX) return INT64_MAX;
    return av_rescale_q(d.curEnd - d.streamStart, d.fmt->streams[d.stream]->time_base, AVRational{1, 1'000'000});
}

TimeUs VideoSource::currentStartUs() const {
    const Impl& d = *d_;
    if (!d.fmt || !d.haveCurrent) return -1;
    return av_rescale_q(d.curStart - d.streamStart, d.fmt->streams[d.stream]->time_base, AVRational{1, 1'000'000});
}

bool VideoSource::fallbackToSoftware() {
    Impl& d = *d_;
    if (!d.info.hardware || d.path.empty()) return false;
    const std::string path = d.path;
    LOGW("el decodificador de hardware rechazó «%s»; se reabre por software", path.c_str());
    std::string err;
    if (!open(path, false, &err)) { LOGE("no se pudo reabrir por software: %s", err.c_str()); return false; }
    return true;
}

VideoSource::Result VideoSource::frameAt(TimeUs ptsUs, VideoFrame* out, const FrameSink& sink) {
    Result r = decodeAt(ptsUs, out, sink);
    if (r == Result::Error && d_->info.hardware && fallbackToSoftware()) r = decodeAt(ptsUs, out, sink);
    return r;
}

VideoSource::Result VideoSource::keyframeAt(TimeUs ptsUs, VideoFrame* out, const FrameSink& sink) {
    Result r = decodeKeyframeAt(ptsUs, out, sink);
    if (r == Result::Error && d_->info.hardware && fallbackToSoftware()) r = decodeKeyframeAt(ptsUs, out, sink);
    return r;
}

VideoSource::Result VideoSource::decodeAt(TimeUs ptsUs, VideoFrame* out, const FrameSink& sink) {
    Impl& d = *d_;
    if (!d.fmt || !out) return Result::Error;
    if (ptsUs < 0) ptsUs = 0;
    AVStream* st = d.fmt->streams[d.stream];
    const int64_t target = d.streamStart + av_rescale_q(ptsUs, AVRational{1, 1'000'000}, st->time_base);

    if (d.haveCurrent && target >= d.curStart && target < d.curEnd) { *out = d.view; return Result::Same; }

    // ¿Seguir decodificando hacia delante o saltar?
    const int64_t jump = av_rescale_q(kForwardSeekUs, AVRational{1, 1'000'000}, st->time_base);
    bool seek;
    if (!d.haveCurrent) seek = target > d.streamStart + jump;
    else seek = target < d.curStart || target >= d.curEnd + jump;
    // Tras el final no se puede seguir hacia delante: cualquier pedido anterior exige saltar.
    if (d.eof && d.haveCurrent && target < d.curStart) seek = true;
    if (seek) {
        // Al fotograma clave anterior al objetivo; desde ahí se decodifica hasta llegar.
        if (av_seek_frame(d.fmt, d.stream, target, AVSEEK_FLAG_BACKWARD) < 0)
            av_seek_frame(d.fmt, d.stream, d.streamStart, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(d.dec);
        av_frame_unref(d.held);
        d.draining = d.eof = false;
        ++d.seekCount;
    } else if (d.eof) {
        // Ya se entregó el último fotograma y se pide algo posterior: sigue siendo ese.
        if (d.haveCurrent) { *out = d.view; return Result::Same; }
        return Result::Error;
    }

    const AVRational tb = st->time_base;
    auto toUs = [&](int64_t p) { return p == INT64_MAX ? INT64_MAX : av_rescale_q(p - d.streamStart, tb, AVRational{1, 1'000'000}); };
    // Un fotograma decodificado de más en el pedido anterior puede ser ya el que toca.
    bool haveHeld = d.held->buf[0] != nullptr || d.held->data[0] != nullptr;
    bool sentLast = false;   // el último fotograma convertido se ofreció como intermedio
    for (;;) {
        if (haveHeld) {
            const int64_t p = d.ptsOf(d.held), e = p + d.durOf(d.held);
            if (target < e) { // cubre el instante (o es el primero disponible tras un salto)
                if (!d.convert(d.held)) return Result::Error;
                d.curStart = p; d.curEnd = e; d.haveCurrent = true;
                av_frame_unref(d.held);
                *out = d.view;
                if (sink) sink(d.view, toUs(p), toUs(e));
                return Result::New;
            }
            // Fotograma intermedio: no es el pedido, pero se ofrece a la caché.
            if (sink) {
                if (!d.convert(d.held)) return Result::Error;
                d.curStart = p; d.curEnd = e; d.haveCurrent = true;
                sink(d.view, toUs(p), toUs(e));
                av_frame_unref(d.held);   // convert pudo moverlo: ya no se puede volver a leer
                haveHeld = false;
                sentLast = true;
            }
        }
        const int r = d.nextFrame();
        if (r < 0) {
            // Fin del archivo: el último fotograma decodificado se queda en pantalla.
            if (haveHeld) {
                if (!d.convert(d.held)) return Result::Error;
                d.curStart = d.ptsOf(d.held); d.curEnd = INT64_MAX; d.haveCurrent = true;
                av_frame_unref(d.held);
                *out = d.view;
                if (sink) sink(d.view, toUs(d.curStart), INT64_MAX);
                return Result::New;
            }
            if (sentLast) { d.curEnd = INT64_MAX; *out = d.view; return Result::New; }
            if (d.haveCurrent) { d.curEnd = INT64_MAX; *out = d.view; return Result::Same; }
            return Result::Error;
        }
        av_frame_unref(d.held);
        av_frame_move_ref(d.held, d.frame);
        haveHeld = true;
    }
}

void VideoSource::setLowDelay(bool enabled) { d_->lowDelay = enabled; }

VideoSource::Result VideoSource::decodeKeyframeAt(TimeUs ptsUs, VideoFrame* out, const FrameSink& sink) {
    Impl& d = *d_;
    if (!d.fmt || !out) return Result::Error;
    if (ptsUs < 0) ptsUs = 0;
    AVStream* st = d.fmt->streams[d.stream];
    const int64_t target = d.streamStart + av_rescale_q(ptsUs, AVRational{1, 1'000'000}, st->time_base);
    if (d.haveCurrent && target >= d.curStart && target < d.curEnd) { *out = d.view; return Result::Same; }
    if (av_seek_frame(d.fmt, d.stream, target, AVSEEK_FLAG_BACKWARD) < 0)
        av_seek_frame(d.fmt, d.stream, d.streamStart, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(d.dec);
    av_frame_unref(d.held);
    d.draining = d.eof = false;
    d.haveCurrent = false;
    ++d.seekCount;
    if (d.nextFrame() < 0) return Result::Error;
    av_frame_move_ref(d.held, d.frame);
    const int64_t p = d.ptsOf(d.held), e = p + d.durOf(d.held);
    if (!d.convert(d.held)) return Result::Error;
    d.curStart = p; d.curEnd = e; d.haveCurrent = true;
    av_frame_unref(d.held);
    *out = d.view;
    if (sink) sink(d.view, av_rescale_q(p - d.streamStart, st->time_base, AVRational{1, 1'000'000}),
                   av_rescale_q(e - d.streamStart, st->time_base, AVRational{1, 1'000'000}));
    return Result::New;
}

} // namespace dcore::desktop
