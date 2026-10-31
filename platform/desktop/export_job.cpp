#include "export_job.h"
#include <algorithm>
#include <android/log.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "DeathCore", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)

namespace dcore::desktop {

// ── el trabajo ─────────────────────────────────────────────────────────

bool ExportRun::preparar(VulkanContext& ctx, const std::string& assetsDir, DesktopRenderer& visor,
                         const std::map<SourceId, std::string>& videosOriginales) {
    ctx_ = &ctx;
    assets_ = assetsDir;
    // El dibujante de la exportación: el tamaño del destino ✓, las mismas
    // imágenes en la GPU (compartidas con el visor ✓, sin duplicar memoria) y
    // SU PROPIA tubería de decodificación, con los ORIGINALES ✓: el visor
    // sigue leyendo su proxy mientras la exportación lee el original, a la
    // vez ✓ (antes compartían tubería y había que cambiar el archivo de la
    // fuente en los límites de la exportación, con el visor congelado).
    dibujo = std::make_unique<DesktopRenderer>();
    if (!dibujo->initExport(ctx, assetsDir, ajustes.width, ajustes.height, visor, videosOriginales)) {
        motivo = "gpuPreparar";     // el motor lo traduce (el motivo va a la interfaz)
        return false;
    }
    // En HDR se exporta la señal PQ/HLG tal cual (transfer 0): la conversión a
    // SDR es solo para la pantalla.
    dibujo->setDisplayTransfer(ajustes.hdr ? 0 : ajustes.transfer);
    dibujo->setWideDisplay(ajustes.wide);
    dibujo->setMotionBlur(TimeUs(0.5e6 / ajustes.fps), 16);   // 180°, calidad de entrega
    dibujo->setBackground(fondo[0], fondo[1], fondo[2], fondo[3]);
    // Las precomposiciones: las suyas (foto al empezar) y con dibujantes
    // PROPIOS — el hilo de la cola no puede tocar los del visor ✓.
    dibujo->setNested([this](SourceId s) { return lineasComp.count(s) > 0; },
                      [this](SourceId s, TimeUs t, uint32_t w, uint32_t h, SourceFrame* f) {
                          return dibujarComp(s, t, w, h, f, 0);
                      });
    if (!lectora.create(ctx, ajustes.width, ajustes.height, ajustes.wide)) {
        motivo = "gpuMemoria";      // el motor lo traduce
        return false;
    }
    // El codificador: el motor lo abre aquí (en su hilo) y la cola solo
    // bombea fotogramas ✓ (el codificador y el audio ya trabajan en sus
    // propios hilos).
    std::string error;
    if (!exportador.begin(ajustes, lineaAudio ? lineaAudio : linea,
                          [this](SourceId id) {
                              auto it = rutas.find(id);
                              return it == rutas.end() ? std::string() : it->second;
                          },
                          &error)) {
        motivo = error;
        return false;
    }
    siguiente_ = 0;
    arranque_ = std::chrono::steady_clock::now();
    return true;
}

void ExportRun::bompear() {
    const int64_t total = exportador.totalFrames();
    auto ultimoAviso = std::chrono::steady_clock::now();
    for (;;) {
        if (cancelar && cancelar->load()) { ok = false; motivo = "cancelada"; break; }
        if (exportador.failed()) { ok = false; break; }
        if (siguiente_ >= total) { ok = true; break; }
        // El búfer del codificador: si el codificador va atrasado, acquire()
        // espera (contrapresión) — FUERA del relevo, para no quitarle la GPU
        // al visor mientras se espera ✓.
        std::vector<uint8_t>* buf = exportador.acquire();
        if (!buf) { ok = false; break; }
        const TimeUs at = exportador.frameTime(siguiente_);
        if (!dibujarFotograma(at, buf)) {
            ok = false;
            motivo = "gpu";
            fotograma = siguiente_;
            break;
        }
        exportador.submit(buf);
        ++siguiente_;
        // El progreso, en tandas (cada 120 ms ✓ como antes).
        const auto ahora = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(ahora - ultimoAviso).count() >= 120 ||
            siguiente_ >= total) {
            ultimoAviso = ahora;
            const double segs = std::max(1e-3, segundos());
            const int64_t hechos = exportador.encodedFrames();
            const double ratio = double(hechos) / segs;
            if (progreso)
                progreso(hechos, total, ratio, ratio > 0 ? double(total - hechos) / ratio : -1.0,
                         exportador.bytesWritten());
        }
    }
    cerrar();
}

bool ExportRun::dibujarFotograma(TimeUs at, std::vector<uint8_t>* buf) {
    if (!dibujo || !linea) return false;
    bool leido = false;
    {
        // El RELEVO con el visor: un fotograma entero (dibujar, esperar la GPU
        // y leer) para que los dos no se pisen la GPU a la vez. El visor tiene
        // preferencia ✓.
        if (relevo) relevo->lockExport();
        struct Suelta {
            GpuGate* g;
            ~Suelta() { if (g) g->unlockExport(); }
        } suelta{relevo};
        const uint64_t v = dibujo->render(*linea, at);
        // La exportación lee el lienzo YA TRADUCIDO A PANTALLA (el pasado de
        // display): así el archivo sale en sRGB, como siempre. A 10 bits se
        // lee el destino de display de 16 bits, no el lienzo flotante (esa
        // copia se cuelga en MoltenVK).
        leido = v && dibujo->wait(v) &&
                (ajustes.wide ? lectora.read16(dibujo->target(), reinterpret_cast<uint16_t*>(buf->data()))
                               : lectora.read(dibujo->target(), buf->data()));
    }
    if (leido) dibujo->prefetch(*linea, at, true);   // los hilos de lectura van por delante
    return leido;
}

// Una precomposición, dibujada por el trabajo: SU dibujante (el del trabajo,
// no el del visor ✓) con la línea de tiempo que se fotografió al empezar.
bool ExportRun::dibujarComp(SourceId id, TimeUs t, uint32_t w, uint32_t h, SourceFrame* out, int depth) {
    if (depth > 4) return false;                          // anidamiento absurdo o ciclo
    auto it = lineasComp.find(id);
    if (it == lineasComp.end() || !it->second) return false;
    auto& ranuras = dibujantesComp[id];
    auto& r = ranuras[{w, h}];
    if (!r) {
        r = std::make_unique<DesktopRenderer>();
        if (!r->initShared(*ctx_, assets_, w, h, *dibujo)) { r.reset(); return false; }
        r->setNested([this](SourceId s) { return lineasComp.count(s) > 0; },
                     [this, depth](SourceId s, TimeUs lt, uint32_t ww, uint32_t hh, SourceFrame* f) {
                         return dibujarComp(s, lt, ww, hh, f, depth + 1);
                     });
    }
    const uint64_t v = r->render(*it->second, t);
    if (!v || !r->wait(v)) return false;
    GpuImage& img = r->target();
    VkCommandBuffer cmd = ctx_->beginOneShot();
    img.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ctx_->endOneShot(cmd);
    *out = SourceFrame{};
    out->view = img.view;
    out->srcW = w;
    out->srcH = h;
    return true;
}

// El cierre del trabajo: los codificadores (que renombran el archivo
// temporal al definitivo ✓) y el dibujo (que es suyo ✓).
void ExportRun::cerrar() {
    if (cerrado_) return;
    cerrado_ = true;
    std::string error;
    if (ok) {
        ok = exportador.finish(&error);   // espera al codificador y al audio y cierra el archivo
        if (!ok) motivo = error;
    } else {
        if (exportador.failed()) {
            exportador.finish(&error);
            if (motivo.empty()) motivo = error;
        } else {
            exportador.cancel();   // borra el archivo a medias ✓
        }
    }
}

// El dibujo del trabajo se tira al destruirlo (lo recoge el motor, en su
// hilo ✓): hasta entonces sigue vivo, para que se pueda mirar cómo acabó
// (el contador de fotogramas de su tubería, por ejemplo ✓).
ExportRun::~ExportRun() {
    lectora.destroy();
    if (dibujo) { dibujo->shutdown(); dibujo.reset(); }
    for (auto& [id, ranuras] : dibujantesComp)
        for (auto& [tamano, r] : ranuras)
            if (r) r->shutdown();
    dibujantesComp.clear();
}

void ExportRun::cancelarTrabajo() {
    ok = false;
    if (motivo.empty()) motivo = "cancelada";
    cerrar();
}

double ExportRun::segundos() const {
    return double(std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - arranque_).count()) / 1000.0;
}

// ── la cola ────────────────────────────────────────────────────────────

void ExportQueue::add(Job j) {
    {
        std::lock_guard lk(mutex_);
        if (parar_) return;
        pendientes_.push_back(std::move(j));
        // El hilo se arranca la primera vez (y se queda hasta join()).
        if (!hilo_.joinable())
            hilo_ = std::thread([this] { threadLoop(); });
    }
    cv_.notify_all();
}

void ExportQueue::cancelActive() {
    std::lock_guard lk(mutex_);
    if (activo_) activo_->store(true);
}

void ExportQueue::cancelPending() {
    std::deque<Job> retirados;
    {
        std::lock_guard lk(mutex_);
        while (!pendientes_.empty()) {
            retirados.push_back(std::move(pendientes_.front()));
            pendientes_.pop_front();
        }
    }
    // Su aviso de fin llega igualmente, como cancelados ✓ (fuera del candado:
    // el aviso puede encolar el siguiente trabajo).
    for (auto& j : retirados)
        if (j.acabar) j.acabar(false);
}

void ExportQueue::join() {
    std::thread hilo;
    {
        std::lock_guard lk(mutex_);
        parar_ = true;
        if (activo_) activo_->store(true);   // el que está bombeando se aborta
        hilo = std::move(hilo_);
    }
    cv_.notify_all();
    if (hilo.joinable()) hilo.join();
    // Los trabajos que quedaban en la cola se retiran con su aviso de fin.
    cancelPending();
}

bool ExportQueue::busy() const {
    std::lock_guard lk(mutex_);
    return hayTrabajo_ || !pendientes_.empty();
}

void ExportQueue::threadLoop() {
    for (;;) {
        Job j;
        bool corrio = true;
        {
            std::unique_lock lk(mutex_);
            cv_.wait(lk, [this] { return parar_ || !pendientes_.empty(); });
            if (parar_) return;                       // la cola se cierra: lo que queda se retira fuera
            if (pendientes_.empty()) continue;
            j = std::move(pendientes_.front());
            pendientes_.pop_front();
            activo_ = j.cancelar;
            hayTrabajo_ = true;
        }
        if (j.cancelar && j.cancelar->load()) {
            // Cancelado antes de arrancar: no se bombea, pero el aviso de fin
            // llega igualmente ✓.
            corrio = false;
        } else if (j.bompear) {
            j.bompear();
        }
        {
            std::lock_guard lk(mutex_);
            activo_.reset();
            hayTrabajo_ = false;
        }
        // El aviso de fin, FUERA del candado: el dueño puede encolar el
        // siguiente trabajo desde aquí ✓.
        if (j.acabar) j.acabar(corrio);
        cv_.notify_all();
    }
}

} // namespace dcore::desktop
