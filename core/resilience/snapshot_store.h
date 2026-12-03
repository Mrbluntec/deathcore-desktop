#pragma once
#include <memory>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include <utility>

namespace dcore {

// COW + publish atómico: UI edita copias, render lee snapshots estables. Sin locks.
//
// Historial de undo/redo: edit()/editTracked()/undo()/redo() solo se llaman
// desde el engine thread (posted vía Engine::post), así que undo_/redo_ no
// necesitan sync propio. snapshot() sigue siendo lock-free para lectores
// concurrentes (UI leyendo playhead/lista de clips sin postear).
//
// Cada entrada del historial guarda la INSTANTÁNEA y el NOMBRE de la acción que
// la produjo ("Transformar", "Cámara"…): sin nombre, la persona y el agente saben
// que hay algo que deshacer pero no QUÉ. El nombre lo pone quien va a ejecutar la
// acción (setPendingLabel) y lo consume el paso que esa acción empuja.
//
// El nombre NO cuenta para el presupuesto de memoria (sizeOf/budget_/trim miden
// solo la instantánea): son unos pocos bytes por paso y no descuadran el tope.
template<typename State>
class SnapshotStore {
public:
    // Una entrada del historial: la instantánea y el nombre de su acción.
    struct Entry {
        std::shared_ptr<const State> state;
        std::string label;              // "" = el paso no tiene nombre
    };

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
        pushUndo(std::move(prev), takePendingLabel());
        trim();
        redo_.clear();
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(0, std::memory_order_relaxed);
        publish(std::move(next));
        syncLabels();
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
        pushUndo(std::move(prev), takePendingLabel());
        trim();
        redo_.clear();
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(0, std::memory_order_relaxed);
        publish(std::move(next));
        syncLabels();
        return true;
    }

    // ── el NOMBRE de los pasos ────────────────────────────────────────────
    // El nombre del próximo paso que entre al historial. Lo pone quien va a
    // ejecutar la acción (la orden del registro, el gesto) ANTES de editarla.
    // Vacío = ese paso no lleva nombre.
    //
    // protected por su propio mutex: lo escribe el hilo que manda la orden y
    // lo toma el hilo del motor (el gesto y la edición son pasos distintos, y
    // el nombre pendiente no puede pisarse entre ambos).
    void setPendingLabel(std::string label) {
        std::lock_guard lk(pendingMtx_);
        pendingLabel_ = std::move(label);
    }
    std::string pendingLabel() const {
        std::lock_guard lk(pendingMtx_);
        return pendingLabel_;
    }

    // El nombre de la acción que se va a deshacer ("" si no hay nada que
    // deshacer) y el de la que se va a rehacer. Se leen desde cualquier hilo:
    // el nombre se publica junto con el cambio, como los contadores
    // canUndo/canRedo (que la UI lee sin postear).
    std::string undoLabel() const {
        std::lock_guard lk(labelsMtx_);
        return undoLabel_;
    }
    std::string redoLabel() const {
        std::lock_guard lk(labelsMtx_);
        return redoLabel_;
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
        return finishPreview(commit, takePendingLabel());
    }
    // Como finishPreview(commit), pero el paso del gesto lleva el NOMBRE que
    // le dio el gesto (no el que quedó pendiente de otra acción): el nombre de
    // un gesto y el de una orden que corre a la vez no se pisan.
    bool finishPreview(bool commit, const std::string& label) {
        if (!previewBase_) return false;
        if (commit && previewDirty_) {
            pushUndo(previewBase_, label);
            trim();
            redo_.clear();
        } else {
            // El gesto no dejó paso: su nombre no se hereda al siguiente.
            if (!commit) publish(previewBase_);
        }
        previewBase_.reset(); previewDirty_ = false;
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(redo_.size(), std::memory_order_relaxed);
        syncLabels();
        return true;
    }

    bool undo() {
        if (previewBase_) return false;
        if (undo_.empty()) return false;
        auto cur = std::atomic_load(&read_);
        Entry e = std::move(undo_.back());
        undo_.pop_back();
        bytes_ -= sizeOf(e.state);
        // La entrada que se rehace es la misma acción: conserva su nombre.
        redo_.push_back(Entry{cur, e.label});
        publish(e.state);
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(redo_.size(), std::memory_order_relaxed);
        syncLabels();
        return true;
    }

    bool redo() {
        if (previewBase_) return false;
        if (redo_.empty()) return false;
        auto cur = std::atomic_load(&read_);
        Entry e = std::move(redo_.back());
        redo_.pop_back();
        pushUndo(cur, e.label);
        publish(e.state);
        undoCount_.store(undo_.size(), std::memory_order_relaxed);
        redoCount_.store(redo_.size(), std::memory_order_relaxed);
        syncLabels();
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
        syncLabels();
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
        syncLabels();
    }

private:
    size_t sizeOf(const std::shared_ptr<const State>& s) const {
        return (s && sizer_) ? sizer_(*s) : 0;
    }
    // Meter un estado en el historial: suma su tamaño estimado. El nombre va
    // aparte: NO cuenta para el presupuesto (ver la nota de la clase).
    void pushUndo(std::shared_ptr<const State> s, std::string label) {
        bytes_ += sizeOf(s);
        undo_.push_back(Entry{std::move(s), std::move(label)});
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
        bytes_ -= sizeOf(undo_.front().state);
        undo_.erase(undo_.begin());
    }
    // El nombre pendiente lo toma el paso que se empuja (y se queda vacío).
    std::string takePendingLabel() {
        std::lock_guard lk(pendingMtx_);
        std::string l;
        l.swap(pendingLabel_);
        return l;
    }
    // Publica los nombres de las cabeceras de las pilas (engine thread).
    void syncLabels() {
        std::lock_guard lk(labelsMtx_);
        undoLabel_ = undo_.empty() ? std::string{} : undo_.back().label;
        redoLabel_ = redo_.empty() ? std::string{} : redo_.back().label;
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
    std::vector<Entry> undo_, redo_;
    mutable std::mutex pendingMtx_;                 // guarda el nombre pendiente
    std::string pendingLabel_;                      // nombre del próximo paso
    mutable std::mutex labelsMtx_;                  // guarda los dos nombres publicados
    std::string undoLabel_, redoLabel_;             // copia publicada de las cabeceras
    // contadores espejo para lecturas lock-free desde la UI
    std::atomic<size_t> undoCount_{0}, redoCount_{0};
};

} // namespace dcore
