// Deathcore Studio · La COLA DE EXPORTACIÓN (fase A2).
//
// Lo que comprueba:
//   · dos exportaciones encadenadas: la cola las hace una detrás de otra ✓ y
//     los dos archivos quedan ✓;
//   · cancelar la que está en marcha: su archivo NO queda (se borra) y la
//     siguiente sigue adelante ✓;
//   · un trabajo que falla no deja la cola colgada: el siguiente se hace ✓;
//   · (con GPU) el trabajo de exportación lee el ORIGINAL en SU tubería y el
//     visor puede cambiar de archivo (su proxy) sin tocarlo ✓.
//
// El codificador es el de verdad: los archivos se abren, se escriben y se
// comprueba su tamaño ✓. Las imágenes las pinta el propio trabajo (un color
// por fotograma), así que la COLA se prueba sin GPU ✓. La parte de la GPU
// (las dos tuberías) se omite si esta máquina no tiene Vulkan — y con
// DCORE_REQUIRE_GPU=1, como en las demás pruebas de dibujo, su ausencia es un
// fallo ✓.
#include "../platform/desktop/export_job.h"
#include "../platform/desktop/exporter.h"
#include "../core/timeline/timeline.h"
#include "../core/timeline/clip.h"
#include "gpu_skip.h"
#include <android/log.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace dcore;
using namespace dcore::desktop;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what.c_str());
}

// Un trabajo de la cola: pinta N fotogramas de color y los deja en un archivo
// de verdad (el codificador es el de verdad ✓).
struct Trabajo {
    std::string ruta;
    int fotogramas = 8;
    std::shared_ptr<std::atomic_bool> cancelar = std::make_shared<std::atomic_bool>(false);
    std::atomic<bool> empezo{false};
    bool ok = false;
    std::mutex mtx;
    std::condition_variable cv;
    bool corrio = false;      // bajo el candado

    void avisar(bool llego) {
        { std::lock_guard lk(mtx); corrio = llego; }
        cv.notify_all();
    }
    bool esperar(int ms) {
        std::unique_lock lk(mtx);
        return cv.wait_for(lk, std::chrono::milliseconds(ms), [this] { return corrio; });
    }
};

bool existe(const std::string& ruta) {
    std::error_code ec;
    const auto tam = std::filesystem::file_size(ruta, ec);
    return !ec && tam > 0;
}

// Los primeros bytes de un archivo (para mirar cabeceras).
std::vector<uint8_t> primerosBytes(const std::string& ruta, size_t n) {
    std::ifstream f(ruta, std::ios::binary);
    std::vector<uint8_t> b(n);
    if (!f) return {};
    f.read(reinterpret_cast<char*>(b.data()), std::streamsize(n));
    b.resize(size_t(f.gcount()));
    return b;
}

// Ejecuta una orden y devuelve su salida. Sirve para ffprobe: si la máquina
// no lo tiene, la prueba lo DICE y hace lo que puede sin él (una prueba que se
// salta sin decirlo es una prueba falsa).
std::string salidaDe(const std::string& orden, const std::string& fichero) {
    std::error_code ec;
    std::filesystem::remove(fichero, ec);
    const std::string cmd = orden + " > \"" + fichero + "\" 2>&1";
    if (std::system(cmd.c_str()) != 0) return {};
    std::ifstream f(fichero, std::ios::binary);
    if (!f) return {};
    std::string out((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return out;
}

// ¿Hay una trama de audio MPEG (MP3) en el archivo? La sincronía es 11 bits
// con unos: 0xFF seguido de 0b111xxxxx. Es lo que permite comprobar el MP3
// sin ffprobe.
bool tieneTramaMp3(const std::string& ruta) {
    const auto b = primerosBytes(ruta, 1u << 16);
    for (size_t i = 0; i + 1 < b.size(); ++i)
        if (b[i] == 0xFF && (b[i + 1] & 0xE0) == 0xE0) return true;
    return false;
}

// El cuerpo del trabajo: abre el codificador, entrega los fotogramas y lo
// cierra. Si le piden la cancelación a mitad, aborta y borra el archivo.
std::function<void()> cuerpo(Trabajo& t) {
    return [&t]() {
        t.empezo.store(true);
        ExportSettings s;
        s.path = t.ruta;
        s.width = 64;
        s.height = 64;
        s.fps = 10;
        s.audio = false;                 // sin audio: no hace falta ningún medio
        s.startUs = 0;
        s.endUs = TimeUs(std::llround(t.fotogramas * 1e6 / s.fps));
        auto tl = std::make_shared<Timeline>();
        Exporter e;
        std::string error;
        if (!e.begin(s, tl, [](SourceId) { return std::string(); }, &error)) {
            std::printf("[AVISO] no se pudo abrir el codificador: %s\n", error.c_str());
            t.ok = false;
            return;
        }
        for (int i = 0; i < t.fotogramas; ++i) {
            if (t.cancelar->load()) { e.cancel(); t.ok = false; return; }
            std::vector<uint8_t>* buf = e.acquire();
            if (!buf) break;
            for (size_t p = 0; p + 3 < buf->size(); p += 4) {
                buf->data()[p + 0] = uint8_t((i * 37) & 0xFF);
                buf->data()[p + 1] = uint8_t((i * 11) & 0xFF);
                buf->data()[p + 2] = uint8_t((i * 5) & 0xFF);
                buf->data()[p + 3] = 255;
            }
            e.submit(buf);
            // Un poco de calma: el cancel tiene que llegar a tiempo.
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        t.ok = e.finish(&error);
    };
}

ExportQueue::Job encolar(Trabajo& t) {
    ExportQueue::Job job;
    job.objetivo = t.ruta;
    job.cancelar = t.cancelar;
    job.bompear = cuerpo(t);
    job.acabar = [&t](bool corrio) { t.avisar(corrio); };
    return job;
}

// ── la parte con GPU: el trabajo lee el ORIGINAL y el visor puede cambiar
//    de archivo (su proxy) sin enterarse ──
bool probarTuberiasSeparadas(const std::string& clip, const std::string& carpeta) {
    VulkanContext ctx;
    if (!ctx.init(true)) {
        if (dcore::test::gpuRequired()) {
            std::printf("[FALLO] no hay Vulkan y DCORE_REQUIRE_GPU lo exige\n");
            ++g_fail;
            ++g_checks;
            return false;
        }
        std::printf("  (sin GPU: la parte de las dos tuberías se omite)\n");
        return false;
    }
    AAssetManager am;
    am.root = DCORE_ASSETS_DIR;
    setAssetManager(&am);

    DesktopRenderer visor;
    check(visor.init(ctx, DCORE_ASSETS_DIR, 128, 72), "el visor arranca su dibujo");
    std::string error;
    const SourceId vid = visor.addVideo(clip, &error);
    check(vid != 0, "el visor abre el video de prueba");

    // El trabajo de exportación: SU tubería, con el ORIGINAL.
    ExportRun run;
    run.ajustes.width = 128;
    run.ajustes.height = 72;
    run.ajustes.fps = 10;
    run.ajustes.audio = false;
    run.ajustes.startUs = 0;
    run.ajustes.endUs = 1'000'000;
    run.ajustes.path = carpeta + "/separado.mp4";
    auto proyecto = std::make_shared<Timeline>();
    const TrackId pista = proyecto->addVideoTrack(TrackType::Main);
    auto clipVideo = std::make_unique<Clip>();
    clipVideo->sourceType = SourceType::Video;
    clipVideo->sourceId = vid;
    clipVideo->start = 0;
    clipVideo->duration = 1'000'000;
    proyecto->addClip(pista, std::move(clipVideo));
    run.linea = proyecto;
    run.rutas[vid] = clip;
    run.cancelar = std::make_shared<std::atomic_bool>(false);
    check(run.preparar(ctx, DCORE_ASSETS_DIR, visor, {{vid, clip}}),
          "el trabajo de exportación prepara su dibujo y su tubería");

    // El visor dibuja un fotograma: decodifica en SU tubería.
    {
        auto tl = std::make_shared<Timeline>(*run.linea);
        const uint64_t v = visor.render(*tl, TimeUs(0));
        check(v != 0 && visor.wait(v), "el visor dibuja un fotograma");
    }
    const PipelineStats antesDelVisor = visor.pipelineStats();
    check(antesDelVisor.frames > 0, "el visor tiene fotogramas en su caché");

    // El trabajo dibuja el suyo: decodifica en la SUYA.
    run.bompear();
    const PipelineStats delTrabajo = run.dibujo->pipelineStats();
    check(delTrabajo.frames > 0, "el trabajo decodificó en su propia tubería");

    // El visor cambia de archivo (como cuando llega su proxy): su tubería se
    // vacía y la del trabajo no se toca ✓. La copia es el «proxy» (otro
    // archivo con el mismo contenido ✓).
    const std::string proxy = carpeta + "/proxy.mp4";
    std::error_code errorCopia;
    std::filesystem::copy_file(clip, proxy, std::filesystem::copy_options::overwrite_existing, errorCopia);
    check(visor.rebindVideoSource(vid, proxy, &error), "el visor cambia de archivo");
    const PipelineStats despuesDelVisor = visor.pipelineStats();
    const PipelineStats delTrabajo2 = run.dibujo->pipelineStats();
    check(despuesDelVisor.frames == 0, "el visor vació su caché al cambiar de archivo");
    check(delTrabajo2.frames == delTrabajo.frames,
          "el trabajo de exportación NO se enteró del cambio de archivo del visor");
    check(existe(run.ajustes.path), "el trabajo de exportación dejó su archivo");
    return true;
}

// ── el ensayo y el vaciado vigilados: ganchos de prueba ──────────────────

// Los avisos del exportador (LOGW) se recogen con el gancho del sustituto
// de <android/log.h>; pueden llegar desde cualquier hilo.
std::mutex g_avisosMtx;
std::vector<std::string> g_avisos;

void capturarAviso(int prio, const char*, const char* msg) {
    if (prio < ANDROID_LOG_WARN) return;
    std::lock_guard lk(g_avisosMtx);
    g_avisos.emplace_back(msg);
}

void limpiarAvisos() {
    std::lock_guard lk(g_avisosMtx);
    g_avisos.clear();
}

int avisosCon(const std::string& trozo) {
    std::lock_guard lk(g_avisosMtx);
    return int(std::count_if(g_avisos.begin(), g_avisos.end(),
                             [&](const std::string& a) { return a.find(trozo) != std::string::npos; }));
}

// Una puerta: el gancho se queda dentro (como un controlador que no vuelve)
// hasta que la prueba la abre.
struct Puerta {
    std::mutex m;
    std::condition_variable cv;
    bool abierta = false;
    int dentro = 0;
    void cruzar() {
        std::unique_lock lk(m);
        ++dentro;
        cv.wait(lk, [this] { return abierta; });
    }
    void abrir() {
        { std::lock_guard lk(m); abierta = true; }
        cv.notify_all();
    }
    int cuantosDentro() {
        std::lock_guard lk(m);
        return dentro;
    }
};

// Qué codificadores llegó a ensayar el gancho, en orden.
struct Ensayados {
    std::mutex m;
    std::vector<std::string> nombres;
    int anotar(const std::string& n) {
        std::lock_guard lk(m);
        nombres.push_back(n);
        return int(nombres.size());
    }
    std::vector<std::string> copia() {
        std::lock_guard lk(m);
        return nombres;
    }
};

// Espera a que no quede vivo ningún hilo vigilado (ensayo o vaciado).
bool esperarHilosVigilados(int ms) {
    for (int t = 0; t < ms; t += 5) {
        if (encoderGuardStats().threadsAlive == 0) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return encoderGuardStats().threadsAlive == 0;
}

struct ResultadoH264 {
    bool empezo = false, termino = false;
    std::string codificador, error;
    long long msBegin = 0, msFinish = 0;
};

// Exporta H.264 de verdad (12 fotogramas) midiendo begin() y finish().
ResultadoH264 exportarH264Medido(const std::string& ruta, uint32_t w, uint32_t h) {
    using Reloj = std::chrono::steady_clock;
    auto ms = [](Reloj::time_point a) {
        return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(Reloj::now() - a).count();
    };
    ResultadoH264 res;
    Exporter e;
    ExportSettings s;
    s.path = ruta;
    s.width = w; s.height = h; s.fps = 24; s.audio = false;
    s.startUs = 0; s.endUs = 500'000;
    auto tl = std::make_shared<Timeline>();
    const auto t0 = Reloj::now();
    res.empezo = e.begin(s, tl, [](SourceId) { return std::string(); }, &res.error);
    res.msBegin = ms(t0);
    if (!res.empezo) return res;
    res.codificador = e.videoEncoderName();
    for (int64_t i = 0; i < e.totalFrames(); ++i) {
        std::vector<uint8_t>* buf = e.acquire();
        if (!buf) break;
        for (size_t p = 0; p + 3 < buf->size(); p += 4) {
            (*buf)[p + 0] = uint8_t(i * 20); (*buf)[p + 1] = 60; (*buf)[p + 2] = 180; (*buf)[p + 3] = 255;
        }
        e.submit(buf);
    }
    const auto t1 = Reloj::now();
    res.termino = e.finish(&res.error);
    res.msFinish = ms(t1);
    return res;
}

void probarEnsayoVigilado(const std::string& carpeta) {
    // a) el veredicto (puro, en todas las plataformas)
    check(judgeEncoderTrial({"", 4, true}).empty(), "ensayo: 4 paquetes y vaciado completo → vale");
    check(judgeEncoderTrial({"no abrió: x", 0, false}) == "no abrió: x", "ensayo: si no abre, el motivo es el suyo");
    check(judgeEncoderTrial({"", 2, true}) == "entregó 2 de 4 paquetes", "ensayo: pocos paquetes → descartado");
    check(judgeEncoderTrial({"", 4, false}) == "el vaciado no terminó", "ensayo: sin EOF → descartado");

    dcoreLogHook() = capturarAviso;
    const EncoderGuardStats base = encoderGuardStats();
    check(base.threadsAlive == 0, "al empezar no hay hilos vigilados vivos");

#if defined(_WIN32)
    // b) ensayo que se cuelga, que falla al abrir y que entrega pocos
    //    paquetes: por ORDEN de llegada (así vale con cualquier FFmpeg que
    //    traiga al menos uno de NVENC/QSV/AMF).
    {
        auto puerta = std::make_shared<Puerta>();
        auto ensayados = std::make_shared<Ensayados>();
        HardwareEncoderTestHooks hooks;
        hooks.trialDeadline = std::chrono::milliseconds(150);
        hooks.trial = [puerta, ensayados](const std::string& n) -> EncoderTrialReport {
            switch (ensayados->anotar(n)) {
            case 1: puerta->cruzar(); return {"", 4, true};          // no vuelve a tiempo
            case 2: return {"no abrió: simulado", 0, false};
            case 3: return {"", 2, true};                            // pocos paquetes
            default: return {"", 4, true};
            }
        };
        setHardwareEncoderTestHooks(hooks);
        hooks = {};   // la única copia de los ganchos es la del exportador
        limpiarAvisos();   // la sección 6 ya ensayó el hardware de verdad

        const ResultadoH264 r1 = exportarH264Medido(carpeta + "/vigilado1.mp4", 640, 360);
        const std::vector<std::string> vistos = ensayados->copia();
        if (vistos.empty()) {
            std::printf("  (este FFmpeg no trae NVENC/QSV/AMF: el ensayo colgado se omite)\n");
        } else {
            check(r1.empezo && r1.termino && existe(carpeta + "/vigilado1.mp4"),
                  "con un ensayo colgado la exportación termina (" + r1.codificador + " " + r1.error + ")");
            for (const std::string& n : vistos)
                check(r1.codificador != n, "el codificador descartado " + n + " no se usa");
            if (vistos.size() >= 3)
                check(!isWindowsHardwareEncoder(r1.codificador), "se cae al software (" + r1.codificador + ")");
            // 3 ensayos como mucho: el plazo de 150 ms solo se agota en uno.
            check(r1.msBegin < 3000, "begin() no se bloquea con el ensayo colgado (" +
                                         std::to_string(r1.msBegin) + " ms)");
            check(puerta->cuantosDentro() == 1, "el ensayo colgado sigue dentro de su hilo");
            const EncoderGuardStats s1 = encoderGuardStats();
            check(s1.trialsStuck == base.trialsStuck + 1, "se cuenta un ensayo que no volvió");
            check(s1.threadsAlive == 1, "queda exactamente un hilo soltado vivo");
            check(avisosCon(vistos[0] + " descartado en el ensayo (no respondió en 150 ms)") == 1,
                  "aviso: el ensayo colgado se descarta por plazo");
            check(avisosCon("el ensayo de " + vistos[0] + " se quedó dentro del controlador") == 1,
                  "aviso: el hilo colgado queda registrado");
            if (vistos.size() >= 2)
                check(avisosCon(vistos[1] + " descartado en el ensayo (no abrió: simulado)") == 1,
                      "aviso: el que no abre se descarta");
            if (vistos.size() >= 3)
                check(avisosCon(vistos[2] + " descartado en el ensayo (entregó 2 de 4 paquetes)") == 1,
                      "aviso: el de pocos paquetes se descarta");

            // Segunda exportación igual: la caché veta a los tres SIN ensayar.
            const ResultadoH264 r2 = exportarH264Medido(carpeta + "/vigilado2.mp4", 640, 360);
            check(r2.empezo && r2.termino, "la segunda exportación termina (" + r2.error + ")");
            check(ensayados->copia().size() == vistos.size(), "la caché no vuelve a ensayar a ninguno");
            check(avisosCon("(ya falló el ensayo en esta sesión)") == int(std::min<size_t>(vistos.size(), 3)),
                  "aviso: los vetados por la caché lo dicen");
            check(encoderGuardStats().trialsStuck == base.trialsStuck + 1, "no se suelta ningún hilo más");
        }

        // El hilo soltado vuelve DESPUÉS: libera su contexto y lo compartido.
        clearHardwareEncoderTestHooks();
        puerta->abrir();
        check(esperarHilosVigilados(5000), "el hilo del ensayo soltado termina al abrir la puerta");
        check(puerta.use_count() == 1 && ensayados.use_count() == 1,
              "el hilo soltado no retiene el estado compartido al terminar");
    }
#endif

    // c) el vaciado de la exportación de verdad que no vuelve: el gancho se
    //    aplica a cualquier codificador (en Windows se rechaza el hardware en
    //    el ensayo para que el codificador sea siempre el mismo software).
    {
        auto puerta = std::make_shared<Puerta>();
        HardwareEncoderTestHooks hooks;
        hooks.trial = [](const std::string&) -> EncoderTrialReport { return {"descartado por la prueba", 0, false}; };
        hooks.beforeFlush = [puerta](const std::string&) { puerta->cruzar(); };
        hooks.flushStall = std::chrono::milliseconds(300);
        setHardwareEncoderTestHooks(hooks);
        hooks = {};
        limpiarAvisos();
        const EncoderGuardStats antes = encoderGuardStats();
        const std::string ruta = carpeta + "/vaciado_colgado.mp4";
        const ResultadoH264 r = exportarH264Medido(ruta, 320, 180);
        check(r.empezo, "begin() con el vaciado vigilado (" + r.error + ")");
        check(!r.termino, "un vaciado que no vuelve hace fallar la exportación");
        check(r.error.find("no terminó de vaciar") != std::string::npos, "el error lo explica (" + r.error + ")");
        check(r.msFinish < 5000, "finish() no se bloquea (" + std::to_string(r.msFinish) + " ms)");
        check(!existe(ruta) && !existe(ruta + ".parcial"), "no queda archivo a medias");
        check(puerta->cuantosDentro() == 1, "el vaciado sigue dentro de su hilo");
        const EncoderGuardStats s = encoderGuardStats();
        check(s.flushesStuck == antes.flushesStuck + 1, "se cuenta un vaciado que no volvió");
        check(s.threadsAlive == 1, "queda un hilo de vaciado soltado vivo");
        check(avisosCon("no avanzó en 300 ms") == 1, "aviso: el vaciado colgado queda registrado");

        // El Exporter ya no existe: el hilo soltado vacía y libera el
        // contexto él solo al abrir la puerta.
        clearHardwareEncoderTestHooks();
        puerta->abrir();
        check(esperarHilosVigilados(10000), "el hilo del vaciado soltado termina al abrir la puerta");
        check(puerta.use_count() == 1, "el hilo del vaciado no retiene el estado compartido");

        // Sin ganchos, la exportación normal sigue igual.
        const ResultadoH264 n = exportarH264Medido(carpeta + "/tras_vigilado.mp4", 320, 180);
        check(n.empezo && n.termino && existe(carpeta + "/tras_vigilado.mp4"),
              "sin ganchos la exportación vuelve a ser la de siempre (" + n.codificador + " " + n.error + ")");
    }
    check(esperarHilosVigilados(10000), "no queda ningún hilo vigilado vivo");

    // d) la codificación vigilada, A MITAD de la exportación (no en el
    //    vaciado). Mismo truco: el hardware se rechaza en el ensayo para que
    //    el codificador sea siempre el mismo software.
    const decltype(HardwareEncoderTestHooks::trial) rechazarHardware = [](const std::string&) -> EncoderTrialReport {
        return {"descartado por la prueba", 0, false};
    };
    {
        // d1) el camino vigilado sin bloqueos exporta igual que el directo.
        auto vistos = std::make_shared<std::atomic<int64_t>>(0);
        HardwareEncoderTestHooks hooks;
        hooks.trial = rechazarHardware;
        hooks.beforeEncode = [vistos](const std::string&, int64_t f) {
            if (f == vistos->load()) vistos->fetch_add(1);   // en orden: 0, 1, 2…
        };
        setHardwareEncoderTestHooks(hooks);
        hooks = {};
        const ResultadoH264 r = exportarH264Medido(carpeta + "/vigilado_sano.mp4", 320, 180);
        check(r.empezo && r.termino && existe(carpeta + "/vigilado_sano.mp4"),
              "la codificación vigilada sin cuelgues termina (" + r.codificador + " " + r.error + ")");
        check(vistos->load() == 12, "el hilo vigilado recibe los 12 fotogramas en orden (" +
                                        std::to_string(vistos->load()) + ")");
        clearHardwareEncoderTestHooks();
        check(esperarHilosVigilados(5000), "el hilo vigilado sano termina con la exportación");
        check(vistos.use_count() == 1, "el hilo vigilado sano no retiene el gancho");
    }
    {
        // d2) el controlador se cuelga en el fotograma 5: finish() falla en
        //     poco tiempo, con error explícito y sin archivo.
        auto puerta = std::make_shared<Puerta>();
        HardwareEncoderTestHooks hooks;
        hooks.trial = rechazarHardware;
        hooks.beforeEncode = [puerta](const std::string&, int64_t f) { if (f == 5) puerta->cruzar(); };
        hooks.encodeStall = std::chrono::milliseconds(300);
        setHardwareEncoderTestHooks(hooks);
        hooks = {};
        limpiarAvisos();
        const EncoderGuardStats antes = encoderGuardStats();
        const std::string ruta = carpeta + "/codificacion_colgada.mp4";
        const ResultadoH264 r = exportarH264Medido(ruta, 320, 180);
        check(r.empezo, "begin() con la codificación vigilada (" + r.error + ")");
        check(!r.termino, "un codificador colgado a mitad hace fallar la exportación");
        check(r.error.find("dejó de responder a mitad de la exportación (fotograma 5") != std::string::npos,
              "el error lo explica (" + r.error + ")");
        check(r.msFinish < 5000, "finish() no se bloquea (" + std::to_string(r.msFinish) + " ms)");
        check(!existe(ruta) && !existe(ruta + ".parcial"), "no queda archivo a medias");
        check(puerta->cuantosDentro() == 1, "la codificación sigue dentro de su hilo");
        const EncoderGuardStats s = encoderGuardStats();
        check(s.encodesStuck == antes.encodesStuck + 1, "se cuenta una codificación que no volvió");
        check(s.flushesStuck == antes.flushesStuck, "no se confunde con un vaciado colgado");
        check(s.threadsAlive == 1, "queda un hilo de codificación soltado vivo");
        check(avisosCon("no entregó nada en 300 ms en el fotograma 5") == 1,
              "aviso: la codificación colgada queda registrada");

        // El Exporter ya no existe: al abrir la puerta el hilo soltado entrega
        // el fotograma a SU contexto, ve que nadie espera y libera todo.
        clearHardwareEncoderTestHooks();
        puerta->abrir();
        check(esperarHilosVigilados(10000), "el hilo de codificación soltado termina al abrir la puerta");
        check(puerta.use_count() == 1, "el hilo de codificación no retiene el estado compartido");
    }
    {
        // d3) cancelar con el codificador colgado: vuelve enseguida, sin
        //     esperar al plazo, y no cuenta como cuelgue.
        auto puerta = std::make_shared<Puerta>();
        HardwareEncoderTestHooks hooks;
        hooks.trial = rechazarHardware;
        hooks.beforeEncode = [puerta](const std::string&, int64_t f) { if (f == 2) puerta->cruzar(); };
        hooks.encodeStall = std::chrono::milliseconds(60000);
        setHardwareEncoderTestHooks(hooks);
        hooks = {};
        const EncoderGuardStats antes = encoderGuardStats();
        const std::string ruta = carpeta + "/codificacion_cancelada.mp4";
        {
            Exporter e;
            ExportSettings s;
            s.path = ruta;
            s.width = 320; s.height = 180; s.fps = 24; s.audio = false;
            s.startUs = 0; s.endUs = 500'000;
            std::string error;
            check(e.begin(s, std::make_shared<Timeline>(), [](SourceId) { return std::string(); }, &error),
                  "begin() para cancelar (" + error + ")");
            for (int i = 0; i < 4; ++i) {   // por debajo de los búferes: acquire() no espera
                std::vector<uint8_t>* buf = e.acquire();
                if (!buf) break;
                std::fill(buf->begin(), buf->end(), uint8_t(200));
                e.submit(buf);
            }
            for (int t = 0; t < 5000 && puerta->cuantosDentro() == 0; t += 5)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            check(puerta->cuantosDentro() == 1, "la codificación se colgó en el fotograma 2");
            const auto t0 = std::chrono::steady_clock::now();
            e.cancel();
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            check(ms < 2000, "cancel() vuelve enseguida con el codificador colgado (" + std::to_string(ms) + " ms)");
        }
        check(!existe(ruta) && !existe(ruta + ".parcial"), "la cancelación no deja archivo");
        check(encoderGuardStats().encodesStuck == antes.encodesStuck, "cancelar no cuenta como cuelgue");
        clearHardwareEncoderTestHooks();
        puerta->abrir();
        check(esperarHilosVigilados(10000), "el hilo de la exportación cancelada termina al abrir la puerta");
        check(puerta.use_count() == 1, "el hilo cancelado no retiene el estado compartido");
    }
    check(esperarHilosVigilados(10000), "no queda ningún hilo vigilado vivo tras la codificación vigilada");
    dcoreLogHook() = nullptr;
}

} // namespace

int main(int argc, char** argv) {
    const std::string clip = argc > 1 ? argv[1] : std::string();
    const std::string carpeta = (std::filesystem::temp_directory_path() / "dcore_export_tests").string();
    std::error_code ec;
    std::filesystem::remove_all(carpeta, ec);
    std::filesystem::create_directories(carpeta, ec);

    // ── 1. dos exportaciones encadenadas ────────────────────────────────
    {
        ExportQueue cola;
        Trabajo a, b;
        a.ruta = carpeta + "/primera.mp4";
        b.ruta = carpeta + "/segunda.mp4";
        cola.add(encolar(a));
        cola.add(encolar(b));
        check(a.esperar(30000), "el primer trabajo termina");
        check(b.esperar(30000), "el segundo trabajo termina (detrás del primero)");
        check(a.ok && b.ok, "los dos trabajos terminaron bien");
        check(existe(a.ruta), "el archivo del primer trabajo queda");
        check(existe(b.ruta), "el archivo del segundo trabajo queda");
        check(a.empezo.load() && b.empezo.load(), "los dos trabajos llegaron a bombearse");
    }

    // ── 2. cancelar la que está en marcha ───────────────────────────────
    {
        ExportQueue cola;
        Trabajo lenta, detras;
        lenta.ruta = carpeta + "/cancelada.mp4";
        lenta.fotogramas = 400;      // tarda lo suyo: da tiempo a cancelar
        detras.ruta = carpeta + "/detras.mp4";
        detras.fotogramas = 4;
        cola.add(encolar(lenta));
        cola.add(encolar(detras));
        for (int i = 0; i < 200 && !lenta.empezo.load(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(lenta.empezo.load(), "el trabajo largo empezó");
        cola.cancelActive();
        check(lenta.esperar(30000), "el trabajo cancelado termina");
        check(!lenta.ok, "el trabajo cancelado no terminó bien");
        check(!existe(lenta.ruta), "el archivo del trabajo cancelado NO queda (se borra)");
        check(detras.esperar(30000), "el trabajo de detrás se hace igual");
        check(detras.ok && existe(detras.ruta), "el archivo del trabajo de detrás queda");
    }

    // ── 3. un trabajo que falla no cuelga la cola ────────────────────────
    {
        ExportQueue cola;
        Trabajo mala, buena;
        mala.ruta = carpeta + "/mala.mp4";
        buena.ruta = carpeta + "/buena.mp4";
        mala.fotogramas = 2;
        buena.fotogramas = 4;
        // El primero falla a mitad (su codificador se cae).
        ExportQueue::Job jobMala = encolar(mala);
        jobMala.bompear = [&mala]() {
            mala.empezo.store(true);
            Exporter e;
            ExportSettings s;
            s.path = mala.ruta;
            s.width = 64; s.height = 64; s.fps = 10; s.audio = false;
            s.startUs = 0; s.endUs = 500'000;
            auto tl = std::make_shared<Timeline>();
            std::string error;
            if (!e.begin(s, tl, [](SourceId) { return std::string(); }, &error)) { mala.ok = false; return; }
            std::vector<uint8_t>* buf = e.acquire();
            if (buf) { std::memset(buf->data(), 0, buf->size()); e.submit(buf); }
            e.cancel();                 // a medias: el archivo no vale
            mala.ok = false;
        };
        cola.add(jobMala);
        cola.add(encolar(buena));
        check(mala.esperar(30000), "el trabajo que falla termina");
        check(!mala.ok, "el trabajo que falla lo dice");
        check(!existe(mala.ruta), "el archivo del trabajo que falla no queda");
        check(buena.esperar(30000), "el trabajo siguiente se hace igual (la cola no se cuelga)");
        check(buena.ok && existe(buena.ruta), "el archivo del trabajo siguiente queda");
    }

    // ── 4. con GPU: el trabajo lee el original y el visor puede cambiar ──
#if defined(__SANITIZE_THREAD__)
#  define DCORE_TSAN_ACTIVE 1
#elif defined(__has_feature)
#  if __has_feature(thread_sanitizer)
#    define DCORE_TSAN_ACTIVE 1
#  endif
#endif
#ifdef DCORE_TSAN_ACTIVE
    // Con ThreadSanitizer el controlador gráfico no funciona (el driver de
    // Vulkan y el instrumentado no conviven ✓): la parte de la GPU se omite
    // y la de la COLA —la queinterestesa aquí— sigue corriendo ✓.
    std::printf("  (con ThreadSanitizer la parte de la GPU se omite)\n");
#else
    if (!clip.empty()) probarTuberiasSeparadas(clip, carpeta);
    else std::printf("  (sin clip de prueba: la parte de las dos tuberías se omite)\n");
#endif

    // ── 5. nuevos formatos profesionales (DNxHR, QTRLE alfa, GIF, EXR, WAV) ──
    {
        auto probarFormato = [&](const std::string& fmt, const std::string& ruta, bool soloAudio, bool esSecuencia) {
            Exporter e;
            ExportSettings s;
            s.path = ruta;
            s.format = fmt;
            s.width = 320; s.height = 180; s.fps = 24;
            s.audio = soloAudio;
            s.quality = 1;
            s.startUs = 0; s.endUs = 250'000;   // 6 fotogramas
            auto tl = std::make_shared<Timeline>();
            std::string error;
            const bool beg = e.begin(s, tl, [](SourceId) { return std::string(); }, &error);
            check(beg, ("begin() " + fmt + (beg ? "" : " (" + error + ")")).c_str());
            if (!beg) return;
            if (!soloAudio) {
                for (int64_t i = 0; i < e.totalFrames(); ++i) {
                    std::vector<uint8_t>* buf = e.acquire();
                    if (!buf) break;
                    // Semitransparente para ejercer el canal alfa en QTRLE / EXR.
                    for (size_t p = 0; p + 3 < buf->size(); p += 4) {
                        (*buf)[p + 0] = 64; (*buf)[p + 1] = 128; (*buf)[p + 2] = 32; (*buf)[p + 3] = 128;
                    }
                    e.submit(buf);
                }
            }
            const bool fin = e.finish(&error);
            check(fin, ("finish() " + fmt + (fin ? "" : " (" + error + ")")).c_str());
            if (esSecuencia) {
                check(existe(ruta + "/frame_00000." + fmt), ("frame_00000." + fmt + " generado").c_str());
            } else {
                check(existe(ruta), ("archivo " + fmt + " generado").c_str());
            }
        };
        probarFormato("dnxhr", carpeta + "/master_dnxhr.mov", false, false);
        probarFormato("qtrle", carpeta + "/alpha_qtrle.mov", false, false);
        probarFormato("gif",   carpeta + "/anim.gif", false, false);
        probarFormato("exr",   carpeta + "/seq_exr", false, true);
        probarFormato("wav",   carpeta + "/audio_24bit.wav", true, false);
    }

    // ── 6. selección del codificador H.264 (hardware de Windows) ─────────
    {
        // La política de tamaño: el hardware de Windows tiene suelo; el resto, no.
        check(isWindowsHardwareEncoder("h264_amf") && isWindowsHardwareEncoder("hevc_nvenc") &&
                  isWindowsHardwareEncoder("h264_qsv"),
              "AMF, NVENC y QSV cuentan como hardware de Windows");
        check(!isWindowsHardwareEncoder("h264_mf") && !isWindowsHardwareEncoder("h264_videotoolbox") &&
                  !isWindowsHardwareEncoder("libopenh264"),
              "Media Foundation, VideoToolbox y OpenH264 no tienen suelo");
        check(!hardwareEncoderFits("h264_amf", 64, 64), "AMF no se usa a 64x64");
        check(hardwareEncoderFits("h264_amf", 1920, 1080), "AMF sí a 1920x1080");
        check(hardwareEncoderFits("h264_videotoolbox", 64, 64), "VideoToolbox no cambia (sin suelo)");

        // Exporta H.264 de verdad y devuelve el nombre del codificador ("" = falló).
        auto exportarH264 = [&](const std::string& ruta, uint32_t w, uint32_t h) {
            Exporter e;
            ExportSettings s;
            s.path = ruta;
            s.width = w; s.height = h; s.fps = 24; s.audio = false;
            s.startUs = 0; s.endUs = 500'000;   // 12 fotogramas
            auto tl = std::make_shared<Timeline>();
            std::string error;
            if (!e.begin(s, tl, [](SourceId) { return std::string(); }, &error)) {
                std::printf("[FALLO] begin() H.264 %ux%u: %s\n", w, h, error.c_str());
                return std::string();
            }
            for (int64_t i = 0; i < e.totalFrames(); ++i) {
                std::vector<uint8_t>* buf = e.acquire();
                if (!buf) break;
                for (size_t p = 0; p + 3 < buf->size(); p += 4) {
                    (*buf)[p + 0] = uint8_t(i * 20); (*buf)[p + 1] = 90; (*buf)[p + 2] = 200; (*buf)[p + 3] = 255;
                }
                e.submit(buf);
            }
            const std::string nombre = e.videoEncoderName();
            if (!e.finish(&error)) {
                std::printf("[FALLO] finish() H.264 %ux%u (%s): %s\n", w, h, nombre.c_str(), error.c_str());
                return std::string();
            }
            return nombre;
        };
        const std::string chico = exportarH264(carpeta + "/chico.mp4", 64, 64);
        check(!chico.empty() && existe(carpeta + "/chico.mp4"), "H.264 a 64x64 termina y deja su archivo");
        check(chico.empty() || hardwareEncoderFits(chico, 64, 64),
              "a 64x64 no se elige un codificador por hardware bajo su mínimo (" + chico + ")");
        const std::string normal = exportarH264(carpeta + "/normal.mp4", 640, 360);
        check(!normal.empty() && existe(carpeta + "/normal.mp4"), "H.264 a 640x360 termina (" + normal + ")");
        // Reexportar sobre el mismo nombre: el temporal reemplaza al archivo
        // anterior (en Windows, std::rename fallaba si el destino existía).
        const auto antes = std::filesystem::last_write_time(carpeta + "/normal.mp4", ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const std::string otra = exportarH264(carpeta + "/normal.mp4", 640, 360);
        check(!otra.empty(), "reexportar sobre un archivo existente termina bien");
        check(std::filesystem::last_write_time(carpeta + "/normal.mp4", ec) != antes,
              "el archivo reexportado reemplazó al anterior");
        check(!existe(carpeta + "/normal.mp4.parcial"), "no queda el temporal .parcial");
        std::printf("  codificador H.264: 64x64 → %s · 640x360 → %s\n", chico.c_str(), normal.c_str());
    }

    // ── 7. el ensayo y el vaciado vigilados, sin controlador colgado ─────
    probarEnsayoVigilado(carpeta);

    // ── 8. el TRAMO de exportación: el video y el audio salen recortados ──
    // El área de trabajo se exporta como un tramo [inicio, fin). Si el video
    // saliera entero y el audio recortado (o al revés), el MP4 se
    // desincronizaría al final: aquí se comprueba que los dos respetan el
    // rango.
    {
        const TimeUs inicio = 1'000'000, fin = 2'000'000; // 1 s dentro de 3 s
        Exporter e;
        ExportSettings s;
        s.path = carpeta + "/tramo.mp4";
        s.width = 320;
        s.height = 180;
        s.fps = 24;
        s.audio = false;
        s.startUs = inicio;
        s.endUs = fin;
        auto tl = std::make_shared<Timeline>();
        std::string error;
        check(e.begin(s, tl, [](SourceId) { return std::string(); }, &error), "begin() del tramo (" + error + ")");
        check(
            e.totalFrames() == 24, "el tramo exporta SOLO sus 24 fotogramas (" + std::to_string(e.totalFrames()) + ")");
        check(e.frameTime(0) == inicio, "el primer fotograma es el inicio del tramo");
        check(e.frameTime(e.totalFrames() - 1) < fin, "el último fotograma está antes del final");
        for (int64_t i = 0; i < e.totalFrames(); ++i) {
            std::vector<uint8_t>* buf = e.acquire();
            if (!buf) break;
            std::fill(buf->begin(), buf->end(), uint8_t(90));
            e.submit(buf);
        }
        check(e.finish(&error), "finish() del tramo (" + error + ")");
        check(existe(s.path), "el archivo del tramo queda");
    }
    {
        // El AUDIO del mismo tramo: un WAV. Su tamaño lo delata (PCM estéreo
        // a 48 kHz): si el mezclador mezclara la línea de tiempo entera, el
        // archivo saldría tres veces más largo.
        const TimeUs inicio = 1'000'000, fin = 2'000'000;
        Exporter e;
        ExportSettings s;
        s.path = carpeta + "/tramo.wav";
        s.format = "wav";
        s.fps = 24;
        s.audio = true;
        s.startUs = inicio;
        s.endUs = fin;
        auto tl = std::make_shared<Timeline>();
        std::string error;
        check(e.begin(
                  s, tl, [](SourceId) { return std::string(); }, &error),
            "begin() del WAV del tramo (" + error + ")");
        check(e.finish(&error), "finish() del WAV del tramo (" + error + ")");
        check(existe(s.path), "el WAV del tramo queda");
        // La cabecera: un RIFF/WAVE válido ("RIFF" … "WAVE").
        {
            const auto cab = primerosBytes(s.path, 12);
            const bool riff = cab.size() >= 12 && std::memcmp(cab.data(), "RIFF", 4) == 0 &&
                              std::memcmp(cab.data() + 8, "WAVE", 4) == 0;
            check(riff, "el WAV del tramo es un RIFF/WAVE válido");
        }
        std::error_code ec;
        const auto tam = std::filesystem::file_size(s.path, ec);
        const int64_t muestras = (fin - inicio) * 48000 / 1'000'000;
        // 2 canales × 2 bytes (PCM 16) es el mínimo; 3 bytes (PCM 24) el
        // máximo, más un pequeño margen por la cabecera del RIFF.
        const int64_t minimo = 44 + muestras * 2 * 2;
        const int64_t maximo = 44 + muestras * 2 * 3 + 8192;
        check(!ec && int64_t(tam) >= minimo && int64_t(tam) <= maximo,
            "el AUDIO sale recortado al tramo (" + std::to_string(tam) + " bytes, entre " + std::to_string(minimo) +
                " y " + std::to_string(maximo) + ")");
    }

    // ── 9. el MP3 de SOLO AUDIO ───────────────────────────────────────────
    // El codificador depende del FFmpeg: el de macOS lo compila este
    // repositorio con LAME (libmp3lame); el de Windows es un binario
    // precompilado que puede o no traerlo. Sin codificador, la prueba SE
    // OMITE y lo dice: no se puede pasar en verde fingiendo que el MP3 sale.
    {
        const std::string cod = mp3EncoderName();
        if (cod.empty()) {
            std::printf("  (este FFmpeg no tiene codificador MP3: la prueba del MP3 SE OMITE)\n");
        } else {
            const TimeUs inicio = 0, fin = 2'000'000;   // 2 s
            Exporter e;
            ExportSettings s;
            s.path = carpeta + "/audio.mp3";
            s.format = "mp3";
            s.fps = 24;
            s.quality = 1;              // 192 kb/s
            s.audio = true;
            s.startUs = inicio;
            s.endUs = fin;
            auto tl = std::make_shared<Timeline>();
            std::string error;
            const bool beg = e.begin(s, tl, [](SourceId) { return std::string(); }, &error);
            check(beg, ("begin() del MP3 (" + error + ")").c_str());
            if (beg) {
                check(e.audioOnly(), "el MP3 es una exportación de SOLO AUDIO");
                check(e.finish(&error), ("finish() del MP3 (" + error + ")").c_str());
                check(e.audioEncoderName() == cod,
                      "el MP3 se codificó con " + cod + " (" + e.audioEncoderName() + ")");
                check(existe(s.path), "el MP3 queda");
                std::error_code ec;
                const auto tam = std::filesystem::file_size(s.path, ec);
                // 2 s a 192 kb/s son ~48 kB: con margen generoso.
                check(!ec && tam > 4096 && tam < 400'000,
                      "el MP3 tiene un tamaño sensato (" + std::to_string(tam) + " bytes)");
                // ffprobe: si está, se comprueba a fondo (códec, streams y
                // duración). Si no está, se comprueba lo que se pueda SIN él.
                const std::string salida = salidaDe("ffprobe -v error -show_entries stream=codec_type,codec_name,duration -of default=noprint_wrappers=1 \"" +
                                                        s.path + "\"",
                                                    carpeta + "/ffprobe.txt");
                if (salida.empty()) {
                    std::printf("  (sin ffprobe en esta máquina: el MP3 se comprueba SIN él)\n");
                    const auto cab = primerosBytes(s.path, 3);
                    const bool id3 = cab.size() == 3 && std::memcmp(cab.data(), "ID3", 3) == 0;
                    const bool trama = tieneTramaMp3(s.path);
                    check(id3 || trama, "el MP3 tiene cabecera ID3 o tramas MPEG");
                } else {
                    const bool hayAudio = salida.find("codec_type=audio") != std::string::npos;
                    const bool hayVideo = salida.find("codec_type=video") != std::string::npos;
                    const bool esMp3 = salida.find("codec_name=mp3") != std::string::npos;
                    check(hayAudio, "el MP3 tiene un stream de AUDIO (ffprobe)");
                    check(!hayVideo, "el MP3 NO tiene stream de video (ffprobe)");
                    check(esMp3, "el códec del MP3 es mp3 (ffprobe)");
                    // La duración: 2 s con el relleno del codificador (el MP3
                    // añade muestras de relleno al final).
                    double dur = -1.0;
                    const size_t p = salida.find("duration=");
                    if (p != std::string::npos) dur = std::atof(salida.c_str() + p + 9);
                    check(dur > 1.5 && dur < 2.6,
                          "la duración del MP3 es la del tramo (" + std::to_string(dur) + " s)");
                    std::printf("  MP3: %s · %.3f s · %lld bytes\n", cod.c_str(), dur, (long long)tam);
                }
            }
        }
    }

    // ── 10. el contrato de los BITRATES que consume la orden de la IA ─────
    // La orden `export_audio` (app/studio/commands_builtin.cpp) no calcula
    // bitrates: pasa la calidad del proyecto (0 normal · 1 alta · 2 máxima)
    // al exportador y el exportador la traduce. Ese contrato se comprueba
    // AQUÍ, en la capa que lo cumple: si el mapeo se moviera, la orden
    // prometería una calidad que el archivo no tiene.
    {
        ExportSettings s;
        s.format = "mp3";
        s.quality = 0; check(exportBitrate(s) == 128000, "el MP3 normal son 128 kb/s (" + std::to_string(exportBitrate(s)) + ")");
        s.quality = 1; check(exportBitrate(s) == 192000, "el MP3 de calidad alta son 192 kb/s (" + std::to_string(exportBitrate(s)) + ")");
        s.quality = 2; check(exportBitrate(s) == 320000, "el MP3 de calidad máxima son 320 kb/s (" + std::to_string(exportBitrate(s)) + ")");
        // El WAV es PCM 24-bit estéreo a 48 kHz: sin pérdida, sin bitrate que
        // negociar (2.304 Mb/s). La calidad no lo cambia.
        ExportSettings w;
        w.format = "wav";
        w.quality = 0;
        const int64_t wavNormal = exportBitrate(w);
        w.quality = 2;
        check(wavNormal == exportBitrate(w) && wavNormal == 48000 * 2 * 24,
              "el WAV es PCM 24-bit estéreo a 48 kHz y no depende de la calidad (" +
                  std::to_string(wavNormal) + " b/s)");
    }

    std::filesystem::remove_all(carpeta, ec);
    std::printf("dcore_export_tests: %d comprobaciones, %d fallos\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
