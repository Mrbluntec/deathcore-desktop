// ESCRITORIO · Pruebas de la auto-edición determinista (núcleo puro).
//
// Las reglas de la auto-edición son matemáticas puras sobre la línea de
// tiempo: se pueden comprobar con clips escritos a mano, donde se sabe de
// antemano qué tiene que pasar. Sin GPU, sin decodificar nada, sin interfaz.
#include "../core/media/auto_edit.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace dcore;
using namespace dcore::media;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

void near(double got, double want, double tol, const char* what) {
    ++g_checks;
    if (std::fabs(got - want) <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.6f, esperado %.6f +- %.6f)\n", what, got, want, tol);
}

// Un clip en la pista: material de la fuente `source`, desde `in` de la
// fuente, `dur` segundos, colocado en `start` de la línea de tiempo.
// El identificador de pista es el índice DENTRO de su familia (de vídeo o de
// audio), así que hay que decir de qué familia es.
Clip* add(Timeline& tl, TrackId tr, uint32_t source, double start, double dur, double in, bool isAudio = false) {
    auto c = std::make_unique<Clip>();
    c->sourceId = source;
    c->sourceType = SourceType::Video;
    c->start = TimeUs(std::llround(start * 1e6));
    c->in = TimeUs(std::llround(in * 1e6));
    c->duration = TimeUs(std::llround(dur * 1e6));
    return tl.addClip(tr, std::move(c), isAudio, false);
}

// Un plano: un tramo con su puntuación y su mejor momento.
Shot shot(double from, double to, double score, double bestFrom, double bestTo) {
    Shot s;
    s.start = from;
    s.end = to;
    s.score = score;
    s.bestFrom = bestFrom;
    s.bestTo = bestTo;
    return s;
}

// La acción de este clip, si la hay.
const EditAction* actionFor(const std::vector<EditAction>& actions, ClipId id) {
    for (const EditAction& a : actions)
        if (a.clipId == id) return &a;
    return nullptr;
}

} // namespace

int main() {
    // ── Los repetidos: el mismo tramo del mismo fichero dos veces ────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 7, 0.0, 2.0, 10.0); // la primera aparición
        Clip* b = add(tl, tr, 7, 2.0, 2.0, 10.0); // el repetido
        Clip* c = add(tl, tr, 7, 4.0, 2.0, 14.0); // otro tramo: se queda
        const std::vector<EditAction> actions = planDedupe(tl);
        check(actions.size() == 1, "dedupe: un repetido y sólo uno");
        if (!actions.empty()) {
            check(actions[0].kind == EditAction::Kind::Remove, "dedupe: la acción es quitar");
            check(actions[0].clipId == b->id, "dedupe: se quita el repetido, no el primero");
            check(!actions[0].reason.empty(), "dedupe: la acción explica por qué");
        }
        check(actionFor(actions, a->id) == nullptr, "dedupe: la primera aparición se conserva");
        check(actionFor(actions, c->id) == nullptr, "dedupe: el otro tramo no se toca");
        // Y con una tolerancia mayor, los dos tramos del mismo fichero cuentan
        // como repetido del mismo material.
        const std::vector<EditAction> loose = planDedupe(tl, 5'000'000);
        check(loose.size() == 2, "dedupe: con tolerancia ancha también cae el segundo tramo");
    }

    // ── Cerrar los huecos ─────────────────────────────────────────────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 1, 0.0, 2.0, 0.0); // 0 → 2
        Clip* b = add(tl, tr, 2, 5.0, 3.0, 0.0); // 5 → 8: hueco de 3 s
        const std::vector<EditAction> actions = planCloseGaps(tl);
        check(actions.size() == 1, "huecos: un hueco y sólo uno");
        if (!actions.empty()) {
            check(actions[0].kind == EditAction::Kind::CloseGap, "huecos: la acción es cerrar");
            check(actions[0].clipId == b->id, "huecos: se mueve el clip que sigue");
            near(actions[0].from, 2.0, 1e-6, "huecos: el clip se pega al anterior");
            near(actions[0].to, 5.0, 1e-6, "huecos: el final se conserva la duración");
        }
        check(actionFor(actions, a->id) == nullptr, "huecos: el ancla no se mueve");
        // Aplicado: la pista queda pegada.
        applyPlan(tl, actions);
        near(double(tl.videoTracks()[0]->clips_[1]->start) / 1e6, 2.0, 1e-6, "huecos: aplicado, el clip se pega");
        // Sin hueco no hay acción.
        Timeline tight;
        const TrackId tr2 = tight.addVideoTrack(TrackType::Main);
        add(tight, tr2, 1, 0.0, 2.0, 0.0);
        add(tight, tr2, 2, 2.0, 3.0, 0.0);
        check(planCloseGaps(tight).empty(), "huecos: una pista pegada no tiene huecos");
    }

    // ── Recortar al mejor momento, sin salir del tramo del clip ──────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 1, 0.0, 10.0, 0.0);
        const std::vector<Shot> shots{shot(0.0, 10.0, 0.8, 3.0, 5.0)};
        const std::vector<EditAction> actions = planTrimToBestMoment(tl, shots);
        check(actions.size() == 1, "recorte: un plano, un recorte");
        if (!actions.empty()) {
            check(actions[0].kind == EditAction::Kind::Trim, "recorte: la acción es recortar");
            near(actions[0].from, 3.0, 1e-6, "recorte: empieza en el mejor momento");
            near(actions[0].to, 5.0, 1e-6, "recorte: acaba en el mejor momento");
            check(actions[0].from >= 0.0 && actions[0].to <= 10.0, "recorte: no sale del tramo que el clip ya ocupa");
        }
        check(actionFor(actions, a->id) != nullptr, "recorte: el clip es el afectado");

        // El mejor momento cae ANTES del clip: el recorte se recorta al borde.
        Timeline early;
        const TrackId tr2 = early.addVideoTrack(TrackType::Main);
        add(early, tr2, 1, 4.0, 3.0, 0.0); // 4 → 7
        const std::vector<Shot> shotsEarly{shot(0.0, 7.0, 0.8, 1.0, 6.0)};
        const std::vector<EditAction> actionsEarly = planTrimToBestMoment(early, shotsEarly);
        check(actionsEarly.size() == 1, "recorte: el mejor momento anterior también recorta");
        if (!actionsEarly.empty()) {
            near(actionsEarly[0].from, 4.0, 1e-6, "recorte: no empieza antes del clip");
            near(actionsEarly[0].to, 6.0, 1e-6, "recorte: no acaba después del clip");
            check(actionsEarly[0].from >= 4.0 && actionsEarly[0].to <= 7.0, "recorte: dentro del tramo del clip");
        }

        // El mejor momento cae DESPUÉS del clip: no hay nada que recortar.
        Timeline late;
        const TrackId tr3 = late.addVideoTrack(TrackType::Main);
        add(late, tr3, 1, 0.0, 2.0, 0.0); // 0 → 2
        const std::vector<Shot> shotsLate{shot(0.0, 9.0, 0.8, 6.0, 9.0)};
        check(planTrimToBestMoment(late, shotsLate).empty(), "recorte: un momento fuera del clip no recorta");
    }

    // ── Poner el corte en el beat ─────────────────────────────────────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 1, 0.0, 2.0, 0.0); // 0 → 2
        Clip* b = add(tl, tr, 2, 2.0, 2.0, 0.0); // 2 → 4
        (void)b;
        const std::vector<double> beats{1.0, 2.08, 3.0, 4.02};
        const std::vector<EditAction> actions = planSnapToBeat(tl, beats, 0.12);
        check(actions.size() == 1, "beat: un corte movido");
        if (!actions.empty()) {
            check(actions[0].kind == EditAction::Kind::SnapToBeat, "beat: la acción es ajustar");
            check(actions[0].clipId == a->id, "beat: lo mueve el clip anterior");
            near(actions[0].at, 2.08, 1e-6, "beat: el beat más cercano");
            near(actions[0].to, 2.08, 1e-6, "beat: el final del clip va al beat");
            check(std::fabs(actions[0].at - 2.0) <= 0.12, "beat: el corte no se mueve más lejos que la tolerancia");
        }
        // Aplicado: el corte queda en el beat y el clip siguiente se pega.
        applyPlan(tl, actions);
        near(double(tl.videoTracks()[0]->clips_[0]->end()) / 1e6, 2.08, 1e-6,
            "beat: aplicado, el corte queda en el beat");
        near(double(tl.videoTracks()[0]->clips_[1]->start) / 1e6, 2.08, 1e-6,
            "beat: aplicado, el clip siguiente se pega al corte");

        // Un beat demasiado lejos: el corte no se mueve.
        const std::vector<EditAction> far = planSnapToBeat(tl, {5.0, 6.0}, 0.12);
        check(far.empty(), "beat: sin beat cerca, el corte se queda donde está");

        // Y el corte se mueve lo justo: nunca más lejos que la tolerancia.
        Timeline tightBeat;
        const TrackId tr2 = tightBeat.addVideoTrack(TrackType::Main);
        add(tightBeat, tr2, 1, 0.0, 2.0, 0.0);
        add(tightBeat, tr2, 2, 2.0, 2.0, 0.0);
        const std::vector<EditAction> nearBeat = planSnapToBeat(tightBeat, {2.11}, 0.12);
        check(nearBeat.size() == 1, "beat: un beat a 0,11 s entra");
        if (!nearBeat.empty())
            check(std::fabs(nearBeat[0].at - 2.0) <= 0.12 + 1e-9, "beat: el movimiento no pasa de la tolerancia");
    }

    // ── Los planos débiles ────────────────────────────────────────────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        add(tl, tr, 1, 0.0, 2.0, 0.0);
        add(tl, tr, 2, 2.0, 2.0, 0.0);
        add(tl, tr, 3, 4.0, 2.0, 0.0);
        const std::vector<Shot> shots{
            shot(0.0, 2.0, 0.9, 0.0, 2.0), shot(2.0, 4.0, 0.05, 2.0, 4.0), shot(4.0, 6.0, 0.9, 4.0, 6.0)};
        const std::vector<EditAction> actions = planDropWeakShots(tl, shots, 0.25);
        check(actions.size() == 1, "débiles: un plano débil y sólo uno");
        if (!actions.empty()) {
            check(actions[0].kind == EditAction::Kind::Remove, "débiles: la acción es quitar");
            check(actions[0].score < 0.25, "débiles: la medida queda en la acción");
            check(!actions[0].reason.empty(), "débiles: la acción explica por qué");
        }
        // La pista nunca queda con menos de dos clips.
        Timeline pair;
        const TrackId tr2 = pair.addVideoTrack(TrackType::Main);
        add(pair, tr2, 1, 0.0, 2.0, 0.0);
        add(pair, tr2, 2, 2.0, 2.0, 0.0);
        const std::vector<Shot> weakShots{shot(0.0, 2.0, 0.01, 0.0, 2.0), shot(2.0, 4.0, 0.01, 2.0, 4.0)};
        check(planDropWeakShots(pair, weakShots, 0.25).empty(), "débiles: una pista de dos clips no se vacía");
    }

    // ── Todo junto: el plan completo y su aplicación ─────────────────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        add(tl, tr, 5, 0.0, 2.0, 0.0); // 0 → 2
        add(tl, tr, 5, 2.0, 2.0, 0.0); // 2 → 4: repetido
        add(tl, tr, 6, 6.0, 2.0, 0.0); // 6 → 8: hueco de 2 s
        std::vector<EditAction> actions;
        const std::vector<EditAction> repeats = planDedupe(tl);
        applyPlan(tl, repeats);
        actions.insert(actions.end(), repeats.begin(), repeats.end());
        const std::vector<EditAction> gaps = planCloseGaps(tl);
        applyPlan(tl, gaps);
        actions.insert(actions.end(), gaps.begin(), gaps.end());
        check(actions.size() == 2, "plan: quitar el repetido y cerrar el hueco");
        // Tras aplicar: un clip menos y la pista pegada.
        check(tl.videoTracks()[0]->clips_.size() == 2, "plan: el repetido se va");
        near(double(tl.videoTracks()[0]->clips_[1]->start) / 1e6, 2.0, 1e-6, "plan: la pista queda pegada");
    }

    // ── El plan es determinista: dos veces, lo mismo ───────────────────────
    // Mismo proyecto, misma medida, mismo plan: ni una acción de diferencia.
    {
        Timeline tl1, tl2;
        const TrackId tr1 = tl1.addVideoTrack(TrackType::Main);
        const TrackId tr2 = tl2.addVideoTrack(TrackType::Main);
        Clip* a1 = add(tl1, tr1, 1, 0.0, 4.0, 0.0);
        Clip* b1 = add(tl1, tr1, 2, 4.0, 4.0, 0.0);
        Clip* c1 = add(tl1, tr1, 3, 9.0, 2.0, 0.0);
        Clip* a2 = add(tl2, tr2, 1, 0.0, 4.0, 0.0);
        Clip* b2 = add(tl2, tr2, 2, 4.0, 4.0, 0.0);
        Clip* c2 = add(tl2, tr2, 3, 9.0, 2.0, 0.0);
        auto shotsOf = [](Clip* a, Clip* b, Clip* c) {
            std::vector<ClipShots> cs;
            cs.push_back({a->id, 0.0, 4.0, {shot(0.0, 4.0, 0.9, 1.0, 3.0)}});
            cs.push_back({b->id, 0.0, 4.0, {shot(0.0, 4.0, 0.9, 1.0, 3.0)}});
            cs.push_back({c->id, 0.0, 2.0, {shot(0.0, 2.0, 0.9, 0.0, 2.0)}});
            return cs;
        };
        AutoEditRules rules;
        rules.dedupe = false;
        rules.weak = false;
        const EditPlan p1 = planAutoEdit(tl1, shotsOf(a1, b1, c1), {3.08}, rules);
        const EditPlan p2 = planAutoEdit(tl2, shotsOf(a2, b2, c2), {3.08}, rules);
        check(p1.actions.size() == p2.actions.size(), "determinismo: el mismo número de acciones");
        for (size_t i = 0; i < p1.actions.size() && i < p2.actions.size(); ++i) {
            const EditAction& x = p1.actions[i];
            const EditAction& y = p2.actions[i];
            check(x.kind == y.kind && x.clipId == y.clipId && x.from == y.from && x.to == y.to && x.at == y.at &&
                      x.reason == y.reason,
                "determinismo: la misma acción, en el mismo orden");
        }
        // Y el mismo resultado en la línea de tiempo.
        Track* t1 = tl1.videoTracks()[0].get();
        Track* t2 = tl2.videoTracks()[0].get();
        check(t1->clips_.size() == t2->clips_.size(), "determinismo: los mismos clips");
        for (size_t i = 0; i < t1->clips_.size() && i < t2->clips_.size(); ++i) {
            check(t1->clips_[i]->start == t2->clips_[i]->start && t1->clips_[i]->duration == t2->clips_[i]->duration,
                "determinismo: el mismo montaje");
        }
    }

    // ── La cadena completa: recortar, cerrar huecos y poner el corte en el beat ──
    // El recorte del motor desplaza a los vecinos: si el plan se calculara de
    // golpe, los objetivos de las acciones siguientes quedarían anticuados.
    // Aquí se comprueba el resultado final, no las piezas.
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 1, 0.0, 4.0, 0.0); // 0 → 4
        Clip* b = add(tl, tr, 2, 4.0, 4.0, 0.0); // 4 → 8
        Clip* c = add(tl, tr, 3, 9.0, 2.0, 0.0); // 9 → 11: hueco
        std::vector<ClipShots> cs;
        cs.push_back({a->id, 0.0, 4.0, {shot(0.0, 4.0, 0.9, 1.0, 3.0)}});
        cs.push_back({b->id, 0.0, 4.0, {shot(0.0, 4.0, 0.9, 1.0, 3.0)}});
        cs.push_back({c->id, 0.0, 2.0, {shot(0.0, 2.0, 0.9, 0.0, 2.0)}});
        AutoEditRules rules;
        rules.dedupe = false;
        rules.weak = false;
        const EditPlan plan = planAutoEdit(tl, cs, {3.08}, rules);
        // Dos recortes, dos huecos y el corte en el beat.
        check(plan.actions.size() == 5, "cadena: dos recortes, dos huecos y el corte en el beat");
        Track* t = tl.videoTracks()[0].get();
        check(t->clips_.size() == 3, "cadena: quedan los tres clips");
        near(double(t->clips_[0]->start) / 1e6, 1.0, 1e-6, "cadena: el primero empieza en su mejor momento");
        near(double(t->clips_[0]->end()) / 1e6, 3.08, 1e-6, "cadena: el primer corte cae en el beat");
        near(double(t->clips_[1]->start) / 1e6, 3.08, 1e-6, "cadena: el segundo está pegado al corte");
        near(double(t->clips_[1]->end()) / 1e6, 5.08, 1e-6, "cadena: el segundo conserva su duración");
        near(double(t->clips_[2]->start) / 1e6, 5.08, 1e-6,
            "cadena: el tercero está pegado al anterior (hueco cerrado)");
        near(double(t->clips_[2]->end()) / 1e6, 7.08, 1e-6, "cadena: el tercero conserva su duración");
    }

    // ── El recorte no puede pasar del final de la fuente ──────────────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 9, 0.0, 2.0, 0.0);
        // La fuente dura 3 s: el recorte a 5 s se topa con el final.
        const std::map<uint32_t, int64_t> durations{{9, 3'000'000}};
        EditAction act;
        act.kind = EditAction::Kind::Trim;
        act.clipId = a->id;
        act.from = 0.0;
        act.to = 5.0;
        applyPlan(tl, {act}, durations);
        near(double(tl.videoTracks()[0]->clips_[0]->end()) / 1e6, 3.0, 1e-6,
            "acotado: el clip no pasa del final de la fuente");
    }

    // ── Recortar la cabeza no solapa lo que viene detrás ──────────────────
    // El motor deja el hueco DELANTE (el material que se quitó) y no mueve lo
    // que viene detrás: si lo moviera, el clip siguiente se metería dentro
    // del recortado y el material quedaría solapado.
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 1, 0.0, 10.0, 0.0);
        Clip* b = add(tl, tr, 2, 10.0, 10.0, 0.0);
        check(tl.trimClip(a->id, true, TimeUs(3'000'000), 0), "cabeza: el recorte se aplica");
        near(double(a->start) / 1e6, 3.0, 1e-6, "cabeza: el clip empieza en el nuevo borde");
        near(double(a->end()) / 1e6, 10.0, 1e-6, "cabeza: el final no se mueve");
        near(double(b->start) / 1e6, 10.0, 1e-6, "cabeza: el clip siguiente no se mueve");
        check(b->start >= a->end(), "cabeza: los clips no se solapan");
    }

    // ── Recortar la cola arrastra a las demás pistas (la sincronía) ──────
    // Al acortar un clip, lo que empieza después en las OTRAS pistas se
    // desplaza con él — salvo en las pistas bloqueadas.
    {
        Timeline tl;
        const TrackId v0 = tl.addVideoTrack(TrackType::Main);
        const TrackId v1 = tl.addVideoTrack(TrackType::Secondary);
        Clip* a = add(tl, v0, 1, 0.0, 10.0, 0.0);
        Clip* b = add(tl, v1, 2, 10.0, 10.0, 0.0);
        EditAction act;
        act.kind = EditAction::Kind::Trim;
        act.clipId = a->id;
        act.from = 0.0;
        act.to = 8.0;
        applyPlan(tl, {act});
        near(double(a->end()) / 1e6, 8.0, 1e-6, "sincronía: el clip se acorta");
        near(double(b->start) / 1e6, 8.0, 1e-6, "sincronía: la otra pista se arrastra");
    }
    {
        // Una pista bloqueada no se mueve: es la excepción que hace la regla.
        Timeline tl;
        const TrackId v0 = tl.addVideoTrack(TrackType::Main);
        const TrackId v1 = tl.addVideoTrack(TrackType::Secondary);
        Clip* a = add(tl, v0, 1, 0.0, 10.0, 0.0);
        Clip* b = add(tl, v1, 2, 10.0, 10.0, 0.0);
        tl.videoTracks()[1]->locked = true;
        EditAction act;
        act.kind = EditAction::Kind::Trim;
        act.clipId = a->id;
        act.from = 0.0;
        act.to = 8.0;
        applyPlan(tl, {act});
        near(double(a->end()) / 1e6, 8.0, 1e-6, "bloqueo: el clip se acorta");
        near(double(b->start) / 1e6, 10.0, 1e-6, "bloqueo: la pista bloqueada no se mueve");
    }

    // ── Los beats van con la música ─────────────────────────────────────
    // El beat es un desfase DESDE el inicio de la música: si la música está
    // a 2 s, el beat de 2,08 s cae en el segundo 4,08 de la línea de tiempo.
    {
        Timeline tl;
        const TrackId v = tl.addVideoTrack(TrackType::Main);
        const TrackId a = tl.addAudioTrack();
        add(tl, v, 1, 0.0, 4.0, 0.0);                      // 0 → 4
        add(tl, v, 2, 4.0, 4.0, 0.0);                      // 4 → 8: el corte está en 4
        Clip* music = add(tl, a, 9, 2.0, 20.0, 0.0, true); // la música, en 2
        AutoEditRules rules;
        rules.dedupe = false;
        rules.weak = false;
        rules.trim = false;
        rules.gaps = false;
        rules.musicClipId = music->id;
        const EditPlan plan = planAutoEdit(tl, {}, {2.08}, rules);
        check(plan.actions.size() == 1, "beat: un corte movido");
        if (!plan.actions.empty()) {
            near(plan.actions[0].at, 4.08, 1e-6, "beat: el corte cae en el beat de la música");
            check(plan.actions[0].kind == EditAction::Kind::SnapToBeat, "beat: la acción es pegar el corte");
        }
        // Y la música no se ha movido: es la referencia.
        near(double(music->start) / 1e6, 2.0, 1e-6, "beat: la música no se mueve");
    }

    // ── El detector de beats ─────────────────────────────────────────────
    // Una envolvente con golpes cada medio segundo: el detector tiene que
    // encontrarlos, y sólo ellos.
    {
        const double step = 0.01;
        std::vector<double> env(600, 0.0); // 6 s
        for (int k = 0; k < 12; ++k) {
            const size_t at = size_t(50 + k * 50); // un golpe cada 50 muestras
            for (size_t i = at; i < at + 3 && i < env.size(); ++i) env[i] = 0.9 - 0.3 * double(i - at);
        }
        const std::vector<double> beats = detectBeats(env, step);
        check(beats.size() >= 10, "beats: se detectan los golpes");
        size_t onGrid = 0;
        for (double b : beats) {
            const double k = std::round(b / 0.5);
            if (std::fabs(b - k * 0.5) <= 0.06) ++onGrid;
        }
        check(onGrid >= 10, "beats: los beats caen sobre los golpes");
    }

    // ── El audio también se limpia, menos la música ──────────────────────
    // Una toma de voz débil se quita; la música no se toca nunca: es la
    // referencia del beat.
    {
        Timeline tl;
        const TrackId v = tl.addVideoTrack(TrackType::Main);
        const TrackId a = tl.addAudioTrack();
        add(tl, v, 1, 0.0, 4.0, 0.0);
        add(tl, v, 2, 4.0, 4.0, 0.0);
        Clip* music = add(tl, a, 9, 0.0, 20.0, 0.0, true); // la música
        Clip* weak = add(tl, a, 10, 20.0, 4.0, 0.0, true); // un susurro
        Clip* good = add(tl, a, 11, 24.0, 4.0, 0.0, true); // una toma buena
        std::vector<ClipShots> cs;
        cs.push_back({weak->id, 0.0, 4.0, {shot(0.0, 4.0, 0.05, 0.0, 4.0)}});
        cs.push_back({good->id, 0.0, 4.0, {shot(0.0, 4.0, 0.80, 0.0, 4.0)}});
        // Los identificadores se guardan antes: quitar un clip destruye el
        // objeto, y un puntero a él quedaría colgando.
        const uint32_t weakId = weak->id, musicId = music->id, goodId = good->id;
        AutoEditRules rules;
        rules.dedupe = false;
        rules.trim = false;
        rules.gaps = false;
        rules.beat = false;
        rules.audioRules = true;
        rules.musicClipId = musicId;
        const EditPlan plan = planAutoEdit(tl, cs, {}, rules);
        check(plan.actions.size() == 1, "audio: sólo se quita la toma débil");
        if (!plan.actions.empty()) check(plan.actions[0].clipId == weakId, "audio: se quita la toma débil");
        check(actionFor(plan.actions, musicId) == nullptr, "audio: la música no se toca");
        check(actionFor(plan.actions, goodId) == nullptr, "audio: la toma buena se queda");
        // Y al aplicar: la pista de audio se queda con la música y la buena.
        check(tl.audioTracks()[0]->clips_.size() == 2, "audio: quedan la música y la toma buena");
    }

    // ── La velocidad del clip se respeta al recortar ─────────────────────
    // Un clip a media velocidad: un segundo de la fuente son dos de la línea
    // de tiempo. El mejor momento se busca en la fuente, pero el recorte se
    // propone en el tiempo de la línea de tiempo.
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack(TrackType::Main);
        Clip* a = add(tl, tr, 1, 0.0, 4.0, 0.0);
        a->timeMap.setConstant(0.5); // la fuente al 50 %
        std::vector<ClipShots> cs;
        cs.push_back({a->id, 0.0, 2.0, {shot(0.0, 2.0, 0.9, 0.5, 1.0)}});
        AutoEditRules rules;
        rules.dedupe = false;
        rules.weak = false;
        rules.gaps = false;
        rules.beat = false;
        const EditPlan plan = planAutoEdit(tl, cs, {}, rules);
        check(plan.actions.size() == 1, "velocidad: un recorte");
        if (!plan.actions.empty()) {
            near(plan.actions[0].from, 1.0, 1e-6, "velocidad: el mejor momento se lleva a la línea de tiempo");
            near(plan.actions[0].to, 2.0, 1e-6, "velocidad: el final también");
        }
        near(double(a->start) / 1e6, 1.0, 1e-6, "velocidad: el clip empieza en el mejor momento");
        near(double(a->end()) / 1e6, 2.0, 1e-6, "velocidad: el clip acaba en el mejor momento");
        near(double(a->in) / 1e6, 0.5, 1e-6, "velocidad: la entrada en la fuente también");
    }

    std::printf("auto_edit: %d comprobaciones, %d fallos\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
