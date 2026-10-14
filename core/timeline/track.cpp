#include "track.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace dcore {

ClipId Track::allocateClipId() {
    if (nextId_ > INT32_MAX) throw std::overflow_error("No quedan identificadores de clips");
    return static_cast<ClipId>(nextId_++);
}

Clip* Track::clipAt(TimeUs t) const {
    for (auto it = clips_.rbegin(); it != clips_.rend(); ++it) {
        if ((*it)->covers(t)) return it->get();
    }
    return nullptr;
}

Clip* Track::find(ClipId id) const {
    for (auto& c : clips_) if (c->id == id) return c.get();
    return nullptr;
}

Clip* Track::insert(std::unique_ptr<Clip> c) {
    if (!c || c->start < 0 || c->in < 0 || c->duration <= 0 ||
        c->start > std::numeric_limits<TimeUs>::max() - c->duration)
        throw std::invalid_argument("Clip con tiempos inválidos");
    if (c->id == 0) c->id = allocateClipId();
    else nextId_ = std::max(nextId_, uint64_t(c->id) + 1);
    resolveOverlaps(*c);
    auto it = std::lower_bound(clips_.begin(), clips_.end(), c->start,
        [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
    return clips_.insert(it, std::move(c))->get();
}

Clip* Track::insertNonDestructive(std::unique_ptr<Clip> c) {
    if (!c) return nullptr;
    if (c->id == 0) c->id = allocateClipId();
    else nextId_ = std::max(nextId_, uint64_t(c->id) + 1);

    // Auditoria 2026-09-08: las lanes Effects/Text/ColorAdjust se insertaban
    // sin verificar solape contra clips vecinos, permitiendo dos bloques
    // superpuestos en el mismo canal tras un split. Se unifica con el mismo
    // criterio de "encoger para caber en el hueco" que ya usan las demas
    // pistas no-destructivas, en vez de recortar/borrar al vecino (eso es
    // trabajo de resolveOverlaps, exclusivo del path destructivo de Track::insert).
    auto it = std::lower_bound(clips_.begin(), clips_.end(), c->start,
        [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });

    TimeUs lo = 0;
    if (it != clips_.begin()) lo = (*(it - 1))->end();
    TimeUs hi = std::numeric_limits<TimeUs>::max();
    if (it != clips_.end()) hi = (*it)->start;

    TimeUs start = std::max(c->start, lo);
    TimeUs freeSpan = (hi > start) ? (hi - start) : 0;
    c->start = start;
    c->duration = std::min(c->duration, freeSpan);
    if (c->duration <= 0) return nullptr;

    it = std::lower_bound(clips_.begin(), clips_.end(), c->start,
        [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
    return clips_.insert(it, std::move(c))->get();
}

std::unique_ptr<Clip> Track::remove(ClipId id) {
    auto it = std::find_if(clips_.begin(), clips_.end(),
        [id](const std::unique_ptr<Clip>& c){ return c->id == id; });
    if (it == clips_.end()) return nullptr;
    auto out = std::move(*it);
    clips_.erase(it);
    return out;
}

bool Track::moveClip(ClipId id, TimeUs newStart) {
    auto c = remove(id);
    if (!c) return false;
    c->moveTo(newStart);
    insert(std::move(c));
    return true;
}

TimeUs Track::duration() const {
    TimeUs d = 0;
    for (auto& c : clips_) d = std::max(d, c->end());
    return d;
}

void Track::refreshTransitions() {
    for (auto& c : clips_) c->transitionInLeadUs = 0;
    for (size_t i = 0; i < clips_.size(); ++i) {
        auto& owner = *clips_[i];
        if (owner.transitionOutType == 0 || owner.transitionOutDurationUs <= 0 ||
            i + 1 == clips_.size() || owner.end() != clips_[i + 1]->start) {
            owner.transitionOutType = 0; owner.transitionOutDurationUs = 0;
            continue;
        }
        owner.transitionOutDurationUs = std::min({owner.transitionOutDurationUs, owner.duration, clips_[i + 1]->duration});
        clips_[i + 1]->transitionInLeadUs = owner.transitionAlign ? 0 : owner.transitionOutDurationUs;
    }
}

// Overwrite editing: el clip entrante recorta lo que pisa.
// Casos: [A] cubierto total → borrar; solape parcial → recortar lado;
// entrante dentro de A → split implícito (A izquierda + A derecha).
void Track::resolveOverlaps(Clip& inc) {
    std::vector<std::unique_ptr<Clip>> extras;
    for (auto it = clips_.begin(); it != clips_.end();) {
        Clip& c = **it;
        if (c.end() <= inc.start || c.start >= inc.end()) { ++it; continue; }

        if (c.start >= inc.start && c.end() <= inc.end()) {
            it = clips_.erase(it);                    // cubierto total
        } else if (c.start < inc.start && c.end() > inc.end()) {
            auto right = c.splitAt(inc.end());        // entrante parte A en dos
            right->id = allocateClipId();
            extras.push_back(std::move(right));
            c.duration = inc.start - c.start;         // izquierda se recorta
            c.transitionOutType = 0;
            c.transitionOutDurationUs = 0;
            ++it;
        } else if (c.start < inc.start) {
            c.duration = inc.start - c.start;         // recorte derecha
            ++it;
        } else {
            TimeUs shift = inc.end() - c.start;       // recorte izquierda
            c.in += c.timeMap.toSource(shift);
            c.timeMap = c.timeMap.trimLeft(shift);
            c.start = inc.end();
            c.duration -= shift;
            ++it;
        }
    }
    for (auto& e : extras) {
        auto it = std::lower_bound(clips_.begin(), clips_.end(), e->start,
            [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
        clips_.insert(it, std::move(e));
    }
}

} // namespace dcore
