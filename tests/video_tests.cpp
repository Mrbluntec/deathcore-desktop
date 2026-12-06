// Pruebas del lector de video (platform/desktop/video_source). Sin GPU.
// Uso: dcore_video_tests clip.mp4      (código de salida 0 = todo correcto)
//
// La idea central: un fotograma debe ser EL MISMO se llegue a él reproduciendo
// de corrido o saltando desde cualquier otro punto. Se compara la huella de
// los píxeles obtenidos por ambos caminos, con y sin aceleración por hardware.
#include "../platform/desktop/video_source.h"
#include "../platform/desktop/decode_pipeline.h"
#include <chrono>
#include <thread>
#include <cstdio>
#include <string>
#include <vector>
#include "../platform/desktop/audio_pcm.h"
#include "../platform/desktop/audio_decoder.h"
#include <fstream>
#include <cmath>

using namespace dcore;
using namespace dcore::desktop;

static int g_checks = 0, g_failed = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s\n", __FILE__, __LINE__, g_ctx.c_str(), #cond); } } while (0)
static std::string g_ctx;

static uint64_t hashFrame(const VideoFrame& f, uint32_t w, uint32_t h) {
    uint64_t x = 1469598103934665603ull; // FNV-1a
    auto feed = [&](const uint8_t* p, int stride, uint32_t rowBytes, uint32_t rows) {
        for (uint32_t r = 0; r < rows; ++r) {
            const uint8_t* row = p + size_t(r) * stride;
            for (uint32_t i = 0; i < rowBytes; ++i) { x ^= row[i]; x *= 1099511628211ull; }
        }
    };
    if (f.layout == VideoFrame::Layout::Rgba) feed(f.plane0, f.stride0, w * 4, h);
    else { feed(f.plane0, f.stride0, w, h); feed(f.plane1, f.stride1, w, h / 2); }
    return x;
}

static void runMode(const std::string& path, bool hardware, bool yuv) {
    g_ctx = std::string(hardware ? "hardware" : "software") + (yuv ? ", planos NV12" : ", RGBA");
    VideoSource v;
    std::string err;
    if (!v.open(path, hardware, &err)) { ++g_checks; ++g_failed; std::printf("    FALLO [%s] no abre: %s\n", g_ctx.c_str(), err.c_str()); return; }
    v.setYuvOutput(yuv);
    const VideoInfo info = v.info();
    CHECK(info.width > 0 && info.height > 0 && info.fps > 0 && info.durationUs > 0);
    const long total = long(double(info.durationUs) / 1e6 * info.fps + 0.5);
    CHECK(total >= 60);
    if (total < 60 || info.fps <= 0) return;
    auto at = [&](long i) { return TimeUs((double(i) + 0.5) / info.fps * 1e6); };

    // 1) De corrido: una huella por fotograma, todas distintas entre vecinos.
    std::vector<uint64_t> seq(size_t(total), 0);
    VideoFrame f;
    for (long i = 0; i < total; ++i) {
        const auto r = v.frameAt(at(i), &f);
        CHECK(r == VideoSource::Result::New);
        if (r == VideoSource::Result::Error) return;
        CHECK(f.layout == (yuv ? VideoFrame::Layout::Nv12 : VideoFrame::Layout::Rgba));
        seq[size_t(i)] = hashFrame(f, info.width, info.height);
        if (i > 0) CHECK(seq[size_t(i)] != seq[size_t(i - 1)]);
    }
    CHECK(v.seeks() == 0);                       // reproducir de corrido no salta
    CHECK(v.decodedFrames() == uint64_t(total)); // ni decodifica de más

    // 2) Pedir dos veces el mismo instante no vuelve a decodificar.
    const uint64_t before = v.decodedFrames();
    CHECK(v.frameAt(at(total - 1), &f) == VideoSource::Result::Same);
    CHECK(v.decodedFrames() == before);

    // 3) Saltos adelante y atrás: mismo fotograma que de corrido.
    const long order[] = {0, total - 1, 1, total / 2, total / 2 - 1, total / 2 + 1, 7, total - 2, 3, 2,
                          total / 3, total / 3 + 40, 0, total - 1};
    for (long i : order) {
        const auto r = v.frameAt(at(i), &f);
        CHECK(r != VideoSource::Result::Error);
        if (r == VideoSource::Result::Error) continue;
        const bool same = hashFrame(f, info.width, info.height) == seq[size_t(i)];
        if (!same) std::printf("    fotograma %ld distinto tras saltar\n", i);
        CHECK(same);
    }
    CHECK(v.seeks() > 0);

    // 4) Dentro del mismo fotograma (principio y final de su intervalo): no cambia.
    const long k = total / 2;
    CHECK(v.frameAt(at(k), &f) != VideoSource::Result::Error);
    const TimeUs quarter = TimeUs(0.25 / info.fps * 1e6);
    CHECK(v.frameAt(at(k) - quarter, &f) == VideoSource::Result::Same);
    CHECK(v.frameAt(at(k) + quarter, &f) == VideoSource::Result::Same);

    // 5) Fuera de rango: antes del inicio = primero; pasado el final = último.
    CHECK(v.frameAt(-5'000'000, &f) != VideoSource::Result::Error);
    CHECK(hashFrame(f, info.width, info.height) == seq[0]);
    CHECK(v.frameAt(info.durationUs + 10'000'000, &f) != VideoSource::Result::Error);
    CHECK(hashFrame(f, info.width, info.height) == seq[size_t(total - 1)]);
    CHECK(v.frameAt(info.durationUs + 20'000'000, &f) == VideoSource::Result::Same);

    // 6) Reabrir da exactamente lo mismo (el lector no guarda estado oculto).
    v.close();
    CHECK(!v.isOpen());
    CHECK(v.open(path, hardware, &err));
    v.setYuvOutput(yuv);
    CHECK(v.frameAt(at(total / 2), &f) != VideoSource::Result::Error);
    CHECK(hashFrame(f, info.width, info.height) == seq[size_t(total / 2)]);
    std::printf("%s  %s  (%ld fotogramas, %s)\n", g_failed ? "FALLA" : "ok   ", g_ctx.c_str(), total,
                v.info().hardware ? "decodificó por hardware" : "decodificó por software");
}

// Tubería de escritorio (caché + varios lectores + hilos de precarga): debe
// entregar EXACTAMENTE los mismos fotogramas que el lector solo, en cualquier
// orden, con la precarga trabajando a la vez y con una caché diminuta que
// obliga a expulsar sin parar.
static void runPipeline(const std::string& path, size_t budget, unsigned threads) {
    g_ctx = "tubería, caché " + std::to_string(budget / (1024 * 1024)) + " MB, " + std::to_string(threads) + " hilos";
    VideoSource ref;
    std::string err;
    if (!ref.open(path, true, &err)) { ++g_checks; ++g_failed; return; }
    ref.setYuvOutput(true);
    const VideoInfo info = ref.info();
    const long total = long(double(info.durationUs) / 1e6 * info.fps + 0.5);
    auto at = [&](long i) { return TimeUs((double(i) + 0.5) / info.fps * 1e6); };
    std::vector<uint64_t> seq(static_cast<size_t>(total));
    VideoFrame f;
    for (long i = 0; i < total; ++i) { ref.frameAt(at(i), &f); seq[size_t(i)] = hashFrame(f, info.width, info.height); }

    DecodePipeline p(budget, threads);
    CHECK(p.addSource(7, path, true, true, &err));
    CHECK(p.info(7) && p.info(7)->width == info.width);
    // Precarga de dos tramos lejanos a la vez (como el clip actual y el siguiente).
    p.schedule({DecodeWant{7, at(total / 2), at(total / 2 + 30)}, DecodeWant{7, 0, at(30)}});
    const long order[] = {total / 2 + 5, 3, total - 1, 0, total / 2, 1, total / 3, total / 2 + 29, 2, total - 2,
                          total / 4, total / 4 + 1, total / 4 + 2, 29, total / 2 + 1};
    for (long i : order) {
        FrameRef fr = p.cached(7, at(i));
        if (!fr) fr = p.decode(7, at(i));
        CHECK(fr != nullptr);
        if (!fr) continue;
        CHECK(fr->startUs <= at(i) && at(i) < fr->endUs);
        const bool same = hashFrame(fr->view(), info.width, info.height) == seq[size_t(i)];
        if (!same) std::printf("    [%s] fotograma %ld distinto\n", g_ctx.c_str(), i);
        CHECK(same);
    }
    // Lo decodificado de paso queda en la caché: el vecino de un pedido ya está.
    if (budget > 64u * 1024 * 1024) CHECK(p.cached(7, at(total / 4 + 3)) != nullptr || p.cached(7, at(total / 4 - 1)) != nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // que la precarga trabaje
    const PipelineStats st = p.stats();
    CHECK(st.bytes <= st.budget || st.frames <= 2);
    if (threads > 0 && budget > 64u * 1024 * 1024) CHECK(st.prefetched > 0);
    CHECK(st.readers >= 1 && st.readers <= 4);
    p.stop();
    std::printf("%s  %s  (lectores %d, precargados %llu, expulsados %llu, %.1f MB en caché)\n",
                g_failed ? "FALLA" : "ok   ", g_ctx.c_str(), st.readers, (unsigned long long)st.prefetched,
                (unsigned long long)st.evicted, double(st.bytes) / (1024 * 1024));
}

// La política de la caché elástica (pura: no mira la máquina).
static void testElasticBudget() {
    constexpr size_t MB = 1024 * 1024, GB = 1024 * MB;
    auto next = [](size_t cur, size_t used, uint64_t avail) {
        return DecodePipeline::adaptBudget(cur, 4 * GB, used, avail, 2 * GB);
    };
    CHECK(next(2 * GB, 2 * GB, 8 * GB) == 2 * GB + 256 * MB);   // llena y sobra: crece
    CHECK(next(2 * GB, 1 * GB, 8 * GB) == 2 * GB);              // sin llenar: no pide más
    CHECK(next(4 * GB, 4 * GB, 8 * GB) == 4 * GB);              // el techo manda
    CHECK(next(2 * GB, 2 * GB, 1 * GB) == 2 * GB - 256 * MB);   // escasea: devuelve
    CHECK(next(256 * MB, 0, 1 * GB) == 256 * MB);               // nunca bajo el suelo
    CHECK(next(128 * MB, 0, 1 * GB) == 128 * MB);               // ni sube un tope pequeño
    CHECK(next(2 * GB, 2 * GB, 0) == 2 * GB);                   // sin medida: igual
    CHECK(DecodePipeline::defaultCeiling() >= DecodePipeline::defaultBudget());
}

int main(int argc, char** argv) {
    testElasticBudget();
    if (argc < 2) { std::printf("uso: dcore_video_tests clip.mp4\n"); return 1; }
    const std::string path = argv[1];
    {   // un archivo que no existe debe fallar con mensaje, no caerse
        g_ctx = "archivo inexistente";
        VideoSource v; std::string err; VideoFrame f;
        CHECK(!v.open(path + ".no-existe", true, &err));
        CHECK(!err.empty());
        CHECK(v.frameAt(0, &f) == VideoSource::Result::Error);
    }
    runMode(path, /*hardware*/false, /*yuv*/false);
    runMode(path, false, true);
    runMode(path, true, false);
    runMode(path, true, true);
    runPipeline(path, 512u * 1024 * 1024, 3);
    runPipeline(path, 4u * 1024 * 1024, 2);      // caché diminuta: expulsa todo el tiempo
    runPipeline(path, 512u * 1024 * 1024, 0);    // sin hilos: solo el camino de dibujo
    {   // El audio como PCM de 16 kHz MONO: lo que espera el motor de voz ✓
        // (una onda de un segundo, escrita a mano como un WAV ✓).
        g_ctx = "PCM 16 kHz mono";
        const int muestras = 16000;
        std::string wav;
        auto u32 = [&](std::string& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(char((v >> (8 * i)) & 0xff)); };
        auto u16 = [&](std::string& b, uint16_t v) { for (int i = 0; i < 2; ++i) b.push_back(char((v >> (8 * i)) & 0xff)); };
        wav += "RIFF";
        u32(wav, 36 + 16 + uint32_t(muestras) * 2);
        wav += "WAVEfmt ";
        u32(wav, 16); u16(wav, 1); u16(wav, 1); u32(wav, 16000); u32(wav, 16000 * 2); u16(wav, 2); u16(wav, 16);
        wav += "data";
        u32(wav, uint32_t(muestras) * 2);
        for (int i = 0; i < muestras; ++i) {
            const double t = double(i) / 16000.0;
            u16(wav, uint16_t(int16_t(std::sin(2.0 * 3.14159265358979 * 440.0 * t) * 12000.0)));
        }
        const std::string ruta = "dcore-pcm-prueba.wav";
        { std::ofstream f(ruta, std::ios::binary); f.write(wav.data(), std::streamsize(wav.size())); }
        std::string err;
        const std::vector<int16_t> pcm = dcore::desktop::decodePcm16kMono(ruta, &err);
        CHECK(err.empty());
        if (!err.empty()) std::printf("  (motivo: %s)\n", err.c_str());
        // Un segundo a 16 kHz ✓ (el remuestreador puede dejar una muestra
        // de más o de menos ✓).
        CHECK(pcm.size() >= size_t(muestras) - 2 && pcm.size() <= size_t(muestras) + 2);
        std::remove(ruta.c_str());
    }
    {   // Audio 48 kHz estéreo → remuestreo + downmix a 16 kHz mono (regresión swr_convert).
        g_ctx = "PCM 48 kHz stereo -> 16 kHz mono";
        const int srcRate = 48000, ch = 2, muestras = 48000;
        std::string wav;
        auto u32 = [&](std::string& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(char((v >> (8 * i)) & 0xff)); };
        auto u16 = [&](std::string& b, uint16_t v) { for (int i = 0; i < 2; ++i) b.push_back(char((v >> (8 * i)) & 0xff)); };
        wav += "RIFF";
        u32(wav, 36 + uint32_t(muestras * ch * 2));
        wav += "WAVEfmt ";
        u32(wav, 16); u16(wav, 1); u16(wav, uint16_t(ch)); u32(wav, uint32_t(srcRate));
        u32(wav, uint32_t(srcRate * ch * 2)); u16(wav, uint16_t(ch * 2)); u16(wav, 16);
        wav += "data";
        u32(wav, uint32_t(muestras * ch * 2));
        for (int i = 0; i < muestras; ++i) {
            const double t = double(i) / double(srcRate);
            const uint16_t s = uint16_t(int16_t(std::sin(2.0 * 3.14159265358979 * 440.0 * t) * 10000.0));
            u16(wav, s); u16(wav, s);
        }
        const std::string ruta = "dcore-pcm-48k-stereo.wav";
        { std::ofstream f(ruta, std::ios::binary); f.write(wav.data(), std::streamsize(wav.size())); }
        std::string err;
        const std::vector<int16_t> pcm = dcore::desktop::decodePcm16kMono(ruta, &err);
        CHECK(err.empty());
        if (!err.empty()) std::printf("  (motivo: %s)\n", err.c_str());
        CHECK(pcm.size() >= 15900 && pcm.size() <= 16050);
        std::remove(ruta.c_str());
    }
    {   // SAR no cuadrado (ej. WhatsApp 1152x1080 con SAR 135:256 -> display 608x1080 = 9:16).
        g_ctx = "VideoInfo displayWidth SAR";
        VideoInfo sq; sq.width = 1920; sq.height = 1080;
        CHECK(sq.displayWidth() == 1920 && sq.displayHeight() == 1080);
        VideoInfo wa; wa.width = 1152; wa.height = 1080; wa.sarNum = 135; wa.sarDen = 256;
        CHECK(wa.displayWidth() == 608 && wa.displayHeight() == 1080);
        CHECK(std::fabs(double(wa.displayWidth()) / double(wa.displayHeight()) - (9.0 / 16.0)) < 0.002);
    }
    std::printf("\n%d comprobaciones, %d fallos\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
