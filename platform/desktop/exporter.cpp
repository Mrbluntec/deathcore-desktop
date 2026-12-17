#include "exporter.h"
#include <cstdio>
#include "core/util/alpha.h"
#include "png_write.h"
#include "../../core/audio/audio_mixer.h"
#include "../../core/audio/loudness.h"
#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <cstdio>
#include <filesystem>
#include <cstring>
#include <system_error>
#include <type_traits>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "DeathCore", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore::desktop {

namespace {
constexpr int kAudioRate = 48000;

constexpr size_t kQueueFrames = 6;          // fotogramas dibujados esperando al codificador
constexpr TimeUs kAudioLeadUs = 2'000'000;  // ventaja máxima del audio sobre el video

std::string avErr(int e) { char b[AV_ERROR_MAX_STRING_SIZE] = {0}; av_strerror(e, b, sizeof b); return b; }

// El compositor entrega RGBA premultiplicado. El video no tiene canal alfa,
// así que la transparencia se compone sobre el fondo ANTES de convertir a
// YUV: si no, sws_scale leería el RGB premultiplicado como si fuera recto y
// el archivo saldría más oscuro que la vista previa.
//
// c_salida = c_premul + (1 - a) · fondo      (en 0..255)
void compositeOverBackground(const uint8_t* src, uint8_t* dst, size_t pixels, uint32_t bg) {
    const int br = int((bg >> 16) & 0xFF), bgn = int((bg >> 8) & 0xFF), bb = int(bg & 0xFF);
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* s = src + i * 4;
        uint8_t* d = dst + i * 4;
        const int inv = 255 - int(s[3]);
        if (inv == 0) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; continue; }
        const int r = int(s[0]) + (inv * br + 127) / 255;
        const int g = int(s[1]) + (inv * bgn + 127) / 255;
        const int b = int(s[2]) + (inv * bb + 127) / 255;
        d[0] = uint8_t(std::min(r, 255));
        d[1] = uint8_t(std::min(g, 255));
        d[2] = uint8_t(std::min(b, 255));
        d[3] = 255;
    }
}

// ¿El fotograma es totalmente opaco? Entonces no hay nada que componer y el
// búfer original se puede convertir tal cual (el caso normal).
bool frameIsOpaque(const uint8_t* p, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i)
        if (p[i * 4 + 3] != 255) return false;
    return true;
}

// Formatos que admite un codificador (FFmpeg ≥ 7.1).
template <typename T>
std::vector<T> supported(const AVCodec* c, AVCodecConfig what) {
    const void* list = nullptr; int n = 0;
    std::vector<T> out;
    if (avcodec_get_supported_config(nullptr, c, what, 0, &list, &n) >= 0 && list)
        for (int i = 0; i < n; ++i) out.push_back(static_cast<const T*>(list)[i]);
    return out;
}

// ── ensayo de un codificador por hardware de Windows ──────────────────────
// El vaciado de h264_amf (ff_amf_receive_packet) espera en un bucle SIN
// límite de tiempo a que el controlador devuelva AMF_EOF: si el controlador
// no lo hace (se vio con 64×64 en una RX 580), el hilo se queda dentro de
// FFmpeg para siempre y nada lo puede interrumpir. Por eso, antes de confiar
// la exportación a un codificador por hardware, se le hace un ensayo corto
// (abrir, unos fotogramas, vaciar) en un hilo aparte con un plazo. Si falla o
// no entrega paquetes a tiempo, se descarta y se prueba el siguiente.
//
// El resultado se recuerda por proceso (codificador + tamaño + píxeles): el
// ensayo cuesta una apertura extra la primera vez y nada las siguientes, y un
// codificador que se colgó no se vuelve a tocar.
constexpr int kTrialFrames = 4;                                   // más que el retardo del codificador
constexpr std::chrono::milliseconds kTrialDeadline{4000};
// Vaciado vigilado de la exportación de verdad: el mismo bucle sin límite de
// ff_amf_receive_packet puede quedarse esperando al final del archivo. Lo que
// cuenta es el tiempo SIN PROGRESO (ni un paquete), no el total: un vaciado
// largo pero vivo nunca se corta.
constexpr std::chrono::milliseconds kFlushStall{15000};

struct TrialOutcome {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    bool ok = false;
    std::string why;
};

using TrialBody = std::function<EncoderTrialReport(const std::string&)>;
using FlushHook = std::function<void(const std::string&)>;

std::mutex g_trialMtx;                      // guarda la caché, los contadores y los ganchos
std::map<std::string, bool> g_trialCache;   // clave → ¿pasó el ensayo?
int g_trialsStuck = 0;                      // ensayos que no volvieron (hilos dentro del controlador)
int g_flushesStuck = 0;                     // vaciados que no volvieron
int g_encodesStuck = 0;                     // codificaciones a mitad de la exportación que no volvieron
HardwareEncoderTestHooks g_hooks;           // vacío en producción
// Hilos vigilados (ensayo o vaciado) vivos. Cada hilo lo baja como ÚLTIMA
// acción, cuando ya soltó todo lo compartido: llegar a 0 significa que no
// queda nadie que pueda tocar un contexto de FFmpeg ni el estado compartido.
std::atomic<int> g_guardThreads{0};

std::chrono::milliseconds trialDeadline(const HardwareEncoderTestHooks& h) {
    return h.trialDeadline.count() > 0 ? h.trialDeadline : kTrialDeadline;
}
std::chrono::milliseconds flushStall(const HardwareEncoderTestHooks& h) {
    return h.flushStall.count() > 0 ? h.flushStall : kFlushStall;
}

// El ensayo de verdad: abre ctx y le pasa kTrialFrames fotogramas grises y el
// vaciado. Solo observa; el veredicto lo da judgeEncoderTrial.
EncoderTrialReport ffmpegTrial(AVCodecContext* ctx, AVDictionary** opts) {
    EncoderTrialReport rep;
    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    int r = avcodec_open2(ctx, ctx->codec, opts);
    if (r < 0) rep.error = "no abrió: " + avErr(r);
    else if (!frame || !pkt) rep.error = "sin memoria";
    else {
        frame->format = ctx->pix_fmt;
        frame->width = ctx->width;
        frame->height = ctx->height;
        if ((r = av_frame_get_buffer(frame, 0)) < 0) rep.error = "sin memoria: " + avErr(r);
        else {
            // Gris medio en todos los planos (8 bits: NV12/YUV420P).
            for (int p = 0; p < AV_NUM_DATA_POINTERS && frame->data[p]; ++p) {
                const int rows = p == 0 ? frame->height : (frame->height + 1) / 2;
                std::memset(frame->data[p], 128, size_t(frame->linesize[p]) * size_t(rows));
            }
            auto receive = [&]() -> bool {
                for (;;) {
                    const int rr = avcodec_receive_packet(ctx, pkt);
                    if (rr == AVERROR(EAGAIN)) return true;
                    if (rr == AVERROR_EOF) { rep.drained = true; return true; }
                    if (rr < 0) { rep.error = "falló al codificar: " + avErr(rr); return false; }
                    ++rep.packets;
                    av_packet_unref(pkt);
                }
            };
            bool ok = true;
            for (int i = 0; i < kTrialFrames && ok; ++i) {
                frame->pts = i;
                if ((r = avcodec_send_frame(ctx, frame)) < 0) { rep.error = "rechazó un fotograma: " + avErr(r); ok = false; }
                else ok = receive();
            }
            if (ok) {
                if ((r = avcodec_send_frame(ctx, nullptr)) < 0) rep.error = "no se pudo vaciar: " + avErr(r);
                else receive();
            }
        }
    }
    av_packet_free(&pkt);
    av_frame_free(&frame);
    return rep;
}

// Cuerpo del hilo del ensayo. Es DUEÑO de ctx y opts: los libera siempre,
// también si quien lo lanzó ya dejó de esperarlo. Los parámetros se mueven a
// locales de un bloque para que todo lo compartido (out, el gancho y lo que
// capture) esté soltado ANTES de bajar g_guardThreads.
void runTrial(AVCodecContext* ctx, AVDictionary* opts, std::shared_ptr<TrialOutcome> outArg,
              TrialBody bodyArg, std::string name) {
    {
        const std::shared_ptr<TrialOutcome> out = std::move(outArg);
        const TrialBody body = std::move(bodyArg);
        const EncoderTrialReport rep = body ? body(name) : ffmpegTrial(ctx, &opts);
        const std::string why = judgeEncoderTrial(rep);
        av_dict_free(&opts);
        avcodec_free_context(&ctx);
        {
            std::lock_guard lk(out->m);
            out->done = true;
            out->ok = why.empty();
            out->why = why;
        }
        out->cv.notify_all();
    }
    g_guardThreads.fetch_sub(1, std::memory_order_acq_rel);
}

// Ensaya el codificador configurado en ctx (sin abrir). Toma la propiedad de
// ctx y opts. true = se puede usar para la exportación.
bool trialEncoder(AVCodecContext* ctx, AVDictionary* opts, const std::string& name, std::string* why) {
    const AVPixFmtDescriptor* pd = av_pix_fmt_desc_get(ctx->pix_fmt);
    const std::string key = name + "|" + std::to_string(ctx->width) + "x" + std::to_string(ctx->height) +
                            "|" + (pd ? pd->name : "?");
    TrialBody body;
    std::chrono::milliseconds deadline;
    {
        std::lock_guard lk(g_trialMtx);
        if (const auto it = g_trialCache.find(key); it != g_trialCache.end()) {
            av_dict_free(&opts);
            avcodec_free_context(&ctx);
            if (!it->second) *why = "ya falló el ensayo en esta sesión";
            return it->second;
        }
        body = g_hooks.trial;
        deadline = trialDeadline(g_hooks);
    }
    auto out = std::make_shared<TrialOutcome>();
    g_guardThreads.fetch_add(1, std::memory_order_acq_rel);
    std::thread worker;
    try {
        worker = std::thread(runTrial, ctx, opts, out, std::move(body), name);
    } catch (const std::system_error& e) {
        // Sin hilo no hay ensayo: el codificador no se usa (y no se cachea:
        // la falta de hilos es del momento, no del codificador).
        g_guardThreads.fetch_sub(1, std::memory_order_acq_rel);
        av_dict_free(&opts);
        avcodec_free_context(&ctx);
        *why = std::string("no se pudo lanzar el ensayo: ") + e.what();
        return false;
    }
    bool done = false, ok = false;
    {
        std::unique_lock lk(out->m);
        done = out->cv.wait_for(lk, deadline, [&] { return out->done; });
        if (done) { ok = out->ok; *why = out->why; }
    }
    if (done) {
        worker.join();
    } else {
        // El hilo está dentro del controlador y no hay forma de sacarlo: se
        // suelta (es dueño de todo lo que usa y lo libera si algún día vuelve)
        // y el codificador queda vetado para el resto del proceso. Se avisa:
        // no es un fallo silencioso.
        worker.detach();
        *why = "no respondió en " + std::to_string(deadline.count()) + " ms";
    }
    std::lock_guard lk(g_trialMtx);
    g_trialCache[key] = ok;
    if (!done) {
        ++g_trialsStuck;
        LOGW("exportar: el ensayo de %s se quedó dentro del controlador (%d en este proceso)",
             name.c_str(), g_trialsStuck);
    }
    return ok;
}

// ── codificación vigilada del video (NVENC/QSV/AMF) ───────────────────────
// El controlador puede quedarse dentro de avcodec_send_frame /
// avcodec_receive_packet A MITAD de la exportación, no solo al vaciar. Con un
// codificador por hardware de Windows, el contexto y el fotograma pasan a un
// estado compartido y send/receive corren en un hilo propio; el hilo de video
// convierte el color, entrega el fotograma, espera a que el codificador lo
// acepte y escribe los paquetes. Lo que cuenta es el tiempo SIN PROGRESO
// mientras hay trabajo pendiente (ni un paquete ni un fotograma aceptado), no
// la duración total: una exportación larga pero viva nunca se corta.
constexpr std::chrono::milliseconds kEncodeStall{15000};
constexpr std::chrono::milliseconds kGuardPoll{50};      // cada cuánto mira el hilo de video
constexpr size_t kGuardPackets = 32;                     // reserva: sin asignaciones en el bucle

using EncodeHook = std::function<void(const std::string&, int64_t)>;

std::chrono::milliseconds encodeStall(const HardwareEncoderTestHooks& h) {
    return h.encodeStall.count() > 0 ? h.encodeStall : kEncodeStall;
}

// Estado que comparten el hilo de video y el del codificador. El último que
// lo suelta libera el contexto, el fotograma y los paquetes: si el hilo del
// codificador se abandona, lo libera él al volver (si vuelve), y nunca toca
// nada del Exporter.
struct GuardedEncoder {
    enum class Job { None, Frame, Flush };
    std::mutex m;
    std::condition_variable work;   // hilo de video → codificador
    std::condition_variable done;   // codificador → hilo de video
    AVCodecContext* ctx = nullptr;  // dueño desde que se entrega
    AVFrame* frame = nullptr;       // lo escribe el hilo de video SOLO con el codificador parado
    Job job = Job::None;
    bool busy = false;              // el codificador está dentro de FFmpeg (o del gancho)
    bool quit = false;              // el hilo de video ya no espera: salir tras el trabajo en curso
    bool flushed = false;
    bool broken = false;            // error del codificador (en `error`)
    int64_t framesIn = 0, framesDone = 0;
    uint64_t progress = 0;          // paquetes + trabajos terminados
    std::string error;
    std::vector<AVPacket*> ready;   // codificados y aún no escritos
    std::vector<AVPacket*> spare;   // vacíos, para reutilizar

    GuardedEncoder() {
        ready.reserve(kGuardPackets);
        spare.reserve(kGuardPackets * 2);
    }
    GuardedEncoder(const GuardedEncoder&) = delete;
    GuardedEncoder& operator=(const GuardedEncoder&) = delete;
    ~GuardedEncoder() {
        for (AVPacket* p : ready) av_packet_free(&p);
        for (AVPacket* p : spare) av_packet_free(&p);
        av_frame_free(&frame);
        avcodec_free_context(&ctx);
    }
};

// Recoge todos los paquetes disponibles. `pkt` es el paquete de trabajo del
// hilo: al publicarse se cambia por uno de la reserva (sin asignar si hay).
std::string receivePackets(GuardedEncoder& st, AVPacket*& pkt) {
    for (;;) {
        const int r = avcodec_receive_packet(st.ctx, pkt);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return {};
        if (r < 0) return "el codificador de video falló: " + avErr(r);
        AVPacket* next = nullptr;
        {
            std::lock_guard lk(st.m);
            st.ready.push_back(pkt);
            ++st.progress;
            if (!st.spare.empty()) { next = st.spare.back(); st.spare.pop_back(); }
        }
        if (!next) next = av_packet_alloc();
        pkt = next;
        if (!pkt) return "sin memoria para los paquetes de video";
    }
}

// Cuerpo del hilo del codificador. Los parámetros se mueven a locales de un
// bloque para que todo lo compartido (el estado, los ganchos y lo que
// capturen) esté soltado ANTES de bajar g_guardThreads.
void runGuardedEncoder(std::shared_ptr<GuardedEncoder> stArg, EncodeHook encodeArg, FlushHook flushArg,
                       std::string name) {
    {
        const std::shared_ptr<GuardedEncoder> st = std::move(stArg);
        const EncodeHook encodeHook = std::move(encodeArg);
        const FlushHook flushHook = std::move(flushArg);
        AVPacket* pkt = av_packet_alloc();
        for (;;) {
            GuardedEncoder::Job job = GuardedEncoder::Job::None;
            int64_t index = 0;
            {
                std::unique_lock lk(st->m);
                st->work.wait(lk, [&] { return st->quit || st->job != GuardedEncoder::Job::None; });
                if (st->quit) break;
                job = st->job;
                st->job = GuardedEncoder::Job::None;
                st->busy = true;
                index = st->framesIn - 1;
            }
            std::string error;
            if (!pkt) {
                error = "sin memoria para los paquetes de video";
            } else if (job == GuardedEncoder::Job::Frame) {
                if (encodeHook) encodeHook(name, index);
                const int r = avcodec_send_frame(st->ctx, st->frame);
                error = r < 0 ? "el codificador rechazó un fotograma: " + avErr(r) : receivePackets(*st, pkt);
            } else {
                if (flushHook) flushHook(name);
                avcodec_send_frame(st->ctx, nullptr);
                error = receivePackets(*st, pkt);
            }
            bool stop = false;
            {
                std::lock_guard lk(st->m);
                st->busy = false;
                ++st->progress;
                if (job == GuardedEncoder::Job::Frame) ++st->framesDone;
                else st->flushed = true;
                if (!error.empty()) { st->error = std::move(error); st->broken = true; }
                stop = st->broken || st->flushed || st->quit;
            }
            st->done.notify_all();
            if (stop) break;
        }
        av_packet_free(&pkt);
    }
    g_guardThreads.fetch_sub(1, std::memory_order_acq_rel);
}

// Dueño del hilo del codificador en el lado del hilo de video. Al soltarlo:
// si el codificador está parado, sale y se espera (join, inmediato); si está
// dentro de FFmpeg, se le pide que salga al volver y se suelta (detach).
class GuardedEncoderThread {
public:
    GuardedEncoderThread(std::shared_ptr<GuardedEncoder> st, std::thread t) : st_(std::move(st)), t_(std::move(t)) {}
    GuardedEncoderThread(const GuardedEncoderThread&) = delete;
    GuardedEncoderThread& operator=(const GuardedEncoderThread&) = delete;
    ~GuardedEncoderThread() { release(); }

    // true = se esperó al hilo; false = se soltó (seguía dentro de FFmpeg).
    bool release() {
        if (!t_.joinable()) return true;
        bool busy = false;
        {
            std::lock_guard lk(st_->m);
            st_->quit = true;
            busy = st_->busy;
        }
        st_->work.notify_all();
        if (busy) { t_.detach(); return false; }
        t_.join();
        return true;
    }

private:
    std::shared_ptr<GuardedEncoder> st_;
    std::thread t_;
};
} // namespace

bool isWindowsHardwareEncoder(const std::string& name) {
    auto endsWith = [&](const char* suffix) {
        const size_t n = std::strlen(suffix);
        return name.size() > n && name.compare(name.size() - n, n, suffix) == 0;
    };
    return endsWith("_nvenc") || endsWith("_qsv") || endsWith("_amf");
}

bool hardwareEncoderFits(const std::string& name, uint32_t width, uint32_t height) {
    if (!isWindowsHardwareEncoder(name)) return true;
    // Un suelo común y con margen sobre los mínimos de los fabricantes (NVENC
    // 145×49 en H.264; AMF HEVC 192×128 en Polaris; AMF H.264 declara 64×64,
    // justo el tamaño con el que se colgó el vaciado). Por debajo, el
    // software es instantáneo y no hay nada que ganar arriesgando.
    return width >= kHardwareMinWidth && height >= kHardwareMinHeight;
}

std::string judgeEncoderTrial(const EncoderTrialReport& r) {
    if (!r.error.empty()) return r.error;
    if (!r.drained) return "el vaciado no terminó";
    if (r.packets < kTrialFrames)
        return "entregó " + std::to_string(r.packets) + " de " + std::to_string(kTrialFrames) + " paquetes";
    return {};
}

void setHardwareEncoderTestHooks(HardwareEncoderTestHooks hooks) {
    std::lock_guard lk(g_trialMtx);
    g_hooks = std::move(hooks);
    g_trialCache.clear();   // los veredictos anteriores salieron de otro ensayo
}

void clearHardwareEncoderTestHooks() { setHardwareEncoderTestHooks({}); }

EncoderGuardStats encoderGuardStats() {
    std::lock_guard lk(g_trialMtx);
    return {g_trialsStuck, g_flushesStuck, g_guardThreads.load(std::memory_order_acquire), g_encodesStuck};
}

// El MP3 según la calidad del proyecto: 128 / 192 / 320 kb/s. El tamaño del
// archivo se calcula con este bitrate (no con el del video).
int64_t mp3Bitrate(int quality) {
    static const int64_t kbps[3] = {128000, 192000, 320000};
    return kbps[std::clamp(quality, 0, 2)];
}

// El codificador MP3 de ESTE FFmpeg: LAME (libmp3lame) o shine. Vacío si el
// build no trae ninguno. El de macOS se compila aquí con LAME; el de Windows
// es un binario precompilado: por eso se pregunta, no se supone.
std::string mp3EncoderName() {
    for (const char* n : {"libmp3lame", "shine"})
        if (avcodec_find_encoder_by_name(n)) return n;
    return {};
}

int64_t exportBitrate(const ExportSettings& s) {
    // Bits por píxel y fotograma: normal / alta / máxima. HEVC rinde lo mismo con ~35 % menos.
    static const double bpp[3] = {0.07, 0.12, 0.20};
    // ProRes / DNxHR son intra-frame: necesitan mucho más bitrate que H.264.
    static const double bppProres[3] = {2.0, 3.5, 5.3};
    static const double bppDnxhr[3] = {1.8, 3.0, 4.5};
    if (s.format == "wav") return 48000 * 2 * 24;   // 2.304 Mb/s (PCM 24-bit estéreo)
    // El MP3: 128 / 192 / 320 kb/s según la calidad.
    if (s.format == "mp3") return mp3Bitrate(s.quality);
    if (s.format == "gif") return int64_t(std::clamp(double(s.width) * s.height * std::max(1.0, s.fps) * 0.25, 0.5e6, 20e6));
    if (s.format == "qtrle") return int64_t(std::clamp(double(s.width) * s.height * std::max(1.0, s.fps) * 8.0, 10e6, 1200e6));
    const bool prores = s.format == "prores" || s.format == "prores422";
    const bool dnxhr = s.format == "dnxhr";
    const double mult = prores ? bppProres[std::clamp(s.quality, 0, 2)]
                      : (dnxhr ? bppDnxhr[std::clamp(s.quality, 0, 2)]
                               : bpp[std::clamp(s.quality, 0, 2)]);
    double b = double(s.width) * s.height * std::max(1.0, s.fps) * mult;
    if (s.hevc && !prores && !dnxhr) b *= 0.65;
    return int64_t(std::clamp(b, 1.5e6, 800e6));
}

struct Exporter::Impl {
    AVFormatContext* oc = nullptr;
    AVCodecContext* venc = nullptr;
    AVCodecContext* aenc = nullptr;
    AVStream* vst = nullptr;
    AVStream* ast = nullptr;
    SwsContext* sws = nullptr;
    SwrContext* swr = nullptr;
    AVFrame* vframe = nullptr;
    bool hasAlpha = false;        // el destino conserva canal alfa (ProRes 4444, QTRLE)
    bool hasAlphaPlane = false;   // el codificador admite un cuarto plano YUVA 10/12 bits (ProRes 4444)
    int alphaMax = 1023;          // valor máximo del alfa según los bits del plano
    AVFrame* aframe = nullptr;
    AVPacket* vpkt = nullptr;
    AVPacket* apkt = nullptr;
    bool headerWritten = false;
    // Búfer donde se compone el RGBA premultiplicado sobre el fondo. Solo se
    // usa si el fotograma tiene transparencia.
    std::vector<uint8_t> comp;
};

Exporter::~Exporter() { cancel(); }

TimeUs Exporter::frameTime(int64_t i) const {
    return s_.startUs + frameTimeUs(i, rate_);       // entero: sin deriva en exportaciones largas
}

namespace {
// Fotogramas del tramo, redondeando al más cercano (el criterio de siempre:
// el último fotograma parcial entra si pasa de la mitad). Entero, sin double.
int64_t exportFrameCount(TimeUs duration, FrameRate r) {
    const int64_t perCycle = int64_t(r.den) * kSecondUs;
    const int64_t q = duration / perCycle, rem = duration % perCycle;
    return std::max<int64_t>(1, q * r.num + (rem * r.num + perCycle / 2) / perCycle);
}
} // namespace


// Secuencia de PNG: un archivo por fotograma en una carpeta. No hay video
// (ni audio): es el formato para entregar a composición o a otro programa.
bool Exporter::beginPngSequence(const ExportSettings& s, std::shared_ptr<const Timeline> tl,
                                PathLookup paths, std::string* error) {
    s_ = s;
    s_.width &= ~1u; s_.height &= ~1u;
    tl_ = std::move(tl);
    paths_ = std::move(paths);
    auto bad = [&](const std::string& why) { if (error) *error = why; return false; };
    if (!tl_ || s_.endUs <= s_.startUs || s_.fps <= 0 || s_.width < 16 || s_.height < 16)
        return bad("ajustes de exportación inválidos");
    rate_ = frameRateFromFps(s_.fps);
    total_ = exportFrameCount(s_.endUs - s_.startUs, rate_);

    // La "ruta" es una carpeta: se crea (o se vacía) y dentro van los PNG.
    folder_ = s_.path;
    if (folder_.empty()) return bad("no se indicó la carpeta de la secuencia");
    std::error_code ec;
    std::filesystem::create_directories(folder_, ec);
    if (ec) return bad("no se pudo crear la carpeta " + folder_ + ": " + ec.message());
    for (const auto& e : std::filesystem::directory_iterator(folder_, ec)) {
        const std::string name = e.path().filename().string();
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".png") == 0)
            std::filesystem::remove(e.path(), ec);
    }

    const size_t frameBytes = size_t(s_.width) * s_.height * 4;
    for (size_t i = 0; i < kQueueFrames + 2; ++i) {
        buffers_.push_back(std::make_unique<std::vector<uint8_t>>(frameBytes));
        free_.push_back(buffers_.back().get());
    }
    LOGI("exportar: secuencia de PNG en %s (%lld fotogramas de %ux%u)", folder_.c_str(),
         (long long)total_, s_.width, s_.height);
    videoThread_ = std::thread([this] { pngLoop(); });
    return true;
}

// El hilo de la secuencia: escribe un PNG por fotograma.
void Exporter::pngLoop() {
    int64_t index = 0;
    for (;;) {
        std::vector<uint8_t>* buf = nullptr;
        {
            std::unique_lock lk(qMtx_);
            qCv_.wait(lk, [this] { return !ready_.empty() || inputDone_ || cancel_ || failed_; });
            if (cancel_ || failed_) return;
            if (ready_.empty() && inputDone_) break;
            buf = ready_.front();
            ready_.pop_front();
        }
        // Los PNG llevan alfa recta: el lienzo es premultiplicado.
        dcore::core::unpremultiplyRGBA(buf->data(), buf->size() / 4);
        char name[64];
        std::snprintf(name, sizeof name, "/frame_%05lld.png", (long long)index);
        const std::string path = folder_ + name;
        if (!writePng(path.c_str(), buf->data(), s_.width, s_.height)) {
            fail("no se pudo escribir " + path);
            return;
        }
        { std::lock_guard lk(qMtx_); free_.push_back(buf); }
        qCv_.notify_all();
        ++index;
        encoded_.store(index);
        progressCv_.notify_all();
    }
    encoded_.store(total_);
    progressCv_.notify_all();
}

// Secuencia OpenEXR: un archivo .exr por fotograma (float32 planar GBRAP con alfa).
bool Exporter::beginExrSequence(const ExportSettings& s, std::shared_ptr<const Timeline> tl,
                                PathLookup paths, std::string* error) {
    s_ = s;
    s_.width &= ~1u; s_.height &= ~1u;
    tl_ = std::move(tl);
    paths_ = std::move(paths);
    auto bad = [&](const std::string& why) { if (error) *error = why; close(true); return false; };
    if (!tl_ || s_.endUs <= s_.startUs || s_.fps <= 0 || s_.width < 16 || s_.height < 16)
        return bad("ajustes de exportación inválidos");
    rate_ = frameRateFromFps(s_.fps);
    total_ = exportFrameCount(s_.endUs - s_.startUs, rate_);

    folder_ = s_.path;
    if (folder_.empty()) return bad("no se indicó la carpeta de la secuencia");
    std::error_code ec;
    std::filesystem::create_directories(folder_, ec);
    if (ec) return bad("no se pudo crear la carpeta " + folder_ + ": " + ec.message());
    for (const auto& e : std::filesystem::directory_iterator(folder_, ec)) {
        const std::string name = e.path().filename().string();
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exr") == 0)
            std::filesystem::remove(e.path(), ec);
    }

    const AVCodec* c = avcodec_find_encoder_by_name("exr");
    if (!c) return bad("no hay codificador OpenEXR disponible");
    d_ = new Impl;
    d_->venc = avcodec_alloc_context3(c);
    d_->venc->width = int(s_.width);
    d_->venc->height = int(s_.height);
    d_->venc->time_base = AVRational{1, 1};
    d_->venc->pix_fmt = AV_PIX_FMT_GBRAPF32LE;
    // Un hilo por fotograma para recibir cada paquete .exr de inmediato al enviarlo.
    d_->venc->thread_count = 1;
    AVDictionary* opts = nullptr;
    av_dict_set(&opts, "compression", "zip1", 0);
    const int r = avcodec_open2(d_->venc, c, &opts);
    av_dict_free(&opts);
    if (r < 0) return bad("no se pudo abrir el codificador OpenEXR: " + avErr(r));
    videoEncName_ = "exr";

    d_->vframe = av_frame_alloc();
    d_->vframe->format = AV_PIX_FMT_GBRAPF32LE;
    d_->vframe->width = int(s_.width);
    d_->vframe->height = int(s_.height);
    if (av_frame_get_buffer(d_->vframe, 0) < 0) return bad("sin memoria para OpenEXR");
    d_->vpkt = av_packet_alloc();

    const size_t frameBytes = size_t(s_.width) * s_.height * (s_.wide ? 8 : 4);
    for (size_t i = 0; i < kQueueFrames + 2; ++i) {
        buffers_.push_back(std::make_unique<std::vector<uint8_t>>(frameBytes));
        free_.push_back(buffers_.back().get());
    }
    LOGI("exportar: secuencia OpenEXR en %s (%lld fotogramas de %ux%u)", folder_.c_str(),
         (long long)total_, s_.width, s_.height);
    videoThread_ = std::thread([this] { exrLoop(); });
    return true;
}

void Exporter::exrLoop() {
    int64_t index = 0;
    for (;;) {
        std::vector<uint8_t>* buf = nullptr;
        {
            std::unique_lock lk(qMtx_);
            qCv_.wait(lk, [this] { return !ready_.empty() || inputDone_ || cancel_ || failed_; });
            if (cancel_ || failed_) return;
            if (ready_.empty() && inputDone_) break;
            buf = ready_.front();
            ready_.pop_front();
        }
        if (s_.wide)
            dcore::core::unpremultiplyRGBA16(reinterpret_cast<uint16_t*>(buf->data()), buf->size() / 8);
        else
            dcore::core::unpremultiplyRGBA(buf->data(), buf->size() / 4);

        if (av_frame_make_writable(d_->vframe) < 0) { fail("sin memoria para OpenEXR"); return; }
        const int gStride = d_->vframe->linesize[0] / 4;
        const int bStride = d_->vframe->linesize[1] / 4;
        const int rStride = d_->vframe->linesize[2] / 4;
        const int aStride = d_->vframe->linesize[3] / 4;
        for (uint32_t y = 0; y < s_.height; ++y) {
            float* gp = reinterpret_cast<float*>(d_->vframe->data[0]) + size_t(y) * gStride;
            float* bp = reinterpret_cast<float*>(d_->vframe->data[1]) + size_t(y) * bStride;
            float* rp = reinterpret_cast<float*>(d_->vframe->data[2]) + size_t(y) * rStride;
            float* ap = reinterpret_cast<float*>(d_->vframe->data[3]) + size_t(y) * aStride;
            if (s_.wide) {
                const uint16_t* row = reinterpret_cast<const uint16_t*>(buf->data()) + size_t(y) * s_.width * 4;
                for (uint32_t x = 0; x < s_.width; ++x) {
                    rp[x] = row[x * 4 + 0] / 65535.0f;
                    gp[x] = row[x * 4 + 1] / 65535.0f;
                    bp[x] = row[x * 4 + 2] / 65535.0f;
                    ap[x] = row[x * 4 + 3] / 65535.0f;
                }
            } else {
                const uint8_t* row = buf->data() + size_t(y) * s_.width * 4;
                for (uint32_t x = 0; x < s_.width; ++x) {
                    rp[x] = row[x * 4 + 0] / 255.0f;
                    gp[x] = row[x * 4 + 1] / 255.0f;
                    bp[x] = row[x * 4 + 2] / 255.0f;
                    ap[x] = row[x * 4 + 3] / 255.0f;
                }
            }
        }
        d_->vframe->pts = index;
        if (avcodec_send_frame(d_->venc, d_->vframe) < 0) { fail("el codificador OpenEXR falló"); return; }
        for (;;) {
            const int r = avcodec_receive_packet(d_->venc, d_->vpkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) { fail("error codificando OpenEXR: " + avErr(r)); return; }
            const int64_t fidx = d_->vpkt->pts >= 0 ? d_->vpkt->pts : index;
            char name[64];
            std::snprintf(name, sizeof name, "/frame_%05lld.exr", (long long)fidx);
            const std::string path = folder_ + name;
            std::FILE* f = std::fopen(path.c_str(), "wb");
            const bool wrote = f && std::fwrite(d_->vpkt->data, 1, size_t(d_->vpkt->size), f) == size_t(d_->vpkt->size);
            if (f) std::fclose(f);
            av_packet_unref(d_->vpkt);
            if (!wrote) { fail("no se pudo escribir " + path); return; }
        }
        { std::lock_guard lk(qMtx_); free_.push_back(buf); }
        qCv_.notify_all();
        ++index;
        encoded_.store(index);
        progressCv_.notify_all();
    }
    // Vaciar el codificador al terminar.
    avcodec_send_frame(d_->venc, nullptr);
    for (;;) {
        const int r = avcodec_receive_packet(d_->venc, d_->vpkt);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF || r < 0) break;
        const int64_t fidx = d_->vpkt->pts >= 0 ? d_->vpkt->pts : index++;
        char name[64];
        std::snprintf(name, sizeof name, "/frame_%05lld.exr", (long long)fidx);
        const std::string path = folder_ + name;
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (f) { std::fwrite(d_->vpkt->data, 1, size_t(d_->vpkt->size), f); std::fclose(f); }
        av_packet_unref(d_->vpkt);
    }
    encoded_.store(total_);
    progressCv_.notify_all();
}

// Exportación de solo audio: WAV PCM 24-bit estéreo 48 kHz (sin GPU).
bool Exporter::beginWavAudio(const ExportSettings& s, std::shared_ptr<const Timeline> tl,
                             PathLookup paths, std::string* error) {
    s_ = s;
    s_.audio = true;
    audioOnly_ = true;
    tl_ = std::move(tl);
    paths_ = std::move(paths);
    auto bad = [&](const std::string& why) { if (error) *error = why; close(true); return false; };
    if (!tl_ || s_.endUs <= s_.startUs) return bad("ajustes de exportación inválidos");
    rate_ = frameRateFromFps(s_.fps > 0 ? s_.fps : 30.0);
    total_ = 0;

    d_ = new Impl;
    tmpPath_ = s_.path + ".parcial";
    int r = avformat_alloc_output_context2(&d_->oc, nullptr, "wav", s_.path.c_str());
    if (r < 0 || !d_->oc) return bad("no se pudo crear el contenedor WAV");
    if constexpr (std::is_array_v<decltype(d_->oc->url)>) {
        std::snprintf(d_->oc->url, sizeof(d_->oc->url), "%s", tmpPath_.c_str());
    } else {
        av_free(d_->oc->url);
        d_->oc->url = av_strdup(tmpPath_.c_str());
    }

    const AVCodec* c = avcodec_find_encoder_by_name("pcm_s24le");
    if (!c) c = avcodec_find_encoder_by_name("pcm_s16le");
    if (!c) return bad("no hay codificador PCM WAV disponible");
    AVCodecContext* ctx = avcodec_alloc_context3(c);
    ctx->sample_rate = kAudioRate;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    av_channel_layout_copy(&ctx->ch_layout, &stereo);
    ctx->sample_fmt = (std::string(c->name) == "pcm_s24le") ? AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16;
    ctx->time_base = AVRational{1, kAudioRate};
    if ((r = avcodec_open2(ctx, c, nullptr)) < 0) {
        avcodec_free_context(&ctx);
        return bad("no se pudo abrir el codificador WAV: " + avErr(r));
    }
    d_->aenc = ctx;
    audioEncName_ = c->name;
    videoEncName_ = "wav";

    d_->ast = avformat_new_stream(d_->oc, nullptr);
    avcodec_parameters_from_context(d_->ast->codecpar, d_->aenc);
    d_->ast->time_base = d_->aenc->time_base;
    if (swr_alloc_set_opts2(&d_->swr, &d_->aenc->ch_layout, d_->aenc->sample_fmt, kAudioRate,
                            &stereo, AV_SAMPLE_FMT_FLT, kAudioRate, 0, nullptr) < 0 || swr_init(d_->swr) < 0)
        return bad("no se pudo preparar el audio WAV");
    d_->aframe = av_frame_alloc();
    d_->aframe->format = d_->aenc->sample_fmt;
    av_channel_layout_copy(&d_->aframe->ch_layout, &d_->aenc->ch_layout);
    d_->aframe->sample_rate = kAudioRate;
    d_->aframe->nb_samples = 1024;
    if (av_frame_get_buffer(d_->aframe, 0) < 0) return bad("sin memoria para el audio WAV");
    d_->apkt = av_packet_alloc();

    if (!(d_->oc->oformat->flags & AVFMT_NOFILE) && (r = avio_open(&d_->oc->pb, tmpPath_.c_str(), AVIO_FLAG_WRITE)) < 0)
        return bad("no se pudo crear " + s_.path + ": " + avErr(r));
    if ((r = avformat_write_header(d_->oc, nullptr)) < 0)
        return bad("no se pudo escribir la cabecera WAV: " + avErr(r));
    d_->headerWritten = true;

    LOGI("exportar: solo audio WAV (%s, %d Hz estéreo) → %s", audioEncName_.c_str(), kAudioRate, s_.path.c_str());
    measureLoudness();
    audioThread_ = std::thread([this] { audioLoop(); });
    return true;
}

// Exportación de solo audio: MP3 (MPEG-1 Layer III) a 48 kHz estéreo.
//
// El codificador NO se da por hecho: depende de cómo se compiló el FFmpeg.
// El de macOS lo compila este repositorio con LAME (libmp3lame, LGPL-2.0); el
// de Windows es un binario precompilado que puede o no traerlo. Se elige en
// tiempo de ejecución (libmp3lame → shine) y, si no hay ninguno, la
// exportación falla con un mensaje que dice qué recompilar —no con el error
// en crudo de FFmpeg.
//
// El resto es el MISMO camino que el WAV: el mezclador del núcleo, el ducking
// del proyecto y la normalización de sonoridad (EBU R128) son los mismos.
bool Exporter::beginMp3Audio(const ExportSettings& s, std::shared_ptr<const Timeline> tl,
                              PathLookup paths, std::string* error) {
    s_ = s;
    s_.audio = true;
    audioOnly_ = true;
    tl_ = std::move(tl);
    paths_ = std::move(paths);
    auto bad = [&](const std::string& why) { if (error) *error = why; close(true); return false; };
    if (!tl_ || s_.endUs <= s_.startUs) return bad("ajustes de exportación inválidos");
    rate_ = frameRateFromFps(s_.fps > 0 ? s_.fps : 30.0);
    total_ = 0;

    const AVCodec* c = nullptr;
    std::string nombre;
    for (const char* n : {"libmp3lame", "shine"}) {
        c = avcodec_find_encoder_by_name(n);
        if (c) { nombre = n; break; }
    }
    if (!c)
        return bad("este FFmpeg no lleva codificador MP3 (ni libmp3lame ni shine): "
                   "recompílalo con --enable-libmp3lame (LAME es LGPL-2.0) para poder exportar MP3");

    d_ = new Impl;
    tmpPath_ = s_.path + ".parcial";
    int r = avformat_alloc_output_context2(&d_->oc, nullptr, "mp3", s_.path.c_str());
    if (r < 0 || !d_->oc) return bad("no se pudo crear el contenedor MP3");
    if constexpr (std::is_array_v<decltype(d_->oc->url)>) {
        std::snprintf(d_->oc->url, sizeof(d_->oc->url), "%s", tmpPath_.c_str());
    } else {
        av_free(d_->oc->url);
        d_->oc->url = av_strdup(tmpPath_.c_str());
    }

    AVCodecContext* ctx = avcodec_alloc_context3(c);
    if (!ctx) return bad("no se pudo crear el contexto del codificador MP3");
    // 48 kHz, la frecuencia del mezclador: el MPEG-1 Layer III la admite, así
    // que no hay que remuestrear a 44,1 kHz (eso solo añadiría ruido).
    ctx->sample_rate = kAudioRate;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    av_channel_layout_copy(&ctx->ch_layout, &stereo);
    // El codificador MP3 trabaja en PLANAR (S16P/FLTP/S32P): el remuestreador
    // pasa la mezcla intercalada del núcleo a lo que pida el codificador.
    const auto sfs = supported<AVSampleFormat>(c, AV_CODEC_CONFIG_SAMPLE_FORMAT);
    ctx->sample_fmt = sfs.empty() ? AV_SAMPLE_FMT_S16P : sfs.front();
    for (AVSampleFormat f : sfs)
        if (f == AV_SAMPLE_FMT_S16P || f == AV_SAMPLE_FMT_FLTP || f == AV_SAMPLE_FMT_S32P) { ctx->sample_fmt = f; break; }
    ctx->bit_rate = mp3Bitrate(s_.quality);
    ctx->time_base = AVRational{1, kAudioRate};
    if ((r = avcodec_open2(ctx, c, nullptr)) < 0) {
        avcodec_free_context(&ctx);
        return bad("no se pudo abrir el codificador MP3 (" + nombre + "): " + avErr(r));
    }
    d_->aenc = ctx;
    audioEncName_ = nombre;   // el log dice qué codificador se usó
    videoEncName_ = "mp3";

    d_->ast = avformat_new_stream(d_->oc, nullptr);
    avcodec_parameters_from_context(d_->ast->codecpar, d_->aenc);
    d_->ast->time_base = d_->aenc->time_base;
    if (swr_alloc_set_opts2(&d_->swr, &d_->aenc->ch_layout, d_->aenc->sample_fmt, kAudioRate,
                            &stereo, AV_SAMPLE_FMT_FLT, kAudioRate, 0, nullptr) < 0 || swr_init(d_->swr) < 0)
        return bad("no se pudo preparar el audio MP3");
    d_->aframe = av_frame_alloc();
    d_->aframe->format = d_->aenc->sample_fmt;
    av_channel_layout_copy(&d_->aframe->ch_layout, &d_->aenc->ch_layout);
    d_->aframe->sample_rate = kAudioRate;
    // La trama del MP3: 1152 muestras (MPEG-1 Layer III). Si el codificador no
    // lo declara, 1152 es el tamaño de trama del Layer III.
    d_->aframe->nb_samples = d_->aenc->frame_size > 0 ? d_->aenc->frame_size : 1152;
    if (av_frame_get_buffer(d_->aframe, 0) < 0) return bad("sin memoria para el audio MP3");
    d_->apkt = av_packet_alloc();

    if (!(d_->oc->oformat->flags & AVFMT_NOFILE) && (r = avio_open(&d_->oc->pb, tmpPath_.c_str(), AVIO_FLAG_WRITE)) < 0)
        return bad("no se pudo crear " + s_.path + ": " + avErr(r));
    if ((r = avformat_write_header(d_->oc, nullptr)) < 0)
        return bad("no se pudo escribir la cabecera MP3: " + avErr(r));
    d_->headerWritten = true;

    LOGI("exportar: solo audio MP3 (%s, %d Hz estéreo, %lld kb/s) → %s", audioEncName_.c_str(), kAudioRate,
         (long long)(ctx->bit_rate / 1000), s_.path.c_str());
    measureLoudness();
    audioThread_ = std::thread([this] { audioLoop(); });
    return true;
}

void Exporter::fail(const std::string& why) {
    if (!failed_.exchange(true)) { error_ = why; LOGW("exportar: %s", why.c_str()); }
    qCv_.notify_all();
    progressCv_.notify_all();
}

bool Exporter::begin(const ExportSettings& s, std::shared_ptr<const Timeline> tl, PathLookup paths, std::string* error) {
    if (s.format == "png") return beginPngSequence(s, std::move(tl), std::move(paths), error);
    if (s.format == "exr") return beginExrSequence(s, std::move(tl), std::move(paths), error);
    if (s.format == "wav") return beginWavAudio(s, std::move(tl), std::move(paths), error);
    if (s.format == "mp3") return beginMp3Audio(s, std::move(tl), std::move(paths), error);
    s_ = s;
    if (s_.format == "gif") s_.audio = false;
    audioOnly_ = false;
    s_.width &= ~1u; s_.height &= ~1u;
    tl_ = std::move(tl);
    paths_ = std::move(paths);
    auto bad = [&](const std::string& why) { if (error) *error = why; close(true); return false; };
    if (!tl_ || s_.endUs <= s_.startUs || s_.fps <= 0 || s_.width < 16 || s_.height < 16) return bad("ajustes de exportación inválidos");
    rate_ = frameRateFromFps(s_.fps);
    total_ = exportFrameCount(s_.endUs - s_.startUs, rate_);

    d_ = new Impl;
    // Se escribe a un archivo temporal y se renombra al terminar. El CONTEXTO
    // se abre con la ruta original (FFmpeg deduce el formato de la
    // extensión: .mp4, .mov…), pero el archivo se escribe aparte.
    tmpPath_ = s_.path + ".parcial";
    int r = avformat_alloc_output_context2(&d_->oc, nullptr, nullptr, s_.path.c_str());
    if (r < 0 || !d_->oc) return bad("no se reconoce el formato de " + s_.path);
    // El muxer puede reabrir el archivo al final (el MP4 con faststart
    // reescribe el mdat para dejar el moov al principio): tiene que hacerlo
    // sobre el TEMPORAL, no sobre la ruta final (que todavía no existe).
    //
    // OJO: AVFormatContext::url es un char* en FFmpeg 8 (un char[1024] antes),
    // así que hay que liberar la memoria y duplicar la cadena; con un array
    // sería un snprintf. Se hace con if constexpr para las dos versiones.
    if constexpr (std::is_array_v<decltype(d_->oc->url)>) {
        std::snprintf(d_->oc->url, sizeof(d_->oc->url), "%s", tmpPath_.c_str());
    } else {
        av_free(d_->oc->url);
        d_->oc->url = av_strdup(tmpPath_.c_str());
    }

    // ── video ─────────────────────────────────────────────────────────
    const char* const h264[] = {
#if defined(__APPLE__)
        "h264_videotoolbox",
#elif defined(_WIN32)
        "h264_nvenc", "h264_qsv", "h264_amf", "h264_mf",
#endif
#if !defined(DCORE_FFMPEG_LGPL)
        "libx264",          // solo en compilaciones de desarrollo (FFmpeg GPL)
#endif
#if defined(_WIN32)
        // Software (BSD) si el FFmpeg lo trae: el último recurso cuando el
        // hardware no vale para el tamaño y Media Foundation tampoco abre.
        "libopenh264",
#endif
        nullptr};
    const char* const hevc[] = {
#if defined(__APPLE__)
        "hevc_videotoolbox",
#elif defined(_WIN32)
        "hevc_nvenc", "hevc_qsv", "hevc_amf", "hevc_mf",
#endif
#if !defined(DCORE_FFMPEG_LGPL)
        "libx265",          // solo en compilaciones de desarrollo (FFmpeg GPL)
#endif
        nullptr};
    // La cadencia del contenedor es el racional exacto: 29.97 → 30000/1001
    // (antes av_d2q daba 2997/100, que no es NTSC).
    const AVRational fr{rate_.num, rate_.den};
    const int64_t bitrate = exportBitrate(s_);
    // ProRes: el estándar de entrega en motion graphics (con alfa).
    // El codificador de Apple (VideoToolbox) es el de hardware: va primero ✓
    // (el de software, prores_ks, solo si la máquina no lo trae).
    const char* const prores[] = {"prores_videotoolbox", "prores_ks", "prores_aw", "prores_2", nullptr};
    // ProRes 422 (10 bits, sin alfa): lo puede hacer el codificador POR
    // HARDWARE de Apple ✓ (el 4444 con alfa necesita un CVPixelBuffer ✗).
    const char* const prores422[] = {"prores_videotoolbox", "prores_ks", "prores_2", nullptr};
    const char* const dnxhr[] = {"dnxhd", nullptr};
    const char* const qtrle[] = {"qtrle", nullptr};
    const char* const gif[] = {"gif", nullptr};
    const char* const* encoders = (s.format == "prores") ? prores
                              : (s.format == "prores422") ? prores422
                              : (s.format == "dnxhr") ? dnxhr
                              : (s.format == "qtrle") ? qtrle
                              : (s.format == "gif") ? gif
                              : (s_.hevc ? hevc : h264);
    // Configura un contexto de codificador (sin abrirlo) con los ajustes de
    // la exportación. Se usa dos veces con un codificador por hardware de
    // Windows: para el ENSAYO (un contexto desechable) y para el de verdad.
    auto configure = [&](const AVCodec* c, const std::string& n, AVDictionary** opts) -> AVCodecContext* {
        AVCodecContext* ctx = avcodec_alloc_context3(c);
        if (!ctx) return nullptr;
        ctx->width = int(s_.width); ctx->height = int(s_.height);
        ctx->time_base = av_inv_q(fr);
        ctx->framerate = fr;
        const auto fmts = supported<AVPixelFormat>(c, AV_CODEC_CONFIG_PIX_FORMAT);
        if (s.format == "prores422") {
            ctx->pix_fmt = AV_PIX_FMT_P210LE;
        } else if (s.format == "dnxhr") {
            // DNxHR HQX (calidad 2) va a 10 bits 4:2:2; SQ/HQ van a 8 bits 4:2:2.
            ctx->pix_fmt = (s_.quality >= 2) ? AV_PIX_FMT_YUV422P10LE : AV_PIX_FMT_YUV422P;
        } else if (s.format == "qtrle") {
            // QuickTime Animation sin pérdida con canal alfa (ARGB).
            ctx->pix_fmt = AV_PIX_FMT_ARGB;
        } else if (s.format == "gif") {
            ctx->pix_fmt = AV_PIX_FMT_RGB8;
        } else if (s.format == "prores") {
            // ProRes 4444 con canal alfa. En HDR (PQ/HLG) el plano va a 12
            // bits: con 10 el código PQ pierde precisión en las sombras y el
            // resultado no coincide con la fuente. Si el codificador no
            // admite 12 bits (el de hardware en algunos equipos), se cae a
            // 10 bits: sale PQ igualmente, solo con menos margen.
            auto has = [&](AVPixelFormat f) { return std::find(fmts.begin(), fmts.end(), f) != fmts.end(); };
            AVPixelFormat pick = AV_PIX_FMT_YUVA444P10LE;
            if (s_.hdr) {
                if (has(AV_PIX_FMT_YUVA444P12LE)) pick = AV_PIX_FMT_YUVA444P12LE;
                else if (has(AV_PIX_FMT_YUV444P12LE)) pick = AV_PIX_FMT_YUV444P12LE;
            }
            if (!has(pick)) pick = has(AV_PIX_FMT_YUVA444P10LE) ? AV_PIX_FMT_YUVA444P10LE : AV_PIX_FMT_YUV444P10LE;
            ctx->pix_fmt = pick;
        } else {
            ctx->pix_fmt = fmts.empty() || std::find(fmts.begin(), fmts.end(), AV_PIX_FMT_NV12) != fmts.end()
                         ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
        }
        if (getenv("DCORE_EXPORT_DEBUG")) {
            std::string fmtsList;
            for (auto f : fmts) fmtsList += std::string(av_pix_fmt_desc_get(f)->name) + " ";
            LOGI("exportar: %s admite [%s]", c->name, fmtsList.c_str());
        }
        const bool autoBitrate = std::string(c->name) == "prores_videotoolbox"
                              || s_.format == "dnxhr" || s_.format == "qtrle" || s_.format == "gif";
        if (!autoBitrate) {
            ctx->bit_rate = bitrate;
            ctx->rc_max_rate = bitrate * 3 / 2;
            ctx->rc_buffer_size = int(std::min<int64_t>(INT32_MAX, bitrate * 2));
        }
        ctx->gop_size = (s_.format == "dnxhr" || s_.format == "qtrle")
                      ? 1
                      : std::max(1, int(std::lround(s_.fps * 2)));
        ctx->color_primaries = s_.hdr ? AVCOL_PRI_BT2020 : AVCOL_PRI_BT709;
        ctx->color_trc = s_.hdr ? (s_.transfer == 2 ? AVCOL_TRC_ARIB_STD_B67 : AVCOL_TRC_SMPTE2084)
                                : AVCOL_TRC_BT709;
        ctx->colorspace = s_.hdr ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
        ctx->color_range = (s_.format == "qtrle" || s_.format == "gif") ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
        ctx->thread_count = 0;
        if (d_->oc->oformat->flags & AVFMT_GLOBALHEADER) ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (n.find("videotoolbox") != std::string::npos) {
            av_dict_set(opts, "allow_sw", "1", 0);       // si el hardware está ocupado, no fallar
            av_dict_set(opts, "realtime", "0", 0);
            av_dict_set(opts, "prio_speed", "0", 0);
            const bool proresFmt = s_.format == "prores" || s_.format == "prores422";
            if (!s_.hevc && !proresFmt) av_dict_set(opts, "profile", "high", 0);
        } else if (n == "dnxhd") {
            const char* prof = s_.quality >= 2 ? "dnxhr_hqx" : (s_.quality == 1 ? "dnxhr_hq" : "dnxhr_sq");
            av_dict_set(opts, "profile", prof, 0);
        } else if (n == "libx264" || n == "libx265") {
            av_dict_set(opts, "preset", s_.quality >= 2 ? "slow" : "medium", 0);
        }
        return ctx;
    };
    for (const char* const* name = encoders; *name && !d_->venc; ++name) {
        const AVCodec* c = avcodec_find_encoder_by_name(*name);
        if (!c) continue;
        const std::string n = *name;
        const bool windowsHw = isWindowsHardwareEncoder(n);
        if (windowsHw && !hardwareEncoderFits(n, s_.width, s_.height)) {
            LOGI("exportar: %s se salta (%ux%u por debajo del mínimo del hardware)", *name, s_.width, s_.height);
            continue;
        }
        if (windowsHw) {
            AVDictionary* probeOpts = nullptr;
            AVCodecContext* probeCtx = configure(c, n, &probeOpts);
            if (!probeCtx) { av_dict_free(&probeOpts); continue; }
            std::string why;
            if (!trialEncoder(probeCtx, probeOpts, n, &why)) {   // se queda con los dos
                LOGW("exportar: %s descartado en el ensayo (%s), se prueba otro", *name, why.c_str());
                continue;
            }
        }
        AVDictionary* opts = nullptr;
        AVCodecContext* ctx = configure(c, n, &opts);
        if (ctx && (r = avcodec_open2(ctx, c, &opts)) == 0) { d_->venc = ctx; videoEncName_ = n; }
        else {
            LOGW("exportar: %s no abrió (%s), se prueba otro", *name, ctx ? avErr(r).c_str() : "sin memoria");
            avcodec_free_context(&ctx);
        }
        av_dict_free(&opts);
    }
    if (!d_->venc) {
        const std::string label = !s_.format.empty() ? s_.format : (s_.hevc ? "HEVC" : "H.264");
        return bad("no hay codificador " + label + " disponible");
    }
    d_->vst = avformat_new_stream(d_->oc, nullptr);
    if (getenv("DCORE_EXPORT_DEBUG"))
        LOGI("exportar: codificador %s, píxeles %s", d_->venc->codec ? d_->venc->codec->name : "?",
             av_pix_fmt_desc_get(d_->venc->pix_fmt)->name);
    avcodec_parameters_from_context(d_->vst->codecpar, d_->venc);
    d_->vst->time_base = d_->venc->time_base;
    d_->vst->avg_frame_rate = fr;
    if (s_.hevc) d_->vst->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1');   // lo exige QuickTime / iPhone

    // ¿El formato del codificador tiene plano alfa (ProRes 4444)? Entonces
    // hay dos cosas que hacer a mano, porque swscale no las hace bien:
    //  - el fondo NO se compone (si no, la transparencia se pierde);
    //  - el plano alfa se escribe a mano (swscale escala mal el alfa de
    //    YUVA a más de 8 bits: 128/255 salía como 2/1023).
    {
        const AVPixFmtDescriptor* de = av_pix_fmt_desc_get(d_->venc->pix_fmt);
        d_->hasAlpha = de && (de->flags & AV_PIX_FMT_FLAG_ALPHA);
        d_->hasAlphaPlane = d_->hasAlpha && de->nb_components == 4 && (de->flags & AV_PIX_FMT_FLAG_PLANAR);
        d_->alphaMax = (d_->venc->pix_fmt == AV_PIX_FMT_YUVA444P12LE) ? 4095 : 1023;
    }

    // Color: RGBA de la GPU → NV12/YUV420P BT.709 rango de video, en varios hilos.
    d_->sws = sws_alloc_context();
    av_opt_set_int(d_->sws, "srcw", s_.width, 0);
    av_opt_set_int(d_->sws, "srch", s_.height, 0);
    av_opt_set_int(d_->sws, "src_format", s_.wide ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA, 0);
    av_opt_set_int(d_->sws, "dstw", s_.width, 0);
    av_opt_set_int(d_->sws, "dsth", s_.height, 0);
    // Con plano alfa, swscale convierte solo el color (el alfa va aparte):
    // el destino de color es el mismo YUV 4:4:4 de 10/12 bits, sin el
    // cuarto plano, que se escribe a mano.
    enum AVPixelFormat colorFmt = d_->venc->pix_fmt;
    if (d_->hasAlphaPlane)
        colorFmt = (d_->venc->pix_fmt == AV_PIX_FMT_YUVA444P12LE) ? AV_PIX_FMT_YUV444P12LE : AV_PIX_FMT_YUV444P10LE;
    av_opt_set_int(d_->sws, "dst_format", colorFmt, 0);
    av_opt_set_int(d_->sws, "sws_flags", SWS_BILINEAR | SWS_ACCURATE_RND, 0);
    av_opt_set_int(d_->sws, "threads", std::clamp<int>(int(std::thread::hardware_concurrency()) / 2, 1, 8), 0);
    if (sws_init_context(d_->sws, nullptr, nullptr) < 0) return bad("no se pudo preparar la conversión de color");
    // La matriz de color: BT.2020 para el HDR, BT.709 para el resto. (En el
    // camino ancho la conversión es a mano; esto solo afecta al resto.)
    const int* colorTable = s_.hdr ? sws_getCoefficients(SWS_CS_BT2020)
                                   : sws_getCoefficients(SWS_CS_ITU709);
    sws_setColorspaceDetails(d_->sws, colorTable, 1, colorTable, 0, 0, 1 << 16, 1 << 16);
    d_->vframe = av_frame_alloc();
    d_->vframe->format = d_->venc->pix_fmt;
    d_->vframe->width = int(s_.width);
    d_->vframe->height = int(s_.height);
    d_->vframe->color_range = AVCOL_RANGE_MPEG;
    d_->vframe->colorspace = s_.hdr ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
    d_->vframe->color_primaries = s_.hdr ? AVCOL_PRI_BT2020 : AVCOL_PRI_BT709;
    d_->vframe->color_trc = s_.hdr ? (s_.transfer == 2 ? AVCOL_TRC_ARIB_STD_B67 : AVCOL_TRC_SMPTE2084)
                                   : AVCOL_TRC_BT709;
    if (av_frame_get_buffer(d_->vframe, 0) < 0) return bad("sin memoria para el fotograma");
    d_->vpkt = av_packet_alloc();

    // ── audio ─────────────────────────────────────────────────────────
    if (s_.audio) {
        for (const char* name : {
#if defined(__APPLE__)
                 "aac_at",          // AudioToolbox: el AAC de Apple, mejor que el interno
#endif
                 "aac"}) {
            const AVCodec* c = avcodec_find_encoder_by_name(name);
            if (!c) continue;
            AVCodecContext* ctx = avcodec_alloc_context3(c);
            ctx->sample_rate = kAudioRate;
            AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            av_channel_layout_copy(&ctx->ch_layout, &stereo);
            const auto sfs = supported<AVSampleFormat>(c, AV_CODEC_CONFIG_SAMPLE_FORMAT);
            ctx->sample_fmt = sfs.empty() ? AV_SAMPLE_FMT_FLTP : sfs.front();
            for (AVSampleFormat f : sfs) if (f == AV_SAMPLE_FMT_FLTP || f == AV_SAMPLE_FMT_FLT) { ctx->sample_fmt = f; break; }
            ctx->bit_rate = s_.quality >= 2 ? 320000 : 192000;
            ctx->time_base = AVRational{1, kAudioRate};
            if (d_->oc->oformat->flags & AVFMT_GLOBALHEADER) ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            if ((r = avcodec_open2(ctx, c, nullptr)) == 0) { d_->aenc = ctx; audioEncName_ = name; break; }
            LOGW("exportar: %s no abrió (%s)", name, avErr(r).c_str());
            avcodec_free_context(&ctx);
        }
        if (!d_->aenc) return bad("no hay codificador AAC disponible");
        d_->ast = avformat_new_stream(d_->oc, nullptr);
        avcodec_parameters_from_context(d_->ast->codecpar, d_->aenc);
        d_->ast->time_base = d_->aenc->time_base;
        const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&d_->swr, &d_->aenc->ch_layout, d_->aenc->sample_fmt, kAudioRate,
                                &stereo, AV_SAMPLE_FMT_FLT, kAudioRate, 0, nullptr) < 0 || swr_init(d_->swr) < 0)
            return bad("no se pudo preparar el audio");
        d_->aframe = av_frame_alloc();
        d_->aframe->format = d_->aenc->sample_fmt;
        av_channel_layout_copy(&d_->aframe->ch_layout, &d_->aenc->ch_layout);
        d_->aframe->sample_rate = kAudioRate;
        d_->aframe->nb_samples = d_->aenc->frame_size > 0 ? d_->aenc->frame_size : 1024;
        if (av_frame_get_buffer(d_->aframe, 0) < 0) return bad("sin memoria para el audio");
        d_->apkt = av_packet_alloc();
    }

    // ── archivo ───────────────────────────────────────────────────────
    if (!(d_->oc->oformat->flags & AVFMT_NOFILE) && (r = avio_open(&d_->oc->pb, tmpPath_.c_str(), AVIO_FLAG_WRITE)) < 0)
        return bad("no se pudo crear " + s_.path + ": " + avErr(r));
    AVDictionary* mux = nullptr;
    if (s_.format != "gif")
        av_dict_set(&mux, "movflags", "+faststart", 0);   // el índice al principio: se reproduce mientras descarga
    r = avformat_write_header(d_->oc, &mux);
    av_dict_free(&mux);
    if (r < 0) return bad("no se pudo escribir la cabecera: " + avErr(r));
    d_->headerWritten = true;

    const size_t frameBytes = size_t(s_.width) * s_.height * (s_.wide ? 8 : 4);
    for (size_t i = 0; i < kQueueFrames + 2; ++i) {
        buffers_.push_back(std::make_unique<std::vector<uint8_t>>(frameBytes));
        free_.push_back(buffers_.back().get());
    }
    LOGI("exportar: %ux%u %.3f fps, %lld fotogramas, %s %.1f Mb/s%s%s → %s", s_.width, s_.height, s_.fps,
         (long long)total_, videoEncName_.c_str(), double(bitrate) / 1e6, d_->aenc ? ", audio " : "",
         d_->aenc ? audioEncName_.c_str() : "", s_.path.c_str());
    // Antes de exportar: si hay que normalizar la sonoridad, se mide el
    // programa (un pase de audio, sin codificar) para saber cuánta ganancia
    // hace falta. Va antes de arrancar los hilos: la medición no necesita
    // ni el video ni el codificador de audio.
    if (d_->aenc) measureLoudness();
    videoThread_ = std::thread([this] { videoLoop(); });
    if (d_->aenc) audioThread_ = std::thread([this] { audioLoop(); });
    return true;
}

std::vector<uint8_t>* Exporter::acquire() {
    std::unique_lock lk(qMtx_);
    qCv_.wait(lk, [this] { return !free_.empty() || cancel_ || failed_; });
    if (cancel_ || failed_) return nullptr;
    auto* b = free_.front();
    free_.pop_front();
    return b;
}

void Exporter::submit(std::vector<uint8_t>* frame) {
    { std::lock_guard lk(qMtx_); ready_.push_back(frame); }
    qCv_.notify_all();
}

// ── hilo de video: color + codificador + mux ───────────────────────────
std::vector<uint8_t>* Exporter::nextReady(bool& ended) {
    std::unique_lock lk(qMtx_);
    qCv_.wait(lk, [this] { return !ready_.empty() || inputDone_ || cancel_ || failed_; });
    ended = false;
    if (cancel_ || failed_) return nullptr;
    if (ready_.empty()) { ended = true; return nullptr; }   // inputDone_ y nada pendiente
    std::vector<uint8_t>* buf = ready_.front();
    ready_.pop_front();
    return buf;
}

bool Exporter::convertFrame(std::vector<uint8_t>* buf, AVFrame* frame) {
    const auto fmt = static_cast<AVPixelFormat>(frame->format);
    // Si el destino tiene canal alfa, el lienzo premultiplicado se
    // deshace antes de convertir (si no, el alfa va doblemente aplicado).
    const int bytesPerPixel = s_.wide ? 8 : 4;
    if (d_->hasAlpha) {
        if (s_.wide)
            dcore::core::unpremultiplyRGBA16(reinterpret_cast<uint16_t*>(buf->data()), buf->size() / 8);
        else
            dcore::core::unpremultiplyRGBA(buf->data(), buf->size() / 4);
    }
    const uint8_t* src[4] = {buf->data(), nullptr, nullptr, nullptr};
    const int srcStride[4] = {int(s_.width) * bytesPerPixel, 0, 0, 0};
    // Composición sobre el fondo si el fotograma tiene transparencia.
    // Con canal alfa NO se compone: el fondo se quedaría pegado al
    // video y la transparencia se perdería.
    const size_t pixels = size_t(s_.width) * s_.height;
    if (!d_->hasAlpha && !s_.wide && s_.background != 0 && !frameIsOpaque(buf->data(), pixels)) {
        if (d_->comp.size() != pixels * 4) d_->comp.resize(pixels * 4);
        compositeOverBackground(buf->data(), d_->comp.data(), pixels, s_.background);
        src[0] = d_->comp.data();
    }
    if (s_.wide) {
        // A mano: swscale se rompe con un origen de 16 bits.
        if (av_frame_make_writable(frame) < 0) { fail("no se pudo preparar el fotograma"); return false; }
        const uint16_t* rgba16 = reinterpret_cast<const uint16_t*>(src[0]);
        const int yStride = frame->linesize[0] / 2;
        const int uStride = frame->linesize[1] / 2;
        const int vStride = frame->linesize[2] / 2;
        const int aStride = frame->linesize[3] / 2;
        // El codificador puede pedir 10 o 12 bits (ProRes 4444 usa 12):
        // la escala del plano tiene que ser la suya, no 1023 fijo.
        const int bits = (fmt == AV_PIX_FMT_YUVA444P12LE || fmt == AV_PIX_FMT_YUV444P12LE) ? 12 : 10;
        const double depthScale = double(int64_t(1) << (bits - 10));
        const double maxCode = double((int64_t(1) << bits) - 1);
        const double yOff = 64.0 * depthScale, yRange = 876.0 * depthScale;
        const double cOff = 512.0 * depthScale, cRange = 448.0 * depthScale;
        // BT.2020 para HDR; BT.709 para el resto.
        const double kr = s_.hdr ? 0.2627 : 0.2126;
        const double kb = s_.hdr ? 0.0593 : 0.0722;
        for (uint32_t y = 0; y < s_.height; ++y) {
            uint16_t* yp = reinterpret_cast<uint16_t*>(frame->data[0]) + size_t(y) * yStride;
            uint16_t* up = reinterpret_cast<uint16_t*>(frame->data[1]) + size_t(y) * uStride;
            uint16_t* vp = reinterpret_cast<uint16_t*>(frame->data[2]) + size_t(y) * vStride;
            uint16_t* ap = reinterpret_cast<uint16_t*>(frame->data[3]) + size_t(y) * aStride;
            const uint16_t* row = rgba16 + size_t(y) * s_.width * 4;
            for (uint32_t x = 0; x < s_.width; ++x) {
                const double r = row[x * 4 + 0] / 65535.0;
                const double g = row[x * 4 + 1] / 65535.0;
                const double b = row[x * 4 + 2] / 65535.0;
                const double luma = kr * r + (1 - kr - kb) * g + kb * b;
                const double u = (b - luma) / (2 * (1 - kb));
                const double v = (r - luma) / (2 * (1 - kr));
                yp[x] = uint16_t(std::clamp(yOff + yRange * luma, 0.0, maxCode) + 0.5);
                up[x] = uint16_t(std::clamp(cOff + cRange * u, 0.0, maxCode) + 0.5);
                vp[x] = uint16_t(std::clamp(cOff + cRange * v, 0.0, maxCode) + 0.5);
                ap[x] = uint16_t((unsigned(row[x * 4 + 3]) * ((1u << bits) - 1) + 32767) / 65535);
            }
        }
    } else if (av_frame_make_writable(frame) < 0 ||
        sws_scale(d_->sws, src, srcStride, 0, int(s_.height), frame->data, frame->linesize) != int(s_.height)) {
        fail("falló la conversión de color");
        return false;
    }
    // El plano alfa se escribe a mano: swscale no escala bien el alfa
    // de los formatos YUVA de más de 8 bits (en el modo ancho ya está
    // escrito con la conversion manual).
    if (d_->hasAlphaPlane && !s_.wide) {
        const uint8_t* rgba = src[0];
        uint16_t* aPlane = reinterpret_cast<uint16_t*>(frame->data[3]);
        const int aStride = frame->linesize[3] / 2;
        const unsigned max = unsigned(d_->alphaMax);
        for (uint32_t y = 0; y < s_.height; ++y) {
            const uint8_t* row = rgba + size_t(y) * s_.width * 4;
            uint16_t* aRow = aPlane + size_t(y) * aStride;
            for (uint32_t x = 0; x < s_.width; ++x)
                aRow[x] = uint16_t((unsigned(row[x * 4 + 3]) * max + 127) / 255);
        }
    }
    { std::lock_guard lk(qMtx_); free_.push_back(buf); }   // el búfer vuelve al dibujo cuanto antes
    qCv_.notify_all();
    return true;
}

void Exporter::videoLoop() {
    bool guarded = false;
    {
        std::lock_guard lk(g_trialMtx);
        guarded = isWindowsHardwareEncoder(videoEncName_) || static_cast<bool>(g_hooks.beforeEncode) ||
                  static_cast<bool>(g_hooks.beforeFlush);
    }
    if (guarded) { videoLoopGuarded(); return; }

    // Camino directo (VideoToolbox, software): sin hilos ni colas añadidos.
    int64_t index = 0;
    auto drain = [&](bool flush) {
        if (flush) avcodec_send_frame(d_->venc, nullptr);
        for (;;) {
            const int r = avcodec_receive_packet(d_->venc, d_->vpkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return;
            if (r < 0) { fail("el codificador de video falló: " + avErr(r)); return; }
            av_packet_rescale_ts(d_->vpkt, d_->venc->time_base, d_->vst->time_base);
            d_->vpkt->stream_index = d_->vst->index;
            std::lock_guard mk(muxMtx_);
            const int w = av_interleaved_write_frame(d_->oc, d_->vpkt);
            if (w < 0) { fail("no se pudo escribir el video: " + avErr(w)); return; }
        }
    };
    for (;;) {
        bool ended = false;
        std::vector<uint8_t>* buf = nextReady(ended);
        if (!buf) { if (ended) break; return; }
        if (!convertFrame(buf, d_->vframe)) return;
        d_->vframe->pts = index++;
        const int r = avcodec_send_frame(d_->venc, d_->vframe);
        if (r < 0) { fail("el codificador rechazó un fotograma: " + avErr(r)); return; }
        drain(false);
        if (failed_) return;
        encoded_.store(index);
        progressCv_.notify_all();
    }
    drain(true);
    encoded_.store(total_);
    progressCv_.notify_all();
}

void Exporter::videoLoopGuarded() {
    EncodeHook encodeHook;
    FlushHook flushHook;
    std::chrono::milliseconds frameStall, endStall;
    {
        std::lock_guard lk(g_trialMtx);
        encodeHook = g_hooks.beforeEncode;
        flushHook = g_hooks.beforeFlush;
        frameStall = encodeStall(g_hooks);
        endStall = flushStall(g_hooks);
    }
    // El contexto y el fotograma pasan al estado compartido: desde aquí el
    // contexto solo lo toca el hilo del codificador, y el fotograma lo
    // escribe el hilo de video solo mientras el codificador está parado.
    const AVRational encTb = d_->venc->time_base;
    auto st = std::make_shared<GuardedEncoder>();
    st->ctx = d_->venc;
    st->frame = d_->vframe;
    d_->venc = nullptr;
    d_->vframe = nullptr;
    g_guardThreads.fetch_add(1, std::memory_order_acq_rel);
    std::thread t;
    try {
        t = std::thread(runGuardedEncoder, st, std::move(encodeHook), std::move(flushHook), videoEncName_);
    } catch (const std::system_error& e) {
        g_guardThreads.fetch_sub(1, std::memory_order_acq_rel);
        fail(std::string("no se pudo lanzar el hilo del codificador: ") + e.what());
        return;
    }
    GuardedEncoderThread worker(st, std::move(t));   // lo suelta en cualquier salida

    std::vector<AVPacket*> batch;
    batch.reserve(kGuardPackets);
    // Espera a que el codificador termine el trabajo entregado, escribiendo
    // los paquetes según llegan. false = la exportación no sigue (error,
    // cancelación o sin progreso en el plazo; failed_ ya lo explica).
    auto await = [&](bool flushing, int64_t frameIndex) -> bool {
        const std::chrono::milliseconds stall = flushing ? endStall : frameStall;
        uint64_t seen = 0;
        { std::lock_guard lk(st->m); seen = st->progress; }
        auto lastProgress = std::chrono::steady_clock::now();
        for (;;) {
            bool finished = false;
            std::string error;
            uint64_t progress = 0;
            {
                std::unique_lock lk(st->m);
                const auto over = [&] {
                    return st->broken || (flushing ? st->flushed : st->framesDone == st->framesIn);
                };
                st->done.wait_for(lk, kGuardPoll, over);
                finished = over();
                if (st->broken) error = st->error;
                progress = st->progress;
                batch.swap(st->ready);   // los dos vectores conservan su reserva
            }
            if (!batch.empty()) {
                bool wrote = !failed_.load();
                for (AVPacket* p : batch) {
                    if (wrote) {
                        av_packet_rescale_ts(p, encTb, d_->vst->time_base);
                        p->stream_index = d_->vst->index;
                        std::lock_guard mk(muxMtx_);
                        const int w = av_interleaved_write_frame(d_->oc, p);
                        if (w < 0) { fail("no se pudo escribir el video: " + avErr(w)); wrote = false; }
                    }
                    av_packet_unref(p);
                }
                {
                    std::lock_guard lk(st->m);
                    st->spare.insert(st->spare.end(), batch.begin(), batch.end());
                }
                batch.clear();
                if (!wrote) return false;
            }
            if (!error.empty()) { fail(error); return false; }
            if (finished) return true;
            if (cancel_.load() || failed_.load()) return false;
            const auto now = std::chrono::steady_clock::now();
            if (progress != seen) {
                seen = progress;
                lastProgress = now;
                continue;
            }
            if (now - lastProgress < stall) continue;
            // Sin progreso en el plazo: el hilo está dentro del controlador y
            // no hay forma de sacarlo. Se suelta (es dueño de todo lo que usa)
            // y se avisa: no es un fallo silencioso.
            worker.release();
            const long long ms = static_cast<long long>(stall.count());
            int stuck = 0;
            {
                std::lock_guard lk(g_trialMtx);
                stuck = flushing ? ++g_flushesStuck : ++g_encodesStuck;
            }
            if (flushing) {
                LOGW("exportar: el vaciado de %s no avanzó en %lld ms; se suelta su hilo (%d en este proceso)",
                     videoEncName_.c_str(), ms, stuck);
                fail("el codificador " + videoEncName_ + " no terminó de vaciar en " + std::to_string(ms) +
                     " ms (el controlador no responde)");
            } else {
                LOGW("exportar: %s no entregó nada en %lld ms en el fotograma %lld; se suelta su hilo "
                     "(%d en este proceso)",
                     videoEncName_.c_str(), ms, static_cast<long long>(frameIndex), stuck);
                fail("el codificador " + videoEncName_ + " dejó de responder a mitad de la exportación (fotograma " +
                     std::to_string(frameIndex) + ", " + std::to_string(ms) + " ms sin progreso)");
            }
            return false;
        }
    };

    int64_t index = 0;
    for (;;) {
        bool ended = false;
        std::vector<uint8_t>* buf = nextReady(ended);
        if (!buf) { if (ended) break; return; }
        // El codificador está parado (el fotograma anterior ya se aceptó):
        // el hilo de video puede escribir en st->frame sin cerrojo.
        if (!convertFrame(buf, st->frame)) return;
        st->frame->pts = index;
        {
            std::lock_guard lk(st->m);
            st->job = GuardedEncoder::Job::Frame;
            ++st->framesIn;
        }
        st->work.notify_one();
        if (!await(false, index)) return;
        encoded_.store(++index);
        progressCv_.notify_all();
    }
    {
        std::lock_guard lk(st->m);
        st->job = GuardedEncoder::Job::Flush;
    }
    st->work.notify_one();
    if (!await(true, index)) return;
    worker.release();   // el hilo ya salió tras el vaciado: join inmediato
    encoded_.store(total_);
    progressCv_.notify_all();
}

// ── sonoridad: pase de medición (sin codificar) ────────────────────────
// Para normalizar a un objetivo hay que saber primero how loud es el
// programa, y eso solo se sabe después de mezclarlo entero. Se hace un
// pase previo que mezcla el audio y lo mide (sin codificar: solo PCM), y
// luego el pase de verdad aplica la ganancia. Cuesta el doble de decodificar
// el audio —que es lo barato, al lado del video— pero es la única forma
// correcta de normalizar (el audio va en un solo archivo, no se puede
// reescribir al final).
void Exporter::measureLoudness() {
    if (!s_.audio || !s_.loudnessNormalize || !tl_) return;
    AudioMixer mixer;
    mixer.setSynchronousOpen(true);
    mixer.setPathLookup(paths_);
    mixer.setDucking(s_.ducking, s_.duckingAmount);
    LoudnessMeter meter(kAudioRate);
    const int block = d_->aframe ? d_->aframe->nb_samples : 1024;
    std::vector<float> mix;
    const int64_t totalSamples = (s_.endUs - s_.startUs) * kAudioRate / 1'000'000;
    int64_t done = 0;
    while (done < totalSamples) {
        const TimeUs at = s_.startUs + done * 1'000'000 / kAudioRate;
        mixer.updateActiveClips(*tl_, at);
        mixer.renderInto(*tl_, mix, size_t(block), at, kAudioRate);
        const int64_t valid = std::min<int64_t>(block, totalSamples - done);
        meter.push(mix.data(), size_t(valid));
        done += valid;
        if (cancel_.load() || failed_.load()) return;
    }
    const LoudnessPlan plan = planLoudness(meter, s_.loudnessTarget, s_.loudnessCeiling);
    if (!plan.valid) {
        LOGI("exportar: no hay audio que medir (sin sonoridad)");
        return;
    }
    measuredLufs_ = plan.measuredLufs;
    loudnessGainDb_ = float(plan.gainDb);
    LOGI("exportar: sonoridad %.1f LUFS -> objetivo %.1f LUFS (ganancia %+.1f dB%s)",
         plan.measuredLufs, s_.loudnessTarget, plan.gainDb,
         plan.limitedBy > 0 ? ", limitado por el techo" : "");
}

// ── hilo de audio: mezcla del núcleo + AAC ─────────────────────────────
void Exporter::audioLoop() {
    AudioMixer mixer;
    mixer.setSynchronousOpen(true);   // sin silencios mientras abre: aquí se puede esperar
    mixer.setPathLookup(paths_);
    mixer.setDucking(s_.ducking, s_.duckingAmount);   // el archivo suena como el visor
    // La normalización de sonoridad (si la hay) se aplica al programa ya
    // mezclado, antes del codificador: así el archivo tiene el nivel pedido.
    const float gain = loudnessGainDb_ != 0.f ? std::pow(10.f, loudnessGainDb_ / 20.f) : 1.f;
    const int n = d_->aframe->nb_samples;
    const int64_t totalSamples = (s_.endUs - s_.startUs) * kAudioRate / 1'000'000;
    std::vector<float> mix;
    int64_t done = 0;
    auto drain = [&](bool flush) {
        if (flush) avcodec_send_frame(d_->aenc, nullptr);
        for (;;) {
            const int r = avcodec_receive_packet(d_->aenc, d_->apkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return;
            if (r < 0) { fail("el codificador de audio falló: " + avErr(r)); return; }
            av_packet_rescale_ts(d_->apkt, d_->aenc->time_base, d_->ast->time_base);
            d_->apkt->stream_index = d_->ast->index;
            std::lock_guard mk(muxMtx_);
            const int w = av_interleaved_write_frame(d_->oc, d_->apkt);
            if (w < 0) { fail("no se pudo escribir el audio: " + avErr(w)); return; }
        }
    };
    while (done < totalSamples) {
        const TimeUs at = s_.startUs + done * 1'000'000 / kAudioRate;
        if (!audioOnly_) {   // Que el audio no se adelante demasiado al video.
            std::unique_lock lk(qMtx_);
            progressCv_.wait_for(lk, std::chrono::milliseconds(50), [&] {
                return cancel_ || failed_ || frameTime(encoded_.load()) + kAudioLeadUs >= at || encoded_.load() >= total_;
            });
            if (cancel_ || failed_) return;
            if (frameTime(encoded_.load()) + kAudioLeadUs < at && encoded_.load() < total_) continue;
        } else if (cancel_ || failed_) {
            return;
        }
        mixer.updateActiveClips(*tl_, at);
        mixer.renderInto(*tl_, mix, size_t(n), at, kAudioRate);
        const int64_t valid = std::min<int64_t>(n, totalSamples - done);
        std::fill(mix.begin() + ptrdiff_t(valid * 2), mix.end(), 0.f);   // el último bloque, completado con silencio
        if (gain != 1.f)
            for (size_t i = 0; i < size_t(valid) * 2; ++i) mix[i] = std::clamp(mix[i] * gain, -1.f, 1.f);
        if (av_frame_make_writable(d_->aframe) < 0) { fail("sin memoria para el audio"); return; }
        const uint8_t* in[1] = {reinterpret_cast<const uint8_t*>(mix.data())};
        if (swr_convert(d_->swr, d_->aframe->data, n, in, n) < 0) { fail("falló la conversión de audio"); return; }
        d_->aframe->pts = done;
        const int r = avcodec_send_frame(d_->aenc, d_->aframe);
        if (r < 0) { fail("el codificador de audio rechazó un bloque: " + avErr(r)); return; }
        drain(false);
        if (failed_) return;
        done += n;
        audioUs_.store(std::min<TimeUs>(s_.endUs - s_.startUs, done * 1'000'000 / kAudioRate));
    }
    drain(true);
}

bool Exporter::finish(std::string* error) {
    { std::lock_guard lk(qMtx_); inputDone_ = true; }
    qCv_.notify_all();
    if (videoThread_.joinable()) videoThread_.join();
    progressCv_.notify_all();
    if (audioThread_.joinable()) audioThread_.join();
    bool ok = !failed_ && !cancel_;
    if (ok && d_ && d_->headerWritten) {
        std::lock_guard mk(muxMtx_);
        const int r = av_write_trailer(d_->oc);
        if (r < 0) { error_ = "no se pudo cerrar el archivo: " + avErr(r); ok = false; }
        d_->headerWritten = false;
    }
    if (!close(!ok) && ok) ok = false;   // el renombrado final falló: error_ lo dice
    if (!ok && error) *error = error_.empty() ? std::string("exportación cancelada") : error_;
    return ok;
}

void Exporter::cancel() {
    if (!d_) return;
    cancel_ = true;
    qCv_.notify_all();
    progressCv_.notify_all();
    if (videoThread_.joinable()) videoThread_.join();
    if (audioThread_.joinable()) audioThread_.join();
    close(true);
}

int64_t Exporter::bytesWritten() const {
    return d_ && d_->oc && d_->oc->pb ? avio_tell(d_->oc->pb) : 0;
}

bool Exporter::close(bool removeFile) {
    if (!d_) return true;
    if (d_->oc) {
        if (d_->oc->pb && !(d_->oc->oformat->flags & AVFMT_NOFILE)) avio_closep(&d_->oc->pb);
        avformat_free_context(d_->oc);
    }
    avcodec_free_context(&d_->venc);
    avcodec_free_context(&d_->aenc);
    sws_freeContext(d_->sws);
    swr_free(&d_->swr);
    av_frame_free(&d_->vframe);
    av_frame_free(&d_->aframe);
    av_packet_free(&d_->vpkt);
    av_packet_free(&d_->apkt);
    delete d_;
    d_ = nullptr;
    // Al cerrar: si ha ido bien, el archivo temporal pasa a ser el
    // definitivo (un rename es atómico); si no, se borra. Así nunca queda un
    // .mp4 a medias con el nombre del producto terminado.
    if (removeFile) {
        if (!tmpPath_.empty()) std::remove(tmpPath_.c_str());
    } else if (!tmpPath_.empty()) {
        // filesystem::rename REEMPLAZA el destino de forma atómica: rename()
        // de POSIX en macOS/Linux y MoveFileEx con REPLACE_EXISTING en
        // Windows (el std::rename de la CRT de Windows falla si el destino
        // existe, y la reexportación sobre el mismo nombre se perdía).
        std::error_code ec;
        std::filesystem::rename(tmpPath_, s_.path, ec);
        if (ec) {
            error_ = "no se pudo renombrar " + tmpPath_ + " a " + s_.path + ": " + ec.message();
            LOGW("exportar: %s", error_.c_str());
            return false;
        }
    }
    return true;
}

} // namespace dcore::desktop
