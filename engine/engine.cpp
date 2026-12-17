#include "engine.h"
#include "../render/effects/catalog.h"
#include "../core/timeline/anim_props.h"
#include "../core/resilience/project_io.h"
#include "../core/serialize/json.h"
#include <android/log.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <fstream>
#include <sstream>
#include <future>
#include <algorithm>
#include <limits>
#include <chrono>
#include <cstdio>
#include <cmath>

#undef LOGI
#undef LOGE
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "DeathCore", __VA_ARGS__)
#define LOGV(...) __android_log_print(ANDROID_LOG_VERBOSE, "DeathCore", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DeathCore", __VA_ARGS__)

namespace dcore {

// Piso de duración: evita que un drag de trim colapse el clip a un tamaño
// inútil (0 o negativo) antes de que la UI alcance a clampar del otro lado.
// FIX (2026-09-06): movida al tope del TU — setEffectWindow() (línea ~980)
// también la usa y estaba declarada a mitad de archivo, tras su primer uso.
static constexpr TimeUs kMinClipDurUs = 100'000; // 100ms

// Espera en CPU a que el productor (codec) termine de escribir el AHB.
// El sync fd señaliza POLLIN cuando los writes son visibles. Scrub es user-paced,
// así que bloquear aquí es correcto y evita importar el fence como semáforo Vulkan.
// Fase 4: timeout ampliado a 350ms (antes 200ms).
// En dispositivos con CPU lenta + 4K HEVC, el fence puede tardar >200ms
// legítimamente bajo carga pesada (múltiples pistas + efectos Vulkan activos).
// Con 200ms se emitía un "acquire fence timeout" falso, el AHB se leía sin
// sincronizar y el frame salía corrupto (verde/basura). 350ms es suficiente
// para el peor caso observado (4K HEVC en SoC de gama media bajo carga).
// Efecto en latencia: el engine thread puede bloquearse hasta 350ms máx en este
// wait — aceptable porque el deadline de 60fps es 16.7ms y acquireAt() ya
// tiene su propio timeout de 500ms (preview) / 3s (export) más amplio.
// waitAcquireFence ahora vive en fence_util.h (incluido transitivamente vía
// engine.h -> decode_worker.h): DecodeWorker (Parte 2 del refactor de
// threading) necesita la misma función desde el hilo de decode, así que se
// extrajo para compartirla en vez de duplicar la lógica de timeout/EINTR/
// close(fd). Comportamiento idéntico al que tenía acá (mismo timeout,
// mismo criterio de reintento, mismo cierre de fd) -- ver fence_util.h.


// FIX (2026-09-07): parámetro const Timeline& — findClip/findClipAnyTrack solo
// leen (Track::find es const y devuelve Clip*), y clipAudioParams() es un
// getter const que consulta un snapshot shared_ptr<const Timeline>: con la
// firma no-const el compilador rechazaba el enlace ("would lose const
// qualifier"). Referencia a const acepta también los Timeline& mutables de
// editTracked, así que los call sites de escritura siguen intactos.
static Clip* findClip(const Timeline& tl, ClipId id, TrackId* outTrack = nullptr) {
    auto& tracks = tl.videoTracks();
    for (size_t t = 0; t < tracks.size(); ++t) {
        if (auto* c = tracks[t]->find(id)) {
            if (outTrack) *outTrack = static_cast<TrackId>(t);
            return c;
        }
    }
    return nullptr;
}

// Igual que findClip, pero también busca en audioTracks() y devuelve en qué
// vector (video vs audio) vivía el clip. Necesario para operaciones que
// antes asumían "todo clip vive en videoTracks()" (p.ej. trimClip) y por eso
// no hacían nada con clips de audio: findClip() nunca los encontraba, así
// que el trim del bloque de audio en el timeline era un no-op silencioso.
static Clip* findClipAnyTrack(const Timeline& tl, ClipId id, TrackId* outTrack, bool* outIsAudio) {
    if (auto* c = findClip(tl, id, outTrack)) {
        if (outIsAudio) *outIsAudio = false;
        return c;
    }
    auto& aTracks = tl.audioTracks();
    for (size_t t = 0; t < aTracks.size(); ++t) {
        if (auto* c = aTracks[t]->find(id)) {
            if (outTrack) *outTrack = static_cast<TrackId>(t);
            if (outIsAudio) *outIsAudio = true;
            return c;
        }
    }
    return nullptr;
}

bool Engine::init(AAssetManager* assets, const char* cacheDir) {
    assets_ = assets;
    setAssetManager(assets);

    if (!ctx_.init(false, cacheDir)) { LOGE("Vulkan init falló"); return false; }
    if (!timeline_.init(ctx_)) return false;
    if (!descPool_.init(ctx_, 3, 256)) return false; // 3 FIF, 256 sets/frame — decode paralelo de 5 clips

    registerCatalog(ctx_);
    codecs_.setInvalidateCallback([this](SourceId s){ onSourceInvalidated(s); });
    // AudioMixer abre sus propios AudioDecoder por path; reusa el mismo
    // registro de SourceId->path que ya mantiene CodecManager en vez de
    // duplicarlo (ver Engine::addSource, que sigue siendo la única función
    // que registra un source nuevo).
    audioMixer_.setPathLookup([this](SourceId s){ return codecs_.pathFor(s); });

    stop_ = false;
    thread_ = std::thread([this]{ threadMain(); });
    LOGI("Engine init ok");
    return true;
}

void Engine::threadMain() {
    auto lastTickWall = std::chrono::steady_clock::now();
    while (!stop_.load()) {
        std::function<void()> fn;
        bool tick = false;
        bool scrub = false;
        bool settle = false;
        TimeUs scrubT = 0;
        uint64_t scrubGeneration = 0;
        {
            std::unique_lock lk(cmdMtx_);
            if (playing_.load()) {
                // Pacing preciso a 60fps (16.666ms por tick). Usamos wait_until
                // desde el tiempo del último tick para que el tiempo consumido
                // en decodificar/renderizar no añada sleep duplicado.
                auto targetWall = lastTickWall + std::chrono::microseconds(playbackTickUs_.load());
                auto now = std::chrono::steady_clock::now();
                if (targetWall > now) {
                    cmdCv_.wait_until(lk, targetWall, [&]{
                        return !cmdQ_.empty() || hasPendingScrub_ || stop_.load() || !playing_.load();
                    });
                }
            } else {
                // An incomplete exact seek continues in short slices, even
                // after touch events stop. A successful preview disarms this.
                const int settleDelayMs = scrubSettleDelayMs_.load();
                const bool settleArmed = lastScrubUs_ >= 0
                                      && scrubSettleLeft_.load() > 0;
                if (settleArmed) {
                    cmdCv_.wait_for(lk, std::chrono::milliseconds(settleDelayMs), [&]{
                        return !cmdQ_.empty() || hasPendingScrub_ || stop_.load();
                    });
                } else {
                    cmdCv_.wait(lk, [&]{ return !cmdQ_.empty() || hasPendingScrub_ || stop_.load(); });
                }
            }
            if (stop_.load()) return;
            if (!cmdQ_.empty()) { fn = std::move(cmdQ_.front()); cmdQ_.pop(); }
            else if (hasPendingScrub_) {
                scrub = true; scrubT = pendingScrubUs_; hasPendingScrub_ = false;
                scrubGeneration = pendingScrubGeneration_;
            }
            else if (!playing_.load() && lastScrubUs_ >= 0
                     && scrubSettleLeft_.load() > 0) {
                settle = true;
                scrubSettleLeft_.fetch_sub(1);
                scrubT = lastScrubUs_;
                scrubGeneration = lastScrubGeneration_;
            }
            else if (playing_.load()) {
                tick = true;
                // Pacing NOMINAL: avanzar el reloj del tick en un período fijo,
                // NO leer now(). `lastTickWall = now()` absorbía el jitter de
                // scheduling del wait_until (despertar ±0.5-1ms del target) y
                // lo propagaba al target siguiente → el present FIFO (vsync)
                // quedaba desalineado y un clip de 30fps (hold 2:2) mostraba
                // judder 2:1:3. Sumar el período fijo hace que cada tick caiga
                // nominalmente cada 16.67ms: el wait compensa el jitter anterior
                // y un tick que se atrasó (decode lento) hace catch-up inmediato
                // en el siguiente sin acumular deriva permanente.
                lastTickWall += std::chrono::microseconds(playbackTickUs_.load());
            }
        }
        if (fn) { currentOp_.store("command"); fn(); }
        else if (scrub || settle) {
            currentOp_.store("previewScrub");
            previewScrub(scrubT, scrubGeneration);
        }
        else if (tick) { currentOp_.store("tickPlayback"); tickPlayback(); }

        // Fase 4 — Watchdog del engine thread: detectar si el thread se congela.
        // Si lastTickWallMs_ no se actualizó en los últimos 5 segundos MIENTRAS
        // el engine está reproduciendo o scrubbing (no en pausa idle), hay un
        // congelado real (vkDeviceWaitIdle bloqueado, codec saturado, etc.).
        if (playing_.load() || hasPendingScrub_) {
            int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            int64_t last = lastTickWallMs_.load();
            if (last > 0 && nowMs - last > 5000) {
                LOGE("[WATCHDOG] engine thread congelado por %lldms (playing=%d, pendingScrub=%d, op=%s) — "
                     "verificar GPU/codec/Vulkan fence",
                     (long long)(nowMs - last), playing_.load() ? 1 : 0,
                     hasPendingScrub_ ? 1 : 0, currentOp_.load());
                lastTickWallMs_.store(nowMs); // reset para no spam en cada tick
            }
        }
        currentOp_.store("idle");
    }
}


void Engine::requestScrub(TimeUs t) {
    const TimeUs duration = store_.snapshot()->duration();
    t = std::clamp<TimeUs>(t, 0, std::max<TimeUs>(0, duration));
    {
        std::lock_guard lk(cmdMtx_);
        pendingScrubUs_ = t;
        // Repeating a target (ACTION_UP, held finger) must not cancel useful
        // in-flight decoding. A different target invalidates the old render.
        if (scrubGeneration_.load() == 0 || playheadUs_.load() != t)
            scrubGeneration_.fetch_add(1);
        pendingScrubGeneration_ = scrubGeneration_.load();
        hasPendingScrub_ = true;
        playheadUs_.store(t); // authoritative requested position, not decoder lag
        scrubSettleLeft_.store(kScrubSettleRetries);
        scrubSettleDelayMs_.store(kScrubSettleDelayInitMs);
    }
    cmdCv_.notify_one();
}

// Avanza el playhead por wall-clock desde playOrigin*, luego scrub.
// El scrub es síncrono (cpuWait): el frame se presenta y el tick siguiente
// recalcula t desde el reloj → no acumula deriva por el costo del decode.
void Engine::tickPlayback() {
    if (!playing_.load()) return;
    // playback activo: la escalera settle/reintento es irrelevante (FIX 2026-09-07;
    // anularla a 0 evita renders redundantes tras pausar durante la escalera).
    scrubSettleLeft_.store(0);
    TimeUs t = playOriginUs_ + (TimeUs)std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - playOriginWall_).count();
    TimeUs end = store_.snapshot()->duration();
    if (end > 0 && t >= end) {
        playing_.store(false);
        previewScrub(end - 1000);
        LOGI("playback: fin de timeline t=%lld", (long long)t);
        return;
    }

    // ANTI-SKIP restaurado: sin este clamp regresa el "clip adelantado"
    // (playhead corre libre y el decoder se queda atrás → video saltado).
    // El 30fps sigue sin resolverse del todo, pero este clamp evita el
    // problema del clip adelantado que reportó el usuario.
    if (lastRequestUs_ >= 0) {
        t = std::min(t, lastRequestUs_ + playbackTickUs_.load());
    }
    previewScrub(t);
}

void Engine::setPlayback(bool playing) {
    if (playing == playing_.load()) return;
    if (playing) {
        // Reset de la cadencia al arrancar: vuelve al tick fijo de 60fps.
        // El callback de invalidación de CodecManager (hardReset/evict) abre
        // medir por sesión es
        // necesario.
        playbackTickUs_.store(kPlaybackTickUs);
        lastRequestUs_ = -1; // reset del ancla anti-skip: el playhead arranca
                             // desde playheadUs_ con el wall-clock; el primer
                             // tick re-limit ofrece la cadencia limpia.
        playOriginWall_ = std::chrono::steady_clock::now();
        {
            std::lock_guard lk(cmdMtx_);
            playOriginUs_ = std::max<TimeUs>(0, playheadUs_.load());
            hasPendingScrub_ = false;
            scrubGeneration_.fetch_add(1);
            scrubSettleLeft_.store(0);
        }
        playing_.store(true);
        cmdCv_.notify_all(); // salir del wait sin timeout en threadMain
        LOGI("playback: play desde %lldus", (long long)playOriginUs_);
    } else {
        playing_.store(false);
        LOGI("playback: pause en %lldus", (long long)playheadUs_.load());
        cmdCv_.notify_all();
    }
}

void Engine::recreatePreview(ANativeWindow* win) {
    preview_.destroy();
    // La surface cambia de tamaño (ej. aspect 9:16 forzado en UI): el renderer
    // y sus targets deben recrearse con las dims nuevas. Si queda ready_, el
    // render seguiría usando w/h del surface anterior → present desalineado.
    rendererReady_ = false;
    if (win) {
        // FIX (2026-09-07): era LOGE — recreatePreview es un camino NORMAL
        // (surfaceChanged al rotar/cambiar aspect del preview) y un nivel de
        // error en logcat lo confunde con fallas reales al diagnosticar
        // (aparecía adyacente al ruido de framework "setMaxDequeuedBufferCount
        // returned Invalid argument" de la reconfiguración del propio Surface,
        // que no es código nuestro y es inofensivo).
        LOGI("recreatePreview: win=%dx%d",
             ANativeWindow_getWidth(win), ANativeWindow_getHeight(win));

        // NOTA (revertido): hubo un intento de recalentar los decoders en
        // background aquí (evictAllOpen()+prepareAllAsync()) para mitigar el
        // lag al volver de background. Se sacó porque, seguido inmediatamente
        // de previewScrub() más abajo, crea una carrera real: el hilo de
        // prepareAllAsync y el fallback síncrono de acquire() dentro de
        // previewScrub() terminan abriendo DOS AImageReader/MediaCodec para
        // la MISMA fuente casi al mismo tiempo — confirmado en logcat (dos
        // ImageReader-*-0/-1 creados juntos) y reproducía un SIGSEGV
        // consistente en el hilo del segundo reader al desconectarse. Un
        // crash es estrictamente peor que el lag original; si se quiere
        // reintentar el prewarm, tiene que ir desacoplado de este scrub
        // inmediato (ej. con un delay o una señal de "decoder listo" antes
        // de dejar que acquire() actúe), no en la misma función.
        preview_.create(ctx_, win); // toma ownership del ANativeWindow
        // Re-ejecutar el último scrub: los scrubs que llegaron antes de tener
        // surface se descartaron silenciosamente en previewScrub.
        if (preview_.valid() && lastScrubUs_ >= 0)
            previewScrub(lastScrubUs_);
    }
}

void Engine::addSource(SourceId id, const std::string& path) {
    codecs_.registerSource(id, path);
    codecs_.prepareAsync(id);
}

void Engine::setSourceProxy(SourceId id, const std::string& proxyPath) {
    codecs_.setSourceProxy(id, proxyPath);
    // El decoder del proxy tiene duración/resolución distintas; evictar el
    // channel del original para que el próximo acquire abra el proxy.
    codecs_.evictAllOpen();
    // FIX (Parte 2, threading): evictAllOpen() de arriba solo invalida
    // decoders residentes en CodecManager -- un DecodeWorker de preview para
    // [id] (ver providePreviewFrame) abre su propio HwDecoder por FUERA de
    // CodecManager y nunca ve ese invalidate. Sin este erase() seguiría
    // decodificando el path VIEJO (pre-proxy) indefinidamente. El próximo
    // providePreviewFrame() para [id] recrea el worker con el path nuevo.
    {
        std::lock_guard lk(engineMediaMtx_);
        decodeWorkers_.erase(id);
        decodeWorkerLastSeenTick_.erase(id);
        lastGoodFrameBySource_.erase(id);
    }
}





void Engine::setDeviceProfile(const std::string& profileCsv) {
    // Formato v2: vendor,cores,bigCores,maxFreqMHz,gpuTier,npuTier,
    //              maxDecoders,maxOverlayTracks,preferProxy,allowDownscale.
    // El plan se calcula en Java (DeviceProfile) para mantener una sola
    // fuente de verdad; C++ solo aplica los límites al pool de decoders y
    // conserva los hints para los caminos de preview/export.
    std::istringstream stream(profileCsv);
    std::vector<int> values;
    std::string token;
    while (std::getline(stream, token, ',')) {
        try { values.push_back(std::stoi(token)); } catch (...) { values.push_back(0); }
    }
    int vendor = values.empty() ? 0 : values[0];
    int decodersValue = values.size() > 6 ? values[6] : 0;
    int overlayValue = values.size() > 7 ? values[7] : 0;
    int proxyValue = values.size() > 8 ? values[8] : 0;
    int downscaleValue = values.size() > 9 ? values[9] : 0;
    size_t decoders = 10;
    if (decodersValue > 0) {
        decoders = static_cast<size_t>(decodersValue);
    } else {
        // Fallback v1: sin plan explícito, mantener la tabla conservadora.
        switch (vendor) {
            case 1: decoders = 10; break; // QUALCOMM
            case 2: case 3: case 4: case 6: decoders = 8; break; // MTK/Exynos/Tensor/Rockchip
            case 5: decoders = 6; break; // UNISOC
            default: decoders = 10; break;
        }
    }
    codecs_.setMaxDecoders(decoders);
    codecs_.setMaxOverlayTracks(overlayValue);
    codecs_.setPreferProxy(proxyValue != 0);
    codecs_.setAllowDownscale(downscaleValue != 0);
    LOGI("device profile: vendor=%d cores=%d big=%d maxFreq=%dMHz gpuTier=%d npuTier=%d -> decoders=%zu overlay=%d proxy=%d downscale=%d",
         vendor,
         values.size() > 1 ? values[1] : 0,
         values.size() > 2 ? values[2] : 0,
         values.size() > 3 ? values[3] : 0,
         values.size() > 4 ? values[4] : 0,
         values.size() > 5 ? values[5] : 0,
         decoders,
         overlayValue,
         proxyValue,
         downscaleValue);
}

void Engine::setProxyMode(bool useOriginals) {
    codecs_.setProxyMode(useOriginals);
    codecs_.evictAllOpen();
    // Mismo motivo que setSourceProxy() arriba: setProxyMode() conmuta TODOS
    // los paths registrados de golpe (edición <-> export), y ningún
    // DecodeWorker de preview se entera por su cuenta -- se descartan todos,
    // el próximo providePreviewFrame() de cada fuente recrea el worker con
    // el path vigente.
    {
        std::lock_guard lk(engineMediaMtx_);
        decodeWorkers_.clear();
        decodeWorkerLastSeenTick_.clear();
        lastGoodFrameBySource_.clear();
    }
}

Engine::GpuInfo Engine::getGpuInfo() const {
    GpuInfo info;
    const VkPhysicalDeviceProperties& p = ctx_.gpuProperties();
    info.name = p.deviceName; // VkPhysicalDeviceProperties::deviceName es char[256] null-terminado
    info.vendorId = p.vendorID;
    info.deviceId = p.deviceID;
    info.isDiscrete = (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
    return info;
}

void Engine::addClipToTimeline(ClipId clipId, SourceId src, TrackId trackIdx, TimeUs startUs, TimeUs inUs, TimeUs durationUs) {
    // probeDuration() en vez de acquire(): solo necesitamos el número, no dejar
    // el decoder residente. acquire() promovía el Channel a map_ (ocupando un
    // slot de kMaxDecoders) por cada clip importado, así que una importación
    // múltiple de varios clips 4K/HEVC dejaba 3-4 decoders de hardware vivos
    // simultáneamente compitiendo por throughput real del vendor, mucho antes
    // de que el playhead llegara a necesitarlos — causa del stall/recover que
    // nunca se recuperaba (ver comentario en codec_manager.h::probeDuration).
    TimeUs dur = codecs_.probeDuration(src);
    if (dur <= 0) { LOGE("addClip: fuente %u sin duración", src); return; }

    TimeUs clampedIn = std::clamp<TimeUs>(inUs, 0, dur);
    TimeUs clampedDur = (durationUs > 0) ? std::min(durationUs, dur - clampedIn) : (dur - clampedIn);
    if (clampedDur <= 0) { LOGE("addClip: duración inválida tras clamp"); return; }

    // El plan del dispositivo es la autoridad de seguridad para overlays: la
    // UI ya clampea, pero una edición/import directa no debe poder superar el
    // límite de pistas secundarias soportado por la GPU detectada.
    if (trackIdx > 0) {
        const TrackId maxOverlay = (TrackId)codecs_.maxOverlayTracks();
        if (maxOverlay > 0 && trackIdx > maxOverlay) {
            LOGW("addClip: overlay track %u > plan max %u (clip %u)", (unsigned)trackIdx, (unsigned)maxOverlay, clipId);
            trackIdx = maxOverlay;
        }
    }

    store_.editTracked([&](Timeline& tl){
        // FIX (PiP congelado 2026-09-07): las pistas de superposición (trackIdx > 0)
        // se creaban con addVideoTrack() sin argumento, cuyo default es
        // TrackType::Main. Con tipo Main, el "MogaPlay hold" del FrameRenderer
        // (sujetar al clip más cercano cuando el playhead cae fuera del rango de
        // la pista) aplicaba TAMBIÉN a la pista del PIP: al terminar la ventana
        // del overlay, cada frame volvía a evaluar su último clip en end()-1000us
        // → el último frame quedaba compuesto para siempre sobre el video base.
        // La pista 0 es el fondo (única pista Main legítima); las superposiciones
        // son Secondary (canal PIP según el comentario en addClipToTimeline).
        while (tl.videoTracks().size() <= trackIdx)
            tl.addVideoTrack(trackIdx == 0 ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = clipId;
        c->sourceId = src;
        c->sourceType = SourceType::Video;
        c->start = startUs;
        c->in = clampedIn;
        c->duration = clampedDur;
        c->timeMap.setConstant(1.0);
        // FIX (pedido del usuario — "los pip de video se dibujan en la
        // totalidad de la pantalla y no deberia ser asi"): un clip
        // trackIdx > 0 (pista Secondary, el canal de superposición/PIP —
        // ver MainActivity.onSuperponer/pipClips) se creaba con
        // sx=sy=1.0 por defecto, igual que el clip de la pista principal
        // (trackIdx == 0). Como sx/sy multiplican el resultado del
        // contain-fit automático del shader (ver comentario en
        // setClipTransform más abajo), sx=sy=1.0 significa "ocupa todo
        // el cuadro" — de ahí que un PIP recién agregado tapara el video
        // principal en vez de leerse como una superposición pequeña.
        // Ahora, para clips de superposición, arranca al 18% (dentro del
        // rango 15-20% pedido) en vez de a pantalla completa. Posición
        // (px/py) se deja centrada.
        //
        // PARIDAD CON EL ESCRITORIO (anotado el 2026-12-17): el escritorio
        // (engine/edit_session.h → EditSession::addVideoClip con
        // pipScale=false) inserta el clip del CABEZAL a TAMAÑO COMPLETO en
        // las pistas superiores: allí una pista superior es OTRA CAPA, no un
        // PIP. Esta copia (Android) mantiene el PIP al 18 %. La diferencia es
        // deliberada; queda escrita en los dos lados para que las copias no
        // se separen en silencio.
        if (trackIdx > 0) {
            constexpr float kDefaultPipScale = 0.18f;
            c->sx.setKey(0, kDefaultPipScale, Interp::Linear);
            c->sy.setKey(0, kDefaultPipScale, Interp::Linear);
        }
        tl.addClip(trackIdx, std::move(c));
    });
    LOGI("clip añadido: id=%u src=%u track=%u in=%lldus dur=%lldus", clipId, src, trackIdx, (long long)clampedIn, (long long)clampedDur);
}

void Engine::removeClipFromTimeline(ClipId id, bool ripple) {
    // FIX FUGA DE DECODER/TEXTURAS TRAS BORRAR UN CLIP (auditoría 2026-09-08,
    // fase 3): ver comentario largo en CodecManager::releaseSource(). Se
    // captura el sourceId ANTES de remover (findClipAnyTrack sobre el
    // estado todavía vigente) para poder, después de la edición, comprobar
    // si algún OTRO clip restante sigue usando esa misma fuente -- solo en
    // ese caso (sourceType==Video, el único tipo que de verdad ocupa un
    // slot de CodecManager; Image/Text nunca lo tocan) se libera el
    // decoder+texturas de inmediato en vez de esperar al LRU pasivo.
    SourceId removedSourceId = 0;
    bool checkSource = false;
    store_.editTracked([&](Timeline& tl){
        if (Clip* c = findClipAnyTrack(tl, id, nullptr, nullptr)) {
            if (c->sourceType == SourceType::Video) {
                removedSourceId = c->sourceId;
                checkSource = true;
            }
        }
        bool removed = false;
        for (size_t t = 0; t < tl.videoTracks().size() && !removed; ++t) {
            removed = tl.removeClip(t, id, ripple);
        }
        // videoTracks() y audioTracks() son DOS espacios de TrackId paralelos:
        // sin esta segunda pasada, "Eliminar" sobre un clip de audio era un
        // no-op silencioso (el clip seguía en el timeline y su bloque/trims
        // seguían táctiles).
        for (size_t t = 0; t < tl.audioTracks().size() && !removed; ++t) {
            removed = tl.removeClip(t, id, ripple, /*isAudioTrack=*/true);
        }
        if (removed) LOGI("clip removido: id=%u", id);
    });
    if (checkSource) {
        bool stillUsed = false;
        auto snap = store_.snapshot();
        for (auto& t : snap->videoTracks())
            for (auto& c : t->clips_)
                if (c->sourceType == SourceType::Video && c->sourceId == removedSourceId) { stillUsed = true; break; }
        if (!stillUsed)
            for (auto& t : snap->audioTracks())
                for (auto& c : t->clips_)
                    if (c->sourceType == SourceType::Video && c->sourceId == removedSourceId) { stillUsed = true; break; }
        if (!stillUsed) codecs_.releaseSource(removedSourceId);
    }
}

void Engine::addEffectToClip(ClipId clipId, const std::string& effectName) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            auto fx = EffectRegistry::create(effectName, ctx_);
            // init() falla silencioso (SPIR-V ausente/corrupto, OOM del
            // driver): un nodo sin pipeline en la fxChain es SIGSEGV en el
            // primer frame que lo renderice (apply() ya degrada a
            // fallbackCopy, pero ni siquiera debe llegar ahí). No admitir.
            if (fx && fx->isValid()) {
                c->fxChain.push_back(std::move(fx));
                LOGI("efecto añadido a clip id=%u: %s", clipId, effectName.c_str());
            } else {
                LOGE("efecto descartado (pipeline inválida): %s", effectName.c_str());
            }
        }
    });
}

std::vector<PresetSummary> Engine::listXytPresets(const std::string& presetDir) const {
    return dcore::listXytPresets(presetDir); // función libre en preset_loader.cpp
}

void Engine::applyXytPreset(ClipId clipId, const std::string& presetDir, const std::string& presetId) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            auto report = dcore::applyXytPreset(presetDir, presetId, *c, ctx_);
            LOGI("preset xyt '%s' aplicado a clip id=%u: opacity=%d efectos=%zu sin-mapear=%zu",
                 presetId.c_str(), clipId, report.opacityApplied,
                 report.effectsAdded.size(), report.unsupportedTracks.size());
        } else {
            LOGE("applyXytPreset: clip id=%u no encontrado", clipId);
        }
    });
}

void Engine::setClipMuted(ClipId clipId, bool muted) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) c->muted = muted;
    });
}

// commit=false para el drag del slider de volumen (no ensucia undo tick a
// tick); commit=true en ACTION_UP. Mismo patrón que setClipTransform.
// (findClipAnyTrack: este setter aplica a clips de audio importados, que
// viven en audioTracks() y antes quedaban invisibles para findClip().)
void Engine::setClipVolume(ClipId clipId, float volume, bool commit) {
    auto fn = [&](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) c->volume.setKeys({{0, volume}});
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

// commit=false para arrastre continuo del slider de opacidad (mismo patrón
// que setClipTransform/setClipVolume: no ensucia undo tick a tick).
void Engine::setClipOpacity(ClipId clipId, float opacity, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) c->opacity.setKey(0, opacity, Interp::Linear);
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

void Engine::setClipEq(ClipId clipId, float lowDb, float midDb, float highDb, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) {
            c->eqLowDb.setKey(0, lowDb, Interp::Linear);
            c->eqMidDb.setKey(0, midDb, Interp::Linear);
            c->eqHighDb.setKey(0, highDb, Interp::Linear);
        }
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

void Engine::setClipReverb(ClipId clipId, bool enabled, float roomSize, float wetDry, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) {
            c->reverbEnabled = enabled;
            c->reverbRoomSize.setKey(0, roomSize, Interp::Linear);
            c->reverbWetDry.setKey(0, wetDry, Interp::Linear);
        }
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

void Engine::setClipNoiseGate(ClipId clipId, bool enabled, float amount, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) {
            c->noiseGateEnabled = enabled;
            c->noiseGateAmount.setKey(0, amount, Interp::Linear);
        }
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

void Engine::setClipPitch(ClipId clipId, float semitones, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) c->pitchSemitones.setKey(0, semitones, Interp::Linear);
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

// Fades de audio por clip (port de MogaFilmora). findClipAnyTrack: los fades
// aplican tanto a clips de audio importados (audioTracks()) como a la pista
// de audio de clips de video (videoTracks()).
void Engine::setClipAudioFade(ClipId clipId, float fadeInMs, float fadeOutMs, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId; bool isAudio = false;
        if (auto* c = findClipAnyTrack(tl, clipId, &tId, &isAudio)) {
            c->audioFadeInMs.setKey(0, std::max(0.f, fadeInMs), Interp::Linear);
            c->audioFadeOutMs.setKey(0, std::max(0.f, fadeOutMs), Interp::Linear);
        }
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

void Engine::setDucking(bool enabled, float amount) {
    audioMixer_.setDucking(enabled, amount);
}

void Engine::setClipHidden(ClipId clipId, bool hidden) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) c->hidden = hidden;
    });
}

// mode: 0=Normal 1=Add 2=Multiply 3=Screen 4=Darken 5=Lighten (ver BlendMode
// en clip.h). Fuera de rango se ignora silenciosamente — el picker de UI ya
// restringe a valores válidos, así que esto es solo defensa en profundidad.
void Engine::setClipBlendMode(ClipId clipId, uint32_t mode) {
    if (mode >= uint32_t(BlendMode::COUNT)) { LOGE("setClipBlendMode: modo inválido %u", mode); return; }
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) c->blend = BlendMode(mode);
    });
}

// Fase G ("Importar Audio" estilo AuraPlay): a diferencia de
// addClipToTimeline (siempre la fuente completa), acá el usuario ya recortó
// un segmento en el diálogo "Select Audio Segment" ANTES de llamar esto —
// inUs/durationUs llegan explícitos, no se derivan de probeDuration(). Sí
// se usa probeDuration() para clamplear: un segmento pedido más largo que
// la fuente real se recorta, no se inserta con audio "fantasma" al final.
void Engine::addAudioClipToTimeline(ClipId clipId, SourceId src, TrackId trackIdx,
                                    TimeUs startUs, TimeUs inUs, TimeUs durationUs) {
    TimeUs srcDur = codecs_.probeDuration(src);
    if (srcDur <= 0) { LOGE("addAudioClip: fuente %u sin duración", src); return; }
    TimeUs clampedIn = std::clamp<TimeUs>(inUs, 0, srcDur);
    TimeUs clampedDur = std::min(durationUs, srcDur - clampedIn);
    if (clampedDur <= 0) { LOGE("addAudioClip: segmento vacío tras clamp"); return; }

    store_.editTracked([&](Timeline& tl){
        while (tl.audioTracks().size() <= trackIdx) tl.addAudioTrack();
        auto c = std::make_unique<Clip>();
        c->id = clipId;
        c->sourceId = src;
        c->sourceType = SourceType::Video; // sin decoder especial para "solo audio" — mismo camino que el audio embebido de un clip de video (ver AudioMixer)
        c->start = startUs;
        c->in = clampedIn;
        c->duration = clampedDur;
        c->timeMap.setConstant(1.0);
        tl.addClip(trackIdx, std::move(c), /*isAudioTrack=*/true);
    });
    LOGI("clip de audio añadido: id=%u src=%u track=%u in=%lldus dur=%lldus",
         clipId, src, trackIdx, (long long)clampedIn, (long long)clampedDur);
}

bool Engine::captureFrameRgba(std::vector<uint8_t>& outRgba, uint32_t& outW, uint32_t& outH) {
    if (!rendererReady_) { LOGE("captureFrameRgba: preview aún no inicializado"); return false; }

    // El resultado vive en shared_ptr: si el engine thread está ocupado
    // (export bloqueante) y el wait_for expira, la lambda que queda en la
    // cola escribe en memoria viva, nunca en el stack del caller (UAF).
    struct Result { std::vector<uint8_t> rgba; uint32_t w = 0, h = 0; };
    auto result = std::make_shared<Result>();
    auto promise = std::make_shared<std::promise<bool>>();
    auto future = promise->get_future();
    post([this, result, promise]{
        GpuImage& target = renderer_.target();
        result->w = target.width; result->h = target.height;
        if (result->w == 0 || result->h == 0) { promise->set_value(false); return; }

        VkDeviceSize bufSize = (VkDeviceSize)result->w * result->h * 4;
        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory stagingMem = VK_NULL_HANDLE;
        VkBufferCreateInfo bci = {};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = bufSize;
        bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(ctx_.device(), &bci, nullptr, &staging) != VK_SUCCESS) {
            promise->set_value(false); return;
        }
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(ctx_.device(), staging, &req);
        VkMemoryAllocateInfo mai = {};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = ctx_.findMemoryType(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (mai.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(ctx_.device(), &mai, nullptr, &stagingMem) != VK_SUCCESS ||
            vkBindBufferMemory(ctx_.device(), staging, stagingMem, 0) != VK_SUCCESS) {
            vkDestroyBuffer(ctx_.device(), staging, nullptr);
            if (stagingMem) vkFreeMemory(ctx_.device(), stagingMem, nullptr);
            promise->set_value(false); return;
        }

        VkCommandBuffer cmd = ctx_.beginOneShot();
        target.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {result->w, result->h, 1};
        vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               staging, 1, &region);
        ctx_.endOneShot(cmd);

        result->rgba.resize((size_t)bufSize);
        void* mapped = nullptr;
        if (vkMapMemory(ctx_.device(), stagingMem, 0, bufSize, 0, &mapped) != VK_SUCCESS) {
            vkDestroyBuffer(ctx_.device(), staging, nullptr);
            vkFreeMemory(ctx_.device(), stagingMem, nullptr);
            promise->set_value(false); return;
        }
        std::memcpy(result->rgba.data(), mapped, (size_t)bufSize);
        vkUnmapMemory(ctx_.device(), stagingMem);

        vkDestroyBuffer(ctx_.device(), staging, nullptr);
        vkFreeMemory(ctx_.device(), stagingMem, nullptr);
        promise->set_value(true);
    });
    if (future.wait_for(std::chrono::milliseconds(2000)) != std::future_status::ready) return false;
    if (!future.get()) return false;
    outW = result->w; outH = result->h;
    outRgba = std::move(result->rgba);
    return true;
}

// Reusa exactamente el mismo mecanismo de textura estática que Fase E
// (textTextures_ + provideFrame) — la única diferencia es SourceType::Image
// en vez de Text, y que el bitmap viene de una captura GPU en vez de
// Canvas. sourceType=Image hace que Clip::frameAt() fije sourcePts=0
// siempre (ver clip.h), consistente con "textura fija, no avanza".
void Engine::freezeClipAtCurrentFrame(ClipId clipId) {
    // IMPORTANTE: esta función corre en el hilo LLAMADOR (JNI/UI), NO en el
    // engine thread — captureFrameRgba ya hace su propio post()+wait interno,
    // así que si freezeClipAtCurrentFrame se posteara TAMBIÉN (o si se
    // llamara desde dentro de un lambda ya posteado), el post() interno de
    // captureFrameRgba jamás correría: el engine thread estaría ocupado
    // esperando a sí mismo → deadlock. Por eso la mutación real (editTracked
    // + upload de textura) va en un post() SEPARADO, después de que
    // captureFrameRgba ya devolvió los bytes al hilo llamador.
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    if (!captureFrameRgba(rgba, w, h)) { LOGE("freezeClipAtCurrentFrame: captura falló"); return; }

    post([this, clipId, rgba = std::move(rgba), w, h]{
        store_.editTracked([&](Timeline& tl){
            TrackId tId;
            if (auto* c = findClip(tl, clipId, &tId)) c->sourceType = SourceType::Image;
        });
        setClipTextBitmap(clipId, rgba, w, h); // reusa el uploader de Fase E, mismo textTextures_
        LOGI("clip %u congelado en frame actual (%ux%u)", clipId, w, h);
    });
}

void Engine::reorderClips(TrackId trackIdx, std::vector<ClipId> orderedIds) {
    store_.editTracked([&](Timeline& tl){
        if (trackIdx >= tl.videoTracks().size()) { LOGE("reorderClips: track %u fuera de rango", trackIdx); return; }
        Track* tk = tl.videoTracks()[trackIdx].get();

        std::vector<std::unique_ptr<Clip>> reordered;
        reordered.reserve(tk->clips_.size());
        for (ClipId id : orderedIds) {
            for (auto& c : tk->clips_) {
                if (c && c->id == id) { reordered.push_back(std::move(c)); break; }
            }
        }
        // Cualquier clip de la pista que no vino en orderedIds (no debería
        // pasar si la UI mandó la lista completa) se agrega al final en vez
        // de perderse — más seguro que descartarlo silenciosamente.
        for (auto& c : tk->clips_) if (c) reordered.push_back(std::move(c));

        TimeUs cursor = 0;
        for (auto& c : reordered) {
            c->start = cursor;
            c->transitionOutType = 0; // transiciones viejas ya no aplican al nuevo vecino
            c->transitionOutDurationUs = 0;
            cursor += c->duration;
        }
        tk->clips_ = std::move(reordered);
    });
    LOGI("clips reordenados en track=%u (%zu ids)", trackIdx, orderedIds.size());
}

// Fase R: ver comentario en engine.h. Busca la pista Main/Secondary más al
// frente (toFront) o más atrás (!toFront) del vector video_ y mueve la
// PISTA ENTERA del clip ahí — no el clip, para no disparar
// Track::resolveOverlaps contra el contenido de la pista destino (un
// overlay/PiP se solapa EN TIEMPO con el fondo a propósito).
void Engine::setClipZOrder(ClipId clipId, bool toFront) {
    store_.editTracked([&](Timeline& tl){
        TrackId curTrack = 0;
        Clip* c = findClip(tl, clipId, &curTrack);
        if (!c) { LOGE("setClipZOrder: clip %u no encontrado", clipId); return; }
        auto& tracks = tl.videoTracks();
        auto isReorderable = [&](size_t t){
            auto ty = tracks[t]->type();
            return ty == TrackType::Main || ty == TrackType::Secondary;
        };
        if (curTrack >= tracks.size() || !isReorderable(curTrack)) {
            LOGE("setClipZOrder: clip %u no está en una pista Main/Secondary, no aplica", clipId);
            return;
        }
        int target = -1;
        if (toFront) {
            for (int t = (int)tracks.size() - 1; t >= 0; --t) if (isReorderable((size_t)t)) { target = t; break; }
        } else {
            for (int t = 0; t < (int)tracks.size(); ++t) if (isReorderable((size_t)t)) { target = t; break; }
        }
        if (target < 0 || (TrackId)target == curTrack) return;
        tl.moveVideoTrack(curTrack, (TrackId)target);
    });
    LOGI("clip %u: pista movida a %s del painter's order", clipId, toFront ? "el frente" : "atrás");
}

void Engine::moveLayer(ClipId clipId, int steps) {
    if (steps == 0) return;
    store_.editTracked([&](Timeline& tl){
        TrackId cur = 0;
        Clip* c = findClip(tl, clipId, &cur);
        if (!c) { LOGE("moveLayer: clip %u no encontrado", clipId); return; }
        const auto& tracks = tl.videoTracks();
        if (cur >= tracks.size() || tracks[cur]->type() != TrackType::Secondary) {
            LOGE("moveLayer: clip %u no está en una pista Secondary, no aplica", clipId);
            return;
        }
        const int dir = steps > 0 ? 1 : -1;
        int remaining = steps > 0 ? steps : -steps;
        while (remaining-- > 0) {
            int t = (int)cur + dir;
            // Solo pistas Secondary con contenido: las vacías no cuentan como capa y las
            // Main/Text/Effects/Freeform conservan su posición en el painter's order.
            while (t >= 0 && t < (int)tracks.size() &&
                   (tracks[(size_t)t]->type() != TrackType::Secondary || tracks[(size_t)t]->clips_.empty())) t += dir;
            if (t < 0 || t >= (int)tracks.size()) break;
            tl.swapVideoTracks(cur, (TrackId)t);
            cur = (TrackId)t;
        }
    });
    LOGI("clip %u: capa reordenada %d paso(s)", clipId, steps);
}

void Engine::duplicateClip(ClipId newClipId, ClipId srcClipId) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        Clip* src = findClip(tl, srcClipId, &tId);
        if (!src) { LOGE("duplicateClip: clip %u no encontrado", srcClipId); return; }
        auto copy = src->deepCopy();
        copy->id = newClipId;
        copy->start = src->end(); // pegado al final del original
        copy->transitionOutType = 0; // no arrastra la transición del original (no tiene sentido duplicada)
        copy->transitionOutDurationUs = 0;
        tl.addClip(tId, std::move(copy));
    });
    LOGI("clip duplicado: src=%u nuevo=%u", srcClipId, newClipId);
}

void Engine::replaceClipSource(ClipId clipId, SourceId newSrc) {
    TimeUs newSrcDur = codecs_.probeDuration(newSrc);
    if (newSrcDur <= 0) { LOGE("replaceClipSource: fuente %u sin duración", newSrc); return; }
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        Clip* c = findClip(tl, clipId, &tId);
        if (!c) { LOGE("replaceClipSource: clip %u no encontrado", clipId); return; }
        c->sourceId = newSrc;
        c->in = std::min<TimeUs>(c->in, std::max<TimeUs>(0, newSrcDur - 1));
        c->duration = std::min(c->duration, newSrcDur - c->in);
    });
    LOGI("fuente reemplazada: clip=%u nueva_src=%u", clipId, newSrc);
}

void Engine::addTextClip(ClipId clipId, TimeUs startUs, TimeUs durationUs) {
    if (durationUs <= 0) { LOGE("addTextClip: duración inválida"); return; }
    store_.editTracked([&](Timeline& tl){
        size_t textTrackIdx = tl.videoTracks().size();
        for (size_t i = 0; i < tl.videoTracks().size(); i++) {
            if (tl.videoTracks()[i]->type() == TrackType::Text) { textTrackIdx = i; break; }
        }
        if (textTrackIdx == tl.videoTracks().size()) tl.addTextTrack();
        auto c = std::make_unique<Clip>();
        c->id = clipId;
        c->sourceId = 0; // sin decoder real, ver Clip::TextStyle/comentario en clip.h
        c->sourceType = SourceType::Text;
        c->start = startUs;
        c->in = 0;
        c->duration = durationUs;
        c->timeMap.setConstant(1.0);
        tl.addClip(textTrackIdx, std::move(c));
    });
    LOGI("clip de texto añadido: id=%u start=%lldus dur=%lldus", clipId, (long long)startUs, (long long)durationUs);
}

void Engine::addAdjustmentClip(ClipId clipId, TimeUs startUs, TimeUs durationUs, bool isColorAdjust) {
    if (durationUs <= 0) { LOGE("addAdjustmentClip: duración inválida"); return; }
    store_.editTracked([&](Timeline& tl){
        const TrackType wantType = isColorAdjust ? TrackType::ColorAdjust : TrackType::Effects;
        size_t targetTrackIdx = tl.videoTracks().size();
        for (size_t i = 0; i < tl.videoTracks().size(); i++) {
            if (tl.videoTracks()[i]->type() == wantType) {
                bool hasOverlap = false;
                for (auto& existing : tl.videoTracks()[i]->clips_) {
                    if (existing && startUs < existing->end() && existing->start < (startUs + durationUs)) {
                        hasOverlap = true;
                        break;
                    }
                }
                if (!hasOverlap) {
                    targetTrackIdx = i;
                    break;
                }
            }
        }
        if (targetTrackIdx == tl.videoTracks().size()) {
            targetTrackIdx = tl.videoTracks().size();
            (isColorAdjust ? tl.addColorAdjustTrack() : tl.addEffectsTrack());
        }
        auto c = std::make_unique<Clip>();
        c->id = clipId;
        c->sourceId = 0; // sin decoder: contenedor puro de fxChain, ver comentario en frame_renderer.cpp
        c->sourceType = SourceType::Text; // no hay SourceType::Effects propio; se ignora en el loop de Effects tracks
        c->start = startUs;
        c->in = 0;
        c->duration = durationUs;
        c->timeMap.setConstant(1.0);
        if (Track* tk = tl.findTrackMut(false, (TrackId)targetTrackIdx)) {
            tk->insertNonDestructive(std::move(c));
        }
    });
    LOGI("capa de ajuste añadida: id=%u start=%lldus dur=%lldus", clipId, (long long)startUs, (long long)durationUs);
}

void Engine::setClipTextBitmap(ClipId clipId, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
    if (rgba.size() < (size_t)w * h * 4) { LOGE("setClipTextBitmap: buffer chico para %ux%u", w, h); return; }
    if (!textSampler_) textSampler_ = renderer_.compositor().regularSampler();

    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    GpuImage img = GpuImage::create(ctx_, w, h, VK_FORMAT_R8G8B8A8_UNORM, usage);
    if (!img.image) { LOGE("setClipTextBitmap: fallo al crear GpuImage %ux%u", w, h); return; }

    // Staging + upload — mismo patrón que CurvesEffect::uploadLut (ver
    // catalog.cpp), solo que acá el buffer es RGBA8 de tamaño variable en
    // vez de una LUT fija de 256 texels.
    VkDeviceSize size = (VkDeviceSize)w * h * 4;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    VkBufferCreateInfo bci = {};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = size;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(ctx_.device(), &bci, nullptr, &staging) != VK_SUCCESS) return;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(ctx_.device(), staging, &req);
    VkMemoryAllocateInfo mai = {};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = ctx_.findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(ctx_.device(), &mai, nullptr, &stagingMem) != VK_SUCCESS ||
        vkBindBufferMemory(ctx_.device(), staging, stagingMem, 0) != VK_SUCCESS) {
        vkDestroyBuffer(ctx_.device(), staging, nullptr);
        if (stagingMem) vkFreeMemory(ctx_.device(), stagingMem, nullptr);
        return;
    }
    void* mapped = nullptr;
    if (vkMapMemory(ctx_.device(), stagingMem, 0, size, 0, &mapped) != VK_SUCCESS) {
        vkDestroyBuffer(ctx_.device(), staging, nullptr);
        vkFreeMemory(ctx_.device(), stagingMem, nullptr);
        return;
    }
    std::memcpy(mapped, rgba.data(), (size_t)size);
    vkUnmapMemory(ctx_.device(), stagingMem);

    VkCommandBuffer cmd = ctx_.beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, staging, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    img.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ctx_.endOneShot(cmd);

    vkDestroyBuffer(ctx_.device(), staging, nullptr);
    vkFreeMemory(ctx_.device(), stagingMem, nullptr);

    // FIX (auditoría 2026-09-06): el mapa crecía sin límite en sesiones
    // largas con muchos clips de texto/congelados (hasta ~8-10MB VRAM por
    // textura a pantalla completa). Cap 24 con eviction FIFO: el caption
    // LRU-8 solo cubre el camino de captions; este es el camino directo
    // JNI. Si la UI re-pide una textura expulsada, Kotlin la vuelve a
    // subir (mismo flujo que una edición de texto).
    if (textTextures_.size() >= 24 && !textTextures_.count(clipId))
        textTextures_.erase(textTextures_.begin());
    textTextures_[clipId] = std::move(img); // destructor de la anterior libera su GPU memory
    LOGI("texto rasterizado subido: clip=%u %ux%u", clipId, w, h);
}

void Engine::setClipMask(ClipId clipId, ClipId maskClipId) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) c->maskClipId = maskClipId;
    });
}

void Engine::beginEffectRegion(ClipId clipId, const std::string& effectName, uint32_t regionId, TimeUs atUs) {
    store_.edit([&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c) return;
        auto node = EffectRegistry::create(effectName, ctx_);
        if (!node) { LOGE("beginEffectRegion: no se pudo crear efecto '%s'", effectName.c_str()); return; }
        node->regionId = regionId;
        node->regionStartUs = atUs;
        node->regionEndUs = atUs; // ventana de largo cero hasta el primer extend
        c->fxChain.push_back(std::move(node));
        LOGI("beginEffectRegion: clip=%u fx=%s region=%u en t=%lldus", clipId, effectName.c_str(), regionId, (long long)atUs);
    });
}

static EffectNode* findRegionNode(Timeline& tl, ClipId clipId, uint32_t regionId) {
    TrackId tId;
    Clip* c = findClip(tl, clipId, &tId);
    if (!c) return nullptr;
    for (auto& fx : c->fxChain) if (fx->regionId == regionId) return fx.get();
    return nullptr;
}

void Engine::extendEffectRegion(ClipId clipId, uint32_t regionId, TimeUs atUs) {
    store_.edit([&](Timeline& tl){
        if (auto* node = findRegionNode(tl, clipId, regionId)) {
            node->regionStartUs = std::min(node->regionStartUs, atUs);
            node->regionEndUs = std::max(node->regionEndUs, atUs);
        }
    });
}

// No-op mutation: el valor ya lo dejaron begin/extend (vía store_.edit(), sin
// historial). Lo único que hace falta acá es que editTracked() empuje el
// estado actual al undo stack UNA vez, colapsando toda la pincelada en un
// solo Ctrl+Z — mismo patrón que setClipTransform(commit=true).
void Engine::finalizeEffectRegion(ClipId clipId, uint32_t regionId) {
    store_.editTracked([&](Timeline& tl){
        if (!findRegionNode(tl, clipId, regionId))
            LOGE("finalizeEffectRegion: region %u no encontrada en clip %u", regionId, clipId);
    });
}

std::pair<TimeUs, TimeUs> Engine::effectWindow(ClipId clipId) {
    // Lectura síncrona sobre snapshot (const, cualquier hilo — mismo camino
    // que los JNI getters de clips). El lookup itera videoTracks() en línea;
    // desde el FIX (2026-09-07) findClip también aceptaría const Timeline&.
    auto snap = store_.snapshot();
    for (const auto& track : snap->videoTracks()) {
        for (const auto& c : track->clips_) {
            if (c->id != clipId) continue;
            const TimeUs lo = c->start, hi = c->end();
            if (c->fxChain.empty()) return {lo, hi};
            TimeUs s = hi, e = lo; // unión de regiones activas
            for (const auto& fx : c->fxChain) {
                s = std::min(s, fx->regionStartUs);
                e = std::max(e, fx->regionEndUs);
            }
            s = std::clamp(s, lo, hi);
            e = std::clamp(e, lo, hi);
            if (s > e) return {lo, hi}; // regiones incoherentes: span completo
            return {s, e};
        }
    }
    return {0, 0}; // clip inexistente: la UI lo ignora (w[1] <= w[0] imposible aquí, pero lo trata como vacío)
}

void Engine::setEffectWindow(ClipId clipId, TimeUs startUs, TimeUs endUs) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c || c->fxChain.empty()) return;
        const TimeUs lo = c->start, hi = c->end();
        TimeUs s = std::clamp<TimeUs>(startUs, lo, hi);
        TimeUs e = std::clamp<TimeUs>(endUs, lo, hi);
        // Defensa en profundidad: la UI ya garantiza ancho >= kMinClipDurUs
        // (updateGhost clampea con kMinWindowUs), pero un valor fuera de
        // rango no debe dejar una ventana degenerada. Ancla = borde
        // izquierdo: si no cabe a la derecha, se re-ancla al final.
        if (e - s < kMinClipDurUs) {
            e = std::min(hi, s + kMinClipDurUs);
            if (e - s < kMinClipDurUs) s = std::max(lo, hi - kMinClipDurUs);
        }
        for (auto& fx : c->fxChain) {
            fx->regionStartUs = s;
            fx->regionEndUs = e;
        }
        LOGI("ventana de efectos: clip=%u [%lld..%lld]us (%u nodos)", clipId, (long long)s, (long long)e, (unsigned)c->fxChain.size());
    });
}

/* FIX (2026-09-06): granularidad por EFECTO. Cada nodo de fxChain es su propio
   "clip" en las pistas de focus, con ventana independiente (el modelo nativo
   ya era per-nodo: regionStartUs/regionEndUs viven en cada EffectNode). El
   match es typeName() == fxName — el mismo identificador que la UI recibe en
   el CSV de efectos, así que no hay traducción de nombres en el puente. */
std::pair<TimeUs, TimeUs> Engine::effectWindow(ClipId clipId, const std::string& fxName) {
    auto snap = store_.snapshot();
    for (const auto& track : snap->videoTracks()) {
        for (const auto& c : track->clips_) {
            if (c->id != clipId) continue;
            const TimeUs lo = c->start, hi = c->end();
            for (const auto& fx : c->fxChain) {
                if (fx->typeName() != fxName) continue;
                TimeUs s = std::clamp<TimeUs>(fx->regionStartUs, lo, hi);
                TimeUs e = std::clamp<TimeUs>(fx->regionEndUs, lo, hi);
                if (s > e) return {lo, hi}; // región incoherente: span completo
                return {s, e};
            }
            return {0, 0}; // efecto inexistente en el clip: la UI lo ignora
        }
    }
    return {0, 0}; // clip inexistente
}

void Engine::setEffectWindow(ClipId clipId, const std::string& fxName, TimeUs startUs, TimeUs endUs) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c) return;
        bool touched = false;
        const TimeUs lo = c->start, hi = c->end();
        TimeUs s = std::clamp<TimeUs>(startUs, lo, hi);
        TimeUs e = std::clamp<TimeUs>(endUs, lo, hi);
        if (e - s < kMinClipDurUs) {
            e = std::min(hi, s + kMinClipDurUs);
            if (e - s < kMinClipDurUs) s = std::max(lo, hi - kMinClipDurUs);
        }
        for (auto& fx : c->fxChain) {
            if (fx->typeName() != fxName) continue;
            fx->regionStartUs = s;
            fx->regionEndUs = e;
            touched = true; // removeEffect/setEffectParam impiden duplicados, pero un bucle es barato y a prueba de estados importados
        }
        if (!touched) { LOGE("setEffectWindow: efecto '%s' no encontrado en clip %u", fxName.c_str(), clipId); return; }
        LOGI("ventana de efecto '%s': clip=%u [%lld..%lld]us", fxName.c_str(), clipId, (long long)s, (long long)e);
    });
}

std::string Engine::effectWindowsCsv(ClipId clipId) {
    auto snap = store_.snapshot();
    for (const auto& track : snap->videoTracks()) {
        for (const auto& c : track->clips_) {
            if (c->id != clipId) continue;
            std::string csv;
            for (const auto& fx : c->fxChain) {
                if (!csv.empty()) csv += ';';
                // typeName() son ids [a-z0-9_]: nunca contiene ',' ni ';'
                csv += fx->typeName();
                csv += ',';
                csv += std::to_string(fx->regionStartUs);
                csv += ',';
                csv += std::to_string(fx->regionEndUs);
            }
            return csv;
        }
    }
    return "";
}

void Engine::setTrackMuted(TrackId track, bool muted, bool isAudioTrack) {
    store_.editTracked([&](Timeline& tl){
        if (auto* t = tl.findTrackMut(isAudioTrack, track)) t->muted = muted;
    });
}

void Engine::setAudioTracksMuted(bool muted) {
    store_.editTracked([&](Timeline& tl){
        const size_t n = tl.audioTracks().size();
        for (size_t i = 0; i < n; ++i)
            if (auto* t = tl.findTrackMut(true, TrackId(i))) t->muted = muted;
    });
}

void Engine::setClipCurve(ClipId clipId, int channel, std::vector<std::pair<float, float>> points, bool commit) {
    // commit=false (gesto en curso): edit no rastreado — el undo entra solo con
    // el commit=true final, un solo paso como el resto de setters de la UI.
    auto apply = [&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c) return;
        EffectNode* curves = nullptr;
        for (auto& fx : c->fxChain) if (fx->typeName() == "curves") { curves = fx.get(); break; }
        if (!curves) {
            auto node = EffectRegistry::create("curves", ctx_);
            if (!node) { LOGE("no se pudo crear efecto 'curves'"); return; }
            curves = node.get();
            c->fxChain.push_back(std::move(node));
        }
        if (!curves->setCurvePoints(channel, std::move(points)))
            LOGE("setClipCurve: canal %d inválido", channel);
    };
    if (commit) store_.editTracked(apply); else store_.edit(apply);
}

void Engine::setClipLutImage(ClipId clipId, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c) return;
        EffectNode* lut = nullptr;
        for (auto& fx : c->fxChain) if (fx->typeName() == "lut") { lut = fx.get(); break; }
        if (!lut) {
            auto node = EffectRegistry::create("lut", ctx_);
            if (!node) { LOGE("no se pudo crear efecto 'lut'"); return; }
            lut = node.get();
            c->fxChain.push_back(std::move(node));
        }
        if (!lut->setLutImage(rgba, w, h))
            LOGE("setClipLutImage: no se pudo subir la imagen (%ux%u)", w, h);
    });
}

void Engine::startExport(const ExportSettings& settings) {
    // Legacy path: convert to ExportConfig and delegate
    dcore::ExportConfig config;
    config.outputPath = settings.outputPath;
    config.width = settings.width;
    config.height = settings.height;
    config.fps = (float)settings.fps;
    config.videoBitrate = (int)settings.videoBitrateBps;
    config.audioBitrate = (int)settings.audioBitrateBps;
    config.audioSampleRate = settings.audioSampleRate;
    config.gopSize = settings.fps;
    config.qualityPreset = dcore::ExportConfig::QualityPreset::CUSTOM;
    config.encoderPreference = dcore::EncoderPreference::AUTO;
    config.fastStart = true;
    config.progressCallback = [this](const dcore::ExportProgress& p) {
        exportProgress_.store(p.progress);
    };
    config.cancellationToken = &exportCancel_;
    startExport(config);
}

void Engine::startExport(const dcore::ExportConfig& config) {
    if (exporting_.load()) { LOGE("startExport: ya hay una exportación en curso"); return; }
    exporting_.store(true);
    exportResult.store(1);
    exportCancel_.store(false);
    exportProgress_.store(0.f);

    post([this, config]{
        // Export starts between renders. Retire preview images now, while
        // the GPU is idle, instead of waiting for the first export submission
        // to free them. Otherwise decoder recovery can run out of buffers
        // before it can produce the submission that releases those buffers.
        auto releaseIdleMedia = [this] {
            vkDeviceWaitIdle(ctx_.device());
            releasePendingImages();
            std::lock_guard lock(engineMediaMtx_);
            while (!pendingRelease_.empty()) {
                AImage_delete(pendingRelease_.front().first);
                pendingRelease_.pop();
            }
            while (!pendingFrameLeases_.empty()) pendingFrameLeases_.pop();
            for (const auto& entry : pendingAhbDestroy_)
                renderer_.compositor().releaseProgram(entry.first->sampler);
            for (const auto& entry : ahbCache_)
                renderer_.compositor().releaseProgram(entry.second->sampler);
            pendingAhbDestroy_.clear();
            ahbCache_.clear();
            ahbsBySource_.clear();
        };
        // Evictar decoders residentes/prewarm ANTES de exportar
        codecs_.evictAllOpen();
        releaseIdleMedia();

        // Proxies de edición: usar proxy si la resolución de salida <= 1080p
        bool needOriginals = config.width >= 2048 || config.height >= 2048;
        if (needOriginals) {
            setProxyMode(true);
            codecs_.evictAllOpen();
        }

        // FrameRenderer propio, dimensionado a la resolución de export
        auto vs = loadSpv(assets_, "shaders/compositor.vert.spv");
        auto fs = loadSpv(assets_, "shaders/copy.frag.spv");
        FrameRenderer exportRenderer;
        bool ok = !vs.empty() && !fs.empty() &&
            exportRenderer.init(ctx_, (uint32_t)config.width, (uint32_t)config.height,
                                vs.data(), vs.size() * 4, fs.data(), fs.size() * 4);
        if (ok) {
            auto snap = store_.snapshot();
            SourceProvider provider = [this, token = config.cancellationToken](const FrameRequest& r) {
                return provideFrame(r, [this, token] {
                    return exportCancel_.load() || (token && token->load());
                });
            };
            exporter_.startExport(config, ctx_, exportRenderer, descPool_, timeline_, *snap, audioMixer_, provider);
            // Wait for completion (blocking in engine thread)
            exporter_.waitForCompletion(0);
            ok = exporter_.getStatus() == dcore::ExportStatus::COMPLETED;
        } else {
            LOGE("startExport: no se pudo inicializar el renderer de export");
        }
        exportRenderer.destroy();
        if (needOriginals) setProxyMode(false); // ya evict-ea internamente (ver Engine::setProxyMode)
        // FIX (preview negro/roto DESPUÉS de exportar): los decoders que
        // quedaron residentes durante el export se abrieron con
        // allowDownscale=false (resolución nativa completa, ver
        // provideFrame) y en modo "preciso" (fastScrub desactivado,
        // deadline de 3s) — parámetros de EXPORT, no de preview.
        // acquire() reutiliza el Channel residente tal cual sin volver a
        // evaluar allowDownscale, así que sin evictar acá el preview
        // hereda decoders sobredimensionados para lo que su pipeline GPU
        // espera. Cuando needOriginals era true esto quedaba cubierto por
        // el evictAllOpen() dentro de setProxyMode(false) de la línea de
        // arriba — pero para el caso más común (exportar en 1080p,
        // needOriginals=false) ese evict nunca corría y los decoders de
        // export se colaban en el próximo previewScrub/tick. Evict
        // incondicional acá: el próximo acquire() del preview siempre
        // reabre limpio, con downscale y modo interactivo correctos.
        if (!needOriginals) codecs_.evictAllOpen();
        releaseIdleMedia();
        exportResult.store(exportCancel_.load() ? 4 : (ok ? 2 : 3));
        exportProgress_.store(ok ? 1.f : exportProgress_.load());
        exporting_.store(false);
        LOGI("startExport: %s (ok=%d)", config.outputPath.c_str(), ok);
    });
}

// "Exportar música": pedido explícito del usuario aparte del export de
// video (ver ROADMAP.md Fase F). Comparte exporting_/exportCancel_/
// exportProgress_ con el export de video a propósito — la UI ya impide
// arrancar dos exports a la vez (isExporting()), no hace falta estado
// duplicado para algo que nunca corre en paralelo.
void Engine::startExportAudio(const AudioExportSettings& settings) {
    if (exporting_.load()) { LOGE("startExportAudio: ya hay una exportación en curso"); return; }
    exporting_.store(true);
    exportResult.store(1);
    exportCancel_.store(false);
    exportProgress_.store(0.f);

    post([this, settings]{
        auto snap = store_.snapshot();
        bool ok = audioExporter_.run(*snap, audioMixer_, settings, exportProgress_, exportCancel_);
        exportResult.store(exportCancel_.load() ? 4 : (ok ? 2 : 3));
        exportProgress_.store(ok ? 1.f : exportProgress_.load());
        exporting_.store(false);
        LOGI("startExportAudio: %s (ok=%d)", settings.outputPath.c_str(), ok);
    });
}

void Engine::renderAudioBlock(std::vector<float>& out, size_t numFrames,
                              TimeUs atUs, int32_t outSampleRate) {
    // Durante export, el export thread es el ÚNICO consumidor del mixer:
    // el audio en vivo retorna silencio (el preview ya no se escucha
    // mientras se exporta) — cierra la carrera sobre decoders_/paths_
    // entre el audio callback y el thread de export.
    // M15 (auditoría): el comentario prometía "retorna silencio" pero el
    // código solo hacía `return` sin tocar `out` — el thread_local del lado
    // JNI (nativeRenderAudioBlock) conservaba el PCM del bloque anterior y
    // el AudioTrack de preview reproducía audio viejo (no silencio real)
    // mientras se exportaba. Ahora sí se silencia explícitamente el buffer.
    if (exporting_.load()) { out.assign(numFrames * 2, 0.f); return; }
    auto snap = store_.snapshot();
    audioMixer_.updateActiveClips(*snap, atUs);
    audioMixer_.renderInto(*snap, out, numFrames, atUs, outSampleRate);
}

// No trackeado a propósito: un drag de slider dispara decenas de llamadas por
// segundo. Si cada una empujara al historial, un solo gesto de arrastre
// destrozaría el stack de undo (habría que deshacer tick por tick). El editor
// de UI decide cuándo un cambio de parámetro es "commit" (ej. onTouchUp) y en
// ese punto puede invocar undo/redo a nivel de clip si quiere granularidad ahí.
bool Engine::applyCatalogEffect(ClipId id, const std::string& name, float intensity, bool replaceLook) {
    if (!std::isfinite(intensity)) return false;
    LOGI("catalog prepare: %s clip=%u", name.c_str(), id);
    auto candidate = EffectRegistry::create(name, ctx_);
    if (!candidate || !candidate->isValid()) { LOGE("catalog pipeline unavailable: %s", name.c_str()); return false; }
    LOGI("catalog pipeline ready: %s", name.c_str());
    bool applied = false;
    store_.editTracked([&](Timeline& timeline) {
        auto* clip = findClip(timeline, id); if (!clip || clip->sourceType == SourceType::Text) return;
        if (replaceLook) clip->fxChain.erase(std::remove_if(clip->fxChain.begin(), clip->fxChain.end(), [&](const auto& effect) {
            return effect->typeName().rfind("look_",0) == 0 && effect->typeName() != name;
        }), clip->fxChain.end());
        EffectNode* target = nullptr;
        for (auto& effect : clip->fxChain) if (effect->typeName() == name) { target = effect.get(); break; }
        if (!target) { target = candidate.get(); clip->fxChain.push_back(std::move(candidate)); }
        auto parameter = target->params().find("intensity");
        if (parameter != target->params().end()) parameter->second->setKey(0, std::clamp(intensity,0.f,1.f));
        applied = true;
    });
    return applied;
}

void Engine::setEffectParam(ClipId clipId, const std::string& effectName, const std::string& paramName, float value) {
    store_.edit([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            for (auto& fx : c->fxChain) {
                if (fx->typeName() == effectName) {
                    auto it = fx->params().find(paramName);
                    if (it != fx->params().end()) {
                        it->second->setKey(0, value, Interp::Linear);
                        LOGI("parametro seteado a clip id=%u fx=%s param=%s val=%f", clipId, effectName.c_str(), paramName.c_str(), value);
                    } else {
                        LOGE("parametro no encontrado: %s", paramName.c_str());
                    }
                    break;
                }
            }
        }
    });
}

bool Engine::hasEffect(ClipId clipId, const std::string& effectName) const {
    auto snap = store_.snapshot();
    for (auto& track : snap->videoTracks()) {
        Clip* c = track->find(clipId);
        if (!c) continue;
        for (auto& fx : c->fxChain) {
            if (fx->typeName() == effectName) return true;
        }
    }
    return false;
}

void Engine::ensureEffectOnClip(ClipId clipId, const std::string& effectName) {
    store_.edit([&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c) return;
        for (auto& fx : c->fxChain) if (fx->typeName() == effectName) return; // ya existe
        auto fx = EffectRegistry::create(effectName, ctx_);
        // Mismo criterio que addEffectToClip: efecto con init() fallido no
        // entra a la fxChain (pipeline null → SIGSEGV al renderizar).
        if (fx && fx->isValid()) {
            c->fxChain.push_back(std::move(fx));
            LOGI("efecto creado por ensure (id=%u): %s", clipId, effectName.c_str());
        } else {
            LOGE("ensureEffectOnClip: efecto descartado (pipeline inválida): %s", effectName.c_str());
        }
    });
}

float Engine::getEffectParam(ClipId clipId, const std::string& effectName, const std::string& paramName) const {
    auto snap = store_.snapshot();
    for (auto& track : snap->videoTracks()) {
        Clip* c = track->find(clipId);
        if (!c) continue;
        for (auto& fx : c->fxChain) {
            if (fx->typeName() != effectName) continue;
            auto it = fx->params().find(paramName);
            if (it != fx->params().end())
                return it->second->evaluate(0); // param animado en t=0 = valor actual
            return std::numeric_limits<float>::quiet_NaN(); // param desconocido
        }
        return std::numeric_limits<float>::quiet_NaN(); // efecto no encontrado
    }
    return std::numeric_limits<float>::quiet_NaN(); // clip no encontrado
}

bool Engine::getClipCurve(ClipId clipId, int channel, std::vector<std::pair<float, float>>& outPoints) const {
    auto snap = store_.snapshot();
    for (auto& track : snap->videoTracks()) {
        Clip* c = track->find(clipId);
        if (!c) continue;
        for (auto& fx : c->fxChain) {
            if (fx->typeName() != "curves") continue;
            return fx->getCurvePoints(channel, &outPoints);
        }
    }
    return false;
}

// CSV ":" separado con los 13 parámetros de audio del clip (ver engine.h).
// snprintf con locale "C" implícito: punto decimal estable para el parser Java.
std::string Engine::clipAudioParams(ClipId clipId) const {
    auto snap = store_.snapshot();
    TrackId tId; bool isAudio = false;
    Clip* c = findClipAnyTrack(*snap, clipId, &tId, &isAudio);
    if (!c) return {};
    char buf[192];
    std::snprintf(buf, sizeof(buf),
        "%.6f:%d:%.6f:%.6f:%.6f:%d:%.6f:%d:%.6f:%.6f:%.6f:%.6f:%.6f",
        c->volume.evaluate(0), c->muted ? 1 : 0,
        c->eqLowDb.evaluate(0), c->eqMidDb.evaluate(0), c->eqHighDb.evaluate(0),
        c->noiseGateEnabled ? 1 : 0, c->noiseGateAmount.evaluate(0),
        c->reverbEnabled ? 1 : 0,
        c->reverbRoomSize.evaluate(0), c->reverbWetDry.evaluate(0),
        c->pitchSemitones.evaluate(0),
        c->audioFadeInMs.evaluate(0), c->audioFadeOutMs.evaluate(0));
    return buf;
}

void Engine::clearEffectsFromClip(ClipId clipId) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            c->fxChain.clear();
            LOGI("efectos limpiados en clip id=%u", clipId);
        }
    });
}

// Pedido de seguimiento: "no se debe crear un bloque por cada ajuste — en el
// mismo bloque se suma el ajuste". Si el canal de color quedó con clips de
// ajuste duplicados (p.ej. sesiones previas donde cada ajuste creaba un clip
// nuevo), absorber la fxChain COMPLETA del source en el target y eliminar el
// source. Para no apilar DOS efectos del mismo tipo (2 color_grade = doble
// exposición, 2 curves = LUT doblada), cuando el target ya tiene un efecto
// con ese typeName se FUSIONAN parámetro a parámetro (el valor del source —
// el más reciente en orden de creación — sobreescribe el del target), no se
// clona un node nuevo. El result: un único clip general con la suma de todos
// los ajustes.
void Engine::mergeAdjustmentClips(ClipId targetId, ClipId sourceId) {
    if (targetId == sourceId) return;
    store_.editTracked([&](Timeline& tl){
        TrackId tId, sId;
        Clip* dst = findClip(tl, targetId, &tId);
        Clip* src = findClip(tl, sourceId, &sId);
        if (!dst || !src) return;
        size_t absorbed = 0, merged = 0;
        for (auto& fx : src->fxChain) {
            EffectNode* existing = nullptr;
            for (auto& e : dst->fxChain)
                if (e->typeName() == fx->typeName()) { existing = e.get(); break; }
            if (!existing) {
                dst->fxChain.push_back(fx->clone());
                absorbed++;
                continue;
            }
            // Mismo tipo de efecto: sumar parámetros (el source gana — es el
            // ajuste más reciente de la sesión).
            for (auto& [name, srcProp] : fx->params()) {
                auto it = existing->params().find(name);
                if (it != existing->params().end())
                    it->second->setKeys(srcProp->keys());
            }
            // Estados no-escalares (puntos de curva, ...): la última edición
            // gana. Sin esto, dos nodes "curves" en la misma cadena aplicarían
            // la LUT dos veces (imagen quemada).
            for (int ch = 0; ch < 4; ++ch) {
                std::vector<std::pair<float, float>> pts;
                if (fx->getCurvePoints(ch, &pts))
                    existing->setCurvePoints(ch, pts);
            }
            merged++;
        }
        tl.removeClip(sId, sourceId, false, false);
        LOGI("ajustes absorbidos: src=%u → dst=%u (%zu nuevos, %zu fusionados)",
             sourceId, targetId, absorbed, merged);
    });
}

// Pendiente pedido por el usuario tras la Fase S (ChromaKeySheet.kt): antes
// solo existía clearEffectsFromClip (borra TODA la cadena) — "Quitar Croma
// Key" de golpe se llevaba puesto cualquier OTRO efecto aplicado al mismo
// clip. Esto borra UNA sola entrada de fxChain por nombre, dejando el resto
// intacto — mismo patrón de búsqueda que ya usan setEffectParam/
// clearEffectsFromClip arriba (findClip + recorrer fxChain por typeName()).
void Engine::removeEffectFromClip(ClipId clipId, const std::string& effectName) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            auto before = c->fxChain.size();
            c->fxChain.erase(
                std::remove_if(c->fxChain.begin(), c->fxChain.end(),
                    [&](const std::unique_ptr<EffectNode>& fx){ return fx->typeName() == effectName; }),
                c->fxChain.end());
            LOGI("efecto '%s' quitado de clip id=%u (%zu -> %zu efectos)",
                 effectName.c_str(), clipId, before, c->fxChain.size());
        }
    });
}

// ── Keyframes / animación de propiedades del clip ────────────────────────
// Habilita la función "Animate" del chrome y el botón Keyframe. Las
// propiedades del clip (clip.h) son `Property<float>` con setKey/removeKey/
// keys (property.h) — la infraestructura de animación YA estaba, pero JNI
// no la exponía. propName se mapea a la Property<float> del Clip vía el
// switch de abajo; cualquier string desconocido retorna false silencioso
// (defensa en profundidad — la UI de Kotlin solo pasa nombres válidos).
// mode: 0=Linear, 1=Hold, 2=EaseInOut (ver Interp en property.h).
// t es ABSOLUTO en el timeline (no local al clip); Property<float>::evaluate
// ya hace la resta internamente desde la línea 0 del clip. Tracked: cada
// keyframe es un commit discreto (botón "Agregar keyframe" en el sheet).
static Interp toInterp(int mode) {
    switch (mode) {
        case 1:  return Interp::Hold;
        case 2:  return Interp::EaseInOut;
        case 0:
        default: return Interp::Linear;
    }
}

// Resuelve propName → puntero a la Property<float> del clip. Devuelve
// nullptr si el nombre no matchea (o el clip es Text — la fxChain y el
// transform no aplican ahí, mismo criterio que ya usa el resto del motor
// para clips de texto). Centraliza el switch para que set/remove/clear/get
// no se desincronicen al agregar una propiedad nueva.
static Property<float>* resolveAnimProp(Clip& c, const std::string& prop) {
    // La tabla compartida con el escritorio (core/timeline/anim_props.h).
    // Los alias que mueven dos propiedades ("scale") los resuelve quien los
    // pide de a una: aquí solo hay un puntero.
    const AnimPropSpec* spec = findAnimProp(prop);
    return spec && !spec->isAlias() ? spec->first(c) : nullptr;
}

void Engine::setClipKeyframe(ClipId clipId, const std::string& propName,
                             TimeUs t, float value, int mode) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            if (auto* p = resolveAnimProp(*c, propName)) {
                p->setKey(t, value, toInterp(mode));
                LOGI("keyframe clip=%u prop=%s t=%lld val=%.4f mode=%d",
                     clipId, propName.c_str(), (long long)t, value, mode);
            } else {
                LOGE("setClipKeyframe: prop desconocida '%s'", propName.c_str());
            }
        }
    });
}

void Engine::removeClipKeyframe(ClipId clipId, const std::string& propName, TimeUs t) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            if (auto* p = resolveAnimProp(*c, propName)) p->removeKey(t);
        }
    });
}

void Engine::clearClipKeyframes(ClipId clipId, const std::string& propName) {
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            if (auto* p = resolveAnimProp(*c, propName)) {
                p->setKeys({}); // vector vacío → evaluate() retorna def_
            }
        }
    });
}

std::string Engine::getClipKeyframes(ClipId clipId, const std::string& propName) const {
    auto snap = store_.snapshot();
    for (auto& track : snap->videoTracks()) {
        if (auto* c = track->find(clipId)) {
            const Property<float>* p = resolveAnimProp(*const_cast<Clip*>(c), propName);
            if (!p) return {};
            const auto& keys = p->keys();
            if (keys.empty()) return {};
            std::string out;
            out.reserve(keys.size() * 24);
            for (size_t i = 0; i < keys.size(); ++i) {
                if (i) out.push_back(';');
                int m = 0;
                if      (keys[i].mode == Interp::Hold)      m = 1;
                else if (keys[i].mode == Interp::EaseInOut) m = 2;
                char buf[64];
                snprintf(buf, sizeof(buf), "%lld:%.6f:%d",
                         (long long)keys[i].t, (double)keys[i].value, m);
                out.append(buf);
            }
            return out;
        }
    }
    return {};
}

bool Engine::setClipKeyframesBatch(ClipId clipId, const std::string& propName, const std::string& csv) {
    bool ok = false;
    store_.editTracked([&](Timeline& tl){
        TrackId tId;
        auto* c = findClip(tl, clipId, &tId);
        if (!c) return;
        auto* p = resolveAnimProp(*c, propName);
        if (!p) { LOGE("setClipKeyframesBatch: prop desconocida '%s'", propName.c_str()); return; }

        std::vector<Property<float>::Key> keys;
        if (!csv.empty()) {
            size_t pos = 0;
            while (pos <= csv.size()) {
                size_t semi = csv.find(';', pos);
                std::string entry = csv.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
                if (!entry.empty()) {
                    size_t c1 = entry.find(':');
                    size_t c2 = c1 == std::string::npos ? std::string::npos : entry.find(':', c1 + 1);
                    if (c1 != std::string::npos && c2 != std::string::npos) {
                        try {
                            long long t = std::stoll(entry.substr(0, c1));
                            float v = std::stof(entry.substr(c1 + 1, c2 - c1 - 1));
                            int m = std::stoi(entry.substr(c2 + 1));
                            if (std::isfinite(v)) {
                                keys.push_back({TimeUs(t), v, toInterp(m)});
                            }
                        } catch (const std::exception&) {
                            // entrada malformada (parse falló) — skip, no aborta el batch
                        }
                    }
                }
                if (semi == std::string::npos) break;
                pos = semi + 1;
            }
            // setKeys() no ordena por sí solo (invariante documentado en
            // property.h: "keys_ ordenado por t") — el CSV de entrada puede
            // no venir ordenado (p.ej. Kotlin construyéndolo por tramos).
            std::sort(keys.begin(), keys.end(),
                      [](const Property<float>::Key& a, const Property<float>::Key& b){ return a.t < b.t; });
        }
        p->setKeys(std::move(keys));
        ok = true;
    });
    return ok;
}

// Reencuadre: sx/sy/px/py/rot se aplican EN NDC sobre el resultado del
// contain-fit automático que ya hace el shader (ver shaders/compositor.vert:
// "contain: escala uniforme ... el transform del clip se aplica DESPUÉS del
// fit"). Por eso sx=sy=1,px=py=0,rot=0 es "Ajustar" (contain, default) y
// escalar hacia arriba desde ahí es lo que produce "Rellenar" o zoom manual —
// no hace falta tocar el shader ni el compositor para ninguno de los dos.
// commit=false (deltas de gesto en curso, decenas/seg) usa store_.edit() para
// no destrozar el historial de undo con cada frame de pinch/pan, igual que
// setEffectParam(); commit=true (ACTION_UP o botón Ajustar/Rellenar) entra
// al historial via editTracked().
void Engine::setClipTransform(ClipId clipId, float sx, float sy, float px, float py, float rot, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId;
        if (auto* c = findClip(tl, clipId, &tId)) {
            c->sx.setKey(0, sx, Interp::Linear);
            c->sy.setKey(0, sy, Interp::Linear);
            c->px.setKey(0, px, Interp::Linear);
            c->py.setKey(0, py, Interp::Linear);
            c->rot.setKey(0, rot, Interp::Linear);
        }
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

// Lectura sincrónica para un solo tap de UI (botón Rellenar): no está en el
// camino caliente de scrub/playback, así que un post()+future bloqueante es
// aceptable (vs. el patrón fire-and-forget del resto de mutaciones). El
// lookup del sourceId usa snapshot() directo (lock-free, cualquier hilo);
// solo probeDims() en CodecManager (paths_/map_, sin proteger para lectores
// externos) necesita correr en el engine thread de verdad.
bool Engine::getClipSourceDims(ClipId clipId, uint32_t& outW, uint32_t& outH, int32_t& outRotDeg) {
    SourceId src = 0;
    {
        auto snap = store_.snapshot();
        for (auto& track : snap->videoTracks()) {
            if (Clip* c = track->find(clipId)) { src = c->sourceId; break; }
        }
    }
    if (src == 0) return false;

    // Resultado en shared_ptr: si el engine thread está ocupado y el wait
    // expira, la lambda posteada escribe en memoria viva, no en el stack
    // del caller (ver captureFrameRgba).
    struct Result { uint32_t w = 0, h = 0; int32_t rot = 0; };
    auto result = std::make_shared<Result>();
    auto promise = std::make_shared<std::promise<bool>>();
    auto future = promise->get_future();
    post([this, src, result, promise]{
        result->w = result->h = 0; result->rot = 0;
        promise->set_value(codecs_.probeDims(src, result->w, result->h, result->rot));
    });
    if (future.wait_for(std::chrono::milliseconds(800)) != std::future_status::ready)
        return false;
    if (!future.get()) return false;
    outW = result->w; outH = result->h; outRotDeg = result->rot;
    return true;
}

// FIX (2026-09-23): subtitulos generados por transcripcion (ver
// nativeSetCaptions) se crean como Clips independientes en una pista de
// texto con tiempos ABSOLUTOS de timeline, y no guardan ningun vinculo con
// el clip de video del que salieron (Clip no tiene un campo parentClipId —
// agregarlo cambiaria el layout de serializacion en muchos sitios sin poder
// compilar para verificarlo, ver auditoria). En vez de eso, cuando un clip
// de video de la pista Main cambia de rango [oldStart,oldEnd) a
// [newStart,newEnd) (trim/move/speed), se buscan por SOLAPE los clips de
// texto cuyo rango caia dentro del rango VIEJO y se remapean linealmente al
// rango nuevo, para que el subtitulo "siga" al clip en vez de quedar
// flotando en su posicion de tiempo absoluta vieja. Sin solape → sin
// cambios (caso normal intacto).
// FASE 5 (2026-09-26): ids de subtítulos que solapan [s,e) ANTES de una
// edición. Timeline ahora hace ripple sincronizado de los demás tracks; sin
// esta lista, un subtítulo POSTERIOR ya corrido por el ripple podía caer
// dentro del rango viejo y ser remapeado por segunda vez.
static std::vector<ClipId> captionsOverlapping(const Timeline& tl, TimeUs s, TimeUs e) {
    std::vector<ClipId> ids;
    for (auto& track : tl.videoTracks()) {
        if (track->type() != TrackType::Text) continue;
        for (auto& c : track->clips_)
            if (c->text.isCaption && c->end() > s && c->start < e) ids.push_back(c->id);
    }
    return ids;
}

static void retargetCaptionsForClipChange(Timeline& tl, TimeUs oldStart, TimeUs oldEnd,
                                           TimeUs newStart, TimeUs newEnd,
                                           const std::vector<ClipId>* only = nullptr) {
    if (oldEnd <= oldStart || newEnd <= newStart) return; // rango degenerado, nada que mapear
    const long double oldDur = static_cast<long double>(oldEnd - oldStart);
    const long double newDur = static_cast<long double>(newEnd - newStart);
    for (auto& track : tl.videoTracks()) {
        if (track->type() != TrackType::Text) continue;
        for (auto& c : track->clips_) {
            if (!c->text.isCaption) continue;
            if (only && std::find(only->begin(), only->end(), c->id) == only->end()) continue;
            const TimeUs capStart = c->start, capEnd = c->end();
            // Solo los captions que se solapaban con el rango VIEJO del clip
            // de video siguen a ESTE cambio (los demas quedan intactos).
            if (capEnd <= oldStart || capStart >= oldEnd) continue;
            auto remap = [&](TimeUs t) -> TimeUs {
                long double ratio = (static_cast<long double>(t) - oldStart) / oldDur;
                long double mapped = static_cast<long double>(newStart) + ratio * newDur;
                if (mapped < newStart) mapped = static_cast<long double>(newStart);
                if (mapped > newEnd) mapped = static_cast<long double>(newEnd);
                return static_cast<TimeUs>(std::llround(mapped));
            };
            TimeUs ns = remap(capStart);
            TimeUs ne = remap(capEnd);
            // Caso limite (documentado, no resuelto del todo): si el trim
            // recorto tanto que el rango mapeado del caption colapsa a un
            // punto, se lo deja con una duracion minima de 1us en vez de
            // borrarlo silenciosamente — perder texto del usuario sin avisar
            // es peor que dejar un caption casi invisible que el usuario
            // puede borrar a mano. No se intenta fusionar/eliminar captions
            // vecinos que queden pisados por este clamp.
            if (ne <= ns) ne = ns + 1;
            if (ne > newEnd) { ne = newEnd; if (ns >= ne) ns = ne - 1; }
            const TimeUs delta = ns - capStart;
            if (delta != 0) c->moveTo(ns); // arrastra los keyframes de estilo/posicion junto con el caption
            c->duration = ne - ns;
        }
    }
}

void Engine::trimClip(ClipId clipId, bool leftEdge, TimeUs newBoundaryUs, bool commit) {
    auto fn = [=, this](Timeline& tl){
        TrackId tId;
        bool isAudio = false;
        Clip* c = findClipAnyTrack(tl, clipId, &tId, &isAudio);
        if (!c) return;
        Track* tk = (isAudio ? tl.audioTracks() : tl.videoTracks())[tId].get();

        int idx = -1;
        for (size_t i = 0; i < tk->clips_.size(); ++i)
            if (tk->clips_[i]->id == clipId) { idx = static_cast<int>(i); break; }
        if (idx < 0) return;

        // FIX (2026-09-23): rango ORIGINAL del clip, capturado antes del trim,
        // para re-anclar despues los subtitulos que se solapaban con el — ver
        // retargetCaptionsForClipChange. Solo la pista Main dispara el reanclaje
        // (ver descripcion del bug: subtitulos son "hijos" del video de fondo).
        const bool captionParentTrack = !isAudio && tk->type() == TrackType::Main;
        const TimeUs oldClipStart = c->start, oldClipEnd = c->end();
        const std::vector<ClipId> linkedCaps = captionParentTrack
            ? captionsOverlapping(tl, oldClipStart, oldClipEnd) : std::vector<ClipId>{};

        if (!tl.trimClip(clipId, leftEdge, newBoundaryUs, codecs_.probeDuration(c->sourceId))) return;

        // FIX (2026-09-23): reancla al nuevo rango del clip los subtitulos que
        // seguian al viejo — ver retargetCaptionsForClipChange.
        if (captionParentTrack) retargetCaptionsForClipChange(tl, oldClipStart, oldClipEnd, c->start, c->end(), &linkedCaps);

        // Una transición nunca puede ser más larga que el clip que la tiene
        // autorada: si el trim dejó a c más corto que su transitionOutDurationUs
        // (borde izquierdo recortando desde la cola, o clip ya venía muy
        // corto), se clampa — evita que FrameRenderer calcule una ventana de
        // transición que empieza ANTES de c->start.
        if (c->transitionOutDurationUs > c->duration) {
            c->transitionOutDurationUs = c->duration;
            if (c->transitionOutDurationUs <= 0) c->transitionOutType = 0;
        }

        // FIX (transición invisible tras recortar el clip DUEÑO): el clamp
        // de arriba reduce c->transitionOutDurationUs pero eso solo vive en
        // c — el clip SIGUIENTE (entrante) guarda su propio espejo en
        // transitionInLeadUs (ver Clip::frameAt), y si no se sincroniza acá
        // queda con un valor viejo/mayor: partner->frameAt(t) evalúa un
        // punto del clip entrante que no corresponde a la ventana real de
        // 'dur' segundos que quedó en c, así que durante esos 'dur' segundos
        // se ve contenido del clip entrante mezclado mal en vez de un cruce
        // — percibido como "no hay transición". Reflejar siempre hacia el
        // vecino tocante, igual que Engine::setTransition.
        if (c->transitionOutType != 0 && idx + 1 < (int)tk->clips_.size()) {
            Clip* nextIn = tk->clips_[idx + 1].get();
            if (nextIn->start == c->end()) nextIn->transitionInLeadUs = c->transitionOutDurationUs;
        }

        // FIX (doble frame post-transición): c también puede ser el clip
        // ENTRANTE de una transición autorada por el vecino ANTERIOR (dueño
        // real de transitionOutType/DurationUs — ver Clip::transitionInLeadUs).
        // Si el trim dejó a c más corto que el 'dur' de esa transición, hay
        // que reclamparla desde el dueño (prev), igual que setTransition())
        // — si no, evalTForPartner/frameAt piden contenido más allá de
        // c->end() real (EOS del decoder → frame congelado repetido).
        if (idx > 0) {
            Clip* prevOwner = tk->clips_[idx - 1].get();
            if (prevOwner->transitionOutType != 0 && prevOwner->end() == c->start &&
                prevOwner->transitionOutDurationUs > c->duration) {
                prevOwner->transitionOutDurationUs = c->duration;
                c->transitionInLeadUs = prevOwner->transitionOutDurationUs;
                if (prevOwner->transitionOutDurationUs <= 0) prevOwner->transitionOutType = 0;
            }
        }

        // Forzar reseek del decoder compartido de esta fuente (ver
        // needsReseek_ en engine.h): el trim reancla in_/timeMap acá pero
        // el decoder de CodecManager (cacheado por SourceId) no se entera,
        // y el heurístico de tolerancia de provideFrame puede saltarse el
        // seek() creyendo que es un scrub fino normal → preview en negro
        // al hacer scroll justo después de un trim. Solo al commitear (el
        // preview de arrastre en vivo, commit=false, ya reancla source-side
        // en cada frame vía el mismo timeMap, así que no lo necesita).
        if (commit) {
            std::lock_guard<std::mutex> lk(needsReseekMtx_);
            needsReseek_.insert(c->sourceId);
        }
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

// Reposicionar SIN ripple ni recorte de duración — ver comentario en
// engine.h. Clampa contra el hueco libre REAL del track: el bloque se
// desliza libremente por su canal pero NUNCA puede solaparse con un
// vecino (queda pegado a su borde si el hueco no alcanza).
//
// Implementación (reescrita): Track mantiene clips_ ordenado por start
// (invariante de Track, ver Track::insert). La versión anterior mutaba
// c->start in-place, rompía ese orden, y el siguiente clamp usaba vecinos
// por ÍNDICE de lista — con la lista desordenada un bloque arrastrado más
// allá de un vecino se congelaba, saltaba o pisaba al vecino real. Acá se
// extrae el clip (Track::remove preserva el orden del resto), se calcula
// el hueco contra los vecinos ESPACIALES reales y se reinserta en
// posición ordenada (mismo patrón que Track::moveClip, con la diferencia
// de que no se recorta la duración: el bloque se queda pegado al borde).
// FIX (auditoría 2026-09-06): moveClip/promoteClipToNewTrack/moveClipToTrack
// insertaban directo en clips_ (sin Track::insert→resolveOverlaps) con un
// clamp que, cuando el hueco entre vecinos era menor que la duración
// (hi < lo), dejaba ns=lo y producía DOS clips solapados en una pista Main:
// el render los pintaba superpuestos y trim/transiciones operaban sobre
// geometría imposible. Este helper encuentra la primera colocación válida
// hacia adelante: cabe en el hueco (posible recorte de duración, nunca por
// debajo del mínimo) o se desliza después del vecino que lo pisaría.
// Terminación: cada iteración avanza ns estrictamente más allá del end()
// de un vecino (duración siempre > 0).
static void clampNoOverlap(Track& tk, TimeUs& ns, TimeUs& dur) {
    for (int guard = 0; guard < 256; ++guard) {
        auto it = std::lower_bound(tk.clips_.begin(), tk.clips_.end(), ns,
            [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
        if (it != tk.clips_.begin()) {
            TimeUs lo = (*(it - 1))->end();
            if (ns < lo) { ns = lo; continue; }
        }
        if (it != tk.clips_.end() && ns + dur > (*it)->start) {
            TimeUs gap = (*it)->start - ns;
            if (gap >= kMinClipDurUs) { dur = gap; break; }
            ns = (*it)->end(); continue;
        }
        break;
    }
}

void Engine::moveClip(ClipId clipId, TimeUs newStartUs, bool commit) {
    auto fn = [=](Timeline& tl){
        TrackId tId;
        bool isAudio = false;
        Clip* c = findClipAnyTrack(tl, clipId, &tId, &isAudio);
        if (!c) return;
        Track* tk = isAudio ? tl.audioTracks()[tId].get() : tl.videoTracks()[tId].get();

        // FIX (2026-09-23): rango ORIGINAL del clip, capturado antes del
        // remove/move, para re-anclar despues los subtitulos que lo seguian
        // — ver retargetCaptionsForClipChange. Solo pista Main.
        const bool captionParentTrack = !isAudio && tk->type() == TrackType::Main;
        const TimeUs oldClipStart = c->start, oldClipEnd = c->end();

        auto self = tk->remove(clipId);
        if (!self) return;
        const TimeUs dur = self->duration;

        TimeUs ns = std::max(newStartUs, (TimeUs)0);
        // Clampar contra vecinos en pistas Main Y Secondary. Antes solo Main
        // era válida porque las pistas de PIP se creaban como Main (bug de tipo
        // — ver FIX en addClipToTimeline): con Secondary y sin clamp, mover un
        // overlay sobre otro en la misma pista los solaparía y clipAt() dejaría
        // al de arriba tapando al otro sin aviso. Effects, Text, ColorAdjust o
        // Audio siguen colocándose libremente en lanes.
        // FIX (auditoría 2026-09-06): si el hueco no alcanza, se recorta la
        // duración (o se desliza tras el vecino) — antes quedaba solapado.
        TimeUs fitDur = dur;
        if (tk->type() == TrackType::Main || tk->type() == TrackType::Secondary) clampNoOverlap(*tk, ns, fitDur);

        self->duration = fitDur;
        self->moveTo(ns);
        auto it = std::lower_bound(tk->clips_.begin(), tk->clips_.end(), ns,
            [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
        tk->clips_.insert(it, std::move(self));
        tk->refreshTransitions();

        // FIX (2026-09-23): reancla al nuevo rango del clip los subtitulos
        // que seguian al viejo — ver retargetCaptionsForClipChange.
        if (captionParentTrack) retargetCaptionsForClipChange(tl, oldClipStart, oldClipEnd, ns, ns + fitDur);
    };
    if (commit) store_.editTracked(fn); else store_.edit(fn);
}

// FASE 6 (2026-09-26) · MOVER GRUPO. Semántica "tope en el primer obstáculo":
// todo el grupo se desplaza el MISMO delta (mantiene los espacios internos) y
// ese delta se reduce hasta el primer clip ajeno que encontraría cualquiera de
// los miembros en su propia pista — nunca se recorta ni se solapa nada (a
// diferencia de moveClip, que achica con clampNoOverlap). Los subtítulos que
// caían ENTEROS sobre un clip Main del grupo viajan con él (mismo criterio de
// "hijos" que retargetCaptionsForClipChange). Un solo editTracked = un undo.
void Engine::moveClipsBy(std::vector<ClipId> ids, TimeUs delta) {
    if (ids.empty() || delta == 0) return;
    store_.editTracked([&](Timeline& tl){
        auto inSet = [&](ClipId id){ return std::find(ids.begin(), ids.end(), id) != ids.end(); };
        // 1) subtítulos hijos de los clips Main del grupo
        std::vector<std::pair<TimeUs,TimeUs>> mainRanges;
        for (auto& t : tl.videoTracks()) if (t->type() == TrackType::Main)
            for (auto& c : t->clips_) if (inSet(c->id)) mainRanges.push_back({c->start, c->end()});
        if (!mainRanges.empty())
            for (auto& t : tl.videoTracks()) if (t->type() == TrackType::Text)
                for (auto& c : t->clips_)
                    if (c->text.isCaption && !inSet(c->id))
                        for (auto& r : mainRanges)
                            if (c->start >= r.first && c->end() <= r.second) { ids.push_back(c->id); break; }
        // 2) delta efectivo: nunca antes de 0 ni contra un clip ajeno
        TimeUs d = delta;
        bool any = false;
        for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()}) for (auto& t : *tracks) {
            for (auto& m : t->clips_) {
                if (!inSet(m->id)) continue;
                any = true;
                if (d < 0) d = std::max(d, -m->start);
                for (auto& n : t->clips_) {
                    if (inSet(n->id)) continue;
                    if (d > 0 && n->start >= m->end()) d = std::min(d, n->start - m->end());
                    if (d < 0 && n->end() <= m->start) d = std::max(d, n->end() - m->start);
                }
            }
        }
        if (!any || d == 0) return;
        // 3) aplicar
        for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()}) for (auto& t : *tracks) {
            bool touched = false;
            for (auto& c : t->clips_) if (inSet(c->id)) { c->moveTo(c->start + d); touched = true; }
            if (!touched) continue;
            std::stable_sort(t->clips_.begin(), t->clips_.end(),
                [](const auto& a, const auto& b) { return a->start < b->start; });
            t->refreshTransitions();
        }
        LOGI("moveClipsBy: %zu clips, delta pedido=%lld aplicado=%lld", ids.size(), (long long)delta, (long long)d);
    });
}

// Crea una pista NUEVA del mismo tipo de la del clip dado (video→video,
// audio→audio, type del nuevo igual al de la pista origen), y mueve el
// clip ahí preservando su start (clampeado contra vecinos del destino).
// Razón: drag vertical desde la UI — el usuario quiere "crear OTRO canal"
// del mismo tipo y mandar el clip ahí. video↔audio NO se cruza (el tipo
// difiere: códec, source probe, etc — incompatibles). El reingreso en el
// destino respeta la invariante "sin solape" (Track::insert→lower_bound)
// igual que Engine::moveClip, así que el clip queda pegado al vecino si
// el hueco es chico.
int Engine::promoteClipToNewTrack(ClipId clipId) {
    int newIdx = -1;
    auto fn = [&](Timeline& tl){
        TrackId tId;
        bool isAudio = false;
        Clip* c = findClipAnyTrack(tl, clipId, &tId, &isAudio);
        if (!c) return;
        // Respetar el plan del dispositivo: las capas overlay no pueden crecer
        // indefinidamente aunque la UI llegue a pedirlo. maxOverlayTracks cuenta
        // SOLO pistas overlay; videoTracks() también incluye la pista base 0.
        if (!isAudio) {
            const TrackId maxOverlay = (TrackId)codecs_.maxOverlayTracks();
            const TrackId overlays = (TrackId)tl.videoTracks().size() > 0
                ? (TrackId)(tl.videoTracks().size() - 1) : 0;
            if (maxOverlay > 0 && overlays >= maxOverlay) {
                LOGW("promoteClip: overlay tracks %u >= plan max %u (clip %u)", (unsigned)overlays, (unsigned)maxOverlay, clipId);
                return;
            }
        }
        if (isAudio) {
            // Audio: nueva pista al final. El TrackType es fijo (Audio).
            tl.addAudioTrack();
            auto& atks = tl.audioTracks();
            newIdx = (int)(atks.size() - 1);
        } else {
            // Video: misma familia de TrackType que el origen (Secondary/
            // Effects/Text/ColorAdjust/Freeform). FIX (PiP congelado 2026-09-07):
            // la pista nueva SIEMPRE se crea en índice >= 1 (se agrega al final),
            // así que un clip que venía de la pista de fondo (Main) pasa a ser
            // superposición → Secondary. Crearla como Main reproducía el bug del
            // hold del FrameRenderer (último frame del overlay congelado tras su
            // ventana) en la pista recién creada.
            TrackType srcType = tl.videoTracks()[tId]->type();
            tl.addVideoTrack(srcType == TrackType::Main ? TrackType::Secondary : srcType);
            newIdx = (int)(tl.videoTracks().size() - 1);
        }
        // Reinsertar: mismo lower_bound/clampeo que Engine::moveClip.
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        Track& src = *tracks[tId];
        Track& dst = *tracks[(TrackId)newIdx];
        auto self = src.remove(clipId);
        if (!self) { newIdx = -1; return; }
        TimeUs keepStart = self->start;
        // FIX (auditoría 2026-09-06): el clamp previo dejaba el clip
        // solapado cuando el hueco del destino no alcanzaba (hi < lo).
        TimeUs ns = keepStart;
        TimeUs fitDur = self->duration;
        clampNoOverlap(dst, ns, fitDur);
        self->duration = fitDur;
        self->moveTo(ns);
        auto it = std::lower_bound(dst.clips_.begin(), dst.clips_.end(), ns,
            [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
        dst.clips_.insert(it, std::move(self));
    };
    store_.editTracked(fn);
    return newIdx;
}

int Engine::moveClipToTrack(ClipId clipId, TrackId targetTrack) {
    int result = -1;
    auto fn = [&](Timeline& tl){
        TrackId srcTrack;
        bool isAudio = false;
        Clip* c = findClipAnyTrack(tl, clipId, &srcTrack, &isAudio);
        if (!c) return;

        // El plan del dispositivo limita las pistas overlay; una edición directa
        // no debe poder saltarse el límite de seguridad de la GPU detectada.
        if (!isAudio && targetTrack > 0) {
            const TrackId maxOverlay = (TrackId)codecs_.maxOverlayTracks();
            if (maxOverlay > 0 && targetTrack > maxOverlay) targetTrack = maxOverlay;
        }

        if (isAudio) {
            while (targetTrack >= tl.audioTracks().size()) {
                tl.addAudioTrack();
            }
            if (srcTrack == targetTrack) { result = (int)targetTrack; return; }

            auto& tracks = tl.audioTracks();
            Track& dst = *tracks[targetTrack];
            TimeUs keepStart = c->start;
            TimeUs dur = c->duration;

            // FIX (auditoría 2026-09-06): keepStart era válido en la pista
            // origen, no en la destino; con hueco menor que la duración el
            // clip quedaba solapado en la destino (antes: sin clamp).
            TimeUs ns = keepStart;
            TimeUs fitDur = dur;
            clampNoOverlap(dst, ns, fitDur);

            auto self = tracks[srcTrack]->remove(clipId);
            if (!self) return;
            self->duration = fitDur;
            self->moveTo(ns);
            auto it2 = std::lower_bound(dst.clips_.begin(), dst.clips_.end(), ns,
                [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
            dst.clips_.insert(it2, std::move(self));
            result = (int)targetTrack;
            LOGI("moveClipToTrack (audio): clip %u → track %u (start %lldus)", clipId, targetTrack, (long long)ns);
        } else {
            TrackType srcType = tl.videoTracks()[srcTrack]->type();
            // FIX (PiP congelado 2026-09-07): mismo criterio que
            // addClipToTimeline/promoteClipToNewTrack — la pista 0 es la única
            // Main; las pistas nuevas en índice > 0 creadas para un clip que
            // venía del fondo son superposiciones (Secondary). Crearlas como Main
            // activaba el hold del FrameRenderer sobre el overlay congelado.
            TrackType newType = targetTrack == 0 ? TrackType::Main
                              : srcType == TrackType::Main ? TrackType::Secondary : srcType;
            while (targetTrack >= tl.videoTracks().size()) {
                tl.addVideoTrack(newType);
            }
            if (srcTrack == targetTrack) { result = (int)targetTrack; return; }

            auto& tracks = tl.videoTracks();
            Track& dst = *tracks[targetTrack];
            TimeUs keepStart = c->start;
            TimeUs dur = c->duration;

            // FIX (auditoría 2026-09-06): keepStart era válido en la pista
            // origen, no en la destino; con hueco menor que la duración el
            // clip quedaba solapado en la destino (antes: sin clamp).
            TimeUs ns = keepStart;
            TimeUs fitDur = dur;
            clampNoOverlap(dst, ns, fitDur);

            auto self = tracks[srcTrack]->remove(clipId);
            if (!self) return;
            self->duration = fitDur;
            self->moveTo(ns);
            auto it2 = std::lower_bound(dst.clips_.begin(), dst.clips_.end(), ns,
                [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
            dst.clips_.insert(it2, std::move(self));
            result = (int)targetTrack;
            LOGI("moveClipToTrack (video/overlay/fx/text): clip %u → track %u (start %lldus)", clipId, targetTrack, (long long)ns);
        }
    };
    store_.editTracked(fn);
    return result;
}

void Engine::setTransition(ClipId aId, ClipId bId, int type, TimeUs durUs) {
    store_.editTracked([=](Timeline& tl){
        TrackId ta, tb;
        Clip* a = findClip(tl, aId, &ta);
        Clip* b = findClip(tl, bId, &tb);
        if (!a || !b) return;
        if (b->start != a->end()) return; // no están pegados: no hay corte que decorar
        TimeUs dur = std::min({durUs, a->duration, b->duration});
        if (dur <= 0 || type <= 0) return;
        // FIX (usuario pide 1.5s, queda en 1s sin aviso): el clamp de arriba
        // es correcto (no puede haber transición más larga que el clip que
        // la contiene) pero antes se aplicaba en silencio — el usuario veía
        // un valor distinto al que pidió sin ninguna pista de por qué. Log
        // explícito cuando el clamp realmente recorta algo, para que quede
        // evidencia en logcat y quien reporte el "debería ser 1.5" tenga
        // una explicación concreta en vez de un misterio.
        if (dur < durUs) {
            LOGW("setTransition: duracion pedida %lldus recortada a %lldus "
                 "(clip %s mas corto: a->duration=%lldus b->duration=%lldus)",
                 (long long)durUs, (long long)dur,
                 (a->duration < b->duration ? "A" : "B"),
                 (long long)a->duration, (long long)b->duration);
        }
        a->transitionOutType = type;
        a->transitionOutDurationUs = dur;
        // FIX (doble frame post-transición): b se previsualiza adelantado
        // 'dur' durante el cruce (ver Clip::frameAt/frame_renderer.cpp) — sin
        // mantener esto en sync, al cerrar la ventana b saltaba atrás a
        // local=0 en vez de continuar desde donde la transición lo dejó.
        b->transitionInLeadUs = dur;
        // Limpieza de la vieja aproximación por keyframes de opacity (fundido
        // a negro hardcodeado): la transición real ahora la resuelve
        // FrameRenderer por push constants (ver Clip::transitionOutType), así
        // que cualquier keyframe residual de una versión previa del proyecto
        // se descarta para no pisarse con la ponderación de opacity que hace
        // FrameRenderer para el tipo Fade.
        a->opacity.setKeys({});
        b->opacity.setKeys({});
        LOGI("transicion tipo=%d entre clips %u/%u, dur=%lldus", type, aId, bId, (long long)dur);
    });
}

void Engine::clearTransition(ClipId aId, ClipId bId) {
    store_.editTracked([=](Timeline& tl){
        TrackId ta;
        if (auto* a = findClip(tl, aId, &ta)) {
            a->transitionOutType = 0;
            a->transitionOutDurationUs = 0;
            a->opacity.setKeys({});
        }
        TrackId tb;
        if (auto* b = findClip(tl, bId, &tb)) {
            b->transitionInLeadUs = 0;
            b->opacity.setKeys({});
        }
    });
}

void Engine::setClipSpeed(ClipId clipId, double speed) {
    if (!std::isfinite(speed) || speed < .25 || speed > 8) return;
    auto snap = store_.snapshot();
    Clip* clip = findClipAnyTrack(*snap, clipId, nullptr, nullptr);
    if (!clip || clip->sourceType != SourceType::Video) return;
    TimeUs sourceDuration = codecs_.probeDuration(clip->sourceId);
    if (sourceDuration <= 0) return;
    store_.editTracked([=](Timeline& tl) {
        // FIX (2026-09-23): rango ORIGINAL del clip, capturado antes del
        // cambio de velocidad, para re-anclar despues los subtitulos que lo
        // seguian — ver retargetCaptionsForClipChange. Solo pista Main.
        TrackId tId; bool isAudio = false;
        Clip* before = findClipAnyTrack(tl, clipId, &tId, &isAudio);
        const bool captionParentTrack = before && !isAudio && tl.videoTracks()[tId]->type() == TrackType::Main;
        const TimeUs oldClipStart = before ? before->start : 0, oldClipEnd = before ? before->end() : 0;
        const std::vector<ClipId> linkedCaps = captionParentTrack
            ? captionsOverlapping(tl, oldClipStart, oldClipEnd) : std::vector<ClipId>{};

        if (!tl.setClipSpeed(clipId, speed, sourceDuration)) return;

        // FIX (2026-09-23): reancla al nuevo rango (duracion cambio con la
        // velocidad) los subtitulos que seguian al viejo — ver
        // retargetCaptionsForClipChange.
        if (captionParentTrack) {
            if (Clip* after = findClipAnyTrack(tl, clipId, nullptr, nullptr))
                retargetCaptionsForClipChange(tl, oldClipStart, oldClipEnd, after->start, after->end(), &linkedCaps);
        }
    });
}


void Engine::splitAtTime(TrackId track, TimeUs t) {
    store_.editTracked([&](Timeline& tl){ tl.splitAt(track, t); });
}

Clip* Engine::splitClipAt(ClipId id, TimeUs t) {
    Clip* result = nullptr;
    store_.editTracked([&](Timeline& tl){ result = tl.splitClipAt(id, t); });
    LOGI("clip dividido: id=%u t=%lld %s", unsigned(id), (long long)t,
         result ? "ok" : "fuera de rango o no existe");
    return result;
}

TrackId Engine::addTrack(TrackType type) {
    TrackId id = 0;
    store_.editTracked([&](Timeline& tl){ id = tl.addVideoTrack(type); });
    LOGI("track añadido: id=%u type=%u", id, unsigned(type));
    return id;
}

void Engine::undo() {
    const std::string what = store_.undoLabel();
    if (store_.undo()) { previewScrub(playheadUs_.load()); LOGI("undo aplicado: %s", what.c_str()); }
    else LOGI("undo: historial vacío");
}

void Engine::redo() {
    const std::string what = store_.redoLabel();
    if (store_.redo()) { previewScrub(playheadUs_.load()); LOGI("redo aplicado: %s", what.c_str()); }
    else LOGI("redo: historial vacío");
}

bool Engine::saveProject(const std::string& path) {
    auto snap = store_.snapshot();
    auto sources = codecs_.getAllSourcePaths();
    std::string json = toJson(*snap, sources);
    // Escritura atómica: escribir a un temporal y renombrar al final. Un
    // crash/lleno de disco a mitad de la escritura directa (std::ios::trunc
    // sobre el path final) dejaría el proyecto truncado/corrupto — pérdida de
    // trabajo del usuario. El rename es atómico dentro del mismo filesystem.
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) { LOGE("saveProject: no se pudo abrir %s", tmp.c_str()); return false; }
        f << json;
        f.flush();
        if (!f.good()) {
            LOGE("saveProject: escritura falló %s", tmp.c_str());
            ::remove(tmp.c_str());
            return false;
        }
    }
    // fsync antes del rename: garantiza que los datos llegaron a disco (no
    // solo al page cache) antes de publicar el archivo final. Si el fsync
    // falla (p.ej. EIO), no publicar un archivo potencialmente corrupto.
    int fd = ::open(tmp.c_str(), O_RDONLY);
    if (fd >= 0) {
        if (::fsync(fd) != 0) {
            LOGE("saveProject: fsync falló %s", tmp.c_str());
            ::close(fd);
            ::remove(tmp.c_str());
            return false;
        }
        ::close(fd);
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        LOGE("saveProject: rename falló %s → %s", tmp.c_str(), path.c_str());
        ::remove(tmp.c_str());
        return false;
    }
    LOGI("proyecto guardado: %s (%zu bytes)", path.c_str(), json.size());
    return true;
}

// Clamp de duraciones de clip contra la fuente real. Un clip estirado más
// allá del video (datos inválidos del JSON o reordenamiento con duración
// copiada) provoca un tramo muerto: el decoder llega a EOS, se congela y la
// reproducción "no termina al final del clip" — el timeline sigue pero sin
// contenido. Recortar el clip a srcDur - in elimina el tramo muerto y el
// siguiente clip arranca donde debe. Los clips de texto/ajuste no tienen
// fuente de video y se saltan.
static void clampClipDurations(Timeline& tl, CodecManager& codecs) {
    auto clampTrack = [&](Track* tr) {
        for (auto& c : tr->clips_) {
            if (c->sourceType != SourceType::Video) continue;
            TimeUs srcDur = codecs.probeDuration(c->sourceId);
            if (srcDur <= 0) continue; // fuente ausente — el decoder la maneja
            TimeUs clampedIn = std::clamp<TimeUs>(c->in, 0, srcDur);
            TimeUs maxDur = srcDur - clampedIn;
            if (maxDur <= 0) { c->duration = 0; continue; }
            if (c->duration > maxDur) {
                LOGW("clampClipDurations: clip %u dura %lldus pero su fuente %u "
                     "solo rinde %lldus desde in=%lld — recortado a %lldus",
                     (unsigned)c->id, (long long)c->duration, (unsigned)c->sourceId,
                     (long long)srcDur, (long long)clampedIn, (long long)maxDur);
                c->duration = maxDur;
            }
        }
    };
    for (auto& tr : tl.videoTracks()) clampTrack(tr.get());
    for (auto& tr : tl.audioTracks()) clampTrack(tr.get());
}

bool Engine::loadProject(const std::string& path) {
    // Evitar ANR: si hay un load previo en curso, su join() bloquea el hilo
    // caller (JNI/UI). En vez de bloquear, se postea un cleanup al thread pool
    // y se reemplaza loadThread_ inmediatamente. El thread anterior se une en
    // background — el nuevo load arranca sin esperar al anterior.
    if (loadThread_.joinable()) {
        auto oldThread = std::thread(); // copia para pasar al lambda
        oldThread.swap(loadThread_);
        std::thread([t = std::move(oldThread)]() mutable {
            t.join();
        }).detach();
    }

    // Capturar shared_ptr (no `this` crudo): el hilo de load puede sobrevivir
    // al Engine si nativeDestroy compite con un load en vuelo (el hilo viejo
    // se une en un joiner detached que shutdown() no ve). shared_from_this()
    // mantiene vivo al Engine hasta que el load termina; el post interno
    // también captura el shared_ptr, no `this`.
    auto self = shared_from_this();
    loadThread_ = std::thread([self, this, path]{
        std::ifstream f(path, std::ios::binary);
        if (!f) { loadResult.store(3); LOGE("loadProject: no se pudo abrir %s", path.c_str()); return; }
        std::ostringstream ss;
        ss << f.rdbuf();

        json::Value root;
        try {
            // I/O + parseo recursivo: 100% CPU, cero Vulkan. Corre aquí, en un
            // hilo dedicado, para que un proyecto grande no bloquee el engine
            // thread (que también arbitra el submit de GPU por frame).
            root = json::parse(ss.str());
        } catch (const std::exception& e) {
            loadResult.store(3);
            LOGE("loadProject: parse falló %s: %s", path.c_str(), e.what());
            return;
        }

        // La reconstrucción SÍ toca GPU (EffectRegistry::create) → se postea
        // al engine thread, único autorizado a llamar Vulkan.
        self->post([self, this, root = std::move(root), path]{
            try {
                // FIX (clips en negro al recargar un proyecto guardado): el
                // motor es un singleton que vive todo el proceso — si ya
                // había un proyecto abierto (el típico caso real: usuario
                // abre proyecto A, vuelve al listado, abre proyecto B), sus
                // decoders residentes (codec_manager map_), imports AHB
                // (ahbCache_/ahbsBySource_) y texturas de texto seguían
                // vivos. Como los SourceId se asignan secuencialmente desde
                // 1 en cada proyecto, el proyecto B reutiliza los MISMOS ids
                // que A — registerSource() de abajo solo sobreescribe
                // paths_, pero el decoder YA RESIDENTE en map_ (abierto
                // contra el archivo de A) se reutiliza tal cual en el
                // próximo acquire() sin reabrirse contra el path nuevo: se
                // decodifica el archivo equivocado (o uno ya evictado/
                // cerrado) y el frame sale negro. resetTimeline() (proyecto
                // nuevo) ya purgaba exactamente este estado — loadProject()
                // nunca lo hacía porque "cargar" no pasaba por ahí. Mismo
                // orden que resetTimeline()/shutdown(): evictAllOpen()
                // primero (dispara onInvalidate_ → pendingAhbDestroy_),
                // luego vkDeviceWaitIdle (los AHB diferidos ya no están en
                // uso por la GPU) y por último limpiar las cachés.
                codecs_.evictAllOpen();
                if (ctx_.device() != VK_NULL_HANDLE) vkDeviceWaitIdle(ctx_.device());
                while (!pendingCmds_.empty()) { ctx_.freeCmd(pendingCmds_.front().first); pendingCmds_.pop(); }
                for (VkCommandBuffer c : freeCmdPool_) ctx_.freeCmd(c);
                freeCmdPool_.clear();
                while (!pendingRelease_.empty()) { AImage_delete(pendingRelease_.front().first); pendingRelease_.pop(); }
                while (!pendingFrameLeases_.empty()) pendingFrameLeases_.pop();
                pendingAhbDestroy_.clear();
                ahbCache_.clear();
                ahbsBySource_.clear();
                textTextures_.clear();
    captionTexturePaths_.clear();

                SourceMap embeddedSources;
                auto tl = dcore::fromJson(root, ctx_, &embeddedSources);

                // Registrar las fuentes embebidas ANTES de aplicar el
                // timeline: si el JSON lleva "sources" (proyectos guardados
                // con la versión nueva), codecs_ queda listo para el primer
                // provideFrame sin depender de la carrera con el hilo UI.
                // Los proyectos viejos sin "sources" siguen funcionando igual
                // (openProjectFromPath ya registró las fuentes vía sources.txt
                // antes de llamar loadProject()).
                for (auto& [id, srcPath] : embeddedSources) {
                    if (!srcPath.empty())
                        codecs_.registerSource(id, srcPath);
                }

                // Clamp de clips sobre la duración REAL de su fuente: un clip
                // cuyo duration excede el video (p.ej. duración copiada de otro
                // clip al reordenar en el editor) deja un tramo muerto que corta
                // la reproducción/export antes del final real del timeline (el
                // decoder en EOS se congela y el motor no tiene frames). Mismo
                // criterio que addAudioClipToTimeline. El export hereda el
                // timeline ya clampado porque usa el mismo store_.
                clampClipDurations(*tl, codecs_);
                {
                    std::lock_guard lk(cmdMtx_);
                    hasPendingScrub_ = false;
                    scrubGeneration_.fetch_add(1);
                    scrubSettleLeft_.store(0);
                    playheadUs_.store(0);
                }
                store_.reset(std::shared_ptr<const Timeline>(std::move(tl)));
                codecs_.prepareAllAsync();
                lastScrubUs_ = 0;
                previewScrub(0);
                loadResult.store(2);
                LOGI("proyecto cargado: %s", path.c_str());
            } catch (const std::exception& e) {
                loadResult.store(3);
                LOGE("loadProject: reconstrucción falló %s: %s", path.c_str(), e.what());
            }
        });
    });
    return true; // encolado con éxito; el resultado real se observa en el log / releyendo getClips()
}

// Proyecto nuevo sobre motor singleton: timeline vacío + historial limpio.
// El Timeline default (sin tracks) es exactamente el estado de un Engine
// recién creado — addClipToTimeline auto-crea los tracks que hagan falta
// (while videoTracks().size() <= trackIdx), así que nada más que resetear.
//
// ADEMÁS purga el estado GPU/decodificación de la sesión anterior: el motor
// vive todo el proceso (EngineProvider), así que sin esto las texturas de
// subtítulos/watermark, los imports AHB y los decoders del proyecto previo
// quedarían retenidos hasta la muerte del proceso. Mismo orden y criterio
// que shutdown(), ejecutado en el engine thread con el VkDevice vivo:
//   1. evictAllOpen() → cierra codecs (dtor de HwDecoder) y dispara
//      onInvalidate_ que mueve los imports AHB a pendingAhbDestroy_.
//   2. vkDeviceWaitIdle → los AhwbImage diferidos ya no están en uso por GPU
//      (shutdown usa exactamente este patrón antes de vaciarlos).
//   3. Caches de imports, texturas y timeline.
// Nota: jobs de prefetch (prepareAsync) de la sesión anterior pueden quedar
// en vuelo; si un channel viejo aterriza en readyChannels_, acquire() lo
// toma pero recover()/hardReset() lo reabre contra paths_ actual — se
// auto-corrige sin crash (stall transitorio como máximo).
void Engine::resetTimeline() {
    post([this]{
        codecs_.evictAllOpen();
        if (ctx_.device() != VK_NULL_HANDLE) vkDeviceWaitIdle(ctx_.device());
        while (!pendingCmds_.empty()) { ctx_.freeCmd(pendingCmds_.front().first); pendingCmds_.pop(); }
        for (VkCommandBuffer c : freeCmdPool_) ctx_.freeCmd(c);
        freeCmdPool_.clear();
        while (!pendingRelease_.empty()) { AImage_delete(pendingRelease_.front().first); pendingRelease_.pop(); }
        while (!pendingFrameLeases_.empty()) pendingFrameLeases_.pop();
        pendingAhbDestroy_.clear();
        ahbCache_.clear();
        ahbsBySource_.clear();
        textTextures_.clear();
    captionTexturePaths_.clear();
        {
            std::lock_guard lk(cmdMtx_);
            hasPendingScrub_ = false;
            scrubGeneration_.fetch_add(1);
            scrubSettleLeft_.store(0);
            playheadUs_.store(0);
        }
        store_.reset(std::make_shared<Timeline>());
        previewScrub(0);
        playheadUs_.store(0);
        lastScrubUs_ = 0;
        lastRequestUs_ = -1;
        prewarmAtUs_ = -1;
        LOGI("timeline reseteado (proyecto nuevo)");
    });
}

// Warmup del catálogo: un nodo por tipo, creado y destruido al momento.
// EffectNode::init() compila el pipeline del tipo en el cache compartido
// (programCache()), que sobrevive al nodo — el costo de compilación de
// TODOS los shaders de efectos se paga una sola vez, en el splash, en vez
// de en el primer uso de cada efecto (hitch de 30-120ms en plena edición).
// Debe correr con la timeline vacía y antes de cualquier render real;
// los nombres deben matchear exactamente el registro de registerCatalog().
void Engine::warmupEffects() {
    post([this]{
        const std::vector<std::string> names = {
            "color_grade", "vignette", "chroma_key", "gaussian_blur",
            "black_white", "sepia", "cinematic", "sharpen", "film_grain",
            "rgb_split", "glitch_vhs", "pixelate", "glow", "uv_warp",
            "hsl", "curves", "lut", "mask_composite",
            // FIX BRINCO AL APLICAR EFECTO (2026-09-07, dato del usuario):
            // "el mismo brinco del scrub pasa al agregar un efecto y
            // previsualizarlo". Causa: el pack Pro del catálogo usa DOS
            // programas compartidos (ProLook → shaders/pro_looks.frag.spv con
            // cache key "dc_pro_looks_v1" para los 24 looks; ProFx →
            // pro_fx.frag.spv con "dc_pro_fx_v1" para los 16 fx, ver
            // pro_pack.cpp / effect_node.cpp::init) y el warmup solo cubría
            // los nodos internos — el PRIMER look_* o fx_* del catálogo
            // aplicado en sesión pagaba loadSpv+compile+link del pipeline en
            // plena previsualización (hitch de decenas de ms = brinco). Basta
            // crear UNA instancia de cada clase: el cache de programas es por
            // sharedProgramKey, así que estas dos entradas precompilan los
            // pipelines de los 40 efectos del catálogo.
            "look_amber", "fx_halftone"
        };
        int ok = 0;
        for (const auto& n : names) {
            auto node = EffectRegistry::create(n, ctx_);
            if (node) { ++ok; node.reset(); }
            else LOGE("warmup: efecto desconocido %s", n.c_str());
        }
        LOGI("warmup: %d/%zu pipelines de efectos precompilados", ok, names.size());
        warmupDone_.store(true);
    });
}

SourceFrame Engine::provideFrame(const FrameRequest& req, const HwDecoder::Cancelled& cancelled) {
    if (cancelled && cancelled()) return {};
    // Purgar AImages consumidas por GPU. En preview esto ya se llamaba en
    // renderFrame(), pero durante export (VideoExporter) renderFrame() NO
    // corre — sin esta llamada acá, pendingRelease_ acumulaba AImages sin
    // borrar jamás, AImageReader agotaba sus 4 slots en los primeros 4 frames,
    // AMediaCodec se bloqueaba esperando slot libre y acquireAt() sufría
    // stalls de 3s constantes ("stall → recover → 4 frames → stall").
    releasePendingImages();

    // Fase E: subtítulos. Un clip SourceType::Text no tiene decoder — su
    // "frame" es la textura que Kotlin rasterizó con android.graphics.Canvas
    // (ver setClipTextBitmap) y subió una sola vez, no cada frame. Si el
    // clip todavía no tiene texto asignado (recién creado, o si Kotlin
    // todavía no llamó setClipTextBitmap), devuelve {} — mismo camino que
    // un stall de decoder normal, FrameRenderer ya sabe saltear eso.
    // SourceType::Image entra por el mismo camino que Text desde Fase H
    // ("Congelar"): ambos son una textura estática subida una vez, nunca
    // decodificada frame a frame. Antes de Fase H, Image no tenía NINGÚN
    // manejo en provideFrame — solo Text lo tenía.
    if (req.type == SourceType::Text || req.type == SourceType::Image) {
        std::lock_guard lk(engineMediaMtx_);
        if (req.type == SourceType::Text) {
            auto snap = store_.snapshot();
            const Clip* caption = nullptr;
            for (const auto& track : snap->videoTracks()) {
                auto* candidate = track->find(req.clipId);
                if (candidate && candidate->text.isCaption) { caption = candidate; break; }
            }
            if (caption && !caption->text.bitmapPath.empty()) {
                const auto& path = caption->text.bitmapPath;
                auto cached = captionTexturePaths_.find(req.clipId);
                if (cached == captionTexturePaths_.end() || cached->second != path) {
                    std::ifstream file(path, std::ios::binary);
                    uint32_t dims[2]{}; // Stored little endian; Android arm64 is little endian.
                    file.read(reinterpret_cast<char*>(dims), sizeof(dims));
                    if (!file || dims[0] == 0 || dims[0] > 4096 || dims[1] == 0 || dims[1] > 1024) return {};
                    std::vector<uint8_t> rgba(size_t(dims[0]) * dims[1] * 4);
                    file.read(reinterpret_cast<char*>(rgba.data()), rgba.size());
                    if (!file) return {};
                    // Wait before retiring textures that earlier GPU submissions can still reference.
                    vkDeviceWaitIdle(ctx_.device());
                    while (captionTexturePaths_.size() >= 8) {
                        auto old = captionTexturePaths_.begin();
                        textTextures_.erase(old->first);
                        captionTexturePaths_.erase(old);
                    }
                    setClipTextBitmap(req.clipId, rgba, dims[0], dims[1]);
                    if (textTextures_.find(req.clipId) != textTextures_.end()) captionTexturePaths_[req.clipId] = path;
                }
            }
        }

        auto it = textTextures_.find(req.clipId);
        if (it == textTextures_.end() || !it->second.image) return {};
        return {it->second.view, textSampler_, VK_NULL_HANDLE, nullptr,
                it->second.width, it->second.height, 0};
    }

    // Decode the coded dimensions. Preview can use a registered proxy;
    // target sizing is handled by the compositor, not MediaFormat max-width.
    // El plan del dispositivo manda: si el perfil pide preview sin downscale,
    // no lo activamos aunque estemos en preview.
    const bool allowDownscale = !exporting_.load() && codecs_.allowDownscale();

    std::lock_guard sourceLock(sourceFrameMutexes_[req.src % sourceFrameMutexes_.size()]);
    if (cancelled && cancelled()) return {};
    HwDecoder* dec = codecs_.acquire(req.src, allowDownscale);
    if (!dec) { LOGE("provide: sin decoder src=%u", req.src); return {}; }

    // A source's complete request is serialized, including import and the GPU
    // lease. HwDecoder decides whether a reverse/forward request needs a seek.
    bool forcedReseek = false;
    {
        std::lock_guard<std::mutex> lk(needsReseekMtx_);
        auto it = needsReseek_.find(req.src);
        if (it != needsReseek_.end()) { forcedReseek = true; needsReseek_.erase(it); }
    }
    const bool interactive = !exporting_.load();
    const int64_t acquireDeadlineNs = interactive ? 40'000'000 : 3'000'000'000;
    FrameAHB f = dec->acquireAt(req.sourcePts, acquireDeadlineNs, req.minPts,
                               cancelled, forcedReseek);
    if (cancelled && cancelled()) return {};
    if (!f.ahb) {
        if (dec->stalled()) { // recover con reseek al PTS pedido
            std::lock_guard recoverLock(recoverMtx_);
            dec->clearStall();
            // Cooldown: si este source ya pasó por recover() hace menos de
            // kRecoverCooldownUs, no reintentar todavía. Un stall persistente
            // (HW saturado) se detecta en CADA frame mientras dure — sin este
            // freno, cada uno dispara un hardReset+seek nuevo encima del
            // anterior, que ni siquiera terminó de drenar sus AHB huérfanos
            // (pendingAhbDestroy_). Devolver {} acá es idéntico, desde el
            // punto de vista del caller, a un stall no recuperable: el frame
            // se salta y FrameRenderer ya sabe tolerarlo.
            int64_t nowUs = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            auto [bIt, bIsNew] = recoverBackoffUs_.try_emplace(req.src, kRecoverCooldownUs);
            int64_t cooldown = bIt->second;
            auto [it, isNew] = lastRecoverAtUs_.try_emplace(req.src, 0);
            if (!isNew && nowUs - it->second < cooldown) {
                return {};
            }
            it->second = nowUs;

            LOGW("stall en src=%u pts=%lld → recover", req.src, (long long)req.sourcePts);
            dec = codecs_.recover(req.src, req.sourcePts);
            if (!dec) return {};
            // Interactive recovery also yields promptly and can be superseded.
            f = dec->acquireAt(req.sourcePts, acquireDeadlineNs, req.minPts, cancelled);
            if (!f.ahb && !interactive)
                f = dec->acquireAt(req.sourcePts, acquireDeadlineNs, req.minPts, cancelled);
            if (cancelled && cancelled()) return {};
            if (!f.ahb) {
                // recover() "tuvo éxito" (hardReset abrió un codec nuevo) pero
                // ese codec falló al primer uso real: probable HW todavía
                // saturado. Duplicar el cooldown (tope kRecoverBackoffCapUs)
                // en vez de seguir reintentando cada kRecoverCooldownUs fijo —
                // sin esto, un stall persistente por saturación de HW nunca
                // le da margen al vendor para liberar recursos y el preview
                // queda negro indefinidamente en vez de recuperarse tras unos
                // segundos.
                bIt->second = std::min(cooldown * 2, kRecoverBackoffCapUs);
                LOGE("recover falló también en src=%u pts=%lld (backoff → %lldms)",
                     req.src, (long long)req.sourcePts, (long long)(bIt->second / 1000));
                return {};
            }
            // Frame recuperado con éxito: volver al cooldown base.
            bIt->second = kRecoverCooldownUs;
        } else return {};
    }

    // Frame entregado: la cadencia de presentación es FIJA a 60fps (ver
    // engine.h kPlaybackTickUs). Un clip de 30fps duplica el frame en 2
    // vsyncs exactos (división 2:1 del refresh 60Hz) — el swapchain FIFO
    // alinea el flip al vsync, eliminando el judder 2:3 del antiguo tick
    // adaptativo de 33.3ms en fase arbitraria.

    // Los writes del codec no son visibles hasta que el fence señaliza.
    // Sin el wait, la GPU lee el AHB a medio escribir → verde/basura.
    waitAcquireFence(f.acquireFence);
    f.acquireFence = -1;

    std::lock_guard lk(engineMediaMtx_);
    auto it = ahbCache_.find(f.ahb);
    if (it == ahbCache_.end()) {
        auto img = std::make_unique<AhwbImage>();
        if (!img->import(ctx_, f.ahb)) {
            // import fallido: el AImage ya fue consumido por acquireAt pero
            // no entra al pendingRelease_ → si no se libera acá, el reader
            // (4 slots) se estanca tras unos pocos fallos.
            if (f.image) AImage_delete(f.image);
            return {};
        }
        it = ahbCache_.emplace(f.ahb, std::move(img)).first;
        ahbsBySource_[req.src].push_back(f.ahb);
    }
    // El AImage puede venir nullptr cuando el decoder re-entrega un frame
    // retenido (frame-hold 30fps→60fps): su AImage ya fue encolado cuando se
    // entregó la primera vez. nullptr se omite (AImage_delete(nullptr) es
    // no-op, pero no tiene sentido encolar basura).
    if (f.image) pendingRelease_.push({f.image, timeline_.current() + 1});
    if (f.lease) pendingFrameLeases_.push({f.lease, timeline_.current() + 1});
    if (++framesShown_ <= 12 || (framesShown_ & 0x3F) == 0)
        LOGI("frame src=%u tgt=%lld got=%lld vk=%d", req.src,
             (long long)req.sourcePts, (long long)f.pts, it->second->view ? 1 : 0);
    return {it->second->view, it->second->sampler, it->second->image, f.ahb,
            it->second->srcW, it->second->srcH, dec->rotationDeg()};
}

// ── Camino de PREVIEW de provideFrame (Parte 2 del refactor de threading) ──
// Un DecodeWorker dedicado por SourceId de video visible: el decode
// (acquireAt/seek/setFastScrub/hardReset, todo bloqueante/con polling) corre
// en su propio hilo, y este método -- que corre en el engine/render thread --
// NUNCA lo espera. Solo hace tryPop() no bloqueante y, si no hay frame
// fresco, reusa el último frame válido de esta fuente (lastGoodFrameBySource_).
// Import a Vulkan (AhwbImage::import) sigue pasando ACÁ, en el render thread
// -- ver el comentario grande en decode_worker.h sobre por qué eso NO se
// movió al hilo de decode (thread-safety de ctx_.device() sin auditar).
SourceFrame Engine::providePreviewFrame(const FrameRequest& req, bool allowDownscale) {
    // El plan del dispositivo manda: si el perfil pide preview sin downscale,
    // respetamos ese límite aunque el caller quiera escalar.
    allowDownscale = allowDownscale && codecs_.allowDownscale();
    DecodeWorker* worker = nullptr;
    {
        std::lock_guard lk(engineMediaMtx_);
        auto it = decodeWorkers_.find(req.src);
        if (it == decodeWorkers_.end()) {
            std::string path = codecs_.pathFor(req.src);
            if (path.empty()) { LOGE("providePreviewFrame: sin path src=%u", req.src); return {}; }
            auto w = std::make_unique<DecodeWorker>();
            // start() ya no bloquea: HwDecoder::open() corre dentro de run(),
            // en el propio hilo de decode (ver decode_worker.h) -- el primer
            // par de ticks de una fuente recién visible simplemente no
            // publican frame todavía, en vez de trabar el render thread con
            // el costo de abrir el codec.
            w->start(std::move(path), allowDownscale);
            worker = w.get();
            it = decodeWorkers_.emplace(req.src, std::move(w)).first;
        } else {
            worker = it->second.get();
            if (worker->openFailed()) {
                // Mismo criterio que el 'if (!dec) return {}' del camino de
                // export: path roto (proxy purgado, archivo movido). Se
                // descarta el worker para no reintentar el open() en cada
                // frame -- si el path se corrige (ej. proxy regenerado), el
                // próximo request lo recrea desde cero.
                decodeWorkers_.erase(it);
                decodeWorkerLastSeenTick_.erase(req.src);
                LOGE("providePreviewFrame: worker con open() fallido, descartado src=%u", req.src);
                return {};
            }
        }
        decodeWorkerLastSeenTick_[req.src] = timeline_.current();
    }

    // SOLO atomics -- jamás bloquea, jamás toca HwDecoder directamente.
    worker->setTarget(req.sourcePts, req.minPts, false);

    AHardwareBuffer* ahb = nullptr;
    TimeUs gotPts = -1;
    int32_t rot = 0;
    bool fresh = worker->tryPop(&ahb, &gotPts, &rot);

    if (fresh) {
        std::lock_guard lk(engineMediaMtx_);
        lastGoodFrameBySource_[req.src] = {ahb, rot};
    } else {
        std::lock_guard lk(engineMediaMtx_);
        auto lg = lastGoodFrameBySource_.find(req.src);
        // Sin frame fresco Y sin fallback (fuente recién agregada, el hilo de
        // decode todavía no entregó su primer frame): idéntico, desde el
        // punto de vista del caller, a un stall de decoder de siempre --
        // FrameRenderer ya sabe saltear una capa sin frame.
        if (lg == lastGoodFrameBySource_.end()) return {};
        ahb = lg->second.first;
        rot = lg->second.second;
    }

    std::lock_guard lk(engineMediaMtx_);
    auto it = ahbCache_.find(ahb);
    if (it == ahbCache_.end()) {
        auto img = std::make_unique<AhwbImage>();
        if (!img->import(ctx_, ahb)) return {};
        it = ahbCache_.emplace(ahb, std::move(img)).first;
        ahbsBySource_[req.src].push_back(ahb);
    }
    if (++framesShown_ <= 12 || (framesShown_ & 0x3F) == 0)
        LOGI("frame(worker) src=%u tgt=%lld got=%lld vk=%d", req.src,
             (long long)req.sourcePts, (long long)gotPts, it->second->view ? 1 : 0);
    return {it->second->view, it->second->sampler, it->second->image, ahb,
            it->second->srcW, it->second->srcH, rot};
}

// Para (stop()+join()) y destruye los DecodeWorker cuya fuente no fue pedida
// por providePreviewFrame() en los últimos kDecodeWorkerIdleTicks ticks de
// timeline_ (avanza 1 por frame renderizado, así que a 60fps son unos
// kDecodeWorkerIdleTicks/60 segundos reales de inactividad). Llamado con
// throttle de wall-clock desde previewScrub() -- NUNCA en el hot path por
// frame: erase() de un DecodeWorker corre su dtor, que hace stop()+join(),
// y join() puede tardar (acotado, pero hasta ~3s en el peor caso de un
// hardReset en curso) -- ver el riesgo documentado en el informe.
void Engine::sweepStaleDecodeWorkers() {
    constexpr uint64_t kDecodeWorkerIdleTicks = 300; // ~5s a 60fps
    std::lock_guard lk(engineMediaMtx_);
    uint64_t now = timeline_.current();
    for (auto it = decodeWorkers_.begin(); it != decodeWorkers_.end(); ) {
        SourceId src = it->first;
        auto seenIt = decodeWorkerLastSeenTick_.find(src);
        uint64_t lastSeen = (seenIt != decodeWorkerLastSeenTick_.end()) ? seenIt->second : 0;
        if (now > lastSeen + kDecodeWorkerIdleTicks) {
            it = decodeWorkers_.erase(it); // ~DecodeWorker(): stop()+join() acá mismo
            decodeWorkerLastSeenTick_.erase(src);
            lastGoodFrameBySource_.erase(src);
        } else {
            ++it;
        }
    }
}

void Engine::releasePendingImages() {
    std::lock_guard lk(engineMediaMtx_);
    uint64_t done = timeline_.completed();
    // AImage solo se libera cuando GPU confirmó el frame que la sampleó.
    // El AHB no se reutiliza por el reader hasta que AImage se libera → cache seguro.
    while (!pendingRelease_.empty() && pendingRelease_.front().second <= done) {
        AImage_delete(pendingRelease_.front().first);
        pendingRelease_.pop();
    }
    while (!pendingFrameLeases_.empty() && pendingFrameLeases_.front().second <= done)
        pendingFrameLeases_.pop();
    // Reciclaje asíncrono seguro de command buffers una vez confirmada su
    // ejecución por GPU: en vez de vkFreeCommandBuffers, se devuelven a
    // freeCmdPool_ para que el próximo previewScrub() los reutilice vía
    // ctx_.resetOneShot() -- cero vkAllocateCommandBuffers/vkFreeCommandBuffers
    // en el hot path de preview/scrub/playback (ver freeCmdPool_ en engine.h).
    while (!pendingCmds_.empty() && pendingCmds_.front().second <= done) {
        freeCmdPool_.push_back(pendingCmds_.front().first);
        pendingCmds_.pop();
    }

    // Imports huérfanos (fuente evictada/reseteada): liberar el Program del
    // compositor ANTES de destruir el AhwbImage (que se lleva el VkSampler).
    for (auto it = pendingAhbDestroy_.begin(); it != pendingAhbDestroy_.end();) {
        if (it->second <= done) {
            renderer_.compositor().releaseProgram(it->first->sampler);
            it = pendingAhbDestroy_.erase(it); // ~AhwbImage: vkImage/view/mem/sampler/conversion
        } else {
            ++it;
        }
    }
}

void Engine::onSourceInvalidated(SourceId src) {
    std::lock_guard lk(engineMediaMtx_);
    // Estabilidad (2026-09-24): el fallback de providePreviewFrame guarda un
    // AHB* crudo en lastGoodFrameBySource_; si sobreviviera la invalidación,
    // el siguiente tick reimportaría un AHB cuya imagen ya está en la cola de
    // destrucción diferida (UAF). Igual que en removeSource/sweep, se suelta:
    // el FrameRenderer ya sabe saltear una capa sin frame un tick.
    lastGoodFrameBySource_.erase(src);
    auto it = ahbsBySource_.find(src);
    if (it == ahbsBySource_.end()) return;
    // valor de timeline en el que el frame ACTUAL (que disparó la invalidación,
    // ej. un recover() a mitad de provideFrame) quedará confirmado por GPU.
    // Cualquier import previo de esta fuente es seguro liberar en/después de ese punto.
    uint64_t fence = timeline_.current() + 1;
    size_t n = 0;
    for (auto* ahb : it->second) {
        auto cIt = ahbCache_.find(ahb);
        if (cIt == ahbCache_.end()) continue;
        pendingAhbDestroy_.push_back({std::move(cIt->second), fence});
        ahbCache_.erase(cIt);
        ++n;
    }
    ahbsBySource_.erase(it);
    if (n) LOGI("fuente invalidada src=%u: %zu import(s) en cola de liberación diferida", src, n);
}

void Engine::previewScrub(TimeUs t, uint64_t generation) {
    const TimeUs duration = store_.snapshot()->duration();
    t = std::clamp<TimeUs>(t, 0, std::max<TimeUs>(0, duration));
    const bool manualRequest = generation != 0;
    {
        std::lock_guard lk(cmdMtx_);
        if (manualRequest && generation != scrubGeneration_.load()) return;
        if (!manualRequest) {
            generation = scrubGeneration_.load();
            if (generation == 0) generation = scrubGeneration_.fetch_add(1) + 1;
            if (hasPendingScrub_) return;
            playheadUs_.store(t);
        }
    }
    if (ctx_.deviceLost()) return;
    t = std::clamp<TimeUs>(t, 0, std::max<TimeUs>(0, duration - 1));
    lastScrubUs_ = t;
    lastScrubGeneration_ = generation;
    const auto cancelled = [this, generation] {
        return stop_.load() || scrubGeneration_.load() != generation;
    };
    if (!preview_.valid()) return;

    auto snap = store_.snapshot();

    if (!rendererReady_) {
        auto vs = loadSpv(assets_, "shaders/compositor.vert.spv");
        auto fs = loadSpv(assets_, "shaders/copy.frag.spv");
        if (vs.empty() || fs.empty()) { LOGE("SPIR-V compositor ausente en assets"); return; }
        // Fase 2: escala interna ADAPTATIVA y GRADUAL según fxPasses activos.
        // Antes: binaria (hasFx=0.5 / noFx=0.66) — un solo efecto bajaba la
        // resolución igual que 8. Ahora: 4 niveles según total de pasadas en
        // todos los clips del timeline (activas o no, para el peor caso posible):
        //   0 passes  → 0.75 (máxima calidad)
        //   1-2 passes → 0.66
        //   3-5 passes → 0.55
        //   6+ passes  → 0.50
        int totalFxPasses = 0;
        for (auto& tr : snap->videoTracks()) {
            for (auto& c : tr->clips_) {
                totalFxPasses += (int)c->fxChain.size();
            }
        }
        float scale;
        if      (totalFxPasses == 0) scale = kPreviewInternalScaleMax;
        else if (totalFxPasses <= 2) scale = kPreviewInternalScale;
        else if (totalFxPasses <= 5) scale = kPreviewInternalScaleMid;
        else                         scale = kPreviewInternalScaleFx;
        LOGI("preview: escala interna %.2f (fxPasses=%d)", scale, totalFxPasses);
        uint32_t rw = std::max(2u, (uint32_t)(preview_.width() * scale));
        uint32_t rh = std::max(2u, (uint32_t)(preview_.height() * scale));
        if (!renderer_.init(ctx_, rw, rh,
                            vs.data(), vs.size() * 4, fs.data(), fs.size() * 4)) {
            LOGE("renderer init falló"); return;
        }
        rendererReady_ = true;
    }

    // Fase 4: fif_ es miembro del objeto Engine (ver engine.h), no static local.
    // Antes, la variable local static era estado global mutable — si el engine
    // se reiniciara (shutdown+init) dentro del mismo proceso, fif no se reseteaba,
    // lo que podía confundir al descPool_ con valores de frame anteriores.
    descPool_.beginFrame(fif_++);

    // Barrido de DecodeWorker inactivos (Parte 2 del refactor de threading):
    // throttled a como mucho una vez cada 2s de wall-clock -- no tiene
    // sentido recorrer el mapa en cada tick de 60fps, y erase() puede
    // bloquear brevemente (join(), ver sweepStaleDecodeWorkers()).
    {
        auto nowWall = std::chrono::steady_clock::now();
        if (nowWall - lastDecodeWorkerSweepAt_ > std::chrono::seconds(2)) {
            lastDecodeWorkerSweepAt_ = nowWall;
            sweepStaleDecodeWorkers();
        }
    }


    // Fase 2: prewarm mejorado — hasta kMaxDecoders/2 sources, ordenados por
    // proximidad al playhead (el más cercano primero).
    // Antes: máximo 3 sources sin orden → con 4+ pistas PiP el 4to source
    // nunca se precalentaba y pagaba open() síncrono al cruzar el clip.
    if (playing_ && (prewarmAtUs_ < 0 || t >= prewarmAtUs_)) {
        // Recolectar todos los clips próximos en la ventana de prewarm
        struct PrewarmCandidate { TimeUs start; SourceId src; };
        std::vector<PrewarmCandidate> candidates;
        TimeUs nextAt = -1;
        for (auto& tr : snap->videoTracks()) {
            for (auto& c : tr->clips_) {
                if (c->sourceType != SourceType::Video || c->sourceId == 0) continue;
                if (c->start > t && c->start <= t + kPrewarmLeadUs) {
                    if (!codecs_.isResidentOrPending(c->sourceId))
                        candidates.push_back({c->start, c->sourceId});
                    if (nextAt < 0 || c->start < nextAt) nextAt = c->start;
                }
            }
        }
        // Ordenar por start ascendente (más próximo primero)
        std::sort(candidates.begin(), candidates.end(),
                  [](const PrewarmCandidate& a, const PrewarmCandidate& b){
                      return a.start < b.start; });
        // Encolar hasta kMaxDecoders/2 (antes era 3 hardcodeado)
        const int kMaxPrewarm = static_cast<int>(codecs_.maxDecoders() / 2);
        int queued = 0;
        for (auto& cand : candidates) {
            if (queued >= kMaxPrewarm) break;
            codecs_.prepareAsync(cand.src);
            ++queued;
        }
        prewarmAtUs_ = nextAt;
    }

    // FIX "primer frame repetido al cruzar de clip en scroll" (2026-09-04):
    // el prewarm de arriba solo corre en playback (playing_) — en scrub
    // manual el decoder del clip ENTRANTE arranca siempre en frío al cruzar
    // la frontera (abrir codec + decodificar su primer GOP), y mientras
    // tanto acquireAt() repite el frame inicial (pts≈0) para cada posición
    // de arrastre que cae en esa ventana — confirmado en logcat: 6
    // solicitudes de tgt distintos devolviendo el mismo got=0 seguidas.
    // Alcance MÍNIMO a propósito para no tocar el prewarm de playback ya
    // probado: solo mira el único clip siguiente más próximo (no toda la
    // ventana de 2s de kPrewarmLeadUs), con un lead corto (400ms) — el
    // costo es un solo prepareAsync() ocasional, throttled igual que
    // arriba via prewarmAtUs_, así que no añade escaneo por cada tick de
    // scrub.
    else if (!playing_ && (prewarmAtUs_ < 0 || t >= prewarmAtUs_)) {
        constexpr TimeUs kScrubPrewarmLeadUs = 400'000;
        TimeUs nearestStart = -1;
        SourceId nearestSrc = 0;
        for (auto& tr : snap->videoTracks()) {
            for (auto& c : tr->clips_) {
                if (c->sourceType != SourceType::Video || c->sourceId == 0) continue;
                if (c->start > t && c->start <= t + kScrubPrewarmLeadUs) {
                    if (nearestStart < 0 || c->start < nearestStart) {
                        nearestStart = c->start;
                        nearestSrc = c->sourceId;
                    }
                }
            }
        }
        if (nearestSrc != 0 && !codecs_.isResidentOrPending(nearestSrc))
            codecs_.prepareAsync(nearestSrc);
        prewarmAtUs_ = nearestStart;
    }


    // Instrumentación de diagnóstico (medición pura, cero cambio de
    // comportamiento): costo total del tick (incluye el wait del fence del
    // blit previo dentro de present(), el build del cmd y el submit) +
    // actividad de efectos del frame (cuántos clips con fx activos y cuántas
    // pasadas full-frame ejecutará la cadena). Log cada 30 frames.
    //
    // PERF: el scan de fxActive/fxPasses (dos loops O(clips) por track) se
    // movió a ejecutar SOLO en el tick que efectivamente va a loguear (ver
    // el bloque `if (++tcount >= 30)` al final de este método) en vez de en
    // los 30 ticks. Antes se pagaba el costo del scan completo — puro
    // trabajo de diagnóstico, cero efecto en el frame renderizado — en
    // CADA tick de scrub/playback (hasta 60/s), aunque el LOGI resultante
    // solo se imprimía 1 de cada 30. En timelines con muchos clips por
    // track esto era ciclos de CPU tirados 29 de cada 30 veces.
    auto tickStart = std::chrono::steady_clock::now();

    std::atomic<bool> complete{true};
    SourceProvider provider = [this, &complete, &cancelled](const FrameRequest& r) {
        auto frame = provideFrame(r, cancelled);
        if (!frame.view) complete.store(false);
        return frame;
    };
    // Reciclar un command buffer del pool si hay uno disponible (ver
    // freeCmdPool_ en engine.h) en vez de pedirle uno nuevo a
    // VulkanContext::beginOneShot() -- evita vkAllocateCommandBuffers/
    // vkFreeCommandBuffers en cada tick de preview/scrub/playback.
    VkCommandBuffer reuseCmd = VK_NULL_HANDLE;
    if (!freeCmdPool_.empty()) {
        reuseCmd = freeCmdPool_.back();
        freeCmdPool_.pop_back();
        ctx_.resetOneShot(reuseCmd);
    }
    VkCommandBuffer cmd = renderer_.render(*snap, t, descPool_, provider, reuseCmd);
    vkEndCommandBuffer(cmd);

    uint64_t tv = timeline_.next();
    VkTimelineSemaphoreSubmitInfo ts{};
    ts.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    ts.signalSemaphoreValueCount = 1;
    ts.pSignalSemaphoreValues = &tv;

    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.pNext = &ts;
    si.signalSemaphoreCount = 1;
    VkSemaphore sem = timeline_.sem();
    si.pSignalSemaphores = &sem;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (!ctx_.checkResult(vkQueueSubmit(ctx_.gfxQueue(), 1, &si, VK_NULL_HANDLE),
                          "Engine::previewScrub/vkQueueSubmit")) {
        // Estabilidad (2026-09-24): el submit falló, el cmd nunca llegó al GPU
        // y no hay fence que esperar: devolverlo al pool directamente (el
        // ciclo normal pasa por pendingCmds_ → releasePendingImages, pero esa
        // ruta exige un valor de señal que aquí nunca se confirma).
        std::lock_guard lk(engineMediaMtx_);
        freeCmdPool_.push_back(cmd);
        return;
    }

    // Submit recorded layout transitions even when decoding was cancelled;
    // only complete, current composites may replace the visible preview.
    const bool present = complete.load() && !cancelled();
    if (present) {
        currentOp_.store("present");
        preview_.present(renderer_.target(), timeline_, tv);
        lastRequestUs_ = t;
    }
    pendingCmds_.push({cmd, tv});
    releasePendingImages();
    {
        std::lock_guard lk(cmdMtx_);
        if (generation == scrubGeneration_.load() && !hasPendingScrub_) {
            if (present) scrubSettleLeft_.store(0);
            else if (!manualRequest && !playing_.load())
                scrubSettleLeft_.store(kScrubSettleRetries);
        }
    }
    // Fase 4 (Watchdog): actualizar el timestamp del último tick exitoso.
    // El watchdog (ver threadMain) usa este valor para detectar congelados >5s.
    lastTickWallMs_.store(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());

    // Fin del tick instrumentado (ver bloque superior): avg/worst cada 30
    // frames. Con efectos activos el avg debe seguir ≤16666us; si el GPU
    // no alcanza, el wait del fence dentro de present() infla el total y
    // el avg lo delata. fxPasses correlaciona el costo con la cadena.
    auto tickUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - tickStart).count();
    tickDiagSum_ += tickUs;
    if (tickUs > tickDiagWorst_) tickDiagWorst_ = tickUs;
    if (++tickDiagCount_ >= 30) {
        // Scan de fxActive/fxPasses reubicado aquí (ver comentario arriba,
        // junto a tickStart): solo se calcula en el tick que va a loguear.
        int fxActive = 0, fxPasses = 0;
        for (auto& tr : snap->videoTracks()) {
            for (auto& c : tr->clips_) {
                if (c->fxChain.empty()) continue;
                if (c->start <= t && t < c->start + c->duration) {
                    ++fxActive;
                    fxPasses += (int)c->fxChain.size();
                }
            }
        }
        // Canales de ajuste (tracks Effects/ColorAdjust): fxChain de todos
        // los clips activos corren sobre TODO el composite — otra cadena
        // completa de pasadas.
        for (auto& tr : snap->videoTracks()) {
            if (tr->type() != TrackType::Effects && tr->type() != TrackType::ColorAdjust) continue;
            for (auto& c : tr->clips_) {
                if (c && c->covers(t) && !c->fxChain.empty()) {
                    ++fxActive;
                    fxPasses += (int)c->fxChain.size();
                }
            }
        }
        LOGI("tick: avg=%lldus worst=%lldus (N=%d) fxClips=%d fxPasses=%d",
             tickDiagSum_ / tickDiagCount_, tickDiagWorst_, tickDiagCount_, fxActive, fxPasses);
        tickDiagCount_ = 0; tickDiagSum_ = 0; tickDiagWorst_ = 0;
    }
}

void Engine::shutdown() {
    // Idempotente: nativeDestroy llama shutdown() explícitamente ANTES de
    // soltar el último shared_ptr (para unir el engine thread en el hilo JNI,
    // no en sí mismo), y ~Engine() lo vuelve a llamar. La segunda llamada no
    // debe re-ejecutar la limpieza (vkDeviceWaitIdle sobre un device ya
    // destruido → SIGSEGV).
    if (shutdownDone_.exchange(true)) return;
    LOGE("shutdown: join loadThread_");
    if (loadThread_.joinable()) loadThread_.join();
    LOGE("shutdown: stop engine thread");
    stop_ = true;
    cmdCv_.notify_all();
    if (thread_.joinable()) thread_.join();
    // Romper el ciclo Engine → cmdQ_ → lambda → shared_ptr<Engine>. El engine
    // thread sale en stop_ SIN drenar la cola (threadMain retorna apenas ve
    // stop_), así que las lambdas pendientes (que capturan shared_ptr<Engine>
    // vía post()) mantendrían vivo al Engine para siempre. Vaciarlas aquí
    // libera esos shared_ptrs y permite que ~Engine() corra en el hilo JNI.
    { std::lock_guard<std::mutex> lk(cmdMtx_); std::queue<std::function<void()>>().swap(cmdQ_); }
    // Parte 2 del refactor de threading: parar TODOS los DecodeWorker antes
    // de tocar Vulkan. Cada ~DecodeWorker() hace stop()+join() -- ningún
    // hilo de decode queda corriendo (ni puede llamar a waitAcquireFence,
    // acquireAt, etc.) por debajo del vkDeviceWaitIdle/ctx_.shutdown() de
    // más abajo. No tocan Vulkan directamente (ver decode_worker.h), pero
    // igual deben pararse antes de que ahbCache_/AhwbImage se destruyan: un
    // AHardwareBuffer que un worker siga publicando después de este punto
    // ya no tendría a nadie que lo importe/consuma.
    LOGE("shutdown: detener DecodeWorker (%zu)", decodeWorkers_.size());
    decodeWorkers_.clear();
    decodeWorkerLastSeenTick_.clear();
    lastGoodFrameBySource_.clear();
    LOGE("shutdown: vkDeviceWaitIdle");
    if (ctx_.device() != VK_NULL_HANDLE) vkDeviceWaitIdle(ctx_.device());
    LOGE("shutdown: drain pendingRelease_ (%zu)", pendingRelease_.size());
    while (!pendingRelease_.empty()) { AImage_delete(pendingRelease_.front().first); pendingRelease_.pop(); }
        while (!pendingFrameLeases_.empty()) pendingFrameLeases_.pop();
    while (!pendingCmds_.empty()) { ctx_.freeCmd(pendingCmds_.front().first); pendingCmds_.pop(); }
    for (VkCommandBuffer c : freeCmdPool_) ctx_.freeCmd(c);
    freeCmdPool_.clear();
    // GPU ya está idle (vkDeviceWaitIdle arriba): destruir directo sin esperar
    // el fence de encolado es seguro. No liberamos Program aquí (compositor_
    // los barre todos en su destroy() más abajo, huérfanos incluidos).
    LOGE("shutdown: pendingAhbDestroy_.clear() (%zu)", pendingAhbDestroy_.size());
    pendingAhbDestroy_.clear();
    LOGE("shutdown: ahbCache_.clear() (%zu)", ahbCache_.size());
    ahbCache_.clear();
    LOGE("shutdown: ahbsBySource_.clear() (%zu)", ahbsBySource_.size());
    ahbsBySource_.clear();
    LOGE("shutdown: codecs_.shutdown()");
    codecs_.shutdown();
    LOGE("shutdown: renderer_.destroy()");
    renderer_.destroy();
    LOGE("shutdown: preview_.destroy()");
    preview_.destroy();
    LOGE("shutdown: descPool_.destroy()");
    descPool_.destroy();
    LOGE("shutdown: timeline_.destroy()");
    timeline_.destroy();
    // BUG FIX: textTextures_ (texturas de subtítulos, Fase E) nunca se
    // liberaba aquí. Al ser miembro de Engine, se destruía automáticamente
    // en ~Engine() DESPUÉS de que ctx_.shutdown() ya mataba el VkDevice —
    // cada ~GpuImage() restante llamaba vkDestroyImage/vkFreeMemory contra
    // un device ya destruido (dispatch table inválida) → SIGSEGV en
    // Java_com_deathcore_Engine_nativeDestroy, justo después de "shutdown:
    // done". Debe destruirse aquí, con el VkDevice todavía vivo, igual que
    // renderer_/preview_/descPool_/timeline_ arriba.
    LOGE("shutdown: textTextures_.clear() (%zu)", textTextures_.size());
    textTextures_.clear();
    captionTexturePaths_.clear();
    // BUG FIX #2: store_ (read_ + undo_ + redo_, hasta 100 snapshots de
    // Timeline por COW) nunca se liberaba aquí. Efectos con textura GPU
    // propia (BlurEffect::scratch_, CurvesEffect/LutEffect::lutImage_/
    // lutMem_ — ver catalog.cpp) NO pasan por el cache de programas
    // compartidos de destroySharedPrograms(); si quedan EffectNode vivos
    // en cualquiera de los tres stacks de store_, se destruyen automático
    // como parte de Engine::store_ en ~Engine(), DESPUÉS de que
    // ctx_.shutdown() ya destruyó el VkDevice → SIGSEGV. Debe correr aquí,
    // con el device aún vivo, y ANTES de destroySharedPrograms() (ver
    // precondición documentada en effect_node.h).
    LOGE("shutdown: store_.destroy()");
    store_.destroy();
    // Debe correr con el VkDevice aún vivo (destruye pipelines/dsl/sampler
    // reales). Ahora sí se cumple la precondición: no quedan EffectNode
    // vivos (store_ ya se vació arriba).
    LOGE("shutdown: EffectNode::destroySharedPrograms()");
    EffectNode::destroySharedPrograms(ctx_);
    LOGE("shutdown: ctx_.shutdown()");
    ctx_.shutdown();
    LOGE("shutdown: done");
}

} // namespace dcore
