// ESCRITORIO · Generador de proxies: la copia ligera (1/4 de línea) de un
// video grande. Ver proxy_generator.h para las reglas.
#include "proxy_generator.h"
#include "video_source.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace dcore::desktop {

namespace {

// El codificador del proxy: el del sistema, que no es GPL.
//  · macOS: VideoToolbox (hardware)
//  · Windows: Media Foundation
//  · otros: mpeg4 del propio FFmpeg (siempre presente en la compilación LGPL)
// Si el del sistema no está, se cae a mpeg4: la calidad de un proxy es de
// edición, no de entrega.
const char* proxyEncoderName() {
#if defined(__APPLE__)
    return "h264_videotoolbox";
#elif defined(_WIN32)
    return "h264_mf";
#else
    return "mpeg4";
#endif
}

// La cadencia exacta del original: 29,97 es 30000/1001, no 30. Si el proxy
// no la respeta, los fotogramas caen en instantes distintos y los clips
// (que hablan en tiempos de la fuente) se desplazan.
AVRational bestRate(double fps) {
    struct R { double fps; AVRational tb; };
    static const R kRates[] = {
        {24000.0 / 1001.0, {1001, 24000}}, {24.0, {1, 24}},
        {25.0, {1, 25}},                 {30000.0 / 1001.0, {1001, 30000}},
        {30.0, {1, 30}},                 {50.0, {1, 50}},
        {60000.0 / 1001.0, {1001, 60000}}, {60.0, {1, 60}},
    };
    const R* best = &kRates[0];
    double bestErr = std::fabs(fps - best->fps);
    for (const R& r : kRates) {
        const double e = std::fabs(fps - r.fps);
        if (e < bestErr) { bestErr = e; best = &r; }
    }
    return best->tb;
}

// Copia la matriz de visualización (giro) del original al proxy, tal cual:
// el proxy se gira igual que el original, sin reinterpretar ángulos.
void copyDisplayMatrix(AVFormatContext* in, AVStream* out) {
    if (!in || !out || in->nb_streams <= 0) return;
    const AVPacketSideData* sd = av_packet_side_data_get(
        in->streams[0]->codecpar->coded_side_data, in->streams[0]->codecpar->nb_coded_side_data,
        AV_PKT_DATA_DISPLAYMATRIX);
    if (!sd) return;
    // av_packet_side_data_add copia el contenido (void* + tamaño).
    av_packet_side_data_add(&out->codecpar->coded_side_data, &out->codecpar->nb_coded_side_data,
                            AV_PKT_DATA_DISPLAYMATRIX, const_cast<void*>(static_cast<const void*>(sd->data)),
                            sd->size, 0);
}

} // namespace

bool generateVideoProxy(const std::string& originalPath, const std::string& targetPath,
                        const std::atomic<bool>* cancel, std::string* error) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return false; };

    // 1. Abrir el original con el MISMO lector que usa el visor (con hardware
    //    si se puede): así el proxy se genera con la misma calidad de entrada.
    VideoSource vs;
    std::string err;
    if (!vs.open(originalPath, true, &err))
        return fail("no se pudo abrir el original: " + err);
    vs.setYuvOutput(true);            // NV12: la GPU lo toma tal cual
    const VideoInfo info = vs.info();
    if (info.width == 0 || info.height == 0) return fail("el original no declara su tamaño");

    // 2. Tamaño del proxy: media resolución (máx. 1280 px de lado mayor, mín. 640 px
    //    si el original llega a eso), siempre par y con SAR corregido.
    //    Antes era 1/4 (320×180 en 720p), que al reencuadrar en 9:16 quedaba pixelado.
    const int dispW = int(info.displayWidth()), dispH = int(info.displayHeight());
    const int major = std::max(dispW, dispH);
    double scale = 0.5;
    if (major * scale > 1280.0) scale = 1280.0 / double(major);
    if (major >= 640 && major * scale < 640.0) scale = 640.0 / double(major);
    int w2 = std::max(2, int(std::lround(dispW * scale)) & ~1);
    int h2 = std::max(2, int(std::lround(dispH * scale)) & ~1);

    // 3. Colorimetría del original: se mira el PRIMER fotograma ANTES de
    //    escribir la cabecera (después ya no cabe cambiarla). Con ella, el
    //    proxy se lee en el mismo espacio que el original.
    int colorMatrix = 709;
    bool fullRange = false;
    {
        VideoFrame peek{};
        if (vs.frameAt(0, &peek) == VideoSource::Result::Error)
            return fail("no se pudo leer el primer fotograma");
        colorMatrix = peek.colorMatrix;
        fullRange = peek.fullRange;
    }

    // 4. Codificador. Se prueba NV12 (el camino rápido: YUV a YUV, sin
    //    conversión de color) y, si el codificador no lo acepta, YUV420P.
    //    El del sistema es el rápido ✓; si no está (o no abre ✗), el de
    //    MPEG-4 propio de FFmpeg sirve de plan B ✓.
    const AVCodec* enc = avcodec_find_encoder_by_name(proxyEncoderName());
    const AVCodec* planB = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!enc) enc = planB;
    if (!enc) return fail("no hay codificador de proxy disponible");

    const AVRational tb = bestRate(info.fps > 0 ? info.fps : 30.0);
    AVCodecContext* ctx = nullptr;
    std::string lastError;
    // `simple`: el codificador de MPEG-4 de FFmpeg es más exquisito ✗ (no
    // acepta todos los modos de color ✗), así que para él se dejan los valores
    // por defecto ✓.
    auto tryOpen = [&](AVPixelFormat fmt, bool simple = false) -> bool {
        if (ctx) { avcodec_free_context(&ctx); ctx = nullptr; }
        ctx = avcodec_alloc_context3(enc);
        if (!ctx) return false;
        ctx->width = w2;
        ctx->height = h2;
        ctx->time_base = tb;
        ctx->framerate = av_inv_q(tb);
        ctx->gop_size = int(ctx->framerate.num / ctx->framerate.den) * 2;
        ctx->max_b_frames = 0;                 // sin B: la marca de tiempo es directa
        ctx->pix_fmt = fmt;
        // 0,22 bits por píxel (mín. 2.5 Mb/s): nítido para editar y reencuadrar sin bloques.
        ctx->bit_rate = std::max<int64_t>(2500000, int64_t(w2) * h2 * av_q2d(ctx->framerate) * 0.22);
        if (!simple) {
            // El codificador del sistema va con calidad constante (QSCALE ✓).
            // OJO: QSCALE y LOW_DELAY JUNTOS lo hacen negarse ✗ (con los dos,
            // VideoToolbox falla ✗), así que aquí va solo QSCALE ✓.
            ctx->flags |= AV_CODEC_FLAG_QSCALE;
            // Colorimetría: la del original, para que el proxy se lea igual.
            // (Nombres de FFmpeg 8: AVCOL_SPC_*; el 601 es SMPTE 170M, que es
            // lo que esperan los codificadores para «BT.601».)
            ctx->colorspace = colorMatrix == 601 ? AVCOL_SPC_SMPTE170M
                            : colorMatrix == 2020 ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
            ctx->color_primaries = colorMatrix == 2020 ? AVCOL_PRI_BT2020 : AVCOL_PRI_BT709;
            ctx->color_trc = info.colorTrc == 16 ? AVCOL_TRC_SMPTE2084
                         : info.colorTrc == 18 ? AVCOL_TRC_ARIB_STD_B67 : AVCOL_TRC_BT709;
            ctx->color_range = fullRange ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
        }
        const int abierto = avcodec_open2(ctx, enc, nullptr);
        if (abierto < 0) {
            char errbuf[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(abierto, errbuf, sizeof(errbuf));
            lastError = errbuf;
            return false;
        }
        return true;
    };
    bool abierto = tryOpen(AV_PIX_FMT_NV12) || tryOpen(AV_PIX_FMT_YUV420P);
    if (!abierto && planB && planB != enc) {
        // El codificador del sistema no abrió ✗: se prueba el de MPEG-4 propio
        // de FFmpeg (más lento ✗ pero siempre está ✓).
        enc = planB;
        lastError.clear();
        abierto = tryOpen(AV_PIX_FMT_YUV420P, true);
    }
    if (!abierto) {
        if (ctx) { avcodec_free_context(&ctx); ctx = nullptr; }
        return fail("no se pudo abrir el codificador de proxy" + (lastError.empty() ? "" : ": " + lastError));
    }
    struct CtxGuard {
        AVCodecContext* c;
        ~CtxGuard() { if (c) avcodec_free_context(&c); }
    } guard{ctx};

    // 4. Contenedor de salida (escritura atómica: temporal + renombrado).
    const std::string tmpPath = targetPath + ".tmp";
    std::remove(tmpPath.c_str());
    AVFormatContext* oc = nullptr;
    if (avformat_alloc_output_context2(&oc, nullptr, "mp4", tmpPath.c_str()) < 0 || !oc)
        return fail("no se pudo crear el archivo del proxy");
    AVStream* ost = avformat_new_stream(oc, nullptr);
    if (!ost) { avformat_free_context(oc); return fail("no se pudo crear el flujo del proxy"); }
    ost->time_base = tb;
    if (avcodec_parameters_from_context(ost->codecpar, ctx) < 0) {
        avformat_free_context(oc);
        return fail("no se pudieron copiar los parámetros del codificador");
    }
    // El giro: la matriz de visualización del original, copiada tal cual.
    {
        AVFormatContext* in = nullptr;
        if (avformat_open_input(&in, originalPath.c_str(), nullptr, nullptr) == 0) {
            if (avformat_find_stream_info(in, nullptr) >= 0) copyDisplayMatrix(in, ost);
            avformat_close_input(&in);
        }
    }
    if (!(oc->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&oc->pb, tmpPath.c_str(), AVIO_FLAG_WRITE) < 0) {
            avformat_free_context(oc);
            return fail("no se pudo escribir el archivo del proxy");
        }
    }
    if (avformat_write_header(oc, nullptr) < 0) {
        avformat_free_context(oc);
        return fail("no se pudo escribir la cabecera del proxy");
    }

    // 5. Escalador y búferes.
    SwsContext* sws = sws_getContext(int(info.width), int(info.height), AV_PIX_FMT_NV12,
                                      w2, h2, ctx->pix_fmt, SWS_BICUBIC, nullptr, nullptr, nullptr);
    if (!sws) {
        avformat_free_context(oc);
        return fail("no se pudo crear el escalador");
    }
    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    // El fotograma es del codificador ✓ (con su propio búfer ✓): el
    // escalador escribe directamente en sus planos ✓.
    if (frame) {
        frame->format = ctx->pix_fmt;
        frame->width = w2;
        frame->height = h2;
        if (av_frame_get_buffer(frame, 0) < 0) {
            if (frame) av_frame_free(&frame);
            if (pkt) av_packet_free(&pkt);
            sws_freeContext(sws);
            avformat_free_context(oc);
            return fail("no se pudo reservar el fotograma del proxy");
        }
    }
    bool ok = true;
    std::string why;
    const double fps = info.fps > 0 ? info.fps : 30.0;
    const int64_t frames = int64_t(double(info.durationUs) / 1e6 * fps + 0.5);
    for (int64_t i = 0; i < frames && ok; ++i) {
        if (cancel && cancel->load()) { ok = false; why = "cancelado"; break; }
        const TimeUs ptsUs = TimeUs(double(i) * 1e6 / fps);
        VideoFrame vf{};
        if (vs.frameAt(ptsUs, &vf) == VideoSource::Result::Error) break;   // fin del archivo
        if (vf.layout != VideoFrame::Layout::Nv12) {
            // ProRes 4444 / QTRLE con canal alfa: H.264 perdería la transparencia,
            // así que se mantiene el original en el visor sin aviso de error.
            ok = false;
            why = "canal alfa (se usa el original)";
            break;
        }
        uint8_t* dst[4] = {frame->data[0], frame->data[1], frame->data[2], frame->data[3]};
        int dstStride[4] = {frame->linesize[0], frame->linesize[1], frame->linesize[2], frame->linesize[3]};
        const uint8_t* src[4] = {vf.plane0, vf.plane1, nullptr, nullptr};
        const int srcStride[4] = {vf.stride0, vf.stride1, 0, 0};
        if (sws_scale(sws, src, srcStride, 0, int(info.height), dst, dstStride) <= 0) {
            ok = false; why = "fallo al escalar el fotograma"; break;
        }
        frame->pts = i;
        frame->pict_type = AV_PICTURE_TYPE_NONE;
        if (avcodec_send_frame(ctx, frame) < 0) { ok = false; why = "el codificador rechazó el fotograma"; break; }
        for (;;) {
            const int r = avcodec_receive_packet(ctx, pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) { ok = false; why = "fallo al codificar"; break; }
            av_packet_rescale_ts(pkt, ctx->time_base, ost->time_base);
            pkt->stream_index = ost->index;
            if (av_interleaved_write_frame(oc, pkt) < 0) { ok = false; why = "no se pudo escribir el proxy"; break; }
        }
    }
    if (ok) {
        // Vaciar el codificador (los fotogramas que quedan dentro).
        avcodec_send_frame(ctx, nullptr);
        for (;;) {
            const int r = avcodec_receive_packet(ctx, pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) { ok = false; why = "fallo al codificar"; break; }
            av_packet_rescale_ts(pkt, ctx->time_base, ost->time_base);
            pkt->stream_index = ost->index;
            if (av_interleaved_write_frame(oc, pkt) < 0) { ok = false; why = "no se pudo escribir el proxy"; break; }
        }
    }
    if (ok) ok = av_write_trailer(oc) >= 0;
    if (!ok && why.empty()) why = "no se pudo cerrar el proxy";

    av_frame_free(&frame);
    av_packet_free(&pkt);
    sws_freeContext(sws);
    if (!(oc->oformat->flags & AVFMT_NOFILE)) avio_closep(&oc->pb);
    avformat_free_context(oc);

    if (!ok) { std::remove(tmpPath.c_str()); if (error) *error = why; return false; }
    // Renombrado atómico: el proxy solo existe completo.
    std::remove(targetPath.c_str());
    if (std::rename(tmpPath.c_str(), targetPath.c_str()) != 0) {
        std::remove(tmpPath.c_str());
        if (error) *error = "no se pudo renombrar el proxy";
        return false;
    }
    return true;
}

} // namespace dcore::desktop
