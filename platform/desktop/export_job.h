// ESCRITORIO: la COLA DE EXPORTACIÓN (fase A2 del plan).
//
// Antes la exportación vivía en el bucle del motor: mientras exportaba, el
// motor no dibujaba (`if (exporter_) { exportStep(); return; }`) y la app se
// quedaba exporting: no se podía seguir editando ni ver el proyecto.
//
// Ahora la exportación es un TRABAJO de la cola. El motor lo PREPARA en su
// hilo —que es el único que puede leer el proyecto— y la cola lo BOMBEA en el
// suyo (dibujar, esperar la GPU, leer el fotograma y entregarlo al
// codificador). Mientras tanto el motor sigue editando y dibujando el visor.
//
// LOS DOS HILOS DIBUJAN EN LA MISMA GPU, así que se reparten el trabajo:
//   · el RELEVO (GpuGate): cada uno hace su fotograma ENTERO bajo el cerrojo
//     (dibujar + esperar + leer). El visor tiene preferencia, para que la
//     interfaz siga viva mientras se exporta;
//   · el CERROJO DEL ENVÍO (VulkanContext::submitLock): las llamadas de
//     Vulkan externo-sincronizadas (el pool de comandos y vkQueueSubmit) las
//     serializa el propio contexto, para que nunca haya dos hilos en la cola.
//
// La cola NO sabe de proyectos ni de Vulkan: es un planificador de trabajos
// (uno detrás de otro, con su cancelación y su aviso de fin). El motor es el
// que sabe qué es un trabajo.
#pragma once
#include "desktop_renderer.h"
#include "exporter.h"
#include "../../core/timeline/timeline.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace dcore::desktop {

// EL RELEVO DE DIBUJO: el hilo del motor (el visor) y el de la cola de
// exportación comparten el device de Vulkan. Cada uno hace su fotograma
// entero bajo este cerrojo —dibujar, esperar la GPU y leer— para que no se
// pisen.
//
// EL VISOR TIENE PREFERENCIA: el trabajo de exportación, antes de ponerse con
// su siguiente fotograma, da tiempo a que el visor saque el suyo (la interfaz
// no se congela mientras se exporta ✓). La espera tiene tope: si el visor
// dejó de pedir turno, la exportación sigue (no se queda esperando).
class GpuGate {
public:
    // El visor pide turno y toma el relevo. Es recursivo: una exportación
    // dibuja las precomposiciones DENTRO de su fotograma, con el relevo ya
    // tomado.
    void lockVisor() {
        elVisorQuiere_.store(true, std::memory_order_release);
        mutex_.lock();
    }
    void unlockVisor() {
        mutex_.unlock();
        elVisorQuiere_.store(false, std::memory_order_release);
    }
    // La exportación: cede el paso al visor y toma el relevo.
    void lockExport() {
        for (int espera = 0; espera < kTopeAlVisor && elVisorQuiere_.load(std::memory_order_acquire); ++espera)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        mutex_.lock();
    }
    void unlockExport() { mutex_.unlock(); }

private:
    static constexpr int kTopeAlVisor = 20;   // 20 ms como máximo de espera
    std::recursive_mutex mutex_;
    std::atomic_bool elVisorQuiere_{false};
};

// UNA EXPORTACIÓN EN MARCHA: el dibujo que se bombea, su codificador y sus
// lecturas. La prepara el motor (en su hilo) y la bombea la cola (en el suyo).
// Nada de esto lo toca el motor mientras corre: es del trabajo ✓ (así el
// motor puede seguir editando el proyecto sin pisarlo).
struct ExportRun {
    // ── lo que el motor deja preparado ──────────────────────────────────
    ExportSettings ajustes;                          // el destino, el tamaño, la calidad…
    std::shared_ptr<const Timeline> linea;           // el proyecto entero, foto al empezar
    // La línea de tiempo del SONIDO: el proyecto con las precomposiciones
    // sustituidas por sus clips (el mezclador no sabe de precomposiciones ✓).
    std::shared_ptr<const Timeline> lineaAudio;
    std::map<SourceId, std::string> rutas;           // los archivos de las fuentes (el audio los abre)
    // Las precomposiciones: foto de sus líneas de tiempo y DIBUJANTES PROPIOS
    // (el hilo de la cola no puede tocar los del visor).
    std::map<SourceId, std::shared_ptr<const Timeline>> lineasComp;
    std::map<SourceId, std::map<std::pair<uint32_t, uint32_t>, std::unique_ptr<DesktopRenderer>>> dibujantesComp;
    float fondo[4] = {0.f, 0.f, 0.f, 0.f};            // el color de fondo del lienzo
    GpuGate* relevo = nullptr;                       // el relevo con el visor
    std::shared_ptr<std::atomic_bool> cancelar;      // el motor lo activa al pedir la cancelación
    // El progreso, en tandas (cada 120 ms ✓ como antes). Lo llama el hilo de
    // la cola.
    std::function<void(int64_t hecho, int64_t total, double fps, double eta, int64_t bytes)> progreso;

    // ── el trabajo en marcha ────────────────────────────────────────────
    Exporter exportador;
    std::unique_ptr<DesktopRenderer> dibujo;
    FrameReadback lectora;

    // ── el resultado (lo escribe el hilo de la cola) ────────────────────
    bool ok = false;
    std::string motivo;      // por qué no terminó bien ("cancelada", "gpu"…)
    int64_t fotograma = -1;  // el fotograma que falló (cuando el motivo es "gpu")

    // El destructor cierra el dibujo (el dibujante, sus precomposiciones y la
    // lectora). Lo recoge el motor, en su hilo ✓ (donde el contexto de
    // Vulkan sigue vivo ✓).
    ~ExportRun();

    // Prepara el dibujo de la exportación: SU dibujante (el tamaño del
    // destino ✓, las mismas imágenes en la GPU ✓) y SU codificador. Lo llama
    // el motor, en su hilo, una sola vez.
    bool preparar(VulkanContext& ctx, const std::string& assetsDir, DesktopRenderer& visor,
                  const std::map<SourceId, std::string>& videosOriginales);
    // El bombeo: dibuja y entrega los fotogramas hasta el final (o hasta que
    // lo cancelen) y cierra el trabajo. En el hilo de la cola.
    void bompear();
    // Cierra el trabajo si no llegó a bompearse (cancelado antes de empezar).
    void cancelarTrabajo();
    // Los segundos que tardó (los cuenta desde el preparo).
    double segundos() const;

private:
    bool dibujarFotograma(TimeUs at, std::vector<uint8_t>* buf);
    bool dibujarComp(SourceId id, TimeUs t, uint32_t w, uint32_t h, SourceFrame* out, int depth);
    void cerrar();

    VulkanContext* ctx_ = nullptr;
    std::string assets_;
    int64_t siguiente_ = 0;                        // el próximo fotograma
    std::chrono::steady_clock::time_point arranque_;
    bool cerrado_ = false;
};

// LA COLA: ejecuta los trabajos uno detrás de otro, en SU hilo. El motor
// encola el trabajo ya preparado y recibe el aviso de fin.
class ExportQueue {
public:
    // Un trabajo: `bombear` lo ejecuta entero (en el hilo de la cola) y
    // `acabar` avisa de que terminó (también en el hilo de la cola). El
    // trabajo deja su resultado donde quiera (el motor lo lee al recibir el
    // aviso ✓).
    struct Job {
        std::string objetivo;                                        // el archivo (para el registro)
        std::shared_ptr<std::atomic_bool> cancelar;                  // el motor lo activa
        std::function<void()> bompear;
        // El aviso de fin: UNA vez por trabajo. `corrio` dice si llegó a
        // bompearse (false = cancelado antes de empezar ✓).
        std::function<void(bool corrio)> acabar;
    };

    ExportQueue() = default;
    ~ExportQueue() { join(); }
    ExportQueue(const ExportQueue&) = delete;
    ExportQueue& operator=(const ExportQueue&) = delete;

    // Encola un trabajo. Si la cola está en marcha, el trabajo espera su turno.
    void add(Job j);
    // Pide el aborto del trabajo EN MARCHA (el que está bombeando).
    void cancelActive();
    // Retira los trabajos de la cola sin llegar a correr (su aviso de fin
    // llega igualmente, como cancelados).
    void cancelPending();
    // Cierra la cola: cancela lo que quede y ESPERA a que el hilo termine (lo
    // llama el motor al apagarse, para que el hilo no se quede con el motor
    // debajo).
    void join();
    // ¿Hay algún trabajo en marcha o en cola?
    bool busy() const;

private:
    void threadLoop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> pendientes_;
    std::shared_ptr<std::atomic_bool> activo_;   // el trabajo en marcha (para cancelarlo)
    bool hayTrabajo_ = false;                   // hay uno bombeándose
    bool parar_ = false;
    std::thread hilo_;
};

} // namespace dcore::desktop
