// Pruebas de EditSession (la mitad de edición del Engine, en escritorio).
// Sin GPU: los efectos no se prueban aquí (ctx nulo); sí cortar, recortar,
// mover, borrar, duplicar, cambiar de pista, gestos y deshacer/rehacer.
#include "../engine/edit_session.h"
#include <cmath>
#include <cstdio>
#include <map>

using namespace dcore;

static int g_checks = 0, g_failed = 0;
static const char* g_test = "";
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s\n", __FILE__, __LINE__, g_test, #cond); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; auto _a = (a); auto _b = (b); if (!(_a == _b)) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, g_test, #a, #b, \
                (long long)_a, (long long)_b); } } while (0)

static constexpr TimeUs S = 1'000'000;

static bool wellFormed(const Timeline& tl) {
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks)
            for (size_t i = 1; i < t->clips_.size(); ++i)
                if (t->clips_[i]->start < t->clips_[i - 1]->end() || t->clips_[i]->start < t->clips_[i - 1]->start) return false;
    return true;
}

static std::map<SourceId, TimeUs> g_sources = {{1, 10 * S}, {2, 4 * S}};
static EditSession makeSession() {
    return EditSession(nullptr, [](SourceId s) { auto it = g_sources.find(s); return it == g_sources.end() ? TimeUs(0) : it->second; });
}
static const Clip* clip(const EditSession& e, ClipId id) { return EditSession::findClip(*e.snapshot(), id); }
static size_t clipsIn(const EditSession& e, TrackId t) {
    auto s = e.snapshot();
    return t < s->videoTracks().size() ? s->videoTracks()[t]->clips_.size() : 0;
}

static void testBuild() {
    g_test = "construir";
    auto e = makeSession();
    const ClipId a = e.appendVideoClip(1);
    const ClipId b = e.appendVideoClip(2);
    CHECK(a != 0 && b != 0 && a != b);
    CHECK_EQ(clip(e, b)->start, 10 * S);
    CHECK_EQ(e.snapshot()->duration(), 14 * S);
    CHECK(e.snapshot()->videoTracks()[0]->type() == TrackType::Main);
    CHECK_EQ(e.appendVideoClip(99), ClipId(0));                       // fuente desconocida
    const ClipId over = e.addVideoClip(1, 1, 2 * S, 1 * S, 3 * S);
    CHECK(e.snapshot()->videoTracks()[1]->type() == TrackType::Secondary);
    CHECK_EQ(clip(e, over)->in, 1 * S);
    CHECK_EQ(clip(e, over)->duration, 3 * S);
    const ClipId img = e.addImageClip(5, 2, 0, 5 * S);
    CHECK(clip(e, img)->sourceType == SourceType::Image);
    CHECK(wellFormed(*e.snapshot()));
}

static void testSplitUndo() {
    g_test = "cortar y deshacer";
    auto e = makeSession();
    const ClipId a = e.appendVideoClip(1);
    const ClipId r = e.splitClipAt(a, 3 * S);
    CHECK(r != 0);
    CHECK_EQ(clipsIn(e, 0), size_t(2));
    CHECK_EQ(clip(e, a)->duration, 3 * S);
    CHECK_EQ(clip(e, r)->start, 3 * S);
    CHECK_EQ(clip(e, r)->in, 3 * S);
    CHECK_EQ(e.splitClipAt(a, 5 * S), ClipId(0));                     // fuera del clip
    CHECK(e.undo());
    CHECK_EQ(clipsIn(e, 0), size_t(1));
    CHECK_EQ(clip(e, a)->duration, 10 * S);
    CHECK(e.redo());
    CHECK_EQ(clipsIn(e, 0), size_t(2));
    CHECK(e.undo() && e.undo());                                     // corte y alta
    CHECK_EQ(clipsIn(e, 0), size_t(0));
    CHECK(!e.canUndo());
}

static void testGesture() {
    g_test = "gesto = un paso";
    auto e = makeSession();
    e.addVideoClip(1, 1, 0, 0, 2 * S);
    const ClipId m = e.addVideoClip(2, 1, 5 * S, 0, 2 * S);
    CHECK(e.beginGesture());
    CHECK(!e.beginGesture());
    for (TimeUs t = 5 * S; t <= 8 * S; t += S / 2) e.moveClip(m, t);
    CHECK_EQ(clip(e, m)->start, 8 * S);
    e.endGesture(true);
    CHECK(e.undo());                                                 // vuelve a ANTES del arrastre
    CHECK_EQ(clip(e, m)->start, 5 * S);
    CHECK(e.redo());
    CHECK_EQ(clip(e, m)->start, 8 * S);

    g_test = "gesto cancelado";
    e.beginGesture();
    e.moveClip(m, 12 * S);
    e.endGesture(false);
    CHECK_EQ(clip(e, m)->start, 8 * S);

    g_test = "mover sin solapar";
    e.moveClip(m, 1 * S);                                            // encima del vecino [0,2)
    CHECK(clip(e, m)->start >= 2 * S);
    CHECK(wellFormed(*e.snapshot()));
}

static void testTrimRemove() {
    g_test = "recortar con ripple";
    auto e = makeSession();
    const ClipId a = e.appendVideoClip(1);
    const ClipId b = e.appendVideoClip(2);
    e.trimClip(a, false, 6 * S);                                     // borde derecho a 6 s
    CHECK_EQ(clip(e, a)->duration, 6 * S);
    CHECK_EQ(clip(e, b)->start, 6 * S);
    e.trimClip(a, false, 30 * S);                                    // no pasa del final de la fuente
    CHECK_EQ(clip(e, a)->duration, 10 * S);
    e.trimClip(b, true, 11 * S);                                     // borde izquierdo: entra 1 s
    CHECK_EQ(clip(e, b)->in, 1 * S);
    CHECK_EQ(clip(e, b)->duration, 3 * S);
    CHECK(wellFormed(*e.snapshot()));

    g_test = "borrar";
    auto f = makeSession();
    const ClipId x = f.appendVideoClip(1);
    const ClipId y = f.appendVideoClip(2);
    CHECK(f.removeClip(x, false));
    CHECK_EQ(clip(f, y)->start, 10 * S);                             // deja el hueco
    f.undo();
    CHECK(f.removeClip(x, true));
    CHECK_EQ(clip(f, y)->start, TimeUs(0));                          // cierra el hueco
    CHECK(!f.removeClip(12345, true));
}

static void testDuplicateTracks() {
    g_test = "duplicar";
    auto e = makeSession();
    const ClipId a = e.addVideoClip(2, 0, 0);
    const ClipId d = e.duplicateClip(a);
    CHECK(d != 0 && d != a);
    CHECK_EQ(clip(e, d)->start, 4 * S);
    CHECK_EQ(clip(e, d)->duration, 4 * S);

    g_test = "cambiar de pista";
    CHECK_EQ(e.moveClipToTrack(d, 2), 2);
    CHECK_EQ(e.snapshot()->videoTracks().size(), size_t(3));
    CHECK(e.snapshot()->videoTracks()[2]->type() == TrackType::Secondary);
    CHECK_EQ(clipsIn(e, 0), size_t(1));
    CHECK_EQ(clipsIn(e, 2), size_t(1));

    g_test = "mover grupo";
    const ClipId b = e.addVideoClip(1, 0, 10 * S, 0, 2 * S);
    e.moveClipsBy({a, b}, 3 * S);
    CHECK_EQ(clip(e, a)->start, 3 * S);
    CHECK_EQ(clip(e, b)->start, 13 * S);
    e.moveClipsBy({a, b}, -10 * S);                                  // tope en 0
    CHECK_EQ(clip(e, a)->start, TimeUs(0));
    CHECK_EQ(clip(e, b)->start, 10 * S);

    g_test = "velocidad";
    e.setClipSpeed(a, 2.0);
    CHECK_EQ(clip(e, a)->duration, 2 * S);
    CHECK(wellFormed(*e.snapshot()));
}

static void testProperties() {
    g_test = "valor fijo";
    auto e = makeSession();
    const ClipId a = e.addVideoClip(1, 1, 0);                        // capa: escala 0,18
    CHECK(e.setProperty(a, -1, "opacity", 0.5f, 3 * S));
    CHECK(clip(e, a)->opacity.evaluate(7 * S) == 0.5f);
    CHECK(!EditSession::isAnimated(clip(e, a)->opacity));
    CHECK(e.setProperty(a, -1, "scale", 0.5f, 0));
    CHECK(clip(e, a)->sx.evaluate(0) == 0.5f && clip(e, a)->sy.evaluate(0) == 0.5f);
    CHECK(!e.setProperty(a, -1, "inexistente", 1.f, 0));
    CHECK(!e.setProperty(a, 0, "intensity", 1.f, 0));                // sin efectos

    g_test = "keyframes";
    CHECK(e.toggleKeyframe(a, -1, "pos_x", 2 * S));                  // primera clave: valor actual (0)
    CHECK(EditSession::isAnimated(clip(e, a)->px));
    CHECK(e.setProperty(a, -1, "pos_x", 0.8f, 6 * S));               // auto-clave en 6 s
    CHECK_EQ(clip(e, a)->px.keys().size(), size_t(2));
    CHECK(std::fabs(clip(e, a)->px.evaluate(4 * S) - 0.4f) < 1e-4f);  // interpolado a mitad
    CHECK(e.setProperty(a, -1, "pos_x", 0.2f, 2 * S));               // reescribe la clave existente
    CHECK_EQ(clip(e, a)->px.keys().size(), size_t(2));
    CHECK(e.toggleKeyframe(a, -1, "pos_x", 6 * S));                  // quitar
    CHECK_EQ(clip(e, a)->px.keys().size(), size_t(1));
    CHECK(clip(e, a)->px.evaluate(9 * S) == 0.2f);

    g_test = "keyframes viajan con el clip";
    e.moveClip(a, 1 * S);
    CHECK_EQ(clip(e, a)->px.keys().front().t, 3 * S);

    g_test = "restablecer";
    CHECK(e.resetProperty(a, -1, "pos_x"));
    CHECK(clip(e, a)->px.keys().empty());
    CHECK(clip(e, a)->px.evaluate(0) == 0.f);
    CHECK(e.undo());
    CHECK_EQ(clip(e, a)->px.keys().size(), size_t(1));
}

int main() {
    std::printf("Pruebas de edición (EditSession)\n");
    testBuild();
    testSplitUndo();
    testGesture();
    testTrimRemove();
    testDuplicateTracks();
    testProperties();
    std::printf("%d comprobaciones, %d fallidas\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
