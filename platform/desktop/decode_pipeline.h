// ESCRITORIO: tubería de decodificación de video. Lo que en el móvil no cabe
// (memoria y núcleos) aquí se aprovecha:
//
//  · CACHÉ DE FOTOGRAMAS en RAM, compartida por todas las fuentes, con tope
//    de memoria y expulsión del menos usado. Todo lo que se decodifica se
//    guarda, también los fotogramas intermedios que hay que atravesar desde
//    el fotograma clave: en videos con pocos fotogramas clave (los de IA
//    suelen tener UNO solo), el primer salto paga y los siguientes son gratis.
//
//  · VARIOS LECTORES por fuente: dos clips del mismo archivo en puntos
//    distintos (un corte, una transición, una capa) ya no se pelean por un
//    único decodificador saltando de un sitio a otro. Para cada pedido se usa
//    el lector que menos tiene que avanzar.
//
//  · HILOS DE PRECARGA: mientras el motor dibuja, otros núcleos decodifican lo
//    que se va a necesitar (los próximos segundos al reproducir, el principio
//    del clip siguiente antes del corte, alrededor del cabezal en pausa).
//
// El hilo de dibujo pide con cached() (no bloquea) y, si no está, con
// decode() (bloquea, pero deja en la caché todo lo decodificado).
#pragma once
#include "video_source.h"
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <list>
#include <unordered_map>
#include <vector>

namespace dcore::desktop {

using SourceKey = uint32_t;

// Un fotograma decodificado, copiado a memoria propia (planos sin relleno).
struct DecodedFrame {
    VideoFrame::Layout layout = VideoFrame::Layout::Rgba;
    uint32_t width = 0, height = 0;
    int colorMatrix = 709;
    bool fullRange = false;
    std::vector<uint8_t> plane0, plane1;   // RGBA (w*4 por fila), o Y (w) + UV (w por fila, h/2 filas)
    TimeUs startUs = 0, endUs = 0;         // intervalo [inicio, fin) en µs de la fuente
    size_t bytes() const { return plane0.size() + plane1.size() + sizeof(*this); }
    VideoFrame view() const;               // vista para subir a la GPU
};
using FrameRef = std::shared_ptr<const DecodedFrame>;

// Tramo de fuente que conviene tener decodificado, en orden de prioridad.
struct DecodeWant { SourceKey src = 0; TimeUs fromUs = 0, toUs = 0; };

struct PipelineStats {
    uint64_t hits = 0, misses = 0;          // pedidos del hilo de dibujo
    uint64_t decoded = 0, seeks = 0;        // de todos los lectores
    uint64_t prefetched = 0;                // fotogramas que dejaron listos los hilos de precarga
    uint64_t evicted = 0;
    size_t bytes = 0, budget = 0, frames = 0;
    int readers = 0, threads = 0;
};

class DecodePipeline {
public:
    // budgetBytes: tope de la caché. threads: hilos de precarga (0 = ninguno).
    DecodePipeline(size_t budgetBytes, unsigned threads);
    ~DecodePipeline();
    DecodePipeline(const DecodePipeline&) = delete;
    DecodePipeline& operator=(const DecodePipeline&) = delete;

    // Tope y hilos razonables para esta máquina (1/8 de la RAM, entre 512 MB y 6 GB;
    // un tercio de los núcleos, entre 2 y 4 hilos).
    static size_t defaultBudget();
    static unsigned defaultThreads();

    // Caché ELÁSTICA: el tope crece (hasta `ceiling`) cuando la caché se llena
    // y a la máquina le sobra memoria, y encoge cuando escasea. Sin llamar a
    // esto el tope es fijo.
    void setElastic(size_t ceiling);
    // Un cuarto de la RAM, con 8 GB como máximo y nunca menos que el tope base.
    static size_t defaultCeiling();
    // La política, pura: el tope siguiente. `reserve` es lo que hay que dejar libre.
    static size_t adaptBudget(size_t current, size_t ceiling, size_t used, uint64_t available, uint64_t reserve);

    // Abre el primer lector de la fuente (los demás se abren al hacer falta).
    bool addSource(SourceKey key, const std::string& path, bool hardware, bool yuv, std::string* error);
    // Cambia el archivo de una fuente YA abierta (proxy ⇄ original): cierra
    // sus lectores, tira su caché (los fotogramas eran de otro archivo y
    // pueden tener otra resolución) y reabre con la ruta nueva. La
    // información de la fuente (tamaño, fps, duración) se actualiza con la
    // del archivo nuevo — de ahí que la caché no pueda sobrevivir al cambio.
    bool rebindSource(SourceKey key, const std::string& path, std::string* error);
    // La fuente se decodifica en 16 bits por canal (RGBA64LE): una fuente de
    // 10 bits no se recorta a 8 por el camino (el espacio de trabajo con
    // margen necesita la precisión).
    void setWideOutput(bool on) { wide_ = on; }
    const VideoInfo* info(SourceKey key) const;

    FrameRef cached(SourceKey key, TimeUs pts);     // no bloquea; nullptr si no está
    FrameRef decode(SourceKey key, TimeUs pts);     // bloquea; deja en la caché todo lo decodificado
    // El fotograma en caché más cercano a pts (a lo sumo maxDistUs). No bloquea.
    // Para arrastrar el cabezal sin esperar a decodificar desde el fotograma clave.
    FrameRef nearestCached(SourceKey key, TimeUs pts, TimeUs maxDistUs);
    // El fotograma clave anterior a pts (decodifica UNO). Bloquea poco.
    FrameRef decodeKeyframe(SourceKey key, TimeUs pts);

    // Sustituye la lista de precarga. Si es igual a la vigente, no hace nada.
    void schedule(std::vector<DecodeWant> wants);

    PipelineStats stats() const;
    void stop();                                     // detiene los hilos (idempotente)

private:
    struct Reader {
        VideoSource vs;
        bool busy = false;
        uint64_t lastUse = 0;
    };
    struct Source {
        std::string path;
        bool hardware = true, yuv = true;
        VideoInfo info;
        std::vector<std::unique_ptr<Reader>> readers;
        std::unique_ptr<Reader> scrub;               // lector aparte, por software y sin demora, para el arrastre
        std::map<TimeUs, FrameRef> frames;           // por inicio del fotograma
        TimeUs frameDurUs = 33'333;
        TimeUs firstStartUs = INT64_MAX;             // inicio del primer fotograma, cuando se conoce
        SourceKey key = 0;
    };
    // Una entrada de la caché de fotogramas. El orden de uso se mantiene en una
    // lista (lruList_): con el mapa solo, expulsar exigía ORDENARLO ENTERO
    // en cada fotograma decodificado (O(n log n) por fotograma, con la caché
    // llena). Con la lista, expulsar es O(1) por entrada.
    struct Entry {
        SourceKey src;
        TimeUs start;
        uint64_t lastUse;
        size_t bytes;
        // Posición en la lista de uso: el nodo más reciente está al frente.
        std::list<uint64_t>::iterator pos;
    };

    Reader* acquire(Source& s, TimeUs pts, bool wait, std::unique_lock<std::mutex>& lk);
    void release(Reader* r);
    FrameRef lookup(Source& s, TimeUs pts);          // con mtx_ tomado; marca el uso
    void store(SourceKey key, Source& s, const VideoFrame& f, TimeUs start, TimeUs end, bool prefetch);
    FrameRef decodeWith(SourceKey key, TimeUs pts, bool wait, bool prefetch);
    void evictIfNeeded();                            // con mtx_ tomado
    // Tira los fotogramas en caché de una fuente y su contabilidad (mtx_ tomado).
    void purgeSourceLocked(SourceKey key, Source& s);
    void workerLoop();

    static constexpr int kMaxReaders = 4;

    mutable std::mutex mtx_;
    std::condition_variable readerFree_, work_;
    // Los Source se guardan por shared_ptr: al decodificar se suelta el mutex
    // y unaFUENTE puede ser sustituida por otra (addSource) mientras el
    // fotograma se decodifica; con unique_ptr el Source se destruía y el
    // decodificador quedaba apuntando a memoria liberada.
    std::unordered_map<SourceKey, std::shared_ptr<Source>> sources_;
    // La información de cada fuente vive aparte, en un std::map: sus nodos no
    // se invalidan al insertar, así que el puntero que devuelve info() sigue
    // siendo válido aunque la fuente se sustituya.
    std::map<SourceKey, VideoInfo> infos_;
    std::unordered_map<uint64_t, Entry> lru_;        // (fuente, inicio) → uso
    // Orden de uso: el frente es lo último usado. Se actualiza al leer un
    // fotograma (moveToFront) y permite expulsar los menos usados sin ordenar.
    std::list<uint64_t> lruList_;
    size_t bytes_ = 0, budget_;
    size_t ceiling_ = 0;                             // 0 = tope fijo
    std::chrono::steady_clock::time_point nextAdapt_{};
    bool wide_ = false;          // la fuente en 16 bits por canal
    uint64_t clock_ = 0;
    std::deque<DecodeWant> queue_;
    std::vector<DecodeWant> scheduled_;
    PipelineStats stats_;
    std::vector<std::thread> threads_;
    bool stopping_ = false;
    int foregroundWaiting_ = 0;
    uint64_t generation_ = 0;
};

} // namespace dcore::desktop
