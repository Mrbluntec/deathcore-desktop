// Pruebas del núcleo de Deathcore sin GPU ni teléfono.
// Compilan contra core/ + render/vk/effect_node_data.cpp + platform/null.
// Ejecutar:  ./dcore_core_tests   (código de salida 0 = todo correcto)
#include "../core/timeline/timeline.h"
#include "../core/timeline/transform_world.h"
#include "../core/timeline/anim_props.h"
#include "../core/time/frame_rate.h"
#include "../core/resilience/timeline_store.h"
#include "../core/resilience/project_io.h"
#include "../render/effects/effect_registry.h"
#include "../render/vk/effect_node.h"
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace dcore;

static int g_checks = 0, g_failed = 0;
static const char* g_test = "";
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s\n", __FILE__, __LINE__, g_test, #cond); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; auto _a = (a); auto _b = (b); if (!(_a == _b)) { ++g_failed; \
    std::printf("    FALLO %s:%d  [%s]  %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, g_test, #a, #b, \
                (long long)_a, (long long)_b); } } while (0)

// La fábrica de efectos sin GPU (ver platform/null/effect_gpu_null.cpp): la
// instalan las pruebas para ejercitar el mismo camino de creación que la
// aplicación (en vez de cargar los efectos como desconocidos).
namespace dcore {
void installNullEffectFactory(VulkanContext& ctx);
}

static constexpr TimeUs S = 1'000'000; // un segundo

static std::unique_ptr<Clip> video(TimeUs start, TimeUs dur, SourceId src = 1) {
    auto c = std::make_unique<Clip>();
    c->sourceType = SourceType::Video; c->sourceId = src;
    c->start = start; c->duration = dur;
    return c;
}
static std::unique_ptr<Clip> caption(TimeUs start, TimeUs dur, const char* text) {
    auto c = std::make_unique<Clip>();
    c->sourceType = SourceType::Text; c->start = start; c->duration = dur;
    c->text.isCaption = true; c->text.text = text;
    return c;
}

// Invariante de toda pista: clips ordenados por inicio y sin montarse.
static bool wellFormed(const Timeline& tl) {
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks)
            for (size_t i = 1; i < t->clips_.size(); ++i)
                if (t->clips_[i]->start < t->clips_[i - 1]->end()) return false;
    return true;
}
static const Clip* byId(const Timeline& tl, ClipId id) {
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks) if (auto* c = t->find(id)) return c;
    return nullptr;
}

// Efecto de prueba: un parámetro animable, sin GPU (usa el shim "GPU nula").
struct TestFx : GpuEffectNode {
    Property<float> amount{0.f};
    explicit TestFx(VulkanContext& ctx) {
        init(ctx, "", "", sizeof(float), "test_fx");
        addParam("amount", &amount);
    }
    void fillParams(TimeUs t, void* out) override { *static_cast<float*>(out) = amount.evaluate(t); }
};

// Proyecto tipo: principal A|B|C de 10 s, una capa, subtítulos, música y voz.
struct Scene {
    Timeline tl;
    TrackId main, layer, text;
    ClipId a, b, c, ovB, ovC, capA, capB, capC, music, voiceC;
    Scene() {
        main = tl.addVideoTrack(TrackType::Main);
        layer = tl.addSecondaryTrack();
        text = tl.addTextTrack();
        tl.addAudioTrack();
        tl.addAudioTrack();
        a = tl.addClip(main, video(0, 10 * S))->id;
        b = tl.addClip(main, video(10 * S, 10 * S))->id;
        c = tl.addClip(main, video(20 * S, 10 * S))->id;
        ovB = tl.addClip(layer, video(12 * S, 3 * S, 2))->id;   // capa dentro de B
        ovC = tl.addClip(layer, video(22 * S, 4 * S, 2))->id;   // capa sobre C
        capA = tl.addClip(text, caption(2 * S, 3 * S, "sobre A"))->id;
        capB = tl.addClip(text, caption(12 * S, 2 * S, "sobre B"))->id;
        capC = tl.addClip(text, caption(21 * S, 2 * S, "sobre C"))->id;
        music = tl.addClip(0, video(0, 30 * S, 3), /*audio*/true)->id;   // cruza todo
        voiceC = tl.addClip(1, video(23 * S, 2 * S, 4), /*audio*/true)->id;
    }
};

static void test_insert_and_split() {
    Timeline tl; TrackId m = tl.addVideoTrack();
    ClipId a = tl.addClip(m, video(0, 10 * S))->id;
    ClipId b = tl.addClip(m, video(10 * S, 5 * S))->id;
    CHECK(a != 0 && b != 0 && a != b);
    CHECK_EQ(tl.duration(), 15 * S);
    Clip* right = tl.splitAt(m, 4 * S);
    CHECK(right != nullptr);
    CHECK_EQ(tl.videoTracks()[m]->clips_.size(), size_t(3));
    CHECK_EQ(byId(tl, a)->duration, 4 * S);
    if (right) { CHECK_EQ(right->start, 4 * S); CHECK_EQ(right->duration, 6 * S); CHECK_EQ(right->in, 4 * S); }
    CHECK(wellFormed(tl));
}

static void test_ripple_delete_synced() {
    Scene s; Timeline& tl = s.tl;
    tl.removeClip(s.layer, s.ovB, /*ripple*/false);    // sin capas dentro del tramo (ese caso va aparte)
    CHECK(tl.removeClip(s.main, s.b, /*ripple*/true));
    CHECK_EQ(byId(tl, s.c)->start, 10 * S);            // C ocupa el hueco
    CHECK_EQ(byId(tl, s.ovC)->start, 12 * S);          // la capa de C llega con él
    CHECK_EQ(byId(tl, s.capC)->start, 11 * S);         // su subtítulo también
    CHECK_EQ(byId(tl, s.voiceC)->start, 13 * S);       // y la voz
    CHECK(byId(tl, s.capB) == nullptr);                // subtítulo del tramo borrado: se va
    CHECK_EQ(byId(tl, s.capA)->start, 2 * S);          // lo anterior al corte no se mueve
    CHECK_EQ(byId(tl, s.music)->start, TimeUs(0));     // la música que cruza el corte, intacta
    CHECK_EQ(byId(tl, s.music)->duration, 30 * S);
    CHECK(wellFormed(tl));
}

// ESCRITORIO (2026-10-13): la decisión que el README tenía pendiente. Antes
// (Android) una capa que vivía ENTERA dentro del tramo borrado se quedaba,
// bloqueaba a las capas siguientes de su pista (que solo corrían lo que
// cabía) y quedaba desfasada de su video. Ahora se va con el metraje al que
// pertenecía — igual que ya hacían los subtítulos — y las demás capas de su
// pista corren TODA la fila sin bloqueo. El invariante inviolable sigue
// siendo «nada se monta» (wellFormed abajo).
static void test_ripple_delete_blocked_track_never_overlaps() {
    Timeline tl; TrackId m = tl.addVideoTrack(); TrackId l = tl.addSecondaryTrack();
    tl.addClip(m, video(0, 10 * S));
    ClipId b = tl.addClip(m, video(10 * S, 10 * S))->id;
    tl.addClip(m, video(20 * S, 10 * S));
    ClipId inside = tl.addClip(l, video(11 * S, 8 * S, 2))->id;  // 11..19, dentro de B
    ClipId after = tl.addClip(l, video(21 * S, 3 * S, 2))->id;   // 21..24
    tl.removeClip(m, b, true);
    CHECK(byId(tl, inside) == nullptr);        // la capa del tramo borrado se va con él
    CHECK_EQ(byId(tl, after)->start, 11 * S);  // corre el hueco completo (10 s), sin bloqueo
    CHECK_EQ(tl.videoTracks()[m]->clips_[1]->start, 10 * S); // su video sí se adelantó 10 s
    CHECK(wellFormed(tl));
}

static void test_non_ripple_delete_moves_nothing() {
    Scene s; Timeline& tl = s.tl;
    tl.removeClip(s.main, s.b, /*ripple*/false);
    CHECK_EQ(byId(tl, s.c)->start, 20 * S);
    CHECK_EQ(byId(tl, s.ovC)->start, 22 * S);
    CHECK(byId(tl, s.capB) != nullptr);
}

static void test_ripple_only_from_main_track() {
    // Desde una capa: todas las pistas desbloqueadas se corren lo mismo, o
    // nada si alguna no puede (aquí el video B cubre el tramo): nunca se desfasan.
    Scene s; Timeline& tl = s.tl;
    tl.removeClip(s.layer, s.ovB, /*ripple*/true);
    CHECK_EQ(byId(tl, s.c)->start, 20 * S);
    CHECK_EQ(byId(tl, s.capC)->start, 21 * S);
    CHECK_EQ(byId(tl, s.ovC)->start, 22 * S);
    CHECK(wellFormed(tl));
    // Con las demás pistas bloqueadas, el hueco se cierra solo en la suya.
    Scene k; Timeline& t2 = k.tl;
    for (auto* tracks : {&t2.videoTracks(), &t2.audioTracks()}) for (auto& tp : *tracks) tp->locked = true;
    t2.findTrackMut(false, k.layer)->locked = false;
    t2.removeClip(k.layer, k.ovB, /*ripple*/true);
    CHECK_EQ(byId(t2, k.ovC)->start, 19 * S);
    CHECK_EQ(byId(t2, k.c)->start, 20 * S);
    CHECK_EQ(byId(t2, k.capC)->start, 21 * S);
    // Desde la principal, una pista bloqueada no se mueve.
    Scene m; Timeline& t3 = m.tl;
    t3.removeClip(m.layer, m.ovB, false);
    t3.findTrackMut(false, m.text)->locked = true;
    CHECK(t3.removeClip(m.main, m.b, true));
    CHECK_EQ(byId(t3, m.c)->start, 10 * S);
    CHECK_EQ(byId(t3, m.ovC)->start, 12 * S);
    CHECK_EQ(byId(t3, m.capC)->start, 21 * S);
    CHECK(wellFormed(t3));
}

static void test_trim_right_ripples_other_tracks() {
    Scene s; Timeline& tl = s.tl;
    CHECK(tl.trimClip(s.a, /*left*/false, 6 * S, /*sourceDuration*/60 * S)); // A: 10 s -> 6 s
    CHECK_EQ(byId(tl, s.a)->duration, 6 * S);
    CHECK_EQ(byId(tl, s.b)->start, 6 * S);
    CHECK_EQ(byId(tl, s.c)->start, 16 * S);
    CHECK_EQ(byId(tl, s.ovB)->start, 8 * S);
    CHECK_EQ(byId(tl, s.ovC)->start, 18 * S);
    CHECK_EQ(byId(tl, s.capB)->start, 8 * S);
    CHECK_EQ(byId(tl, s.voiceC)->start, 19 * S);
    CHECK_EQ(byId(tl, s.capA)->start, 2 * S);   // estaba sobre A: lo reancla Engine, no Timeline
    CHECK(wellFormed(tl));
    // y al alargar, todo vuelve a su sitio
    CHECK(tl.trimClip(s.a, false, 10 * S, 60 * S));
    CHECK_EQ(byId(tl, s.c)->start, 20 * S);
    CHECK_EQ(byId(tl, s.ovC)->start, 22 * S);
    CHECK_EQ(byId(tl, s.voiceC)->start, 23 * S);
    CHECK(wellFormed(tl));
}

static void test_speed_ripples_other_tracks() {
    Scene s; Timeline& tl = s.tl;
    CHECK(tl.setClipSpeed(s.a, 2.0, 60 * S));        // A: 10 s -> 5 s
    CHECK_EQ(byId(tl, s.a)->duration, 5 * S);
    CHECK_EQ(byId(tl, s.b)->start, 5 * S);
    CHECK_EQ(byId(tl, s.ovB)->start, 7 * S);
    CHECK_EQ(byId(tl, s.capC)->start, 16 * S);
    CHECK_EQ(byId(tl, s.music)->start, TimeUs(0));
    CHECK(wellFormed(tl));
}

static void test_keyframes_travel_with_ripple() {
    Scene s; Timeline& tl = s.tl;
    tl.removeClip(s.layer, s.ovB, /*ripple*/false);
    Clip* ov = const_cast<Clip*>(byId(tl, s.ovC));
    ov->opacity.setKey(22 * S, 0.f); ov->opacity.setKey(23 * S, 1.f);
    tl.removeClip(s.main, s.b, true);                // todo lo de C se adelanta 10 s
    auto& keys = byId(tl, s.ovC)->opacity.keys();
    CHECK_EQ(keys.size(), size_t(2));
    if (keys.size() == 2) { CHECK_EQ(keys[0].t, 12 * S); CHECK_EQ(keys[1].t, 13 * S); }
}

static void test_swap_video_tracks() {
    Timeline tl; tl.addVideoTrack();
    TrackId l1 = tl.addSecondaryTrack(), l2 = tl.addSecondaryTrack();
    ClipId x = tl.addClip(l1, video(0, 5 * S, 2))->id;
    ClipId y = tl.addClip(l1, video(8 * S, 5 * S, 2))->id;   // misma pista: viajan juntos
    ClipId z = tl.addClip(l2, video(2 * S, 9 * S, 3))->id;   // se solapa en tiempo con x e y
    tl.findTrackMut(false, l1)->muted = true;
    tl.swapVideoTracks(l1, l2);
    CHECK(tl.videoTracks()[l2]->find(x) && tl.videoTracks()[l2]->find(y));
    CHECK(tl.videoTracks()[l1]->find(z) != nullptr);
    CHECK_EQ(byId(tl, x)->duration, 5 * S);          // nada se recorta
    CHECK_EQ(byId(tl, z)->duration, 9 * S);
    CHECK(tl.videoTracks()[l2]->muted && !tl.videoTracks()[l1]->muted); // el silencio viaja con la pista
    tl.swapVideoTracks(l1, 99);                      // fuera de rango: no hace nada
    tl.swapVideoTracks(l1, l1);
    CHECK(tl.videoTracks()[l1]->find(z) != nullptr);
    CHECK(wellFormed(tl));
}

static void test_undo_redo_snapshots() {
    TimelineStore store;
    store.reset(std::make_shared<Timeline>());
    ClipId b = 0;
    store.edit([&](Timeline& tl) {
        TrackId m = tl.addVideoTrack(); TrackId t = tl.addTextTrack();
        tl.addClip(m, video(0, 10 * S));
        b = tl.addClip(m, video(10 * S, 10 * S))->id;
        tl.addClip(m, video(20 * S, 10 * S));
        tl.addClip(t, caption(12 * S, 2 * S, "se borra"));
        tl.addClip(t, caption(22 * S, 2 * S, "se corre"));
    });
    CHECK(!store.canUndo());
    store.editTracked([&](Timeline& tl) { tl.removeClip(0, b, true); });
    CHECK_EQ(store.snapshot()->duration(), 20 * S);
    CHECK_EQ(store.snapshot()->videoTracks()[1]->clips_.size(), size_t(1));
    CHECK(store.undo());                             // un solo deshacer lo devuelve todo
    CHECK_EQ(store.snapshot()->duration(), 30 * S);
    CHECK_EQ(store.snapshot()->videoTracks()[1]->clips_.size(), size_t(2));
    CHECK_EQ(store.snapshot()->videoTracks()[1]->clips_[1]->start, 22 * S);
    CHECK(store.redo());
    CHECK_EQ(store.snapshot()->videoTracks()[1]->clips_[0]->start, 12 * S);
    CHECK(!store.canRedo());
}

static void test_effects_clone_and_move() {
    VulkanContext ctx; // sin init(): la GPU nula no lo usa
    EffectRegistry::reg("test_fx", [](VulkanContext& c) { return std::make_unique<TestFx>(c); });
    Timeline tl; TrackId m = tl.addVideoTrack();
    Clip* c = tl.addClip(m, video(5 * S, 10 * S));
    auto fx = EffectRegistry::create("test_fx", ctx);
    CHECK(fx != nullptr);
    static_cast<TestFx*>(fx.get())->amount.setKey(6 * S, 0.25f);
    c->fxChain.push_back(std::move(fx));
    Timeline copy(tl);                               // copia profunda (la que usa deshacer)
    const Clip* cc = copy.videoTracks()[m]->clips_[0].get();
    CHECK_EQ(cc->fxChain.size(), size_t(1));
    CHECK(cc->fxChain[0].get() != c->fxChain[0].get());
    CHECK_EQ(cc->fxChain[0]->params().at("amount")->keys().size(), size_t(1));
    tl.videoTracks()[m]->clips_[0]->moveTo(15 * S);  // los keyframes del efecto viajan
    CHECK_EQ(c->fxChain[0]->params().at("amount")->keys()[0].t, 16 * S);
    CHECK_EQ(cc->fxChain[0]->params().at("amount")->keys()[0].t, 6 * S); // la copia no se toca
}

static void test_project_roundtrip() {
    VulkanContext ctx;
    EffectRegistry::reg("test_fx", [](VulkanContext& c) { return std::make_unique<TestFx>(c); });
    installNullEffectFactory(ctx);
    Scene s; Timeline& tl = s.tl;
    tl.findTrackMut(false, s.main)->muted = true;
    tl.findTrackMut(true, 1)->muted = true;
    Clip* a = const_cast<Clip*>(byId(tl, s.a));
    a->opacity.setKey(1 * S, 0.5f); a->hidden = false;
    auto fx = EffectRegistry::create("test_fx", ctx);
    static_cast<TestFx*>(fx.get())->amount.setKey(2 * S, 0.75f);
    a->fxChain.push_back(std::move(fx));
    // Una máscara vectorial en la capa (After Effects ✓): tiene que
    // sobrevivir al guardado y la carga ✓.
    {
        Mask m;
        m.mode = Mask::Mode::Subtract;
        m.feather = 12.f;
        m.expansion = -4.f;
        m.opacity = 0.75f;
        m.inverted = true;
        m.path.vertices.push_back({10.f, 20.f, 1.f, 2.f, 3.f, 4.f, true});
        m.path.vertices.push_back({110.f, 20.f, 0, 0, 0, 0, true});
        m.path.vertices.push_back({110.f, 120.f, 0, 0, 0, 0, true});
        // El PLANO PROPIO de la máscara (3D ✓): su Z y sus giros, relativos a
        // la capa ✓. También tienen que sobrevivir al guardado ✓.
        m.posZ.setKey(0, 140.f);
        m.rotX.setKey(0, 12.f);
        m.rotY.setKey(0, 38.f);
        a->masks.push_back(std::move(m));
    }
    // El 3D de la capa: la profundidad, la orientación y el ancla se
    // guardan SIEMPRE ✓, aunque la capa esté en 2D (si no, al pasar a 2D y
    // volver a 3D los valores se perdían ✗).
    {
        a->layer3d.is3D = true;
        a->layer3d.posZ.setKey(0, 250.f);
        a->layer3d.rotX.setKey(0, 15.f);
        a->layer3d.rotY.setKey(0, -30.f);
        a->layer3d.rotZ.setKey(0, 45.f);
        a->layer3d.anchorZ.setKey(0, 12.f);
    }
    // La copia del clip (la que hacen el COW de los snapshots y el
    // deshacer) tiene que llevarse las mascaras ✓. El constructor de copia
    // es privado ✗, asi que se comprueba con el JSON (que usa la misma
    // copia por detras ✗) y con el snapshot del motor ✗.
    {
        const std::string conMascara = toJson(tl);
        CHECK(conMascara.find("\"masks\"") != std::string::npos);
    }
    SourceMap sources{{1, "/videos/principal.mp4"}, {3, "/audio/musica.mp3"}};
    const std::string text = toJson(tl, sources);
    CHECK(!text.empty());
    CHECK(text.find("masks") != std::string::npos);
    SourceMap loadedSources;
    std::unique_ptr<Timeline> back;
    try { back = fromJson(text, &loadedSources); }
    catch (const std::exception& e) { std::printf("    excepción: %s\n", e.what()); }
    CHECK(back != nullptr);
    if (!back) return;
    CHECK_EQ(back->videoTracks().size(), tl.videoTracks().size());
    CHECK_EQ(back->audioTracks().size(), tl.audioTracks().size());
    CHECK_EQ(back->duration(), tl.duration());
    CHECK(back->videoTracks()[s.main]->muted);       // el silencio de pista se guarda
    CHECK(!back->videoTracks()[s.layer]->muted);
    CHECK(back->audioTracks()[1]->muted && !back->audioTracks()[0]->muted);
    // El 3D de la capa sobrevive al viaje ✓.
    {
        Clip* b = const_cast<Clip*>(byId(*back, s.a));
        CHECK(b != nullptr);
        if (b) {
            CHECK(b->layer3d.is3D);
            CHECK_EQ(b->layer3d.posZ.evaluate(0), 250.f);
            CHECK_EQ(b->layer3d.rotX.evaluate(0), 15.f);
            CHECK_EQ(b->layer3d.rotY.evaluate(0), -30.f);
            CHECK_EQ(b->layer3d.rotZ.evaluate(0), 45.f);
            CHECK_EQ(b->layer3d.anchorZ.evaluate(0), 12.f);
            // Y también cuando la capa vuelve a 2D: los valores se quedan
            // guardados ✓ (el 3D→2D→3D no los pierde ✗). Se hace sobre una
            // COPIA, para no tocar el proyecto que se compara después ✓.
            std::unique_ptr<Timeline> copia;
            try { copia = fromJson(toJson(*back), nullptr); } catch (...) {}
            CHECK(copia != nullptr);
            if (copia) {
                Clip* c0 = const_cast<Clip*>(byId(*copia, s.a));
                CHECK(c0 != nullptr);
                if (c0) {
                    c0->layer3d.is3D = false;
                    std::unique_ptr<Timeline> back2;
                    try { back2 = fromJson(toJson(*copia), nullptr); } catch (...) {}
                    CHECK(back2 != nullptr);
                    if (back2) {
                        const Clip* c2 = byId(*back2, s.a);
                        CHECK(c2 != nullptr);
                        if (c2) {
                            CHECK(!c2->layer3d.is3D);
                            CHECK_EQ(c2->layer3d.posZ.evaluate(0), 250.f);
                            CHECK_EQ(c2->layer3d.rotY.evaluate(0), -30.f);
                            CHECK_EQ(c2->layer3d.anchorZ.evaluate(0), 12.f);
                        }
                    }
                }
            }
        }
    }
    // La pista que "cede" (sidechain) también se guarda ✓.
    tl.audioTracks()[0]->ducked = true;
    tl.videoTracks()[s.layer]->ducked = true;
    {
        SourceMap s2{{1, "/videos/principal.mp4"}, {3, "/audio/musica.mp3"}};
        std::unique_ptr<Timeline> back2;
        try { back2 = fromJson(toJson(tl, s2), nullptr); }
        catch (const std::exception& e) { std::printf("    excepción: %s\n", e.what()); }
        CHECK(back2 != nullptr);
        if (back2) {
            CHECK(back2->audioTracks()[0]->ducked);
            CHECK(back2->videoTracks()[s.layer]->ducked);
            CHECK(!back2->audioTracks()[1]->ducked);
        }
        tl.audioTracks()[0]->ducked = false;
        tl.videoTracks()[s.layer]->ducked = false;
    }
    CHECK(back->videoTracks()[s.text]->type() == TrackType::Text);
    const Clip* capB = byId(*back, s.capB);
    CHECK(capB && capB->text.isCaption && capB->text.text == "sobre B");
    const Clip* a2 = byId(*back, s.a);
    CHECK(a2 && a2->opacity.keys().size() == 1 && a2->fxChain.size() == 1);
    // La mascara: modo, difuminado, engorde, opacidad, inversion y el camino ✓.
    CHECK(a2 && a2->masks.size() == 1);
    if (a2 && a2->masks.size() == 1) {
        const Mask& m = a2->masks[0];
        CHECK(m.mode == Mask::Mode::Subtract);
        CHECK(std::fabs(m.feather - 12.f) < 0.01f);
        CHECK(std::fabs(m.expansion + 4.f) < 0.01f);
        CHECK(std::fabs(m.opacity - 0.75f) < 0.01f);
        CHECK(m.inverted);
        CHECK(m.path.vertices.size() == 3);
        if (m.path.vertices.size() == 3) {
            CHECK(std::fabs(m.path.vertices[0].x - 10.f) < 0.01f);
            CHECK(std::fabs(m.path.vertices[0].outX - 3.f) < 0.01f);
            CHECK(m.path.vertices[0].closed);
        }
        // El plano propio de la máscara (3D ✓) ✓.
        CHECK(m.posZ.keys().size() == 1 && std::fabs(m.posZ.evaluate(0) - 140.f) < 0.01f);
        CHECK(m.rotX.keys().size() == 1 && std::fabs(m.rotX.evaluate(0) - 12.f) < 0.01f);
        CHECK(m.rotY.keys().size() == 1 && std::fabs(m.rotY.evaluate(0) - 38.f) < 0.01f);
    }
    if (a2 && a2->fxChain.size() == 1) CHECK(a2->fxChain[0]->typeName() == "test_fx");
    CHECK(loadedSources.size() == 2 && loadedSources[3] == "/audio/musica.mp3");
    // guardar-abrir-guardar es estable. Se compara sin el mapa de fuentes: es un
    // unordered_map y el orden en que se escribe puede variar sin que cambie el contenido.
    CHECK(toJson(*back) == toJson(tl));
    CHECK(wellFormed(*back));
}


// ESCRITORIO: versión del formato y efectos desconocidos.
// Antes, un proyecto con un efecto que esta versión no conoce fallaba
// ENTERO al abrir (la persona perdía el proyecto) y el formato no tenía
// versión: no se podía ni detectar un archivo del futuro.
static void test_project_schema_and_unknown_effects() {
    VulkanContext ctx;
    EffectRegistry::reg("test_fx2", [](VulkanContext& c) { return std::make_unique<TestFx>(c); });
    installNullEffectFactory(ctx);
    Scene s; Timeline& tl = s.tl;
    Clip* a = const_cast<Clip*>(byId(tl, s.a));

    // 1. Al guardar se escribe la versión del formato.
    const std::string text = toJson(tl);
    CHECK(text.find("\"schema\"") != std::string::npos);

    // 2. Un proyecto de una versión más nueva se rechaza con un mensaje claro.
    {
        // El número de esquema se busca por la ETIQUETA, no por su valor: el
        // formato sube de versión (la capa de cámara lo llevó a la 2 ✓) y una
        // prueba que buscara un número fijo dejaría de probar nada ✓.
        std::string future = text;
        const size_t p = future.find("\"schema\":");
        CHECK(p != std::string::npos);
        if (p != std::string::npos) {
            const size_t fin = future.find_first_of(",}", p);
            future.replace(p, fin - p, "\"schema\": 99");
        }
        bool threw = false;
        std::string msg;
        try { fromJson(future); }
        catch (const std::exception& e) { threw = true; msg = e.what(); }
        CHECK(threw);
        CHECK(msg.find("más nueva") != std::string::npos);
    }

    // 3. Un efecto desconocido se CONSERVA y no rompe la carga.
    {
        std::string withUnknown = text;
        // Se inserta un efecto inventado en la cadena del primer clip.
        const size_t fxKey = withUnknown.find("\"fx\": [");
        CHECK(fxKey != std::string::npos);
        if (fxKey != std::string::npos) {
            const size_t arr = withUnknown.find('[', fxKey);
            const size_t close = withUnknown.find(']', arr);
            const bool empty = withUnknown.find_first_not_of(" \n\r\t", arr + 1) == close;
            const std::string ins = std::string("{\"type\":\"efecto_del_futuro\",\"params\":{\"x\":3.5}}") +
                                    (empty ? "" : ",");
            withUnknown.insert(arr + 1, ins);
            std::unique_ptr<Timeline> back;
            bool threw = false;
            try { back = fromJson(withUnknown); }
            catch (const std::exception& e) { threw = true; std::printf("    excepción: %s\n", e.what()); }
            CHECK(!threw);
            CHECK(back != nullptr);
            if (back) {
                const Clip* c = byId(*back, s.a);
                CHECK(c != nullptr);
                bool found = false;
                if (c) for (const auto& fx : c->fxChain) found = found || fx->typeName() == "efecto_del_futuro";
                CHECK(found);
                // Y al volver a guardar, sigue ahí (no se pierde).
                CHECK(toJson(*back).find("efecto_del_futuro") != std::string::npos);
            }
        }
    }

    // 4. deepCopy() de un clip con efecto desconocido no guarda un nullptr
    //    (antes era una desreferencia nula latente).
    {
        std::unique_ptr<Clip> copy = a->deepCopy();
        CHECK(copy != nullptr);
        if (copy) CHECK(copy->fxChain.size() == a->fxChain.size());
    }
}

// ESCRITORIO: comportamientos. Sin pila, el clip se dibuja EXACTAMENTE igual;
// con pila, el valor es determinista y viaja en el proyecto.

static void test_camera_layer_project() {
    // ── Fase B1: la cámara como CAPA, ida y vuelta del proyecto ──
    Timeline tl;
    tl.addVideoTrack();
    tl.addClip(0, video(0, 10 * S), false, false);
    tl.addCameraTrack();
    auto cl = std::make_unique<Clip>();
    cl->sourceId = 0; cl->sourceType = SourceType::Video;
    cl->start = 2 * S; cl->duration = 4 * S;          // solo cubre una parte
    cl->cam = std::make_unique<Camera3DData>();
    cl->cam->enabled = true;
    cl->cam->posX.setKey(2 * S, -300.f);
    cl->cam->fov.setKey(2 * S, 40.f);
    tl.addClip(tl.videoTracks().size() - 1, std::move(cl), false, false);
    CHECK(wellFormed(tl));

    // Ida y vuelta: la pista de cámara, el dato y sus claves vuelven.
    const std::string text = toJson(tl);
    std::unique_ptr<Timeline> back;
    try { back = fromJson(text, nullptr); }
    catch (const std::exception& e) { std::printf("    excepción: %s\n", e.what()); }
    CHECK(back != nullptr);
    if (!back) return;
    CHECK_EQ(back->videoTracks().size(), size_t(2));
    CHECK(back->videoTracks()[1]->type() == TrackType::Camera);
    const Clip* camLayer = back->videoTracks()[1]->clips_.front().get();
    CHECK(camLayer && camLayer->isCameraLayer());
    CHECK(camLayer->cam != nullptr);
    CHECK(camLayer->cam->enabled);
    CHECK(std::fabs(camLayer->cam->posX.evaluate(2 * S) + 300.f) < 1e-4f);
    CHECK(std::fabs(camLayer->cam->fov.evaluate(2 * S) - 40.f) < 1e-4f);
    CHECK(std::fabs(camLayer->cam->posZ.evaluate(0) + 1000.f) < 1e-4f);   // el resto, de fábrica

    // La cámara que DIBUJA: dentro del tramo, la capa manda… ✓
    CHECK(std::fabs(activeCamera3D(*back, 3 * S, 960.f, 540.f).cam->posX.evaluate(3 * S) + 300.f) < 1e-3f);
    // … y fuera de su tramo, sin legacy encendida: la implícita ✓.
    CHECK(activeCamera3D(*back, 8 * S, 960.f, 540.f).cam == &back->camera);
    CHECK(!back->camera.enabled);
    // Con la legacy encendida: fuera del tramo manda la legacy…
    back->camera.enabled = true;
    back->camera.posX.setKey(0, -50.f);
    CHECK(std::fabs(activeCamera3D(*back, 8 * S, 960.f, 540.f).cam->posX.evaluate(8 * S) + 50.f) < 1e-3f);
    // … y DENTRO del tramo sigue mandando la capa, aunque haya las dos ✓.
    CHECK(std::fabs(activeCamera3D(*back, 3 * S, 960.f, 540.f).cam->posX.evaluate(3 * S) + 300.f) < 1e-3f);

    // Las claves de la capa de cámara van con el clip (moveTo ✓).
    Clip* ml = back->videoTracks()[1]->clips_.front().get();
    ml->moveTo(4 * S);
    CHECK_EQ(ml->start, 4 * S);
    CHECK(std::fabs(ml->cam->posX.evaluate(4 * S) + 300.f) < 1e-4f);
}

static void test_custom_props_roundtrip_and_move() {
    Timeline tl;
    const TrackId v = tl.addVideoTrack(TrackType::Main);
    auto c = video(1 * S, 4 * S);
    c->id = 42;
    c->customProps["trim_start"] = Property<float>{0.0f};
    c->customProps["trim_start"].setKey(1 * S, 0.1f, Interp::Linear);
    c->customProps["trim_start"].setKey(3 * S, 0.8f, Interp::EaseInOut);
    c->customProps["trim_end"] = Property<float>{1.0f};
    c->customProps["trim_offset"] = Property<float>{0.0f};
    c->customProps["trim_offset"].setKey(1 * S, -45.0f, Interp::Linear);
    c->customProps["trim_offset"].setKey(3 * S, 90.0f, Interp::Linear);
    const_cast<Track*>(tl.videoTracks()[v].get())->clips_.push_back(std::move(c));

    std::unique_ptr<Timeline> back;
    try { back = fromJson(toJson(tl), nullptr); } catch (...) {}
    CHECK(back != nullptr);
    if (!back) return;
    Clip* r = back->videoTracks()[0]->clips_[0].get();
    CHECK_EQ(r->customProps.size(), size_t(3));
    CHECK_EQ(r->customProps["trim_start"].keys().size(), size_t(2));
    CHECK(std::fabs(r->customProps["trim_start"].evaluate(2 * S) - 0.45f) < 1e-4f);
    CHECK(std::fabs(r->customProps["trim_end"].defaultValue() - 1.0f) < 1e-6f);
    CHECK(std::fabs(r->customProps["trim_end"].evaluate(2 * S) - 1.0f) < 1e-6f);
    CHECK(std::fabs(r->customProps["trim_offset"].evaluate(2 * S) - 22.5f) < 1e-4f);

    r->moveTo(3 * S);
    CHECK_EQ(r->start, 3 * S);
    CHECK(std::fabs(r->customProps["trim_start"].evaluate(3 * S) - 0.1f) < 1e-4f);
    CHECK(std::fabs(r->customProps["trim_start"].evaluate(5 * S) - 0.8f) < 1e-4f);
}

static void test_behaviors() {
    auto c = video(2 * S, 4 * S);
    c->id = 7;
    c->px.setKey(2 * S, 0.1f); c->px.setKey(6 * S, 0.3f);
    const Mat3 before = c->buildTransform(3 * S);
    const float opBefore = c->frameAt(3 * S).opacity;
    c->behaviors.push_back({"oscillate", "pos_x", 1.f, 1.f, 1, 0, 0, false, {}});   // apagado: nada cambia
    const Mat3 off = c->buildTransform(3 * S);
    bool same = true; for (int i = 0; i < 9; ++i) same = same && off.m[i] == before.m[i];
    CHECK(same);
    c->behaviors[0].enabled = true;
    // oscilar 1 Hz, intensidad 1 = 0,05 en NDC: a 0,25 s del inicio del clip suma +0,05
    const Mat3 m = c->buildTransform(2 * S + S / 4);
    CHECK(std::fabs(m.m[6] - (c->px.evaluate(2 * S + S / 4) + 0.05f)) < 1e-4f);
    CHECK(c->frameAt(3 * S).opacity == opBefore);                 // no toca otras propiedades
    c->behaviors.push_back({"pulse", "scale", 2.f, 1.f, 1, 0, 0, true, {}});
    c->behaviors.push_back({"wiggle", "rotation", 1.f, 3.f, 42, 0, 0, true, {}});
    c->behaviors.push_back({"futuro_desconocido", "pos_y", 1.f, 1.f, 1, 0, 0, true, {}});
    const Mat3 a = c->buildTransform(3 * S + 123), b = c->buildTransform(3 * S + 123);
    same = true; for (int i = 0; i < 9; ++i) same = same && a.m[i] == b.m[i] && std::isfinite(a.m[i]);
    CHECK(same);                                                    // determinista y finito
    CHECK(findBehaviorType("wiggle") != nullptr && findBehaviorType("futuro_desconocido") == nullptr);
    // copia profunda y guardado
    auto copy = c->deepCopy();
    CHECK(copy->behaviors.size() == 4);
    Timeline tl; tl.addVideoTrack(TrackType::Main);
    const_cast<Track*>(tl.videoTracks()[0].get())->clips_.push_back(std::move(c));
    VulkanContext ctx;
    std::unique_ptr<Timeline> back;
    try { back = fromJson(toJson(tl), nullptr); } catch (...) {}
    CHECK(back != nullptr);
    if (!back) return;
    const Clip& r = *back->videoTracks()[0]->clips_[0];
    CHECK(r.behaviors.size() == 4 && r.behaviors[2].type == "wiggle" && r.behaviors[2].seed == 42 && r.behaviors[3].type == "futuro_desconocido");
    const Mat3 rm = r.buildTransform(3 * S + 123);
    same = true; for (int i = 0; i < 9; ++i) same = same && std::fabs(rm.m[i] - a.m[i]) < 1e-5f;
    CHECK(same);
    CHECK(toJson(*back) == toJson(tl));
    if (toJson(*back) != toJson(tl)) { const std::string x = toJson(*back), y = toJson(tl); size_t i = 0; while (i < x.size() && i < y.size() && x[i] == y[i]) ++i; std::printf("    difiere en %zu: «%s» vs «%s»\n", i, x.substr(i > 60 ? i - 60 : 0, 140).c_str(), y.substr(i > 60 ? i - 60 : 0, 140).c_str()); }
}


// La tabla de propiedades animables es un CONTRATO: los nombres viajan en los
// proyectos, en las órdenes MCP, en las expresiones y entre plataformas.
static void test_anim_props_contract() {
    // Los nombres no se pueden quitar ni cambiar (romperían proyectos viejos).
    const char* const frozen[] = {
        "pos_x", "pos_y", "scale_x", "scale_y", "rotation", "opacity", "anchor_x", "anchor_y",
        "pos_z", "rot_x", "rot_y", "rot_z", "anchor_z",
        "volume", "eq_low", "eq_mid", "eq_high", "pitch", "reverb_room", "reverb_wet",
        "gate_amount", "fade_in", "fade_out", "duck_attack", "duck_release", "scale"};
    for (const char* n : frozen) CHECK(dcore::findAnimProp(n) != nullptr);
    CHECK(dcore::findAnimProp("no_existe") == nullptr);

    Clip c;
    std::vector<const void*> seen;
    std::vector<std::string_view> names;
    for (const auto& s : dcore::kAnimProps) {
        for (auto n : names) CHECK(n != s.name);          // sin nombres repetidos
        names.push_back(s.name);
        Property<float>* p = s.first(c);
        CHECK(p != nullptr);
        if (s.isAlias()) continue;
        for (const void* q : seen) CHECK(q != p);         // cada fila, una propiedad distinta
        seen.push_back(p);
        // El puntero apunta DENTRO del clip (no a una copia temporal).
        const auto* base = reinterpret_cast<const char*>(&c);
        const auto* at = reinterpret_cast<const char*>(p);
        CHECK(at >= base && at < base + sizeof(Clip));
    }
    const auto* scale = dcore::findAnimProp("scale");
    CHECK(scale && scale->isAlias() && scale->first(c) == &c.sx && scale->second(c) == &c.sy);
}

// La cadencia como racional: las NTSC exactas y el instante de cada fotograma
// sin deriva (antes av_d2q(29.97) = 2997/100 y el tiempo iba en double).
static void test_frame_rate() {
    using dcore::FrameRate;
    using dcore::frameRateFromFps;
    CHECK(frameRateFromFps(23.976) == (FrameRate{24000, 1001}));
    CHECK(frameRateFromFps(29.97) == (FrameRate{30000, 1001}));
    CHECK(frameRateFromFps(30000.0 / 1001.0) == (FrameRate{30000, 1001}));   // lo que da av_q2d
    CHECK(frameRateFromFps(59.94) == (FrameRate{60000, 1001}));
    CHECK(frameRateFromFps(119.88) == (FrameRate{120000, 1001}));
    CHECK(frameRateFromFps(24) == (FrameRate{24, 1}));
    CHECK(frameRateFromFps(25) == (FrameRate{25, 1}));
    CHECK(frameRateFromFps(60) == (FrameRate{60, 1}));
    CHECK(frameRateFromFps(12.5) == (FrameRate{25, 2}));
    CHECK(!frameRateFromFps(0).valid());
    CHECK(!frameRateFromFps(-5).valid());

    const FrameRate ntsc{30000, 1001};
    CHECK_EQ(dcore::frameTimeUs(0, ntsc), TimeUs(0));
    CHECK_EQ(dcore::frameTimeUs(1, ntsc), TimeUs(33367));            // 33 366,67 µs
    CHECK_EQ(dcore::frameTimeUs(30000, ntsc), TimeUs(1'001'000'000)); // exacto: 1001 s
    // Una hora de 29,97: 107 892 fotogramas; con double y 29.97 el último
    // instante se iba 3,6 ms respecto a 30000/1001.
    CHECK_EQ(dcore::frameTimeUs(107'892, ntsc), TimeUs(3'599'996'400));
    CHECK_EQ(dcore::frameCountForDuration(1'001'000'000, ntsc), int64_t(30000));
    CHECK_EQ(dcore::frameCountForDuration(10'000'000, FrameRate{25, 1}), int64_t(250));
    // Monótono y sin saltos dobles en una exportación larga (24 h a 59,94).
    const FrameRate r5994{60000, 1001};
    TimeUs prev = -1;
    bool monotonic = true;
    for (int64_t f = 0; f < 5'178'816; f += 997) {
        const TimeUs t = dcore::frameTimeUs(f, r5994);
        monotonic = monotonic && t > prev;
        prev = t;
    }
    CHECK(monotonic);
}

// La entrada y la salida de la CAPA (la pista): su pose en el tiempo, que no
// se pisen en una capa corta, y que viajen por el proyecto — junto con la
// opacidad animada de la capa, que antes NO se guardaba.
static void test_layer_transitions() {
    Scene s; Timeline& tl = s.tl;
    Track& t = *tl.findTrackMut(false, s.layer);   // clips de 12 s a 26 s
    CHECK(!t.hasLayerTransitions());
    CHECK(t.layerTransitionAt(13 * S).identity());
    t.layerIn = LayerTransition::Fade;   t.layerInUs = 1 * S;
    t.layerOut = LayerTransition::SlideLeft; t.layerOutUs = 2 * S;
    CHECK(t.hasLayerTransform());
    CHECK(t.layerTransitionAt(12 * S).opacity == 0.f);                    // empieza invisible
    const float half = t.layerTransitionAt(12 * S + S / 2).opacity;
    CHECK(half > 0.5f && half < 1.f);                                      // ease-out: pasado de la mitad
    CHECK(t.layerTransitionAt(18 * S).identity());                         // en medio, en su sitio
    {
        // El convenio de signos (py positiva = abajo en pantalla): «desde
        // arriba» empieza ARRIBA (dy < 0) y «desde abajo», abajo.
        Track& u = *tl.findTrackMut(false, s.text);
        u.layerIn = LayerTransition::SlideUp;   u.layerInUs = S / 2;
        CHECK(u.layerTransitionAt(u.clips_.front()->start).dy == -2.f);
        u.layerIn = LayerTransition::SlideDown;
        CHECK(u.layerTransitionAt(u.clips_.front()->start).dy == 2.f);
        u.layerIn = LayerTransition::None;
    }
    CHECK(t.layerTransitionAt(26 * S).dx == -2.f);                         // al final, fuera por la izquierda
    CHECK(t.layerTransitionAt(25 * S).dx < 0.f && t.layerTransitionAt(25 * S).dx > -2.f);
    // La matriz de la capa lleva el desplazamiento; la de los clips no cambia.
    CHECK(std::fabs(t.buildTransform(26 * S).m[6] - (-2.f)) < 1e-6f);
    // Una capa corta (2 s) con entrada y salida de 5 s: se recortan a la
    // mitad del tramo y no se pisan (a mitad, la capa está entera).
    Track& m = *tl.findTrackMut(false, s.main);   // 0..30 s
    m.layerIn = LayerTransition::Zoom; m.layerInUs = 40 * S;
    CHECK(m.layerTransitionAt(15 * S).identity());
    m.layerIn = LayerTransition::None;
    // Viaje por el proyecto, con la opacidad animada de la capa.
    t.topacity.setKeys({{12 * S, 0.25f, Interp::Linear}, {20 * S, 1.f, Interp::Linear}});
    std::unique_ptr<Timeline> back;
    try { back = fromJson(toJson(tl), nullptr); }
    catch (const std::exception& e) { std::printf("    excepción: %s\n", e.what()); }
    CHECK(back != nullptr);
    if (!back) return;
    const Track& b = *back->videoTracks()[s.layer];
    CHECK(b.layerIn == LayerTransition::Fade && b.layerInUs == 1 * S);
    CHECK(b.layerOut == LayerTransition::SlideLeft && b.layerOutUs == 2 * S);
    CHECK_EQ(b.topacity.keys().size(), size_t(2));                        // antes se perdía
    CHECK(std::fabs(b.topacity.evaluate(16 * S) - t.topacity.evaluate(16 * S)) < 1e-6f);
    CHECK(!back->videoTracks()[s.main]->hasLayerTransitions());
}

int main() {
    const std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"comportamientos", test_behaviors},
        {"propiedades animables: la tabla compartida", test_anim_props_contract},
        {"propiedades dinámicas (trim_*): guardar y mover", test_custom_props_roundtrip_and_move},
        {"cadencia racional (NTSC exacta)", test_frame_rate},
        {"entrada y salida de la capa (y su opacidad guardada)", test_layer_transitions},
        {"insertar y cortar", test_insert_and_split},
        {"cerrar espacio sincroniza todas las pistas", test_ripple_delete_synced},
        {"cerrar espacio: la capa entera dentro del tramo se va con él", test_ripple_delete_blocked_track_never_overlaps},
        {"eliminar sin cerrar espacio no mueve nada", test_non_ripple_delete_moves_nothing},
        {"solo el video principal arrastra a los demás", test_ripple_only_from_main_track},
        {"recortar el final arrastra las demás pistas", test_trim_right_ripples_other_tracks},
        {"cambiar velocidad arrastra las demás pistas", test_speed_ripples_other_tracks},
        {"los keyframes viajan con el corrimiento", test_keyframes_travel_with_ripple},
        {"intercambio de capas", test_swap_video_tracks},
        {"deshacer y rehacer", test_undo_redo_snapshots},
        {"efectos: copia profunda y movimiento", test_effects_clone_and_move},
        {"guardar y abrir proyecto", test_project_roundtrip},
        {"versión del formato y efectos desconocidos", test_project_schema_and_unknown_effects},
        {"la capa de cámara en el proyecto", test_camera_layer_project},
    };
    for (auto& [name, fn] : tests) {
        g_test = name; int before = g_failed;
        try { fn(); } catch (const std::exception& e) { ++g_failed; std::printf("    EXCEPCIÓN [%s] %s\n", name, e.what()); }
        std::printf("%s  %s\n", g_failed == before ? "ok   " : "FALLA", name);
    }
    std::printf("\n%d comprobaciones, %d fallos\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
