#include "timeline.h"
#include <utility>
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace dcore {

TrackId Timeline::addVideoTrack(TrackType type) {
    video_.push_back(std::make_unique<Track>(type));
    return TrackId(video_.size() - 1);
}

TrackId Timeline::addAudioTrack() {
    audio_.push_back(std::make_unique<Track>(TrackType::Audio));
    return TrackId(audio_.size() - 1);
}

Track* Timeline::track(std::vector<std::unique_ptr<Track>>& v, TrackId id) {
    return id < v.size() ? v[id].get() : nullptr;
}

// FASE 5 (2026-09-26) · RIPPLE SINCRONIZADO. Cuando el track Main se contrae o
// expande (ripple delete, trim derecho, cambio de velocidad), todo lo que
// empieza en o después de `from` en los DEMÁS tracks (capas, textos,
// subtítulos, efectos, audio) se desplaza `delta` con él — sin esto, los
// subtítulos quedaban desfasados de la voz y las capas de su plano.
// Reglas: (1) lo que empieza antes de `from` no se toca (p.ej. una música de
// fondo que cruza el corte); (2) al contraer, el desplazamiento de cada track
// se limita al hueco libre para respetar el invariante "sin solapes" — si no
// cabe entero, ese track se corre lo que puede y nunca pisa al anterior;
// (3) el orden relativo se conserva, así que no hace falta reordenar.
void Timeline::rippleLinkedTracks(const Track* origin, TimeUs from, TimeUs delta) {
    // Cualquier pista arrastra a las demás (sincronía); las bloqueadas no se mueven.
    if (!origin || delta == 0) return;
    for (auto* tracks : {&video_, &audio_}) for (auto& tp : *tracks) {
        Track* t = tp.get();
        if (!t || t == origin || t->locked || t->clips_.empty()) continue;
        TimeUs stayEnd = 0;
        size_t first = t->clips_.size();
        for (size_t i = 0; i < t->clips_.size(); ++i) {
            const Clip& c = *t->clips_[i];
            if (c.start >= from) { if (first == t->clips_.size()) first = i; }
            else stayEnd = std::max(stayEnd, c.end());
        }
        if (first == t->clips_.size()) continue;
        TimeUs d = delta;
        if (d < 0) {
            const TimeUs room = t->clips_[first]->start - stayEnd;
            d = std::max(d, -std::max<TimeUs>(0, room));
        }
        if (d == 0) continue;
        for (size_t i = first; i < t->clips_.size(); ++i)
            if (t->clips_[i]->start >= from) t->clips_[i]->moveTo(t->clips_[i]->start + d);
        std::stable_sort(t->clips_.begin(), t->clips_.end(),
            [](const auto& a, const auto& b) { return a->start < b->start; });
        t->refreshTransitions();
    }
}

// Cuánto se pueden correr hacia atrás, a la vez, todas las pistas
// desbloqueadas (menos origin) sin pisar nada: el mínimo de sus huecos.
static TimeUs rippleRoom(const std::vector<std::unique_ptr<Track>>& video,
                         const std::vector<std::unique_ptr<Track>>& audio,
                         const Track* origin, TimeUs from, TimeUs want) {
    TimeUs d = want;
    for (auto* tracks : {&video, &audio}) for (auto& tp : *tracks) {
        const Track* t = tp.get();
        if (!t || t == origin || t->locked || t->clips_.empty()) continue;
        TimeUs stayEnd = 0, firstStart = -1;
        for (auto& c : t->clips_) {
            if (c->start >= from) { if (firstStart < 0) firstStart = c->start; }
            else stayEnd = std::max(stayEnd, c->end());
        }
        if (firstStart >= 0) d = std::min(d, std::max<TimeUs>(0, firstStart - stayEnd));
    }
    return d;
}

ClipId Timeline::nextClipId() const {
    uint64_t next = 1;
    for (const auto* tracks : {&video_, &audio_})
        for (const auto& t : *tracks) for (const auto& c : t->clips_)
            next = std::max(next, uint64_t(c->id) + 1);
    if (next > INT32_MAX) throw std::overflow_error("No quedan identificadores de clips");
    return static_cast<ClipId>(next);
}

Clip* Timeline::addClip(TrackId tr, std::unique_ptr<Clip> c, bool isAudioTrack, bool overwrite) {
    Track* t = track(isAudioTrack ? audio_ : video_, tr);
    if (!t || !c) return nullptr;
    if (c->start < 0 || c->in < 0 || c->duration <= 0 ||
        c->start > std::numeric_limits<TimeUs>::max() - c->duration)
        throw std::invalid_argument("Clip con tiempos inválidos");
    const ClipId next = nextClipId();
    if (c->id == 0) c->id = next;
    else {
        if (c->id > INT32_MAX) throw std::invalid_argument("Identificador de clip inválido");
        for (const auto* tracks : {&video_, &audio_})
            for (const auto& existing : *tracks)
                if (existing->find(c->id)) throw std::invalid_argument("Identificador de clip duplicado");
    }
    // insert() can also split a neighbour; those fragments share the global ID space.
    t->reserveClipIds(next);
    if (!overwrite) {
        t->reserveClipIds(c->id + 1);
        auto position = std::upper_bound(t->clips_.begin(), t->clips_.end(), c->start,
            [](TimeUs start, const auto& existing) { return start < existing->start; });
        return t->clips_.insert(position, std::move(c))->get();
    }
    return t->insert(std::move(c));
}

Clip* Timeline::splitAt(TrackId tr, TimeUs t) {
    Track* tk = track(video_, tr);
    if (!tk) return nullptr;
    Clip* c = tk->clipAt(t);
    if (!c || t <= c->start || t >= c->end()) return nullptr; // corte dentro del clip
    auto right = c->splitAt(t);
    right->id = nextClipId();
    c->duration = t - c->start;                               // izquierdo se recorta
    // 'right' (copiado vía Clip's copy ctor) heredó la transición hacia el
    // vecino ORIGINAL — correcto, sigue pegado a él. 'c' (izquierdo) ahora
    // linda con 'right' en un corte nuevo que nadie autoró como transición,
    // así que se limpia para no arrastrar una transición fantasma.
    c->transitionOutType = 0;
    c->transitionOutDurationUs = 0;
    return addClip(tr, std::move(right), false, /*overwrite=*/false);
}

Clip* Timeline::splitClipAt(ClipId id, TimeUs t) {
    auto trySplit = [&](std::vector<std::unique_ptr<Track>>& tracks, bool audio) -> Clip* {
        for (size_t index = 0; index < tracks.size(); ++index) {
            auto& tk = tracks[index];
            Clip* c = tk->find(id);
            if (!c) continue;
            if (t <= c->start || t >= c->end()) return nullptr; // playhead fuera del clip
            auto right = c->splitAt(t);
            right->id = nextClipId();
            c->duration = t - c->start;
            c->transitionOutType = 0;
            c->transitionOutDurationUs = 0;
            return addClip(static_cast<TrackId>(index), std::move(right), audio, /*overwrite=*/false);
        }
        return nullptr;
    };
    if (auto* r = trySplit(video_, false)) return r;
    return trySplit(audio_, true);
}

void Timeline::moveVideoTrack(TrackId fromIdx, TrackId toIdx) {
    if (fromIdx >= video_.size() || toIdx >= video_.size() || fromIdx == toIdx) return;
    auto t = std::move(video_[fromIdx]);
    video_.erase(video_.begin() + fromIdx);
    video_.insert(video_.begin() + toIdx, std::move(t));
}

void Timeline::swapVideoTracks(TrackId a, TrackId b) {
    if (a >= video_.size() || b >= video_.size() || a == b) return;
    std::swap(video_[a], video_[b]);
}

bool Timeline::moveClip(TrackId from, TrackId to, ClipId id, TimeUs newStart) {
    if (from == to) {
        Track* t = track(video_, from);
        if (t) t->reserveClipIds(nextClipId());
        return t ? t->moveClip(id, std::max<TimeUs>(0, newStart)) : false;
    }
    Track* a = track(video_, from);
    Track* b = track(video_, to);
    if (!a || !b) return false;
    b->reserveClipIds(nextClipId());
    auto c = a->remove(id);
    if (!c) return false;
    c->moveTo(std::max<TimeUs>(0, newStart));
    b->insert(std::move(c));
    return true;
}

bool Timeline::removeClip(TrackId tr, ClipId id, bool ripple, bool isAudioTrack) {
    Track* t = track(isAudioTrack ? audio_ : video_, tr);
    if (!t) return false;
    auto c = t->remove(id);
    if (!c) return false;
    if (ripple) { // posteriores se desplazan a ocupar el hueco
        const bool fromMain = !isAudioTrack && t->type() == TrackType::Main;
        const TimeUs d = fromMain ? c->duration : rippleRoom(video_, audio_, t, c->end(), c->duration);
        for (auto& other : t->clips_)
            if (other->start >= c->end()) other->moveTo(other->start - d);
        if (fromMain) {
            // Limpieza de huérfanos: cualquier clip en OTRAS pistas que viva
            // ENTERO dentro del tramo borrado se va con él. La propia pista
            // origen se excluye: sus clips posteriores ya corrieron al hueco
            // (líneas de arriba) y el que quedó pegado al hueco coincide
            // EXACTO con el tramo borrado — sin esta exclusión, el ripple
            // borraba el clip que venía a la vez que creaba el hueco.
            for (auto& tp : video_) {
                if (!tp || tp.get() == t) continue;
                std::vector<ClipId> orphans;
                for (auto& k : tp->clips_)
                    if (k->start >= c->start && k->end() <= c->end())
                        orphans.push_back(k->id);
                for (ClipId oid : orphans) tp->remove(oid);
            }
        }
        rippleLinkedTracks(t, c->end(), -d);
    }
    return true;
}

bool Timeline::setClipSpeed(ClipId id, double speed, TimeUs sourceDuration) {
    if (!std::isfinite(speed) || speed < .25 || speed > 8 || sourceDuration <= 0) return false;
    for (auto* tracks : {&video_, &audio_}) for (auto& track : *tracks) {
        Clip* c = track->find(id);
        if (!c || c->sourceType != SourceType::Video) continue;
        // Retiming changes the duration of the chosen footage, not its out-point.
        TimeUs span = std::min(c->timeMap.toSource(c->duration), sourceDuration - c->in);
        if (span <= 0) return false;
        long double desired = static_cast<long double>(span) / speed;
        TimeUs available = c->duration + (std::numeric_limits<TimeUs>::max() - track->duration());
        if (desired >= static_cast<long double>(available)) return false;
        TimeUs newDuration = static_cast<TimeUs>(desired);
        if (newDuration < 1) return false;
        TimeUs oldEnd = c->end(), delta = newDuration - c->duration;
        // Preserve all chosen footage. Later clips and their animations ripple
        // together, keeping intentional gaps instead of truncating this clip.
        for (auto& next : track->clips_)
            if (next->id != id && next->start >= oldEnd) next->moveTo(next->start + delta);
        c->timeMap.setConstant(speed);
        c->duration = newDuration;
        std::stable_sort(track->clips_.begin(), track->clips_.end(),
            [](const auto& a, const auto& b) { return a->start < b->start; });
        track->refreshTransitions();
        rippleLinkedTracks(track.get(), oldEnd, delta);
        return true;
    }
    return false;
}

bool Timeline::trimClip(ClipId id, bool left, TimeUs boundary, TimeUs sourceDuration) {
    for (auto* tracks : {&video_, &audio_}) for (auto& track : *tracks) {
        for (size_t idx = 0; idx < track->clips_.size(); ++idx) {
            Clip& c = *track->clips_[idx];
            if (c.id != id) continue;
            const TimeUs minimum = std::min<TimeUs>(100'000, c.duration);
            const TimeUs oldStart = c.start, oldEnd = c.end();
            if (left) {
                TimeUs lower = 0;
                if (c.sourceType == SourceType::Video) {
                    auto earliest = c.timeMap.timelineForSource(-c.in);
                    if (!earliest) return false;
                    lower = std::max<TimeUs>(lower, c.start + *earliest);
                }
                TimeUs upper = oldEnd - minimum;
                if (lower > upper) return false;
                TimeUs next = std::clamp(boundary, lower, upper);
                if (next == oldStart) return false;
                TimeUs cut = next - oldStart;
                if (c.sourceType == SourceType::Video) {
                    c.in = std::max<TimeUs>(0, c.in + c.timeMap.toSource(cut));
                    c.timeMap = c.timeMap.trimLeft(cut);
                }
                c.start = next; c.duration = oldEnd - next;
                // Recortar la CABERA acorta el clip por su final: el material
                // que se quita es el de delante, y el clip se queda pegado a
                // lo que tenía detrás. Los clips POSTERIORES NO se mueven
                // (como en Premiere sin ripple): antes se desplazaban hacia
                // la izquierda y se metían DENTRO del clip recortado, lo que
                // rompía el invariante de "sin solapes" (wellFormed) y
                // solapaba el material. El hueco que abre el recorte queda
                // delante, que es donde está el material que se quitó.
                std::stable_sort(track->clips_.begin(), track->clips_.end(),
                    [](const auto& a, const auto& b) { return a->start < b->start; });
            } else {
                TimeUs upper = std::numeric_limits<TimeUs>::max() - c.start;
                if (c.sourceType == SourceType::Video && sourceDuration > 0) {
                    auto latest = c.timeMap.timelineForSource(sourceDuration - c.in);
                    if (!latest) return false;
                    upper = std::min(upper, *latest);
                }
                // Leave room for the suffix when rippling a very long timeline.
                upper = std::min(upper, c.duration + (std::numeric_limits<TimeUs>::max() - track->duration()));
                if (upper < minimum) return false;
                TimeUs nextDuration = std::clamp(std::max<TimeUs>(0, boundary) - c.start, minimum, upper);
                TimeUs delta = nextDuration - c.duration;
                if (delta == 0) return false;
                c.duration = nextDuration;
                for (size_t i = idx + 1; i < track->clips_.size(); ++i)
                    if (track->clips_[i]->start >= oldEnd)
                        track->clips_[i]->moveTo(track->clips_[i]->start + delta);
                std::stable_sort(track->clips_.begin(), track->clips_.end(),
                    [](const auto& a, const auto& b) { return a->start < b->start; });
                rippleLinkedTracks(track.get(), oldEnd, delta);
            }
            track->refreshTransitions();
            return true;
        }
    }
    return false;
}

// ── roll y slide (como Premiere) ───────────────────────────────────────
// El recorte normal (trimClip) PROPAGA: si se alarga un clip, los de detrás
// se mueven. Por eso no puede expresar un roll (la unión entre dos clips
// pegados se mueve y los dos cambian de longitud, sin que nada más se
// mueva) ni un slide (el clip se desliza y sus vecinos se estiran). Son
// operaciones propias, y viven aquí: la verdad de los datos es del núcleo.

bool Timeline::rollClips(ClipId leftId, ClipId rightId, TimeUs boundary) {
    for (auto* tracks : {&video_, &audio_}) for (auto& track : *tracks) {
        Clip* left = nullptr;
        Clip* right = nullptr;
        for (auto& c : track->clips_) {
            if (c->id == leftId) left = c.get();
            else if (c->id == rightId) right = c.get();
        }
        if (!left || !right) continue;
        // Los dos tienen que estar pegados (la unión se mueve, no se crea).
        if (std::llabs(left->end() - right->start) > 1) return false;
        const TimeUs minLen = 100'000;   // un clip no puede quedarse sin nada
        // La unión no puede pasar del final del izquierdo ni del principio
        // del derecho (uno se quedaría sin longitud).
        const TimeUs lo = left->start + minLen;
        const TimeUs hi = right->end() - minLen;
        if (lo > hi) return false;
        const TimeUs next = std::clamp(boundary, lo, hi);
        const TimeUs unionStart = left->end();
        if (next == unionStart) return false;

        // El izquierdo se estira (o se encoge) por la derecha.
        left->duration = next - left->start;
        // El derecho se recorta por la izquierda: su final no se mueve, así
        // que hay que adelantar su entrada en la fuente.
        const TimeUs rightOldEnd = right->end();
        const TimeUs cut = next - right->start;
        if (right->sourceType == SourceType::Video) {
            right->in = std::max<TimeUs>(0, right->in + right->timeMap.toSource(cut));
            right->timeMap = right->timeMap.trimLeft(cut);
        }
        right->start = next;
        right->duration = rightOldEnd - next;
        track->refreshTransitions();
        return true;
    }
    return false;
}

bool Timeline::slideClip(ClipId id, TimeUs newStart) {
    for (auto* tracks : {&video_, &audio_}) for (auto& track : *tracks) {
        Clip* mid = nullptr;
        for (auto& c : track->clips_) if (c->id == id) { mid = c.get(); break; }
        if (!mid) continue;
        // Los vecinos pegados: el de antes y el de después.
        Clip* prev = nullptr;
        Clip* next = nullptr;
        for (auto& c : track->clips_) {
            if (c->id == id) continue;
            if (std::llabs(c->end() - mid->start) <= 1) prev = c.get();
            else if (std::llabs(c->start - mid->end()) <= 1) next = c.get();
        }
        if (!prev || !next) return false;   // sin los dos no hay slide
        const TimeUs minLen = 100'000;
        const TimeUs delta = newStart - mid->start;
        if (delta == 0) return false;
        // Ni el anterior ni el siguiente pueden quedarse sin longitud.
        if (prev->duration + delta < minLen) return false;
        if (next->duration - delta < minLen) return false;

        // El anterior se estira por la derecha (su entrada en la fuente no
        // se toca: lo que se mueve es su final).
        prev->duration += delta;
        // El clip deslizado se mueve entero.
        mid->start = newStart;
        // El siguiente se encoge por la izquierda: hay que adelantar su
        // entrada en la fuente.
        if (next->sourceType == SourceType::Video) {
            next->in = std::max<TimeUs>(0, next->in + next->timeMap.toSource(delta));
            next->timeMap = next->timeMap.trimLeft(delta);
        }
        next->start = next->start + delta;
        next->duration -= delta;
        track->refreshTransitions();
        return true;
    }
    return false;
}

TimeUs Timeline::duration() const {
    // Incluye audioTracks_: un clip de música que se extiende más allá del
    // último clip de video define el fin real del proyecto (playback, scrub
    // y export clampa contra este valor — ver Engine::tickPlayback,
    // previewScrub y Exporter). Antes solo se miraba video_, y la cola de
    // audio posterior al último video se truncaba silenciosamente.
    TimeUs d = 0;
    for (auto& t : video_) d = std::max(d, t->duration());
    for (auto& t : audio_) d = std::max(d, t->duration());
    return d;
}

} // namespace dcore
