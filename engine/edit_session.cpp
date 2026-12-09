// ESCRITORIO: operaciones de edición trasladadas de engine.cpp (Android).
// Los comentarios "Android:" señalan dónde y por qué se apartan del original.
#include "edit_session.h"
#include "../core/timeline/anim_props.h"
#include "../core/timeline/effect_factory.h"
#include "../core/timeline/transform_world.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace dcore {

static constexpr TimeUs kMinClipDurUs = 100'000;      // igual que engine.cpp
static constexpr TimeUs kImageSourceDuration = 24LL * 3600 * 1'000'000; // imágenes: sin límite práctico

EditSession::EditSession(DurationFn sourceDuration) : duration_(std::move(sourceDuration)) {
    // El historial guarda copias profundas: se acota por MEMORIA, no solo por
    // número de pasos (100 copias de un proyecto grande son cientos de MB).
    store_.setSizer([](const Timeline& tl) { return tl.footprintBytes(); });
    store_.setMemoryBudget(kHistoryMemoryBudget);
}

// ── búsqueda (engine.cpp: findClip / findClipAnyTrack) ──────────────────
static Clip* findMut(const Timeline& tl, ClipId id, TrackId* outTrack = nullptr, bool* outIsAudio = nullptr) {
    auto& v = tl.videoTracks();
    for (size_t t = 0; t < v.size(); ++t)
        if (auto* c = v[t]->find(id)) { if (outTrack) *outTrack = TrackId(t); if (outIsAudio) *outIsAudio = false; return c; }
    auto& a = tl.audioTracks();
    for (size_t t = 0; t < a.size(); ++t)
        if (auto* c = a[t]->find(id)) { if (outTrack) *outTrack = TrackId(t); if (outIsAudio) *outIsAudio = true; return c; }
    return nullptr;
}

const Clip* EditSession::findClip(const Timeline& tl, ClipId id, TrackId* track, bool* isAudio) {
    return findMut(tl, id, track, isAudio);
}

ClipId EditSession::nextId(const Timeline& tl) const { return tl.nextClipId(); }

TimeUs EditSession::sourceDuration(const Clip& c) const {
    if (c.sourceType != SourceType::Video) return kImageSourceDuration;
    return duration_ ? duration_(c.sourceId) : 0;
}

// ── subtítulos que siguen al clip principal (engine.cpp, sin cambios) ───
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
    if (oldEnd <= oldStart || newEnd <= newStart) return;
    const long double oldDur = static_cast<long double>(oldEnd - oldStart);
    const long double newDur = static_cast<long double>(newEnd - newStart);
    for (auto& track : tl.videoTracks()) {
        if (track->type() != TrackType::Text) continue;
        for (auto& c : track->clips_) {
            if (!c->text.isCaption) continue;
            if (only && std::find(only->begin(), only->end(), c->id) == only->end()) continue;
            const TimeUs capStart = c->start, capEnd = c->end();
            if (capEnd <= oldStart || capStart >= oldEnd) continue;
            auto remap = [&](TimeUs t) -> TimeUs {
                long double ratio = (static_cast<long double>(t) - oldStart) / oldDur;
                long double mapped = static_cast<long double>(newStart) + ratio * newDur;
                if (mapped < newStart) mapped = static_cast<long double>(newStart);
                if (mapped > newEnd) mapped = static_cast<long double>(newEnd);
                return static_cast<TimeUs>(std::llround(mapped));
            };
            TimeUs ns = remap(capStart), ne = remap(capEnd);
            if (ne <= ns) ne = ns + 1;
            if (ne > newEnd) { ne = newEnd; if (ns >= ne) ns = ne - 1; }
            if (ns != capStart) c->moveTo(ns);
            c->duration = ne - ns;
        }
    }
}

// Primera colocación válida hacia adelante sin solapar (engine.cpp, sin cambios).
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

static void insertSorted(Track& tk, std::unique_ptr<Clip> c) {
    const TimeUs s = c->start;
    auto it = std::lower_bound(tk.clips_.begin(), tk.clips_.end(), s,
        [](const std::unique_ptr<Clip>& a, TimeUs v){ return a->start < v; });
    tk.clips_.insert(it, std::move(c));
}

// ── construir ─────────────────────────────────────────────────────────
ClipId EditSession::addVideoClip(SourceId src, TrackId track, TimeUs start, TimeUs in, TimeUs dur) {
    const TimeUs total = duration_ ? duration_(src) : 0;
    if (total <= 0) return 0;
    const TimeUs clampedIn = std::clamp<TimeUs>(in, 0, total);
    const TimeUs clampedDur = dur > 0 ? std::min(dur, total - clampedIn) : total - clampedIn;
    if (clampedDur <= 0) return 0;
    ClipId id = 0;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        // Pista 0 = fondo (Main); las superposiciones son Secondary (engine.cpp, FIX PiP congelado).
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = nextId(tl);
        c->sourceId = src;
        c->sourceType = SourceType::Video;
        c->start = std::max<TimeUs>(0, start);
        c->in = clampedIn;
        c->duration = clampedDur;
        c->timeMap.setConstant(1.0);
        if (track > 0) {                                  // superposición al 18 % (engine.cpp)
            c->sx.setKey(0, 0.18f, Interp::Linear);
            c->sy.setKey(0, 0.18f, Interp::Linear);
        }
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    return id;
}

ClipId EditSession::addImageClip(SourceId src, TrackId track, TimeUs start, TimeUs dur) {
    if (dur <= 0) return 0;
    ClipId id = 0;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        while (tl.videoTracks().size() <= track)
            tl.addVideoTrack(tl.videoTracks().empty() ? TrackType::Main : TrackType::Secondary);
        auto c = std::make_unique<Clip>();
        c->id = nextId(tl);
        c->sourceId = src;
        c->sourceType = SourceType::Image;
        c->start = std::max<TimeUs>(0, start);
        c->duration = dur;
        if (Clip* added = tl.addClip(track, std::move(c))) id = added->id;
        return id != 0;
    });
    return id;
}

ClipId EditSession::addAudioClip(SourceId src, TrackId track, TimeUs start, TimeUs in, TimeUs dur) {
    const TimeUs total = duration_ ? duration_(src) : 0;
    if (total <= 0) return 0;
    const TimeUs clampedIn = std::clamp<TimeUs>(in, 0, total);
    const TimeUs clampedDur = dur > 0 ? std::min(dur, total - clampedIn) : total - clampedIn;
    if (clampedDur <= 0) return 0;
    ClipId id = 0;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        while (tl.audioTracks().size() <= track) tl.addAudioTrack();
        auto c = std::make_unique<Clip>();
        c->id = nextId(tl);
        c->sourceId = src;
        c->sourceType = SourceType::Video;     // el mezclador lee su audio igual que el de un video
        c->start = std::max<TimeUs>(0, start);
        c->in = clampedIn;
        c->duration = clampedDur;
        c->timeMap.setConstant(1.0);
        if (Clip* added = tl.addClip(track, std::move(c), /*isAudioTrack=*/true)) id = added->id;
        return id != 0;
    });
    return id;
}

bool EditSession::edit(const std::function<bool(Timeline&)>& fn) {
    bool changed = false;
    store_.editTrackedIf([&](Timeline& tl) -> bool { changed = fn(tl); return changed; });
    return changed;
}

Clip* EditSession::findClipMut(Timeline& tl, ClipId id, TrackId* track, bool* isAudio) { return findMut(tl, id, track, isAudio); }

ClipId EditSession::appendVideoClip(SourceId src) {
    auto snap = store_.snapshot();
    const TimeUs end = snap->videoTracks().empty() ? 0 : snap->videoTracks()[0]->duration();
    return addVideoClip(src, 0, end);
}

void EditSession::reset(std::unique_ptr<Timeline> tl) {
    gesture_ = false;
    store_.reset(std::shared_ptr<const Timeline>(std::move(tl)));
}

// ── editar ────────────────────────────────────────────────────────────
bool EditSession::removeClip(ClipId id, bool ripple) {
    bool removed = false;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        for (size_t t = 0; t < tl.videoTracks().size() && !removed; ++t) removed = tl.removeClip(TrackId(t), id, ripple);
        for (size_t t = 0; t < tl.audioTracks().size() && !removed; ++t) removed = tl.removeClip(TrackId(t), id, ripple, true);
        return removed;
    });
    // Android: aquí también liberaba el decodificador si la fuente quedaba sin
    // uso. En escritorio la fuente sigue registrada (la biblioteca la conserva).
    return removed;
}

ClipId EditSession::splitClipAt(ClipId id, TimeUs t) {
    ClipId right = 0;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        if (Clip* r = tl.splitClipAt(id, t)) right = r->id;
        return right != 0;
    });
    return right;
}

ClipId EditSession::duplicateClip(ClipId id) {
    ClipId out = 0;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId tId; bool isAudio = false;
        Clip* src = findMut(tl, id, &tId, &isAudio);
        if (!src || isAudio) return false;
        auto copy = src->deepCopy();
        copy->id = nextId(tl);
        copy->moveTo(src->end());                  // Android: start = end() sin mover keyframes; aquí viajan con la copia
        copy->transitionOutType = 0;
        copy->transitionOutDurationUs = 0;
        copy->transitionInLeadUs = 0;
        if (Clip* added = tl.addClip(tId, std::move(copy))) out = added->id;
        return out != 0;
    });
    return out;
}

void EditSession::trimClip(ClipId clipId, bool leftEdge, TimeUs newBoundary) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId tId; bool isAudio = false;
        Clip* c = findMut(tl, clipId, &tId, &isAudio);
        if (!c) return false;
        Track* tk = (isAudio ? tl.audioTracks() : tl.videoTracks())[tId].get();
        int idx = -1;
        for (size_t i = 0; i < tk->clips_.size(); ++i) if (tk->clips_[i]->id == clipId) { idx = int(i); break; }
        if (idx < 0) return false;

        const bool captionParent = !isAudio && tk->type() == TrackType::Main;
        const TimeUs oldStart = c->start, oldEnd = c->end();
        const auto linked = captionParent ? captionsOverlapping(tl, oldStart, oldEnd) : std::vector<ClipId>{};
        if (!tl.trimClip(clipId, leftEdge, newBoundary, sourceDuration(*c))) return false;
        if (captionParent) retargetCaptionsForClipChange(tl, oldStart, oldEnd, c->start, c->end(), &linked);

        // Transiciones: nunca más largas que el clip (engine.cpp, sin cambios).
        if (c->transitionOutDurationUs > c->duration) {
            c->transitionOutDurationUs = c->duration;
            if (c->transitionOutDurationUs <= 0) c->transitionOutType = 0;
        }
        if (c->transitionOutType != 0 && idx + 1 < int(tk->clips_.size())) {
            Clip* nextIn = tk->clips_[idx + 1].get();
            if (nextIn->start == c->end()) nextIn->transitionInLeadUs = c->transitionAlign ? 0 : c->transitionOutDurationUs;
        }
        if (idx > 0) {
            Clip* prev = tk->clips_[idx - 1].get();
            if (prev->transitionOutType != 0 && prev->end() == c->start && prev->transitionOutDurationUs > c->duration) {
                prev->transitionOutDurationUs = c->duration;
                c->transitionInLeadUs = prev->transitionAlign ? 0 : prev->transitionOutDurationUs;
                if (prev->transitionOutDurationUs <= 0) prev->transitionOutType = 0;
            }
        }
        // Android: aquí marcaba needsReseek_ para su decodificador. VideoSource
        // de escritorio ya busca solo cuando el instante pedido salta.
        return true;
    });
}

// Roll: la unión entre dos clips pegados se mueve. Los dos cambian de
// longitud y nada más se mueve (a diferencia del recorte, que propaga).
void EditSession::rollClips(ClipId leftId, ClipId rightId, TimeUs boundary) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        if (!tl.rollClips(leftId, rightId, boundary)) return false;
        // Los subtítulos que dependan del clip se reanclan (como al recortar).
        for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
            for (auto& track : *tracks)
                for (auto& c : track->clips_)
                    if (c->transitionOutDurationUs > c->duration) {
                        c->transitionOutDurationUs = c->duration;
                        if (c->transitionOutDurationUs <= 0) c->transitionOutType = 0;
                    }
        return true;
    });
}

// Slide: el clip se desliza y sus vecinos pegados se estiran.
void EditSession::slideClip(ClipId clipId, TimeUs newStart) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        if (!tl.slideClip(clipId, newStart)) return false;
        for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
            for (auto& track : *tracks)
                for (auto& c : track->clips_)
                    if (c->transitionOutDurationUs > c->duration) {
                        c->transitionOutDurationUs = c->duration;
                        if (c->transitionOutDurationUs <= 0) c->transitionOutType = 0;
                    }
        return true;
    });
}

void EditSession::moveClip(ClipId clipId, TimeUs newStart) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId tId; bool isAudio = false;
        Clip* c = findMut(tl, clipId, &tId, &isAudio);
        if (!c) return false;
        Track* tk = (isAudio ? tl.audioTracks() : tl.videoTracks())[tId].get();
        const bool captionParent = !isAudio && tk->type() == TrackType::Main;
        const TimeUs oldStart = c->start, oldEnd = c->end();
        auto self = tk->remove(clipId);
        if (!self) return false;
        TimeUs ns = std::max<TimeUs>(newStart, 0), fitDur = self->duration;
        if (tk->type() == TrackType::Main || tk->type() == TrackType::Secondary) clampNoOverlap(*tk, ns, fitDur);
        const bool changed = ns != oldStart || fitDur != oldEnd - oldStart;
        self->duration = fitDur;
        self->moveTo(ns);
        insertSorted(*tk, std::move(self));
        tk->refreshTransitions();
        if (captionParent && changed) retargetCaptionsForClipChange(tl, oldStart, oldEnd, ns, ns + fitDur);
        return changed;
    });
}

int EditSession::moveClipToTrack(ClipId clipId, TrackId target) {
    int result = -1;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId srcTrack; bool isAudio = false;
        Clip* c = findMut(tl, clipId, &srcTrack, &isAudio);
        if (!c) return false;
        if (isAudio) {
            while (target >= tl.audioTracks().size()) tl.addAudioTrack();
        } else {
            const TrackType srcType = tl.videoTracks()[srcTrack]->type();
            const TrackType newType = target == 0 ? TrackType::Main
                                    : srcType == TrackType::Main ? TrackType::Secondary : srcType;
            while (target >= tl.videoTracks().size()) tl.addVideoTrack(newType);
        }
        if (srcTrack == target) { result = int(target); return false; }
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        Track& dst = *tracks[target];
        TimeUs ns = c->start, fitDur = c->duration;
        clampNoOverlap(dst, ns, fitDur);
        auto self = tracks[srcTrack]->remove(clipId);
        if (!self) return false;
        self->duration = fitDur;
        self->moveTo(ns);
        insertSorted(dst, std::move(self));
        result = int(target);
        return true;
    });
    return result;
}

void EditSession::moveClipsBy(std::vector<ClipId> ids, TimeUs delta) {
    if (ids.empty() || delta == 0) return;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        auto inSet = [&](ClipId id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
        std::vector<std::pair<TimeUs, TimeUs>> mainRanges;
        for (auto& t : tl.videoTracks()) if (t->type() == TrackType::Main)
            for (auto& c : t->clips_) if (inSet(c->id)) mainRanges.push_back({c->start, c->end()});
        if (!mainRanges.empty())
            for (auto& t : tl.videoTracks()) if (t->type() == TrackType::Text)
                for (auto& c : t->clips_)
                    if (c->text.isCaption && !inSet(c->id))
                        for (auto& r : mainRanges)
                            if (c->start >= r.first && c->end() <= r.second) { ids.push_back(c->id); break; }
        TimeUs d = delta;
        bool any = false;
        for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()}) for (auto& t : *tracks)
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
        if (!any || d == 0) return false;
        for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()}) for (auto& t : *tracks) {
            bool touched = false;
            for (auto& c : t->clips_) if (inSet(c->id)) { c->moveTo(c->start + d); touched = true; }
            if (!touched) continue;
            std::stable_sort(t->clips_.begin(), t->clips_.end(), [](const auto& a, const auto& b) { return a->start < b->start; });
            t->refreshTransitions();
        }
        return true;
    });
}

bool EditSession::addEffect(ClipId id, const std::string& name) {
    // Los efectos se crean por la fábrica del núcleo: el motor de edición no
    // sabe qué es un efecto con GPU (eso es del lado del dibujo).
    EffectFactory* factory = effectFactory();
    if (!factory) return false;
    bool ok = false;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        if (Clip* c = findMut(tl, id)) {
            auto fx = factory->create(name);
            if (fx && fx->isValid()) { c->fxChain.push_back(std::move(fx)); ok = true; }
        }
        return ok;
    });
    return ok;
}

bool EditSession::removeEffectAt(ClipId id, size_t index) {
    // Android quitaba por nombre (todas las copias); aquí por posición, para
    // poder apilar dos veces el mismo efecto y quitar solo uno.
    bool ok = false;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        if (Clip* c = findMut(tl, id); c && index < c->fxChain.size()) {
            c->fxChain.erase(c->fxChain.begin() + std::ptrdiff_t(index));
            ok = true;
        }
        return ok;
    });
    return ok;
}

void EditSession::setTransition(ClipId aId, ClipId bId, int type, TimeUs durUs, int align) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* a = findMut(tl, aId);
        Clip* b = findMut(tl, bId);
        if (!a || !b || b->start != a->end()) return false;
        const TimeUs dur = std::min({durUs, a->duration, b->duration});
        if (dur <= 0 || type <= 0) return false;
        // align: 1 centrada en el corte, 0 al final de A, -1 la que ya tenía
        // (una transición nueva nace centrada, como en Premiere y DaVinci).
        if (align >= 0) a->transitionAlign = uint8_t(align ? 1 : 0);
        else if (a->transitionOutType == 0) a->transitionAlign = 1;
        a->transitionOutType = type;
        a->transitionOutDurationUs = dur;
        b->transitionInLeadUs = a->transitionAlign ? 0 : dur;
        a->opacity.setKeys({});
        b->opacity.setKeys({});
        return true;
    });
}

void EditSession::clearTransition(ClipId aId, ClipId bId) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* a = findMut(tl, aId);
        Clip* b = findMut(tl, bId);
        if (!a || a->transitionOutType == 0) return false;
        a->transitionOutType = 0; a->transitionOutDurationUs = 0; a->transitionAlign = 0; a->opacity.setKeys({});
        if (b) { b->transitionInLeadUs = 0; b->opacity.setKeys({}); }
        return true;
    });
}

void EditSession::setClipSpeed(ClipId clipId, double speed) {
    if (!std::isfinite(speed) || speed < .25 || speed > 8) return;
    auto snap = store_.snapshot();
    const Clip* clip = findClip(*snap, clipId);
    if (!clip || clip->sourceType != SourceType::Video) return;
    const TimeUs srcDur = sourceDuration(*clip);
    if (srcDur <= 0) return;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId tId; bool isAudio = false;
        Clip* before = findMut(tl, clipId, &tId, &isAudio);
        const bool captionParent = before && !isAudio && tl.videoTracks()[tId]->type() == TrackType::Main;
        const TimeUs oldStart = before ? before->start : 0, oldEnd = before ? before->end() : 0;
        const auto linked = captionParent ? captionsOverlapping(tl, oldStart, oldEnd) : std::vector<ClipId>{};
        if (!tl.setClipSpeed(clipId, speed, srcDur)) return false;
        if (captionParent)
            if (Clip* after = findMut(tl, clipId))
                retargetCaptionsForClipChange(tl, oldStart, oldEnd, after->start, after->end(), &linked);
        return true;
    });
}

void EditSession::setClipHidden(ClipId id, bool hidden) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        if (!c || c->hidden == hidden) return false;
        c->hidden = hidden;
        return true;
    });
}

void EditSession::setClipOpacity(ClipId id, float opacity) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        if (!c) return false;
        c->opacity.setKey(0, std::clamp(opacity, 0.f, 1.f), Interp::Linear);
        return true;
    });
}

void EditSession::setTrackMuted(TrackId track, bool muted, bool isAudio) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Track* t = tl.findTrackMut(isAudio, track);
        if (!t || t->muted == muted) return false;
        t->muted = muted;
        return true;
    });
}

void EditSession::setTrackLocked(TrackId track, bool locked, bool isAudio) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Track* t = tl.findTrackMut(isAudio, track);
        if (!t || t->locked == locked) return false;
        t->locked = locked;
        return true;
    });
}

static const Property<float>::Key* keyAt(const Property<float>& p, TimeUs at) {
    for (auto& k : p.keys()) if (std::llabs(k.t - at) <= EditSession::kKeyTolerance) return &k;
    return nullptr;
}
// El transform de la CAPA: la misma propiedad en todos los clips de la
// pista, en una sola edición (un paso de deshacer).
bool EditSession::setLayerProperty(TrackId track, bool isAudio, const std::string& prop, float value, TimeUs at) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        if (track >= tracks.size()) return false;
        bool alguno = false;
        for (auto& c : tracks[track]->clips_) {
            auto props = resolveAnimProps(*c, -1, prop);
            if (props.empty()) continue;
            for (auto* p : props) {
                if (isAnimated(*p)) {
                    const auto* k = keyAt(*p, at);
                    p->setKey(k ? k->t : at, value, k ? k->mode : Interp::Linear);
                } else {
                    p->setKeys({{0, value, Interp::Linear}});
                }
            }
            alguno = true;
        }
        return alguno;
    });
}

// El transform de la CAPA: vive en la pista y se compone con el de cada
// clip (así un clip con su propia animación no se pisa con la de la capa).
bool EditSession::setLayerTransform(TrackId track, bool isAudio, const std::string& prop, float value, TimeUs at) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        if (track >= tracks.size()) return false;
        Track& t = *tracks[track];
        // Como en los clips: si la propiedad ya está animada, la clave se
        // escribe en el cabezal; si no, se fija el valor.
        auto set = [&](Property<float>& p) {
            if (isAnimated(p)) {
                const auto* k = keyAt(p, at);
                p.setKey(k ? k->t : at, value, k ? k->mode : Interp::Linear);
            } else {
                p.setKeys({{0, value, Interp::Linear}});
            }
        };
        if (prop == "pos_x") set(t.tpx);
        else if (prop == "pos_y") set(t.tpy);
        else if (prop == "scale") { set(t.tsx); set(t.tsy); }
        else if (prop == "scale_x") set(t.tsx);
        else if (prop == "scale_y") set(t.tsy);
        else if (prop == "rotation") set(t.trot);
        else if (prop == "opacity") set(t.topacity);
        else if (prop == "anchor_x") set(t.tax);
        else if (prop == "anchor_y") set(t.tay);
        else return false;
        return true;
    });
}

// Una clave exacta del transform de la CAPA (como add_keyframe de los clips).
bool EditSession::setLayerKeyAt(TrackId track, bool isAudio, const std::string& prop, TimeUs at, float value, int mode) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        if (track >= tracks.size()) return false;
        Track& t = *tracks[track];
        Property<float>* ps[2] = {nullptr, nullptr};
        if (prop == "pos_x") ps[0] = &t.tpx;
        else if (prop == "pos_y") ps[0] = &t.tpy;
        else if (prop == "scale") { ps[0] = &t.tsx; ps[1] = &t.tsy; }
        else if (prop == "scale_x") ps[0] = &t.tsx;
        else if (prop == "scale_y") ps[0] = &t.tsy;
        else if (prop == "rotation") ps[0] = &t.trot;
        else if (prop == "opacity") ps[0] = &t.topacity;
        else if (prop == "anchor_x") ps[0] = &t.tax;
        else if (prop == "anchor_y") ps[0] = &t.tay;
        else return false;
        for (auto* p : ps) {
            if (!p) continue;
            const Interp m = Interp(std::clamp(mode, 0, 8));
            p->setKey(at, value, m);
        }
        return true;
    });
}

// El ◆ del transform de la CAPA: pone o quita una clave en el cabezal.
bool EditSession::toggleLayerKeyframe(TrackId track, bool isAudio, const std::string& prop, TimeUs at) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        if (track >= tracks.size()) return false;
        Track& t = *tracks[track];
        Property<float>* ps[2] = {nullptr, nullptr};
        if (prop == "pos_x") ps[0] = &t.tpx;
        else if (prop == "pos_y") ps[0] = &t.tpy;
        else if (prop == "scale") { ps[0] = &t.tsx; ps[1] = &t.tsy; }
        else if (prop == "scale_x") ps[0] = &t.tsx;
        else if (prop == "scale_y") ps[0] = &t.tsy;
        else if (prop == "rotation") ps[0] = &t.trot;
        else if (prop == "opacity") ps[0] = &t.topacity;
        else if (prop == "anchor_x") ps[0] = &t.tax;
        else if (prop == "anchor_y") ps[0] = &t.tay;
        if (!ps[0]) return false;
        const TimeUs kt = at == 0 ? 1 : at;
        const bool removing = isAnimated(*ps[0]) && keyAt(*ps[0], at);
        for (auto* p : ps) {
            if (!p) continue;
            if (removing) {
                if (const auto* k = keyAt(*p, at)) p->removeKey(k->t);
            } else {
                const float v = p->evaluate(at);
                if (!isAnimated(*p)) p->setKeys({{kt, v, Interp::Linear}});
                else p->setKey(kt, v, Interp::Linear);
            }
        }
        return true;
    });
}

// El reset del transform de la CAPA: a los valores de fábrica.
bool EditSession::resetLayerProperty(TrackId track, bool isAudio, const std::string& prop) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        auto& tracks = isAudio ? tl.audioTracks() : tl.videoTracks();
        if (track >= tracks.size()) return false;
        Track& t = *tracks[track];
        if (prop == "pos_x") t.tpx.setKeys({});
        else if (prop == "pos_y") t.tpy.setKeys({});
        else if (prop == "scale") { t.tsx.setKeys({}); t.tsy.setKeys({}); }
        else if (prop == "scale_x") t.tsx.setKeys({});
        else if (prop == "scale_y") t.tsy.setKeys({});
        else if (prop == "rotation") t.trot.setKeys({});
        else if (prop == "opacity") t.topacity.setKeys({});
        else if (prop == "anchor_x") t.tax.setKeys({});
        else if (prop == "anchor_y") t.tay.setKeys({});
        else return false;
        return true;
    });
}

// El posterize temporal del clip: la imagen solo cambia N veces por segundo.
void EditSession::setPosterizeFps(ClipId clipId, float fps) {
    const float v = (fps > 0.f) ? std::clamp(fps, 0.1f, 240.f) : 0.f;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, clipId);
        if (!c || c->posterizeFps == v) return false;
        c->posterizeFps = v;
        return true;
    });
}

// Convierte la capa en 3D (o la deja en 2D).
void EditSession::setLayer3D(ClipId clipId, bool is3D) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, clipId);
        if (!c || c->layer3d.is3D == is3D) return false;
        c->layer3d.is3D = is3D;
        return true;
    });
}

void EditSession::setLayerAcceptLights(ClipId clipId, bool accept) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, clipId);
        if (!c || c->layer3d.acceptLights == accept) return false;
        c->layer3d.acceptLights = accept;
        return true;
    });
}

namespace {
// Los NOMBRES de las propiedades de cámara viven en el núcleo ahora (fase
// B1, core/timeline/layer3d.h): los mismos nombres sirven para la cámara de
// la línea de tiempo y para las CAPAS DE CÁMARA de un proyecto.
Property<float>* resolveCameraProp(Camera3DData& cam, const std::string& prop, float* clampVal = nullptr) {
    return camera3DPropByName(cam, prop, clampVal);
}

Property<float>* resolveLightProp(Light3DData& lt, const std::string& prop, float* clampVal = nullptr) {
    if (prop == "pos_x") return &lt.posX;
    if (prop == "pos_y") return &lt.posY;
    if (prop == "pos_z") return &lt.posZ;
    if (prop == "intensity") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 4.f);
        return &lt.intensity;
    }
    if (prop == "ambient") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 1.f);
        return &lt.ambient;
    }
    if (prop == "specular") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 2.f);
        return &lt.specular;
    }
    if (prop == "shininess") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 1.f, 256.f);
        return &lt.shininess;
    }
    if (prop == "light_type") {
        if (clampVal) *clampVal = std::clamp(std::round(*clampVal), 0.f, 3.f);
        return &lt.lightType;
    }
    if (prop == "cone_angle") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 5.f, 160.f);
        return &lt.coneAngle;
    }
    if (prop == "fill_intensity") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 2.f);
        return &lt.fillIntensity;
    }
    if (prop == "cone_feather") {
        if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 100.f);
        return &lt.coneFeather;
    }
    if (prop == "color_r") { if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 1.f); return &lt.colorR; }
    if (prop == "color_g") { if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 1.f); return &lt.colorG; }
    if (prop == "color_b") { if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 1.f); return &lt.colorB; }
    if (prop == "poi_x") return &lt.poiX;
    if (prop == "poi_y") return &lt.poiY;
    if (prop == "poi_z") return &lt.poiZ;
    if (prop == "casts_shadows") { if (clampVal) *clampVal = *clampVal >= 0.5f ? 1.f : 0.f; return &lt.castsShadows; }
    if (prop == "shadow_darkness") { if (clampVal) *clampVal = std::clamp(*clampVal, 0.f, 100.f); return &lt.shadowDarkness; }
    return nullptr;
}
} // namespace

// Fase B1 · La CAPA DE CÁMARA. La pista de cámara se crea una sola (la
// primera vez) y las capas de cámara entran en ella, como cualquier clip:
// cubren un tramo, se mueven, se recortan y guardan con el proyecto ✓.
ClipId EditSession::addCameraLayer(TimeUs start, TimeUs dur, const Camera3DData* withValues) {
    if (dur <= 0) return 0;
    Camera3DData d;
    if (withValues) d = *withValues;      // los valores que traiga (o de fábrica)
    d.enabled = true;                     // una capa de cámara presente está activa
    ClipId id = 0;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId camTrack = tl.videoTracks().size();
        bool have = false;
        for (size_t i = 0; i < tl.videoTracks().size(); ++i)
            if (tl.videoTracks()[i]->type() == TrackType::Camera) { camTrack = TrackId(i); have = true; break; }
        if (!have) tl.addCameraTrack();
        auto c = std::make_unique<Clip>();
        c->id = nextId(tl);
        c->sourceId = 0;                  // sin fuente: no se dibuja
        c->sourceType = SourceType::Video;
        c->start = std::max<TimeUs>(0, start);
        c->duration = dur;
        c->cam = std::make_unique<Camera3DData>(d);
        if (Clip* added = tl.addClip(camTrack, std::move(c))) id = added->id;
        return id != 0;
    });
    return id;
}

// La cámara que el panel y set_camera editan: la capa de cámara (preferida
// si cubre el cabezal), o la de la línea de tiempo en los proyectos sin
// capas de cámara ✓.
bool EditSession::setCameraDof(bool enabled, int irisSides, TimeUs at) {
    const int sides = irisSides >= 3 ? std::min(irisSides, 10) : 0;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        Camera3DData& cam = *editingCameraMut(tl, at, &owner);
        if (cam.dofEnabled == enabled && cam.irisSides == sides) return false;
        cam.dofEnabled = enabled;
        cam.irisSides = sides;
        if (!owner && enabled) tl.camera.enabled = true;   // línea de tiempo: sin cámara no hay enfoque
        return true;
    });
}

bool EditSession::setCameraEnabled(bool enabled, TimeUs at) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        (void)editingCameraMut(tl, at, &owner);
        if (owner) {
            // La capa: apagarla es ocultarla (el ojo de la capa ✓).
            Clip* c = EditSession::findClipMut(tl, owner);
            if (!c || c->hidden != !enabled) return false;
            c->hidden = !enabled;
            return true;
        }
        if (tl.camera.enabled == enabled) return false;
        tl.camera.enabled = enabled;
        return true;
    });
}

bool EditSession::setCameraProperty(const std::string& prop, float value, TimeUs at) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        float v = value;
        ClipId owner = 0;
        Camera3DData& cam = *editingCameraMut(tl, at, &owner);
        Property<float>* p = resolveCameraProp(cam, prop, &v);
        if (!p) return false;
        if (!owner) tl.camera.enabled = true;   // la línea de tiempo se enciende al editarla
        if (isAnimated(*p)) {
            const auto* k = keyAt(*p, at);
            p->setKey(k ? k->t : at, v, k ? k->mode : Interp::Linear);
        } else {
            p->setKeys({{0, v, Interp::Linear}});
        }
        return true;
    });
}

bool EditSession::toggleCameraKeyframe(const std::string& prop, TimeUs at) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        Camera3DData& cam = *editingCameraMut(tl, at, &owner);
        Property<float>* p = resolveCameraProp(cam, prop);
        if (!p) return false;
        if (!owner) tl.camera.enabled = true;
        const TimeUs t = at == 0 ? 1 : at;
        const bool removing = isAnimated(*p) && keyAt(*p, at);
        if (removing) {
            if (const auto* k = keyAt(*p, at)) p->removeKey(k->t);
        } else {
            const float v = p->evaluate(at);
            if (!isAnimated(*p)) p->setKeys({{t, v, Interp::Linear}});
            else p->setKey(t, v, Interp::Linear);
        }
        return true;
    });
}

bool EditSession::resetCameraProperty(const std::string& prop) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        // El reset no se ancla al instante: borra la animación de LA cámara
        // que se edita (la capa de cámara si hay capas ✓).
        Camera3DData& cam = *editingCameraMut(tl, 0, &owner);
        Property<float>* p = resolveCameraProp(cam, prop);
        if (!p || p->keys().empty()) return false;
        p->setKeys({});
        return true;
    });
}

void EditSession::setLightEnabled(bool enabled) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        if (tl.light.enabled == enabled) return false;
        tl.light.enabled = enabled;
        return true;
    });
}

bool EditSession::setLightProperty(const std::string& prop, float value, TimeUs at) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        float v = value;
        Property<float>* p = resolveLightProp(tl.light, prop, &v);
        if (!p) return false;
        tl.light.enabled = true;
        if (isAnimated(*p)) {
            const auto* k = keyAt(*p, at);
            p->setKey(k ? k->t : at, v, k ? k->mode : Interp::Linear);
        } else {
            p->setKeys({{0, v, Interp::Linear}});
        }
        return true;
    });
}

bool EditSession::toggleLightKeyframe(const std::string& prop, TimeUs at) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Property<float>* p = resolveLightProp(tl.light, prop);
        if (!p) return false;
        tl.light.enabled = true;
        const TimeUs t = at == 0 ? 1 : at;
        const bool removing = isAnimated(*p) && keyAt(*p, at);
        if (removing) {
            if (const auto* k = keyAt(*p, at)) p->removeKey(k->t);
        } else {
            const float v = p->evaluate(at);
            if (!isAnimated(*p)) p->setKeys({{t, v, Interp::Linear}});
            else p->setKey(t, v, Interp::Linear);
        }
        return true;
    });
}

bool EditSession::resetLightProperty(const std::string& prop) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Property<float>* p = resolveLightProp(tl.light, prop);
        if (!p || p->keys().empty()) return false;
        p->setKeys({});
        return true;
    });
}

ClipId EditSession::addLightLayer(TimeUs start, TimeUs dur, const Light3DData* withValues) {
    ClipId created = 0;
    const TimeUs s = std::max<TimeUs>(0, start);
    const TimeUs d = std::max<TimeUs>(200'000, dur);
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        TrackId tr = TrackId(tl.videoTracks().size());
        for (size_t i = 1; i < tl.videoTracks().size(); ++i) {
            if (tl.videoTracks()[i]->type() != TrackType::Secondary) continue;
            bool busy = false;
            for (auto& existing : tl.videoTracks()[i]->clips_)
                if (existing->start < s + d && existing->end() > s) { busy = true; break; }
            if (!busy) { tr = TrackId(i); break; }
        }
        if (tr >= tl.videoTracks().size()) tr = tl.addSecondaryTrack();
        auto c = std::make_unique<Clip>();
        c->id = tl.nextClipId();
        c->start = s;
        c->duration = d;
        c->light = std::make_unique<Light3DData>(withValues ? *withValues : Light3DData{});
        c->light->enabled = true;
        c->text.bitmapPath = "light3d:";
        if (Clip* added = tl.addClip(tr, std::move(c))) created = added->id;
        return created != 0;
    });
    return created;
}

bool EditSession::setLightLayerProperty(ClipId clipId, const std::string& prop, float value, TimeUs at) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findClipMut(tl, clipId);
        if (!c || !c->light) return false;
        if (prop == "enabled") {
            const bool on = value >= 0.5f;
            if (c->light->enabled == on) return false;
            c->light->enabled = on;
            return true;
        }
        float v = value;
        Property<float>* p = resolveLightProp(*c->light, prop, &v);
        if (!p) return false;
        c->light->enabled = true;
        if (isAnimated(*p)) {
            const auto* k = keyAt(*p, at);
            p->setKey(k ? k->t : at, v, k ? k->mode : Interp::Linear);
        } else {
            p->setKeys({{0, v, Interp::Linear}});
        }
        return true;
    });
}

bool EditSession::toggleLightLayerKeyframe(ClipId clipId, const std::string& prop, TimeUs at) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findClipMut(tl, clipId);
        if (!c || !c->light) return false;
        Property<float>* p = resolveLightProp(*c->light, prop);
        if (!p) return false;
        c->light->enabled = true;
        const TimeUs t = at == 0 ? 1 : at;
        const bool removing = isAnimated(*p) && keyAt(*p, at);
        if (removing) {
            if (const auto* k = keyAt(*p, at)) p->removeKey(k->t);
        } else {
            const float v = p->evaluate(at);
            if (!isAnimated(*p)) p->setKeys({{t, v, Interp::Linear}});
            else p->setKey(t, v, Interp::Linear);
        }
        return true;
    });
}

bool EditSession::resetLightLayerProperty(ClipId clipId, const std::string& prop) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findClipMut(tl, clipId);
        if (!c || !c->light) return false;
        Property<float>* p = resolveLightProp(*c->light, prop);
        if (!p || p->keys().empty()) return false;
        p->setKeys({});
        return true;
    });
}

// Órbita de Cámara 3D estilo After Effects (Two-Node Camera alrededor del Punto de Interés)
bool EditSession::orbitCamera(float dYawDeg, float dPitchDeg, TimeUs at) {
    if (!std::isfinite(dYawDeg) || !std::isfinite(dPitchDeg)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        Camera3DData& cam = *editingCameraMut(tl, at, &owner);
        if (!owner) tl.camera.enabled = true;
        cam.enabled = true;
        const float px = cam.poiX.evaluate(at), py = cam.poiY.evaluate(at), pz = cam.poiZ.evaluate(at);
        const float cx = cam.posX.evaluate(at), cy = cam.posY.evaluate(at), cz = cam.posZ.evaluate(at);
        float dx = cx - px, dy = cy - py, dz = cz - pz;
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist < 10.f) { dx = 0.f; dy = 0.f; dz = -1158.f; dist = 1158.f; }
        constexpr float kRad = 3.14159265358979f / 180.f;
        float yaw = std::atan2(dx, -dz) + dYawDeg * kRad;
        float pitch = std::asin(std::clamp(dy / dist, -0.99f, 0.99f)) + dPitchDeg * kRad;
        pitch = std::clamp(pitch, -1.48f, 1.48f); // ±85° sin gimbal flip
        const float cp = std::cos(pitch);
        const float nx = px + dist * cp * std::sin(yaw);
        const float ny = py + dist * std::sin(pitch);
        const float nz = pz - dist * cp * std::cos(yaw);
        auto setP = [&](Property<float>& p, float val) {
            if (isAnimated(p)) { const auto* k = keyAt(p, at); p.setKey(k ? k->t : at, val, k ? k->mode : Interp::Linear); }
            else p.setKeys({{0, val, Interp::Linear}});
        };
        setP(cam.posX, nx); setP(cam.posY, ny); setP(cam.posZ, nz);
        return true;
    });
}

bool EditSession::panCamera(float dxPx, float dyPx, TimeUs at) {
    if (!std::isfinite(dxPx) || !std::isfinite(dyPx)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        Camera3DData& cam = *editingCameraMut(tl, at, &owner);
        if (!owner) tl.camera.enabled = true;
        cam.enabled = true;
        const Camera3D c = cam.camera(at);
        // Base derecha y arriba de la cámara a partir de su cuaternión
        const Mat4 R = mat4FromQuat(c.rot);
        const float rx = R.at(0, 0), ry = R.at(0, 1), rz = R.at(0, 2);
        const float ux = R.at(1, 0), uy = R.at(1, 1), uz = R.at(1, 2);
        const float mx = -dxPx * rx + dyPx * ux;
        const float my = -dxPx * ry + dyPx * uy;
        const float mz = -dxPx * rz + dyPx * uz;
        auto shiftP = [&](Property<float>& p, float delta) {
            const float val = p.evaluate(at) + delta;
            if (isAnimated(p)) { const auto* k = keyAt(p, at); p.setKey(k ? k->t : at, val, k ? k->mode : Interp::Linear); }
            else p.setKeys({{0, val, Interp::Linear}});
        };
        shiftP(cam.posX, mx); shiftP(cam.posY, my); shiftP(cam.posZ, mz);
        shiftP(cam.poiX, mx); shiftP(cam.poiY, my); shiftP(cam.poiZ, mz);
        return true;
    });
}

bool EditSession::dollyCamera(float dzPx, TimeUs at) {
    if (!std::isfinite(dzPx)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        ClipId owner = 0;
        Camera3DData& cam = *editingCameraMut(tl, at, &owner);
        if (!owner) tl.camera.enabled = true;
        cam.enabled = true;
        const float px = cam.poiX.evaluate(at), py = cam.poiY.evaluate(at), pz = cam.poiZ.evaluate(at);
        const float cx = cam.posX.evaluate(at), cy = cam.posY.evaluate(at), cz = cam.posZ.evaluate(at);
        float dx = cx - px, dy = cy - py, dz = cz - pz;
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist < 10.f) { dx = 0.f; dy = 0.f; dz = -1158.f; dist = 1158.f; }
        const float newDist = std::clamp(dist + dzPx, 120.f, 8000.f);
        const float ratio = newDist / dist;
        auto setP = [&](Property<float>& p, float val) {
            if (isAnimated(p)) { const auto* k = keyAt(p, at); p.setKey(k ? k->t : at, val, k ? k->mode : Interp::Linear); }
            else p.setKeys({{0, val, Interp::Linear}});
        };
        setP(cam.posX, px + dx * ratio);
        setP(cam.posY, py + dy * ratio);
        setP(cam.posZ, pz + dz * ratio);
        return true;
    });
}

// La pista que "cede": su audio baja cuando hay voz (sidechain).
void EditSession::setTrackDucked(TrackId track, bool ducked, bool isAudio) {
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Track* t = tl.findTrackMut(isAudio, track);
        if (!t || t->ducked == ducked) return false;
        t->ducked = ducked;
        return true;
    });
}

bool EditSession::setLayerTransition(TrackId track, bool in, LayerTransition type, TimeUs durationUs) {
    const TimeUs dur = std::clamp<TimeUs>(durationUs, 50'000, 10'000'000);
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Track* t = tl.findTrackMut(false, track);   // solo las capas de vídeo
        if (!t) return false;
        LayerTransition& kind = in ? t->layerIn : t->layerOut;
        TimeUs& d = in ? t->layerInUs : t->layerOutUs;
        if (kind == type && (type == LayerTransition::None || d == dur)) return false;
        kind = type;
        if (type != LayerTransition::None) d = dur;
        return true;
    });
}

void EditSession::setClipSidechain(ClipId id, int duckRole, ClipId sourceClipId) {
    const int role = std::clamp(duckRole, 0, 2);
    const ClipId src = (sourceClipId == id) ? 0 : sourceClipId;
    store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        if (!c || (c->duckRole == role && c->sidechainSourceId == src)) return false;
        c->duckRole = role;
        c->sidechainSourceId = src;
        return true;
    });
}

// ── propiedades animables ─────────────────────────────────────────────
bool EditSession::isAnimated(const Property<float>& p) {
    const auto& k = p.keys();
    return k.size() >= 2 || (k.size() == 1 && k.front().t != 0);
}

// Fuente única de verdad para nombre → Property<float>* (ver declaración en
// edit_session.h). El estudio la reutiliza: antes había un switch copiado en
// setKeyAt, otro en la gráfica y otro en Easy Ease, y el audio añadido aquí
// quedaba mudo en esas rutas.
// Fase B1: las CAPAS DE CÁMARA animan su dato de cámara con los MISMOS
// nombres que la cámara de la composición (pos_x, pos_z, poi_x, fov…, la
// tabla de camera3DPropByName ✓). No entra en kAnimProps: esa es la tabla
// compartida con Android (que no tiene capas de cámara) y ahí «pos_x» es la
// posición NDC de la capa; en una capa de cámara es la posición de la
// cámara, en píxeles del lienzo. Lo decide el PAPEL del clip, de modo que
// la cámara se anima con las herramientas de cualquier capa ✓.
std::vector<Property<float>*> EditSession::resolveAnimPropsC(Clip& c, const std::string& prop) {
    if (!c.cam) return {};
    return {camera3DPropByName(*c.cam, prop)};
}

std::vector<Property<float>*> EditSession::resolveAnimProps(Clip& c, int fxIndex, const std::string& prop) {
    if (fxIndex >= 0) {
        if (size_t(fxIndex) >= c.fxChain.size()) return {};
        auto& params = c.fxChain[size_t(fxIndex)]->params();
        auto it = params.find(prop);
        return it == params.end() ? std::vector<Property<float>*>{} : std::vector<Property<float>*>{it->second};
    }
    // Fase B1: una capa de cámara solo lleva las propiedades de cámara.
    if (c.cam) return resolveAnimPropsC(c, prop);
    // La tabla compartida con Android (core/timeline/anim_props.h).
    const AnimPropSpec* spec = findAnimProp(prop);
    if (spec) {
        if (spec->second) return {spec->first(c), spec->second(c)};
        return {spec->first(c)};
    }
    // Propiedades dinámicas animables (modelos 3D m3d_*, máscaras mask_*, recorte de trazados trim_*).
    if (prop.rfind("m3d_", 0) == 0 || prop.rfind("mask_", 0) == 0)
        return {&c.customProps[prop]};
    if (prop.rfind("trim_", 0) == 0) {
        auto it = c.customProps.find(prop);
        if (it == c.customProps.end()) {
            const bool isEnd = prop.size() >= 4 && prop.compare(prop.size() - 4, 4, "_end") == 0;
            it = c.customProps.emplace(prop, Property<float>{isEnd ? 1.0f : 0.0f}).first;
        }
        return {&it->second};
    }
    return {};
}

// Todas las propiedades animables del clip (visual + audio) para prop "*":
// F9 «suavizar todos los keyframes» y «A todas» del inspector alcanzan también
// a las claves de audio, no solo a las visuales. En las capas de cámara B1:
// las de la cámara (las demás no significan nada ahí).
std::vector<Property<float>*> EditSession::allAnimProps(Clip& c) {
    if (c.cam) {
        std::vector<Property<float>*> out;
        out.reserve(14);
        const char* names[] = {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                               "rot_x", "rot_y", "rot_z", "fov",
                               "dof_focus", "dof_aperture", "dof_blur", "iris_rotation"};
        for (const char* n : names)
            if (auto* p = resolveAnimPropsC(c, n).front(); p) out.push_back(p);
        return out;
    }
    if (c.light) {
        std::vector<Property<float>*> out;
        out.reserve(16);
        const char* names[] = {"light_type", "pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                               "intensity", "ambient", "specular", "shininess", "cone_angle",
                               "cone_feather", "fill_intensity", "color_r", "color_g", "color_b",
                               "casts_shadows", "shadow_darkness"};
        for (const char* n : names)
            if (auto* p = resolveLightProp(*c.light, n); p) out.push_back(p);
        return out;
    }
    std::vector<Property<float>*> out;
    out.reserve(kAnimProps.size() + c.customProps.size());
    for (const auto& s : kAnimProps)
        if (!s.isAlias()) out.push_back(s.first(c));
    for (auto& kv : c.customProps)
        out.push_back(&kv.second);
    return out;
}

// Variante de lectura: mismos miembros, const (el modelo QML solo mira las
// claves, no las toca). La tabla da punteros mutables; aquí no se escribe.
std::vector<const Property<float>*> EditSession::allAnimProps(const Clip& c) {
    if (c.cam) {
        std::vector<const Property<float>*> out;
        out.reserve(14);
        const char* names[] = {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                               "rot_x", "rot_y", "rot_z", "fov",
                               "dof_focus", "dof_aperture", "dof_blur", "iris_rotation"};
        for (const char* n : names)
            if (auto* p = resolveAnimPropsC(const_cast<Clip&>(c), n).front(); p) out.push_back(p);
        return out;
    }
    if (c.light) {
        std::vector<const Property<float>*> out;
        out.reserve(19);
        const char* names[] = {"light_type", "pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                               "intensity", "ambient", "specular", "shininess", "cone_angle",
                               "cone_feather", "fill_intensity", "color_r", "color_g", "color_b",
                               "casts_shadows", "shadow_darkness"};
        for (const char* n : names)
            if (auto* p = resolveLightProp(*const_cast<Clip&>(c).light, n); p) out.push_back(p);
        return out;
    }
    std::vector<const Property<float>*> out;
    out.reserve(kAnimProps.size() + c.customProps.size());
    for (const auto& s : kAnimProps)
        if (!s.isAlias()) out.push_back(s.first(const_cast<Clip&>(c)));
    for (const auto& kv : c.customProps)
        out.push_back(&kv.second);
    return out;
}

bool EditSession::setProperty(ClipId id, int fxIndex, const std::string& prop, float value, TimeUs at) {
    if (!std::isfinite(value)) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        if (!c) return false;
        auto props = resolveAnimProps(*c, fxIndex, prop);
        if (props.empty()) return false;
        for (auto* p : props) {
            if (isAnimated(*p)) {
                const auto* k = keyAt(*p, at);
                p->setKey(k ? k->t : at, value, k ? k->mode : Interp::Linear);
            } else {
                p->setKeys({{0, value, Interp::Linear}});
            }
        }
        return true;
    });
}

bool EditSession::nudgeClip(ClipId id, double dx, double dy, double stepX, double stepY, TimeUs at) {
    if (dx == 0.0 && dy == 0.0) return false;
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        // Fase B1: el arrastre del lienzo no mueve las capas de cámara (su
        // posición es de cámara, en píxeles y con otro semántico).
        if (!c || c->cam) return false;
        if (dx != 0.0) {
            const float v = c->px.evaluate(at) + float(dx * stepX);
            auto* p = resolveAnimProps(*c, -1, "pos_x").front();
            if (isAnimated(*p)) {
                const auto* k = keyAt(*p, at);
                p->setKey(k ? k->t : at, v, k ? k->mode : Interp::Linear);
            } else {
                p->setKeys({{0, v, Interp::Linear}});
            }
        }
        if (dy != 0.0) {
            const float v = c->py.evaluate(at) + float(dy * stepY);
            auto* p = resolveAnimProps(*c, -1, "pos_y").front();
            if (isAnimated(*p)) {
                const auto* k = keyAt(*p, at);
                p->setKey(k ? k->t : at, v, k ? k->mode : Interp::Linear);
            } else {
                p->setKeys({{0, v, Interp::Linear}});
            }
        }
        return true;
    });
}

bool EditSession::toggleKeyframe(ClipId id, int fxIndex, const std::string& prop, TimeUs at) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        if (!c) return false;
        auto props = resolveAnimProps(*c, fxIndex, prop);
        if (props.empty()) return false;
        // Una clave en t = 0 significa "valor fijo": si el cabezal está ahí, se
        // pone la clave 1 µs después para que la propiedad quede animada.
        const TimeUs t = at == 0 ? 1 : at;
        const bool removing = isAnimated(*props.front()) && keyAt(*props.front(), at);
        for (auto* p : props) {
            if (removing) {
                if (const auto* k = keyAt(*p, at)) p->removeKey(k->t);
            } else {
                const float v = p->evaluate(at);
                if (!isAnimated(*p)) p->setKeys({{t, v, Interp::Linear}});
                else p->setKey(t, v, Interp::Linear);
            }
        }
        return true;
    });
}

bool EditSession::resetProperty(ClipId id, int fxIndex, const std::string& prop) {
    return store_.editTrackedIf([&](Timeline& tl) -> bool {
        Clip* c = findMut(tl, id);
        if (!c) return false;
        auto props = resolveAnimProps(*c, fxIndex, prop);
        if (props.empty()) return false;
        if (fxIndex < 0 && prop.rfind("trim_", 0) == 0) {
            const bool isEnd = prop.size() >= 4 && prop.compare(prop.size() - 4, 4, "_end") == 0;
            *props.front() = Property<float>{isEnd ? 1.0f : 0.0f};
            return true;
        }
        for (auto* p : props) p->setKeys({});
        return true;
    });
}

// ── gestos e historial ────────────────────────────────────────────────
bool EditSession::beginGesture() {
    if (gesture_) return false;
    // El gesto lleva su propio nombre: el que estivera pendiente de otra
    // acción (una orden que va a editar) no se pisa con el del gesto.
    gestureLabel_.clear();
    gesture_ = store_.beginPreview();
    return gesture_;
}

bool EditSession::beginGesture(const std::string& label) {
    if (gesture_) return false;
    gestureLabel_ = label;
    gesture_ = store_.beginPreview();
    if (!gesture_) gestureLabel_.clear();
    return gesture_;
}

void EditSession::endGesture(bool commit) {
    if (!gesture_) return;
    store_.finishPreview(commit, gestureLabel_);
    gestureLabel_.clear();
    gesture_ = false;
}

bool EditSession::undo() { if (gesture_) endGesture(true); return store_.undo(); }
bool EditSession::redo() { if (gesture_) endGesture(true); return store_.redo(); }

} // namespace dcore
