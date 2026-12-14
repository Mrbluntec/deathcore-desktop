#include "decode_pipeline.h"
#include <algorithm>
#include <iterator>
#include <chrono>
#include <cstring>

#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace dcore::desktop {

namespace {
// Avance hacia delante que un lector hace más barato que saltar (igual que
// VideoSource: un grupo de imágenes típico dura entre medio y dos segundos).
constexpr TimeUs kSequentialUs = 1'500'000;
constexpr size_t kMB = 1024 * 1024;
constexpr size_t kBudgetStep = 256 * kMB;
constexpr size_t kBudgetFloor = 256 * kMB;

uint64_t physicalMemory() {
    uint64_t mem = 0;
#if defined(__APPLE__)
    size_t len = sizeof(mem);
    if (sysctlbyname("hw.memsize", &mem, &len, nullptr, 0) != 0) mem = 0;
#elif defined(_WIN32)
    MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) mem = ms.ullTotalPhys;
#else
    mem = uint64_t(sysconf(_SC_PHYS_PAGES)) * uint64_t(sysconf(_SC_PAGE_SIZE));
#endif
    return mem ? mem : uint64_t(8) * 1024 * kMB;
}

// La memoria que el sistema puede dar ahora sin paginar; 0 = no se sabe.
uint64_t availableMemory() {
#if defined(__APPLE__)
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const mach_port_t host = mach_host_self();
    const kern_return_t ok = host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &count);
    mach_port_deallocate(mach_task_self(), host);
    if (ok != KERN_SUCCESS) return 0;
    return (uint64_t(vm.free_count) + vm.inactive_count + vm.purgeable_count) * uint64_t(vm_page_size);
#elif defined(_WIN32)
    MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms);
    return GlobalMemoryStatusEx(&ms) ? ms.ullAvailPhys : 0;
#else
    return uint64_t(sysconf(_SC_AVPHYS_PAGES)) * uint64_t(sysconf(_SC_PAGE_SIZE));
#endif
}

uint64_t entryKey(SourceKey s, TimeUs start) { return (uint64_t(s) << 44) ^ uint64_t(start); }
} // namespace

VideoFrame DecodedFrame::view() const {
    VideoFrame v;
    v.layout = layout;
    v.colorMatrix = colorMatrix;
    v.fullRange = fullRange;
    v.plane0 = plane0.data();
    if (layout == VideoFrame::Layout::Nv12) {
        v.stride0 = int(width);
        v.plane1 = plane1.data();
        v.stride1 = int(width);
    } else {
        v.stride0 = int(width) * 4;
    }
    return v;
}

size_t DecodePipeline::defaultBudget() {
    return size_t(std::clamp<uint64_t>(physicalMemory() / 8, 512 * kMB, uint64_t(6) * 1024 * kMB));
}

size_t DecodePipeline::defaultCeiling() {
    const uint64_t third = std::min<uint64_t>(physicalMemory() / 3, uint64_t(12) * 1024 * kMB);
    return std::max(defaultBudget(), size_t(third));
}

void DecodePipeline::setElastic(size_t ceiling) {
    std::lock_guard lk(mtx_);
    ceiling_ = ceiling;
}

size_t DecodePipeline::adaptBudget(size_t current, size_t ceiling, size_t used, uint64_t available, uint64_t reserve) {
    if (available == 0) return current;                       // sin medida no se toca
    if (available < reserve) {                                // escasea: devolver memoria
        const size_t lower = current > kBudgetStep ? current - kBudgetStep : 0;
        return std::max(lower, std::min(current, kBudgetFloor));
    }
    // Crece solo si la caché está llena y sobra el doble de la reserva.
    if (used >= current && current < ceiling && available > 2 * reserve + kBudgetStep)
        return std::min(current + kBudgetStep, ceiling);
    return current;
}

unsigned DecodePipeline::defaultThreads() {
    const unsigned hc = std::max(1u, std::thread::hardware_concurrency());
    return std::clamp(hc / 3, 2u, 4u);
}

DecodePipeline::DecodePipeline(size_t budgetBytes, unsigned threads) : budget_(budgetBytes) {
    stats_.budget = budgetBytes;
    stats_.threads = int(threads);
    for (unsigned i = 0; i < threads; ++i) threads_.emplace_back([this] { workerLoop(); });
}

DecodePipeline::~DecodePipeline() {
    stop();
    std::lock_guard lk(mtx_);
    sources_.clear();          // cierra todos los lectores
}

void DecodePipeline::stop() {
    {
        std::lock_guard lk(mtx_);
        if (stopping_ && threads_.empty()) return;
        stopping_ = true;
        queue_.clear();
    }
    work_.notify_all();
    readerFree_.notify_all();
    for (auto& t : threads_) if (t.joinable()) t.join();
    threads_.clear();
}

bool DecodePipeline::addSource(SourceKey key, const std::string& path, bool hardware, bool yuv, std::string* error) {
    auto s = std::make_shared<Source>();
    s->path = path; s->hardware = hardware; s->yuv = yuv; s->key = key;
    auto r = std::make_unique<Reader>();
    if (!r->vs.open(path, hardware, error)) return false;
    r->vs.setYuvOutput(yuv);
    r->vs.setWideOutput(wide_);
    s->info = r->vs.info();
    if (s->info.fps > 0) s->frameDurUs = TimeUs(1e6 / s->info.fps);
    s->readers.push_back(std::move(r));
    std::lock_guard lk(mtx_);
    auto old = sources_.find(key);
    if (old != sources_.end()) {
        // La fuente sustituida liberaba sus lectores, pero el contador de
        // estadísticas solo suma: informaba de más para siempre.
        stats_.readers -= int(old->second->readers.size() + (old->second->scrub ? 1 : 0));
        // Y sus fotogramas seguían contabilizados en la caché: la fuente
        // sustituida se iba con ellos, pero bytes_ no bajaba y la lista de
        // uso guardaba entradas de fotogramas que ya no existían.
        purgeSourceLocked(key, *old->second);
    }
    sources_[key] = std::move(s);
    infos_[key] = sources_[key]->info;
    ++stats_.readers;
    return true;
}

// Tira los fotogramas en caché de una fuente y su contabilidad (mtx_ tomado).
// Sus fotogramas son del archivo viejo: con otro archivo pueden tener otra
// resolución, así que no sirven ni como dato ni como memoria.
void DecodePipeline::purgeSourceLocked(SourceKey key, Source& s) {
    for (auto e = lruList_.begin(); e != lruList_.end();) {
        auto lit = lru_.find(*e);
        if (lit != lru_.end() && lit->second.src == key) {
            bytes_ -= std::min(bytes_, lit->second.bytes);
            lru_.erase(lit);
            e = lruList_.erase(e);
        } else ++e;
    }
    s.frames.clear();
    s.firstStartUs = INT64_MAX;
}

// Cambia el archivo de una fuente ya abierta (proxy ⇄ original). Es
// TRANSACCIONAL: el lector nuevo se abre antes de tirar el viejo, así un
// archivo inválido deja la fuente como estaba.
bool DecodePipeline::rebindSource(SourceKey key, const std::string& path, std::string* error) {
    std::lock_guard lk(mtx_);
    auto it = sources_.find(key);
    if (it == sources_.end()) { if (error) *error = "la fuente no está abierta"; return false; }
    const std::shared_ptr<Source>& s = it->second;
    if (s->path == path) return true;

    // 1. Abrir el lector nuevo antes de tocar nada.
    auto nr = std::make_unique<Reader>();
    std::string err;
    if (!nr->vs.open(path, s->hardware, &err)) { if (error) *error = err; return false; }
    nr->vs.setYuvOutput(s->yuv);
    nr->vs.setWideOutput(wide_);

    // 2. Cerrar los lectores viejos.
    const int open = int(s->readers.size()) + (s->scrub ? 1 : 0);
    s->readers.clear();
    s->scrub.reset();
    if (open > 0) stats_.readers = std::max(0, stats_.readers - open);

    // 3. Tirar la caché de esta fuente (los fotogramas eran del otro archivo).
    purgeSourceLocked(key, *s);

    // 4. Instalar el lector nuevo y actualizar lo que la fuente declara.
    s->info = nr->vs.info();
    if (s->info.fps > 0) s->frameDurUs = TimeUs(1e6 / s->info.fps);
    s->readers.push_back(std::move(nr));
    ++stats_.readers;
    s->path = path;
    infos_[key] = s->info;
    return true;
}

const VideoInfo* DecodePipeline::info(SourceKey key) const {
    std::lock_guard lk(mtx_);
    auto it = infos_.find(key);
    return it == infos_.end() ? nullptr : &it->second;   // el nodo de un std::map no se invalida al insertar
}

// ── caché ─────────────────────────────────────────────────────────────
FrameRef DecodePipeline::lookup(Source& s, TimeUs pts) {
    if (s.frames.empty()) return nullptr;
    if (s.firstStartUs != INT64_MAX && pts < s.firstStartUs) pts = s.firstStartUs;   // antes del primero = el primero
    auto it = s.frames.upper_bound(pts);
    if (it == s.frames.begin()) return nullptr;
    --it;
    const FrameRef& f = it->second;
    if (pts >= f->endUs) return nullptr;
    // Marcarlo como el más usado: moverlo al frente de la lista es O(1) y
    // permite expulsar por orden de uso sin ordenar el mapa entero.
    if (auto e = lru_.find(entryKey(s.key, f->startUs)); e != lru_.end()) {
        e->second.lastUse = ++clock_;
        lruList_.splice(lruList_.begin(), lruList_, e->second.pos);
    }
    return f;
}

FrameRef DecodePipeline::cached(SourceKey key, TimeUs pts) {
    std::lock_guard lk(mtx_);
    auto it = sources_.find(key);
    if (it == sources_.end()) return nullptr;
    FrameRef f = lookup(*it->second, pts);
    if (f) ++stats_.hits;
    return f;
}

FrameRef DecodePipeline::nearestCached(SourceKey key, TimeUs pts, TimeUs maxDistUs) {
    std::lock_guard lk(mtx_);
    auto it = sources_.find(key);
    if (it == sources_.end() || it->second->frames.empty()) return nullptr;
    const auto& fr = it->second->frames;
    FrameRef best;
    TimeUs bestD = maxDistUs + 1;
    auto hi = fr.lower_bound(pts);
    if (hi != fr.end() && hi->first - pts < bestD) { bestD = hi->first - pts; best = hi->second; }
    if (hi != fr.begin()) {
        const auto lo = std::prev(hi);
        const TimeUs d = pts < lo->second->endUs ? 0 : pts - lo->second->endUs;
        if (d < bestD) { bestD = d; best = lo->second; }
    }
    return bestD <= maxDistUs ? best : nullptr;
}

void DecodePipeline::store(SourceKey key, Source& s, const VideoFrame& v, TimeUs start, TimeUs end, bool prefetch) {
    {   // ¿ya está? (otro lector pudo llegar antes)
        std::lock_guard lk(mtx_);
        if (s.frames.count(start)) return;
    }
    // La copia, fuera del cerrojo: es lo más pesado.
    auto f = std::make_shared<DecodedFrame>();
    f->layout = v.layout;
    f->width = s.info.width; f->height = s.info.height;
    f->colorMatrix = v.colorMatrix; f->fullRange = v.fullRange;
    f->startUs = start; f->endUs = end;
    const uint32_t w = f->width, h = f->height;
    // Copia fila a fila sin rellenar antes de ceros: son 12 MB por fotograma
    // en 4K que se sobrescribían enteros.
    const auto copyRows = [](std::vector<uint8_t>& dst, const uint8_t* src, size_t stride, size_t rowBytes, uint32_t rows) {
        dst.reserve(rowBytes * rows);
        for (uint32_t y = 0; y < rows; ++y) {
            const uint8_t* row = src + size_t(y) * stride;
            dst.insert(dst.end(), row, row + rowBytes);
        }
    };
    if (v.layout == VideoFrame::Layout::Nv12) {
        copyRows(f->plane0, v.plane0, v.stride0, w, h);
        copyRows(f->plane1, v.plane1, v.stride1, w, h / 2);
    } else {
        copyRows(f->plane0, v.plane0, v.stride0, size_t(w) * 4, h);
    }
    std::lock_guard lk(mtx_);
    if (!s.frames.emplace(start, f).second) return;
    const size_t b = f->bytes();
    const uint64_t ek = entryKey(key, start);
    lruList_.push_front(ek);   // lo recién guardado es el más usado
    lru_[ek] = Entry{key, start, ++clock_, b, lruList_.begin()};
    bytes_ += b;
    if (prefetch) ++stats_.prefetched;
    evictIfNeeded();
}

void DecodePipeline::evictIfNeeded() {
    if (ceiling_ != 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextAdapt_) {   // consultar al sistema, como mucho una vez por segundo
            nextAdapt_ = now + std::chrono::seconds(1);
            static const uint64_t reserve = physicalMemory() / 8;
            budget_ = adaptBudget(budget_, ceiling_, bytes_, availableMemory(), reserve);
            stats_.budget = budget_;
        }
    }
    if (bytes_ <= budget_) return;
    // Lo menos usado primero, hasta bajar al 85 % del tope.
    //
    // Antes: se copiaba el mapa entero a un vector y se ORDENABA (O(n log n))
    // en CADA fotograma decodificado. Con la caché llena (miles de
    // fotogramas) eso es un coste constante y grande por fotograma. Ahora la
    // lista de uso ya está ordenada: se recorre del final (lo menos usado)
    // al principio y se expulsan hasta bajar del objetivo: O(evictados).
    const size_t target = budget_ / 100 * 85;
    while (bytes_ > target && !lruList_.empty()) {
        const uint64_t k = lruList_.back();
        auto it = lru_.find(k);
        if (it == lru_.end()) { lruList_.pop_back(); continue; }
        Entry& e = it->second;
        // El recién guardado está al frente de la lista (es el más nuevo) y
        // no se puede expulsar: es el que se va a usar. Si lastUse == clock_ es
        // el único caso en que tocaría el frente, así que no se sigue.
        if (e.lastUse == clock_) break;
        auto sit = sources_.find(e.src);
        if (sit != sources_.end()) sit->second->frames.erase(e.start);
        bytes_ -= std::min(bytes_, e.bytes);
        ++stats_.evicted;
        lru_.erase(it);
        lruList_.pop_back();
    }
}

// ── lectores ──────────────────────────────────────────────────────────
DecodePipeline::Reader* DecodePipeline::acquire(Source& s, TimeUs pts, bool wait, std::unique_lock<std::mutex>& lk) {
    for (;;) {
        if (stopping_) return nullptr;
        // La precarga cede el paso al hilo de dibujo cuando éste espera.
        if (!wait && foregroundWaiting_ > 0) return nullptr;
        Reader* best = nullptr;
        TimeUs bestCost = INT64_MAX;
        for (auto& r : s.readers) {
            if (r->busy) continue;
            const TimeUs pos = r->vs.positionUs();
            const TimeUs cur = r->vs.currentStartUs();
            TimeUs cost;
            if (pos >= 0 && cur >= 0 && pts >= cur && pts < pos) cost = 0;                       // ya lo tiene
            else if (pos >= 0 && pos <= pts && pts - pos < kSequentialUs) cost = 1 + (pts - pos); // avanzar un poco
            else cost = INT64_MAX / 2 - TimeUs(std::min<uint64_t>(r->lastUse, INT64_MAX / 4));    // saltar: el más antiguo
            if (cost < bestCost) { bestCost = cost; best = r.get(); }
        }
        // Si habría que saltar y cabe otro lector, la PRECARGA abre uno nuevo:
        // así cada punto de la fuente (clip actual, clip siguiente) conserva el
        // suyo. El dibujo no: abrir un decodificador cuesta 100-150 ms y saltar
        // con uno libre suele costar menos; solo abre si no hay ninguno libre.
        const bool wouldSeek = !best || bestCost >= INT64_MAX / 4;
        if (wouldSeek && int(s.readers.size()) < kMaxReaders && (!wait || !best)) {
            s.readers.push_back(std::make_unique<Reader>());
            Reader* nr = s.readers.back().get();
            nr->busy = true;
            lk.unlock();
            const bool ok = nr->vs.open(s.path, s.hardware, nullptr);
            if (ok) nr->vs.setYuvOutput(s.yuv);
            if (ok) nr->vs.setWideOutput(wide_);
            lk.lock();
            if (ok) { ++stats_.readers; return nr; }
            s.readers.erase(std::find_if(s.readers.begin(), s.readers.end(), [nr](auto& p) { return p.get() == nr; }));
            readerFree_.notify_all();
            if (!best) { if (!wait) return nullptr; continue; }
        }
        if (best) { best->busy = true; return best; }
        if (!wait) return nullptr;
        ++foregroundWaiting_;
        readerFree_.wait(lk);
        --foregroundWaiting_;
    }
}

void DecodePipeline::release(Reader* r) {
    r->busy = false;
    r->lastUse = ++clock_;
    readerFree_.notify_all();
}

FrameRef DecodePipeline::decodeWith(SourceKey key, TimeUs pts, bool wait, bool prefetch) {
    std::unique_lock lk(mtx_);
    auto sit = sources_.find(key);
    if (sit == sources_.end()) return nullptr;
    // Se copia el shared_ptr: si otro hilo sustituye la fuente mientras este
    // fotograma se decodifica (con el mutex suelto), el Source sigue vivo
    // hasta que terminamos. Antes era un unique_ptr y quedaba colgando.
    std::shared_ptr<Source> sp = sit->second;
    Source& s = *sp;
    if (FrameRef f = lookup(s, pts)) return f;
    Reader* r = acquire(s, pts, wait, lk);
    if (!r) return nullptr;
    if (FrameRef f = lookup(s, pts)) { release(r); return f; }   // llegó otro mientras se esperaba
    if (!prefetch) ++stats_.misses;
    const uint64_t dec0 = r->vs.decodedFrames(), seek0 = r->vs.seeks();
    // El modo de salida (16 bits o 8) se asegura en cada lectura: así da
    // igual por dónde se creara el lector. OJO: ponerlo invalida el
    // fotograma en curso, así que solo si cambia.
    if (r->vs.wideOutput() != wide_) r->vs.setWideOutput(wide_);
    lk.unlock();

    VideoFrame out;
    const auto res = r->vs.frameAt(pts, &out, [&](const VideoFrame& f, TimeUs a, TimeUs b) {
        store(key, s, f, a, b, prefetch);
    });
    // Mismo fotograma que ya tenía el lector pero expulsado de la caché: se vuelve a guardar.
    if (res == VideoSource::Result::Same) store(key, s, out, r->vs.currentStartUs(), r->vs.positionUs(), prefetch);

    lk.lock();
    stats_.decoded += r->vs.decodedFrames() - dec0;
    stats_.seeks += r->vs.seeks() - seek0;
    // el lector cayó a software (el hardware rechazó el flujo): los lectores
    // nuevos de esta fuente ya nacen por software
    if (s.hardware && !r->vs.info().hardware) s.hardware = false;
    FrameRef f;
    if (res != VideoSource::Result::Error) {
        const TimeUs cur = r->vs.currentStartUs();
        // Pedido anterior al primer fotograma de la fuente: ése vale para todo lo previo.
        if (cur > pts) s.firstStartUs = std::min(s.firstStartUs, cur);
        f = lookup(s, pts);
        if (!f) if (auto it = s.frames.find(cur); it != s.frames.end()) f = it->second;
    }
    release(r);
    return f;
}

FrameRef DecodePipeline::decode(SourceKey key, TimeUs pts) { return decodeWith(key, pts, true, false); }

FrameRef DecodePipeline::decodeKeyframe(SourceKey key, TimeUs pts) {
    std::unique_lock lk(mtx_);
    auto sit = sources_.find(key);
    if (sit == sources_.end()) return nullptr;
    std::shared_ptr<Source> sp = sit->second;
    Source& s = *sp;
    if (FrameRef f = lookup(s, pts)) return f;
    // Lector propio: no espera a los de la precarga (que pueden estar a mitad
    // de un tramo largo) ni paga la demora del decodificador por hardware.
    Reader* r = nullptr;
    bool own = false;
    if (!s.scrub) {
        s.scrub = std::make_unique<Reader>();
        s.scrub->busy = true;
        Reader* nr = s.scrub.get();
        lk.unlock();
        nr->vs.setLowDelay(true);
        const bool ok = nr->vs.open(s.path, false, nullptr);
        if (ok) nr->vs.setYuvOutput(s.yuv);
        if (ok) nr->vs.setWideOutput(wide_);
        lk.lock();
        if (ok) { ++stats_.readers; r = nr; own = true; }
        else s.scrub.reset();
    } else if (!s.scrub->busy) { r = s.scrub.get(); r->busy = true; own = true; }
    if (!r) r = acquire(s, pts, true, lk);
    if (!r) return nullptr;
    const uint64_t dec0 = r->vs.decodedFrames(), seek0 = r->vs.seeks();
    lk.unlock();
    VideoFrame out;
    const auto res = r->vs.keyframeAt(pts, &out, [&](const VideoFrame& f, TimeUs a, TimeUs b) { store(key, s, f, a, b, false); });
    if (res == VideoSource::Result::Same) store(key, s, out, r->vs.currentStartUs(), r->vs.positionUs(), false);
    lk.lock();
    stats_.decoded += r->vs.decodedFrames() - dec0;
    stats_.seeks += r->vs.seeks() - seek0;
    FrameRef f;
    if (res != VideoSource::Result::Error)
        if (auto it = s.frames.find(r->vs.currentStartUs()); it != s.frames.end()) f = it->second;
    if (own) r->busy = false;
    else release(r);
    return f;
}

// ── precarga ──────────────────────────────────────────────────────────
void DecodePipeline::schedule(std::vector<DecodeWant> wants) {
    {
        std::lock_guard lk(mtx_);
        if (stopping_) return;
        const bool same = wants.size() == scheduled_.size() &&
            std::equal(wants.begin(), wants.end(), scheduled_.begin(), [](const DecodeWant& a, const DecodeWant& b) {
                return a.src == b.src && a.fromUs == b.fromUs && a.toUs == b.toUs;
            });
        if (same) return;
        scheduled_ = wants;
        queue_.assign(wants.begin(), wants.end());
        ++generation_;
    }
    work_.notify_all();
}

void DecodePipeline::workerLoop() {
    std::unique_lock lk(mtx_);
    for (;;) {
        work_.wait(lk, [this] { return stopping_ || !queue_.empty(); });
        if (stopping_) return;
        const DecodeWant w = queue_.front();
        queue_.pop_front();
        const uint64_t gen = generation_;
        auto sit = sources_.find(w.src);
        if (sit == sources_.end()) continue;
        std::shared_ptr<Source> sp = sit->second;   // la fuente puede ser sustituida durante la precarga
        Source& s = *sp;
        TimeUs t = std::max<TimeUs>(0, w.fromUs);
        bool requeue = false;
        while (t < w.toUs && !stopping_ && gen == generation_) {
            if (FrameRef f = lookup(s, t)) {
                if (f->endUs == INT64_MAX) break;
                t = std::max(f->endUs, t + 1);
                continue;
            }
            lk.unlock();
            FrameRef f = decodeWith(w.src, t, /*wait*/false, /*prefetch*/true);
            lk.lock();
            if (!f) { requeue = true; break; }    // sin lector libre: el dibujo tiene prioridad
            if (f->endUs == INT64_MAX) break;
            t = std::max(f->endUs, t + 1);
        }
        if (requeue && !stopping_ && gen == generation_) {
            // Se reintenta el resto del tramo un poco más tarde.
            queue_.push_back(DecodeWant{w.src, t, w.toUs});
            lk.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            lk.lock();
        }
    }
}

PipelineStats DecodePipeline::stats() const {
    std::lock_guard lk(mtx_);
    PipelineStats st = stats_;
    st.bytes = bytes_;
    st.frames = lru_.size();
    return st;
}

} // namespace dcore::desktop
