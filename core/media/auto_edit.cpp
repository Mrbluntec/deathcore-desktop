// ESCRITORIO · Auto-edición determinista (implementación).
#include "auto_edit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace dcore::media {
namespace {

constexpr double kEps = 1e-6;
constexpr TimeUs kMinClipDurUs = 100'000; // igual que en el motor

// Un número corto y legible para el motivo de la acción.
std::string num(double v, int dec = 2) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", dec, v);
    return buf;
}

// Los clips de las pistas que entran en la regla, pista por pista y en el
// orden de la línea de tiempo. El clip de referencia (la música) queda fuera
// de la regla, pero cuenta: la pista no puede quedar con menos de dos clips.
struct TrackClips {
    std::vector<Clip*> clips;
    size_t total = 0;
};

std::vector<TrackClips> clipsOf(const Timeline& tl, const RuleScope& scope) {
    std::vector<TrackClips> out;
    auto add = [&](const auto& tracks) {
        for (const auto& t : tracks) {
            TrackClips tc;
            tc.total = t->clips_.size();
            for (auto& c : t->clips_)
                if (c->id != scope.skipClipId) tc.clips.push_back(c.get());
            if (!tc.clips.empty()) out.push_back(std::move(tc));
        }
    };
    if (scope.video) add(tl.videoTracks());
    if (scope.audio) add(tl.audioTracks());
    return out;
}

// El plano que más se solapa con el clip y, a igualdad de solape, el mejor
// puntuado. Sin solape no hay plano: el clip no se toca.
const Shot* shotOf(const Clip& c, const std::vector<Shot>& shots) {
    const double a = double(c.start) / 1e6;
    const double b = double(c.end()) / 1e6;
    const Shot* best = nullptr;
    double bestOverlap = 0.0;
    for (const Shot& s : shots) {
        const double ov = std::min(b, s.end) - std::max(a, s.start);
        if (ov <= kEps) continue;
        if (!best || ov > bestOverlap + kEps || (std::fabs(ov - bestOverlap) <= kEps && s.score > best->score)) {
            best = &s;
            bestOverlap = ov;
        }
    }
    return best;
}

// El instante de la FUENTE dentro del clip, en el tiempo de la línea de
// tiempo. Lo dice el mapa de tiempo del clip, que puede tener velocidad
// variable: el cálculo es lineal sólo cuando la velocidad es 1.
double timelineOfSource(const Clip& c, double sourceSeconds) {
    const double inSeconds = double(c.in) / 1e6;
    const auto local = c.timeMap.timelineForSource(TimeUs(std::llround((sourceSeconds - inSeconds) * 1e6)));
    if (!local) return double(c.start) / 1e6; // el mapa no vale: el clip entero
    return double(c.start + *local) / 1e6;
}

// ── La mecánica del motor, en miniature ─────────────────────────────────
// El recorte del motor PROPAGA: al acortar un clip, los clips posteriores
// se desplazan para cerrar el hueco. Y al desplazarse una pista, las demás
// la siguen (sincronía), salvo las bloqueadas. Aquí se reproduce el motor
// casi línea a línea —los mismos topes, el mismo orden— para que lo que el
// plan dice sea lo que de verdad sale cuando se aplica.
//
// La sincronía NO se copia: se LLAMA a la del motor
// (`Timeline::rippleLinkedTracks`), que es pública por eso. Copiarla era
// dejar dos versiones de la misma regla —la que anuncia el plan y la que
// ejecuta el motor— con la deriva entre las dos en silencio.

void trimLeft(Clip* c, TimeUs boundary) {
    const TimeUs minimum = std::min<TimeUs>(kMinClipDurUs, c->duration);
    const TimeUs oldStart = c->start, oldEnd = c->end();
    TimeUs lower = 0;
    if (c->sourceType == SourceType::Video) {
        const auto earliest = c->timeMap.timelineForSource(-c->in);
        if (!earliest) return;
        lower = std::max<TimeUs>(lower, c->start + *earliest);
    }
    const TimeUs upper = oldEnd - minimum;
    if (lower > upper) return;
    const TimeUs next = std::clamp(boundary, lower, upper);
    if (next == oldStart) return;
    const TimeUs cut = next - oldStart;
    if (c->sourceType == SourceType::Video) {
        c->in = std::max<TimeUs>(0, c->in + c->timeMap.toSource(cut));
        c->timeMap = c->timeMap.trimLeft(cut);
    }
    c->start = next;
    c->duration = oldEnd - next;
    // Recortar la cabeza NO mueve a los clips posteriores (ni a las demás
    // pistas): el motor deja el hueco delante, que es el material que se
    // quitó. Antes se desplazaban y se metían dentro del clip recortado.
}

void trimRight(Timeline& tl, Track* tr, Clip* c, TimeUs boundary, TimeUs sourceDuration) {
    const TimeUs minimum = std::min<TimeUs>(kMinClipDurUs, c->duration);
    const TimeUs oldEnd = c->end();
    TimeUs upper = std::numeric_limits<TimeUs>::max() - c->start;
    if (c->sourceType == SourceType::Video && sourceDuration > 0) {
        const auto latest = c->timeMap.timelineForSource(sourceDuration - c->in);
        if (!latest) return;
        upper = std::min(upper, *latest);
    }
    upper = std::min(upper, c->duration + (std::numeric_limits<TimeUs>::max() - tr->duration()));
    if (upper < minimum) return;
    const TimeUs nextDuration = std::clamp(std::max<TimeUs>(0, boundary) - c->start, minimum, upper);
    const TimeUs delta = nextDuration - c->duration;
    if (delta == 0) return;
    c->duration = nextDuration;
    for (auto& other : tr->clips_)
        if (other.get() != c && other->start >= oldEnd) other->moveTo(other->start + delta);
    tl.rippleLinkedTracks(tr, oldEnd, delta);
}

// El motor, al mover un clip, lo quita de la pista, lo coloca sin solapar
// (acortándolo si no cabe) y lo vuelve a insertar. Aquí igual.
void moveToMirroring(Track* tr, Clip* c, TimeUs newStart) {
    TimeUs ns = std::max<TimeUs>(newStart, 0);
    TimeUs dur = c->duration;
    for (int guard = 0; guard < 256; ++guard) {
        const Clip* prev = nullptr;
        const Clip* next = nullptr;
        for (const auto& o : tr->clips_) {
            if (o.get() == c) continue;
            if (o->start >= ns) {
                if (!next || o->start < next->start) next = o.get();
            } else if (!prev || o->end() > prev->end()) {
                prev = o.get();
            }
        }
        if (prev) {
            const TimeUs lo = prev->end();
            if (ns < lo) {
                ns = lo;
                continue;
            }
        }
        if (next && ns + dur > next->start) {
            const TimeUs gap = next->start - ns;
            if (gap >= kMinClipDurUs) {
                dur = gap;
                break;
            }
            ns = next->end();
            continue;
        }
        break;
    }
    c->duration = dur;
    c->moveTo(ns);
}

struct Found {
    Track* track = nullptr;
    Clip* clip = nullptr;
};

Found findClip(Timeline& tl, ClipId id) {
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks)
            if (auto* c = t->find(id)) return Found{t.get(), c};
    return {};
}

TimeUs sourceDurationOf(const Clip& c, const std::map<uint32_t, int64_t>& durations) {
    const auto it = durations.find(c.sourceId);
    if (it == durations.end() || it->second <= 0) return 0;
    return TimeUs(it->second);
}

void applyOne(Timeline& tl, const EditAction& a, const std::map<uint32_t, int64_t>& durations) {
    const Found f = findClip(tl, a.clipId);
    if (!f.clip) return;
    switch (a.kind) {
    case EditAction::Kind::Remove:
        // El motor borra sin propagar: el hueco lo cierra la regla de huecos.
        f.track->remove(a.clipId);
        break;
    case EditAction::Kind::Trim:
        trimLeft(f.clip, TimeUs(std::llround(a.from * 1e6)));
        trimRight(tl, f.track, f.clip, TimeUs(std::llround(a.to * 1e6)), sourceDurationOf(*f.clip, durations));
        break;
    case EditAction::Kind::CloseGap:
        moveToMirroring(f.track, f.clip, TimeUs(std::llround(a.from * 1e6)));
        break;
    case EditAction::Kind::SnapToBeat:
        trimRight(tl, f.track, f.clip, TimeUs(std::llround(a.to * 1e6)), sourceDurationOf(*f.clip, durations));
        break;
    case EditAction::Kind::KeepOrder:
        break;
    }
}

} // namespace

std::vector<EditAction> planDedupe(const Timeline& tl, double toleranceUs, const RuleScope& scope) {
    struct Item {
        Clip* clip;
        double start;
    };
    std::vector<Item> all;
    for (const auto& tc : clipsOf(tl, scope))
        for (Clip* c : tc.clips) all.push_back({c, double(c->start) / 1e6});
    // El orden de la línea de tiempo: la primera aparición es la que se
    // conserva, aunque esté en otra pista.
    std::stable_sort(all.begin(), all.end(), [](const Item& a, const Item& b) { return a.start < b.start; });

    std::vector<EditAction> actions;
    std::vector<const Item*> kept;
    const TimeUs tol = TimeUs(std::llround(toleranceUs));
    for (const Item& it : all) {
        const Clip* c = it.clip;
        if (c->sourceId == 0) continue; // texto o forma: no hay material que repetir
        const Item* twin = nullptr;
        TimeUs delta = 0;
        for (const Item* k : kept) {
            if (k->clip->sourceId != c->sourceId) continue;
            const TimeUs d = std::llabs(k->clip->in - c->in);
            if (d > tol) continue;
            twin = k;
            delta = d;
            break;
        }
        if (!twin) {
            kept.push_back(&it);
            continue;
        }
        EditAction a;
        a.kind = EditAction::Kind::Remove;
        a.clipId = c->id;
        a.from = double(c->start) / 1e6;
        a.to = double(c->end()) / 1e6;
        a.score = 1.0 - double(delta) / std::max(1.0, double(tol));
        a.reason = "repetido: el mismo tramo de la misma fuente ya sale antes (" + num(double(delta) / 1e6, 3) +
                   " s de diferencia)";
        actions.push_back(std::move(a));
    }
    return actions;
}

std::vector<EditAction> planDropWeakShots(
    const Timeline& tl, const std::vector<Shot>& shots, double minScore, const RuleScope& scope) {
    std::vector<EditAction> actions;
    for (const auto& tc : clipsOf(tl, scope)) {
        std::vector<std::pair<double, size_t>> weak;
        for (size_t i = 0; i < tc.clips.size(); ++i) {
            const Shot* s = shotOf(*tc.clips[i], shots);
            if (!s) continue; // sin medida: no se toca
            if (s->score < minScore) weak.push_back({s->score, i});
        }
        std::stable_sort(weak.begin(), weak.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        // Nunca se deja la pista con menos de dos clips: una pista vacía no
        // es un plan, es una catástrofe. Se cuenta la pista ENTERA (con la
        // música, que queda fuera de la regla pero sigue ahí).
        const size_t maxDrop = tc.total > 2 ? tc.total - 2 : 0;
        for (size_t k = 0; k < weak.size() && k < maxDrop; ++k) {
            const Clip* c = tc.clips[weak[k].second];
            EditAction a;
            a.kind = EditAction::Kind::Remove;
            a.clipId = c->id;
            a.from = double(c->start) / 1e6;
            a.to = double(c->end()) / 1e6;
            a.score = weak[k].first;
            a.reason = "plano débil: el tramo vale " + num(weak[k].first) + " y el umbral es " + num(minScore);
            actions.push_back(std::move(a));
        }
    }
    return actions;
}

std::vector<EditAction> planTrimToBestMoment(
    const Timeline& tl, const std::vector<Shot>& shots, double windowSeconds, const RuleScope& scope) {
    std::vector<EditAction> actions;
    for (const auto& tc : clipsOf(tl, scope)) {
        for (const Clip* c : tc.clips) {
            const Shot* s = shotOf(*c, shots);
            if (!s) continue;
            const double curFrom = double(c->start) / 1e6;
            const double curTo = double(c->end()) / 1e6;
            // El recorte NO sale del tramo que el clip ya ocupa.
            double from = std::max(s->bestFrom, curFrom);
            double to = std::min(s->bestTo, from + windowSeconds);
            to = std::min(to, curTo);
            if (to - from <= kEps) continue;
            if (to - from >= (curTo - curFrom) - 1e-3) continue; // no cabe: no se recorta
            EditAction a;
            a.kind = EditAction::Kind::Trim;
            a.clipId = c->id;
            a.from = from;
            a.to = to;
            a.score = s->score;
            a.reason = "el mejor momento del plano (puntuación " + num(s->score) + ")";
            actions.push_back(std::move(a));
        }
    }
    return actions;
}

std::vector<EditAction> planSnapToBeat(const Timeline& tl, const std::vector<double>& beats, double toleranceSeconds) {
    std::vector<EditAction> actions;
    if (beats.empty() || toleranceSeconds <= 0) return actions;
    std::vector<double> sorted = beats;
    std::sort(sorted.begin(), sorted.end());

    for (const auto& tc : clipsOf(tl, RuleScope{})) {
        for (size_t i = 1; i < tc.clips.size(); ++i) {
            const Clip* prev = tc.clips[i - 1];
            // El corte es donde termina el clip anterior. Se lee del estado
            // ACTUAL: si un recorte anterior movió la pista, el corte ya no
            // está donde estaba (el planificador lo aplica paso a paso).
            const double cut = double(prev->end()) / 1e6;
            auto it = std::lower_bound(sorted.begin(), sorted.end(), cut);
            double best = 0.0;
            double bestDist = std::numeric_limits<double>::max();
            auto consider = [&](double b) {
                const double d = std::fabs(b - cut);
                if (d < bestDist) {
                    bestDist = d;
                    best = b;
                }
            };
            if (it != sorted.end()) consider(*it);
            if (it != sorted.begin()) consider(*(it - 1));
            if (bestDist > toleranceSeconds) continue; // ningún beat cerca: no se toca
            if (bestDist <= kEps) continue;            // ya está en el beat: no hay nada que mover
            EditAction a;
            a.kind = EditAction::Kind::SnapToBeat;
            a.clipId = prev->id;
            a.from = double(prev->start) / 1e6;
            a.to = best;
            a.at = best;
            a.score = 1.0 - bestDist / toleranceSeconds;
            a.reason = "el corte cae en el beat de " + num(best, 3) + " s (a " + num(bestDist, 3) + " s)";
            actions.push_back(std::move(a));
        }
    }
    return actions;
}

std::vector<EditAction> planCloseGaps(const Timeline& tl, const RuleScope& scope) {
    std::vector<EditAction> actions;
    for (const auto& tc : clipsOf(tl, scope)) {
        // El primer clip es el ancla: no se mueve.
        double cursor = double(tc.clips[0]->end()) / 1e6;
        for (size_t i = 1; i < tc.clips.size(); ++i) {
            const double start = double(tc.clips[i]->start) / 1e6;
            const double dur = double(tc.clips[i]->duration) / 1e6;
            if (start > cursor + 1e-3) {
                EditAction a;
                a.kind = EditAction::Kind::CloseGap;
                a.clipId = tc.clips[i]->id;
                a.from = cursor;
                a.to = cursor + dur;
                a.score = start - cursor;
                a.reason = "hueco de " + num(start - cursor, 3) + " s entre planos";
                actions.push_back(std::move(a));
                cursor = cursor + dur;
            } else {
                cursor = start + dur;
            }
        }
    }
    return actions;
}

void applyPlan(
    Timeline& tl, const std::vector<EditAction>& actions, const std::map<uint32_t, int64_t>& sourceDurations) {
    for (const EditAction& a : actions) applyOne(tl, a, sourceDurations);
}

EditPlan planAutoEdit(Timeline& tl, const std::vector<ClipShots>& clipShots, const std::vector<double>& beats,
    const AutoEditRules& rules, const std::map<uint32_t, int64_t>& sourceDurations) {
    EditPlan plan;

    // Los planos llevados al tiempo de la LÍNEA DE TIEMPO, con la posición
    // REAL del clip en este momento y con su mapa de tiempo (que puede llevar
    // velocidad variable): si un clip se ha movido o cambia de velocidad, sus
    // planos le siguen y no calculan un recorte equivocado.
    auto timelineShots = [&]() {
        std::vector<Shot> out;
        for (const ClipShots& cs : clipShots) {
            const Found f = findClip(tl, cs.clipId);
            if (!f.clip) continue;
            std::vector<Shot> mapped;
            mapped.reserve(cs.shots.size());
            for (const Shot& s : cs.shots) {
                Shot t = s;
                t.start = timelineOfSource(*f.clip, s.start);
                t.end = timelineOfSource(*f.clip, s.end);
                t.bestFrom = timelineOfSource(*f.clip, s.bestFrom);
                t.bestTo = timelineOfSource(*f.clip, s.bestTo);
                mapped.push_back(t);
            }
            out.insert(out.end(), mapped.begin(), mapped.end());
        }
        return out;
    };

    // Los beats: desfases desde el inicio de la música. Si la música se
    // mueve (el recorte arrastra las pistas), los cortes van con ella.
    auto absoluteBeats = [&]() {
        std::vector<double> out;
        double base = 0.0;
        if (rules.musicClipId) {
            const Found f = findClip(tl, rules.musicClipId);
            if (f.clip) base = double(f.clip->start) / 1e6;
        }
        out.reserve(beats.size());
        for (double b : beats) out.push_back(base + b);
        return out;
    };

    // Una regla se aplica ACCIÓN A ACCIÓN: cada una se calcula sobre el
    // estado que deja la anterior. Es lo que hace que el plan sea el plan:
    // el recorte propaga, así que un objetivo calculado de golpe quedaría
    // anticuado en cuanto la acción anterior moviera a los vecinos.
    int budget = rules.maxActions;
    auto stage = [&](auto&& compute) {
        while (budget > 0) {
            const std::vector<EditAction> acts = compute();
            if (acts.empty()) return;
            const EditAction a = acts.front();
            applyOne(tl, a, sourceDurations);
            plan.actions.push_back(a);
            if (a.kind == EditAction::Kind::Remove) plan.removedSeconds += std::max(0.0, a.to - a.from);
            --budget;
        }
        plan.warnings.push_back("Se ha alcanzado el tope de acciones: el plan puede estar incompleto.");
    };

    // Lo que suena (menos la música) se limpia también: una toma mala se
    // quita y un hueco se cierra. Lo que no se recorta: a una toma de voz no
    // se le corta el mejor momento, se cambia entera.
    RuleScope everything;
    everything.video = true;
    everything.audio = rules.audioRules;
    everything.skipClipId = rules.musicClipId;
    RuleScope picture;
    picture.video = true;
    picture.audio = false;
    picture.skipClipId = rules.musicClipId;

    if (rules.dedupe) stage([&] { return planDedupe(tl, rules.dedupeToleranceUs, everything); });
    if (rules.weak) stage([&] { return planDropWeakShots(tl, timelineShots(), rules.minScore, everything); });
    if (rules.trim) stage([&] { return planTrimToBestMoment(tl, timelineShots(), rules.windowSeconds, picture); });
    if (rules.gaps) stage([&] { return planCloseGaps(tl, everything); });
    if (rules.beat) stage([&] { return planSnapToBeat(tl, absoluteBeats(), rules.beatTolerance); });

    return plan;
}

std::vector<double> detectBeats(const std::vector<double>& envelope, double stepSeconds) {
    std::vector<double> beats;
    const size_t n = envelope.size();
    if (n < 64 || stepSeconds <= 0) return beats;

    // 1. La fuerza de los ataques: el salto de la envolvente, sin lo que sube
    //    y lo que baja (un silencio no es un ataque).
    std::vector<double> onset(n, 0.0);
    for (size_t i = 1; i < n; ++i) onset[i] = std::max(0.0, envelope[i] - envelope[i - 1]);
    // Suavizado: una media móvil de ~50 ms, para que el ruido no sea un
    // ataque y el golpe sí.
    const size_t win = std::max<size_t>(1, size_t(0.05 / stepSeconds));
    std::vector<double> smooth(n, 0.0);
    double acc = 0.0;
    size_t count = 0;
    for (size_t i = 0; i < n; ++i) {
        acc += onset[i];
        if (++count > win) acc -= onset[i - win];
        smooth[i] = acc / double(std::min(count, win));
    }
    double peak = 0.0;
    for (double v : smooth) peak = std::max(peak, v);
    if (peak <= 0.0) return beats;
    for (double& v : smooth) v /= peak; // 0..1

    // 2. El tempo: la autocorrelación de los ataques entre 60 y 180 lpm.
    const size_t minLag = std::max<size_t>(1, size_t(std::floor(60.0 / 180.0 / stepSeconds)));
    const size_t maxLag = std::min<size_t>(n / 2, size_t(std::ceil(60.0 / 60.0 / stepSeconds)));
    if (maxLag <= minLag) return beats;
    double bestLag = 0.0;
    double bestScore = -1.0;
    for (size_t lag = minLag; lag <= maxLag; ++lag) {
        double s = 0.0;
        for (size_t i = lag; i < n; ++i) s += smooth[i] * smooth[i - lag];
        if (s > bestScore) {
            bestScore = s;
            bestLag = double(lag);
        }
    }
    if (bestLag <= 0.0) return beats;

    // 3. La fase: el desfase que más ataques recoge.
    const size_t period = size_t(bestLag);
    size_t bestPhase = 0;
    double phaseScore = -1.0;
    for (size_t ph = 0; ph < period; ++ph) {
        double s = 0.0;
        for (size_t i = ph; i < n; i += period) s += smooth[i];
        if (s > phaseScore) {
            phaseScore = s;
            bestPhase = ph;
        }
    }

    // 4. Los beats: fase + k*period, cada uno refinado al pico de ataques
    //    más cercano (el golpe no cae justo en la rejilla).
    const double half = bestLag * 0.25;
    for (double t = double(bestPhase) * stepSeconds; t < double(n) * stepSeconds; t += bestLag * stepSeconds) {
        double refined = t;
        double best = smooth[size_t(std::min(n - 1, size_t(std::max(0.0, t / stepSeconds))))];
        const size_t from = size_t(std::max(0.0, t / stepSeconds - half / stepSeconds));
        const size_t to = size_t(std::min(double(n - 1), t / stepSeconds + half / stepSeconds));
        for (size_t i = from; i <= to && i < n; ++i) {
            if (smooth[i] > best) {
                best = smooth[i];
                refined = double(i) * stepSeconds;
            }
        }
        beats.push_back(refined);
    }
    return beats;
}

} // namespace dcore::media
