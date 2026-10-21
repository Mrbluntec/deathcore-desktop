#pragma once
#include <memory>
#include <atomic>
#include <functional>
#include <vector>
#include <utility>

namespace dcore {

// COW + publish atómico: UI edita copias, render lee snapshots estables. Sin locks.
//
// Historial de undo/redo: edit()/editTracked()/undo()/redo() solo se llaman
// desde el engine thread (posted vía Engine::post), así que undo_/redo_ no
// necesitan sync propio. snapshot() sigue siendo lock-free para lectores
// concurrentes (UI leyendo playhead/lista de clips sin postear).
template<typename State>
class SnapshotStore {
public:
    template<typename Fn>
    void edit(Fn&& mut) { // mutación no trackeada (no entra al historial)
        auto next = std::make_shared<State>(*std::atomic_load(&read_));
        mut(*next);
        if (previewBase_) previewDirty_ = true;
        publish(std::move(next));
    }

    // Como edit(), pero empuja el estado previo al stack de undo y limpia
    // redo_. Usar para toda mutación iniciada por el usuario.
    template<typename Fn>
    void editTracked(Fn&& mut) {
        if (previewBase_) { edit(std::forward<Fn>(mut)); return; }
        auto prev = std::atomic_load(&read_);
        auto next = std::make_shared<State>(*prev);
        mut(*next);
        pushUndo(std::move(prev));
        trim();
        redo_.clear();
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(0, std::memory_order_relaxed);
        publish(std::move(next));
    }

    // ESCRITORIO: como editTracked(), pero `mut` devuelve si cambió algo. Si
    // devuelve false no se publica nada ni se apila un paso de deshacer vacío
    // (con editTracked, cortar fuera del clip o borrar un id inexistente dejaba
    // un "deshacer" que no deshacía nada visible).
    template<typename Fn>
    bool editTrackedIf(Fn&& mut) {
        auto prev = std::atomic_load(&read_);
        auto next = std::make_shared<State>(*prev);
        if (!mut(*next)) return false;
        if (previewBase_) { previewDirty_ = true; publish(std::move(next)); return true; }
        pushUndo(std::move(prev));
        trim();
        redo_.clear();
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(0, std::memory_order_relaxed);
        publish(std::move(next));
        return true;
    }

    // ── tope de memoria del historial ────────────────────────────────
    // El historial guarda COPIAS PROFUNDAS del estado: 100 pasos de un
    // proyecto grande son cientos de megabytes (y cada copia re-clona la
    // cadena de efectos). Con sizer() instalado, el historial se acota por
    // bytes: cuando se pasa del presupuesto, se echan los pasos más viejos.
    // Sin sizer, solo cuenta el número de pasos (como antes).
    using Sizer = std::function<size_t(const State&)>;
    void setSizer(Sizer s) { sizer_ = std::move(s); }
    // 0 = sin tope de memoria.
    void setMemoryBudget(size_t bytes) { budget_ = bytes; }
    size_t memoryUsed() const { return bytes_; }

    // Engine-thread-only transaction. Intermediate edits render but never enter history.
    bool beginPreview() {
        if (previewBase_) return false;
        previewBase_ = snapshot(); previewDirty_ = false; return true;
    }
    bool finishPreview(bool commit) {
        if (!previewBase_) return false;
        if (commit && previewDirty_) {
            pushUndo(previewBase_);
            trim();
            redo_.clear();
        } else if (!commit) publish(previewBase_);
        previewBase_.reset(); previewDirty_ = false;
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(redo_.size(), std::memory_order_relaxed);
        return true;
    }

    bool undo() {
        if (previewBase_) return false;
        if (undo_.empty()) return false;
        auto cur = std::atomic_load(&read_);
        redo_.push_back(cur);
        publish(undo_.back());
        popUndo();
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(redo_.size(), std::memory_order_relaxed);
        return true;
    }

    bool redo() {
        if (previewBase_) return false;
        if (redo_.empty()) return false;
        auto cur = std::atomic_load(&read_);
        pushUndo(cur);
        publish(redo_.back());
        redo_.pop_back();
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(redo_.size(), std::memory_order_relaxed);
        return true;
    }

    // canUndo/canRedo leen contadores atómicos, NO los vectores: la UI los
    // consulta sin postear desde un hilo distinto al del engine, y el
    // acceso concurrente al std::vector era data race (UB) — un contador
    // atómico relajado es seguro y suficiente para pintar un botón.
    uint64_t revision() const { return revision_.load(std::memory_order_acquire); }

    bool canUndo() const { return undoCount_.load(std::memory_order_relaxed) > 0; }
    bool canRedo() const { return redoCount_.load(std::memory_order_relaxed) > 0; }

    // Reemplaza el timeline entero (ej. tras cargar un proyecto). Limpia
    // el historial: no tiene sentido deshacer hacia un estado pre-load.
    void reset(std::shared_ptr<const State> tl) {
        publish(std::move(tl));
        previewBase_.reset(); previewDirty_ = false;
        undo_.clear();
        redo_.clear();
        bytes_ = 0;
        undoCount_.store(0, std::memory_order_relaxed);
        redoCount_.store(0, std::memory_order_relaxed);
    }

    std::shared_ptr<const State> snapshot() const {
        return std::atomic_load_explicit(&read_, std::memory_order_acquire);
    }

    // Llamar UNA vez en Engine::shutdown(), ANTES de
    // EffectNode::destroySharedPrograms()/ctx_.shutdown(). Libera read_ Y
    // undo_/redo_ — los tres pueden contener State completos con Clip/
    // fxChain clonados (COW), y cada EffectNode (BlurEffect::scratch_,
    // CurvesEffect/LutEffect::lutImage_, etc.) posee texturas GPU propias
    // que no pasan por el cache de programas compartidos. Sin esto, esos
    // EffectNode sobreviven como miembro de Engine::store_ y se destruyen
    // automáticamente en ~Engine() DESPUÉS de que el VkDevice ya murió →
    // vkDestroyImage contra un device destruido (SIGSEGV).
    void destroy() {
        publish(std::make_shared<const State>());
        previewBase_.reset(); previewDirty_ = false;
        undo_.clear();
        redo_.clear();
        bytes_ = 0;
        undoCount_.store(0, std::memory_order_relaxed);
        redoCount_.store(0, std::memory_order_relaxed);
    }

private:
    size_t sizeOf(const std::shared_ptr<const State>& s) const {
        return (s && sizer_) ? sizer_(*s) : 0;
    }
    // Meter un estado en el historial: suma su tamaño estimado.
    void pushUndo(std::shared_ptr<const State> s) {
        bytes_ += sizeOf(s);
        undo_.push_back(std::move(s));
    }
    // Echa los pasos MÁS VIEJOS hasta estar por debajo del presupuesto (y
    // nunca más de kMaxHistory pasos).
    void trim() {
        while (undo_.size() > kMaxHistory) dropOldest();
        if (budget_ == 0) return;
        while (!undo_.empty() && bytes_ > budget_) dropOldest();
    }
    // Saca el más viejo (el primero): es el que se echa al acotar.
    void dropOldest() {
        bytes_ -= sizeOf(undo_.front());
        undo_.erase(undo_.begin());
    }
    // Saca el más reciente (el último): es el que consume un "deshacer".
    void popUndo() {
        bytes_ -= sizeOf(undo_.back());
        undo_.pop_back();
    }

    void publish(std::shared_ptr<const State> tl) {
        std::atomic_store_explicit(&read_, std::move(tl), std::memory_order_release);
        revision_.fetch_add(1, std::memory_order_release);
    }

    std::shared_ptr<const State> previewBase_;
    bool previewDirty_ = false;
    std::atomic<uint64_t> revision_{0};
    // Tope de PASOS. Con el tope de memoria instalado, este es el máximo
    // theoretical (el de memoria manda).
    static constexpr size_t kMaxHistory = 100;
    Sizer sizer_;
    size_t budget_ = 0;      // 0 = sin tope de memoria
    size_t bytes_ = 0;       // memoria estimada del historial
    std::shared_ptr<const State> read_ = std::make_shared<const State>();
    std::vector<std::shared_ptr<const State>> undo_, redo_;
    // contadores espejo para lecturas lock-free desde la UI
    std::atomic<size_t> undoCount_{0}, redoCount_{0};
};

} // namespace dcore
