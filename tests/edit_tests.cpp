// Pruebas de EditSession (la mitad de edición del Engine, en escritorio).
// Sin GPU: los efectos no se prueban aquí (ctx nulo); sí cortar, recortar,
// mover, borrar, duplicar, cambiar de pista, gestos y deshacer/rehacer.
#include "../engine/edit_session.h"
#include "../core/timeline/transform_world.h"
#include "../core/resilience/project_io.h"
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
    return EditSession([](SourceId s) { auto it = g_sources.find(s); return it == g_sources.end() ? TimeUs(0) : it->second; });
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
    // El subclip (el «Insertar» con In/Out): el `in` y la duración se acotan
    // a la fuente (aquí 10 s), y la superposición al 18 % —la del motor, para
    // el picture-in-picture de Android— se puede apagar (el escritorio pone
    // las pistas superiores a tamaño completo).
    const ClipId sub = e.addVideoClip(1, 1, 6 * S, 8 * S, 5 * S, /*pipScale=*/false);
    CHECK(sub != 0);
    CHECK_EQ(clip(e, sub)->in, 8 * S);
    CHECK_EQ(clip(e, sub)->duration, 2 * S); // no pasa de la fuente
    CHECK(clip(e, sub)->sx.keys().empty());  // sin la escala del PiP
    const ClipId pip = e.addVideoClip(1, 2, 6 * S, 0, 1 * S);
    CHECK(pip != 0);
    CHECK(!clip(e, pip)->sx.keys().empty()); // con la escala del PiP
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

// Roll y slide (como Premiere). Son operaciones propias: el recorte normal
// propaga (si alargas un clip, los de detrás se mueven), así que no puede
// expresarlas.
static void testRollSlide() {
    // Fuentes de 10 s cada una: los tres clips de la pista caben enteros.
    auto make = [] {
        return EditSession([](SourceId) { return TimeUs(10 * S); });
    };
    g_test = "roll: la unión se mueve y los dos clips cambian de longitud";
    auto e = make();
    const ClipId a = e.addVideoClip(1, 0, 0);        // [0, 10)
    const ClipId b = e.addVideoClip(2, 0, 10 * S);   // [10, 20)
    const ClipId c = e.addVideoClip(3, 0, 20 * S);   // [20, 30)
    CHECK_EQ(clip(e, a)->duration, 10 * S);
    CHECK_EQ(clip(e, b)->start, 10 * S);

    e.rollClips(a, b, 12 * S);                       // la unión pasa de 10 s a 12 s
    CHECK_EQ(clip(e, a)->duration, 12 * S);           // el izquierdo se alarga
    CHECK_EQ(clip(e, b)->start, 12 * S);             // el derecho empieza ahí
    CHECK_EQ(clip(e, b)->duration, 8 * S);            // y se acorta: su final no se mueve
    CHECK_EQ(clip(e, b)->end(), 20 * S);              // el final de la pista, igual
    CHECK_EQ(clip(e, c)->start, 20 * S);              // los de detrás NO se mueven
    CHECK_EQ(clip(e, b)->in, 2 * S);                  // la entrada en la fuente avanza
    CHECK(wellFormed(*e.snapshot()));

    // La unión no puede pasar de los límites: el movimiento se LIMITA (como
    // en Premiere) y ningún clip se queda sin longitud.
    e.rollClips(a, b, 0);
    CHECK_EQ(clip(e, a)->duration, 100'000);          // lo mínimo
    CHECK_EQ(clip(e, b)->duration, 20 * S - 100'000);
    e.rollClips(a, b, 100 * S);
    CHECK_EQ(clip(e, b)->duration, 100'000);          // también por el otro lado
    CHECK(wellFormed(*e.snapshot()));

    g_test = "slide: el clip se desliza y los vecinos se estiran";
    auto f = make();
    const ClipId x = f.addVideoClip(1, 0, 0);        // [0, 10)
    const ClipId y = f.addVideoClip(2, 0, 10 * S);   // [10, 20)
    const ClipId z = f.addVideoClip(3, 0, 20 * S);   // [20, 30)
    const TimeUs before = f.snapshot()->duration();

    f.slideClip(y, 12 * S);                           // el del medio va de 10 s a 12 s
    CHECK_EQ(clip(f, x)->duration, 12 * S);           // el anterior se estira
    CHECK_EQ(clip(f, y)->start, 12 * S);
    CHECK_EQ(clip(f, y)->duration, 10 * S);           // el deslizado conserva su duración
    CHECK_EQ(clip(f, z)->start, 22 * S);             // el siguiente también se mueve
    CHECK_EQ(clip(f, z)->duration, 8 * S);            // y se acorta
    CHECK_EQ(f.snapshot()->duration(), before);       // la pista no cambia de largo
    CHECK_EQ(clip(f, z)->in, 2 * S);
    CHECK(wellFormed(*f.snapshot()));

    // El transform de la CAPA vive en la PISTA y se compone con el de cada
    // clip (así un clip con su propia animación no se pisa con la de la capa).
    g_test = "transform de capa en la pista";
    auto m2 = make();
    const ClipId q1 = m2.addVideoClip(1, 0, 0);
    const ClipId q2 = m2.addVideoClip(2, 0, 10 * S);
    CHECK(m2.setLayerTransform(0, false, "pos_x", 0.25f));
    // El clip NO se toca: el transform vive en la pista.
    CHECK_EQ(clip(m2, q1)->px.keys().size(), size_t(0));
    CHECK_EQ(clip(m2, q2)->px.keys().size(), size_t(0));
    // La matriz de la pista lleva el desplazamiento.
    const Mat3 tm = m2.snapshot()->videoTracks()[0]->buildTransform(0);
    CHECK(std::fabs(tm.m[6] - 0.25f) < 0.001f);
    // Y se compone con el transform del clip al construir el fotograma.
    const FrameRequest fr = clip(m2, q1)->frameAt(0, &tm);
    CHECK(std::fabs(fr.transform.m[6] - 0.25f) < 0.001f);
    m2.undo();
    CHECK(m2.snapshot()->videoTracks()[0]->tpx.keys().empty());

    // La capa se ANIMA: dos claves y la matriz cambia con el tiempo.
    CHECK(m2.setLayerKeyAt(0, false, "pos_x", 0, 0.25f, 2));
    CHECK(m2.setLayerKeyAt(0, false, "pos_x", 2 * S, 0.75f, 2));
    CHECK_EQ(m2.snapshot()->videoTracks()[0]->tpx.keys().size(), size_t(2));
    const Mat3 t0 = m2.snapshot()->videoTracks()[0]->buildTransform(0);
    const Mat3 t1 = m2.snapshot()->videoTracks()[0]->buildTransform(1 * S);
    const Mat3 t2 = m2.snapshot()->videoTracks()[0]->buildTransform(2 * S);
    CHECK(std::fabs(t0.m[6] - 0.25f) < 0.001f);
    CHECK(std::fabs(t1.m[6] - 0.50f) < 0.001f);   // en el medio, interpolado
    CHECK(std::fabs(t2.m[6] - 0.75f) < 0.001f);
    // Y el fotograma lo lleva puesto.
    const FrameRequest fr2 = clip(m2, q1)->frameAt(1 * S, &t1);
    CHECK(std::fabs(fr2.transform.m[6] - 0.50f) < 0.001f);
    m2.undo();

    // El ANCLAJE de la capa: el pivote del giro y la escala.
    g_test = "anclaje de capa";
    auto a2 = make();
    const ClipId ac = a2.addVideoClip(1, 0, 0);
    CHECK(a2.setLayerTransform(0, false, "anchor_x", 0.5f, 0));
    // Sin escala ni giro, el pivote no mueve nada (L es la identidad):
    // t + a − L·a = 0 + 0,5 − 0,5 = 0.
    const Mat3 am = a2.snapshot()->videoTracks()[0]->buildTransform(0);
    CHECK(std::fabs(am.m[6]) < 0.001f);
    // Con escala ×2, el pivote hace de pivote de verdad: 0 + 0,5 − 2·0,5 = −0,5.
    CHECK(a2.setLayerTransform(0, false, "scale", 2.f, 0));
    const Mat3 am2 = a2.snapshot()->videoTracks()[0]->buildTransform(0);
    CHECK(std::fabs(am2.m[6] + 0.5f) < 0.001f);
    CHECK(std::fabs(am2.m[0] - 2.f) < 0.001f);
    // Y worldTransform (el que consume el renderizador en GPU) compone el
    // transform de la pista con el del clip.
    const Mat3 wm = worldTransform(*a2.snapshot(), *clip(a2, ac), 0);
    CHECK(std::fabs(wm.m[6] + 0.5f) < 0.001f);
    CHECK(std::fabs(wm.m[0] - 2.f) < 0.001f);
    a2.undo(); a2.undo();
    CHECK(a2.snapshot()->videoTracks()[0]->tax.keys().empty());

    // CAPA 3D y CÁMARA DE COMPOSICIÓN:
    g_test = "capa 3D y camara";
    {
        auto s3 = make();
        const ClipId c = s3.addVideoClip(1, 0, 0);
        s3.setLayer3D(c, true);
        CHECK(clip(s3, c)->layer3d.is3D);
        CHECK(s3.setProperty(c, -1, "pos_z", 400.f, 0));
        CHECK(s3.setProperty(c, -1, "rot_y", 30.f, 0));
        CHECK(s3.setProperty(c, -1, "anchor_z", 120.f, 0));
        CHECK(std::fabs(clip(s3, c)->layer3d.posZ.evaluate(0) - 400.f) < 0.001f);
        CHECK(std::fabs(clip(s3, c)->layer3d.rotY.evaluate(0) - 30.f) < 0.001f);
        CHECK(std::fabs(clip(s3, c)->layer3d.anchorZ.evaluate(0) - 120.f) < 0.001f);
        CHECK(s3.setCameraProperty("fov", 65.f, 0));
        CHECK(s3.setCameraProperty("pos_z", -1200.f, 0));
        CHECK(s3.snapshot()->camera.enabled);
        CHECK(std::fabs(s3.snapshot()->camera.fov.evaluate(0) - 65.f) < 0.001f);
        CHECK(std::fabs(s3.snapshot()->camera.posZ.evaluate(0) + 1200.f) < 0.001f);
        s3.setCameraEnabled(false);
        CHECK(!s3.snapshot()->camera.enabled);
    }

    // SIDECHAIN POR CLIP (Fase 7): rol, clip de voz fuente y attack/release propios.
    g_test = "sidechain por clip";
    {
        auto sc = make();
        const ClipId cVoice = sc.addVideoClip(1, 0, 0);
        const ClipId cMusic = sc.addAudioClip(2, 0, 0);
        sc.setClipSidechain(cMusic, 2, cVoice);
        CHECK_EQ(clip(sc, cMusic)->duckRole, 2);
        CHECK_EQ(clip(sc, cMusic)->sidechainSourceId, cVoice);
        CHECK(sc.setProperty(cMusic, -1, "duck_attack", 25.f, 0));
        CHECK(sc.setProperty(cMusic, -1, "duck_release", 800.f, 0));
        CHECK(std::fabs(clip(sc, cMusic)->duckAttackMs.evaluate(0) - 25.f) < 1e-4f);
        CHECK(std::fabs(clip(sc, cMusic)->duckReleaseMs.evaluate(0) - 800.f) < 1e-4f);

        const std::string j = toJson(*sc.snapshot(), {});
        auto loaded = fromJson(j);
        CHECK(loaded != nullptr);
        const Clip* mLoaded = EditSession::findClip(*loaded, cMusic);
        CHECK(mLoaded != nullptr);
        CHECK_EQ(mLoaded->duckRole, 2);
        CHECK_EQ(mLoaded->sidechainSourceId, cVoice);
        CHECK(std::fabs(mLoaded->duckAttackMs.evaluate(0) - 25.f) < 1e-4f);
        CHECK(std::fabs(mLoaded->duckReleaseMs.evaluate(0) - 800.f) < 1e-4f);

        sc.undo(); // deshace duck_release
        sc.undo(); // deshace duck_attack
        sc.undo(); // deshace setClipSidechain
        CHECK_EQ(clip(sc, cMusic)->duckRole, 0);
        CHECK_EQ(clip(sc, cMusic)->sidechainSourceId, ClipId(0));
    }

    // POSTERIZE TIME: la imagen solo cambia N veces por segundo (cuantiza el
    // instante que se le pide a la fuente).
    g_test = "posterize time";
    {
        auto po = make();
        const ClipId c = po.addVideoClip(1, 0, 0);
        // A 30 fps, el frame pedido dentro de un mismo frame se mantiene.
        CHECK_EQ(po.snapshot()->videoTracks()[0]->clips_[0]->frameAt(0).sourcePts, TimeUs(0));
        po.setPosterizeFps(c, 12.f);
        // A 12 fps (83,333 ms), los instantes 0..83,332 ms piden el frame 0.
        CHECK_EQ(po.snapshot()->videoTracks()[0]->clips_[0]->frameAt(40'000).sourcePts, TimeUs(0));
        CHECK_EQ(po.snapshot()->videoTracks()[0]->clips_[0]->frameAt(83'333).sourcePts, TimeUs(0));
        // Y a los 83.334 ms ya piden el siguiente múltiplo (83.333 ms).
        CHECK_EQ(po.snapshot()->videoTracks()[0]->clips_[0]->frameAt(83'334).sourcePts, TimeUs(83'333));
        CHECK_EQ(po.snapshot()->videoTracks()[0]->clips_[0]->frameAt(200'000).sourcePts, TimeUs(166'666));
        // Apagado: el instante exacto.
        po.setPosterizeFps(c, 0.f);
        CHECK_EQ(po.snapshot()->videoTracks()[0]->clips_[0]->frameAt(40'001).sourcePts, TimeUs(40'001));
        // Y deshacer lo deja como estaba.
        po.setPosterizeFps(c, 24.f);
        po.undo();
        CHECK(po.snapshot()->videoTracks()[0]->clips_[0]->posterizeFps == 0.f);
    }

    // El transform de la CAPA: la misma propiedad en todos los clips de la pista.
    g_test = "transform de capa";
    auto h = make();
    const ClipId p1 = h.addVideoClip(1, 0, 0);        // [0, 10)
    const ClipId p2 = h.addVideoClip(2, 0, 10 * S);   // [10, 20)
    const ClipId p3 = h.addVideoClip(3, 0, 20 * S);   // [20, 30)
    CHECK(h.setLayerProperty(0, false, "pos_x", 0.25f, 0));
    CHECK_EQ(clip(h, p1)->px.evaluate(0), 0.25f);
    CHECK_EQ(clip(h, p2)->px.evaluate(0), 0.25f);
    CHECK_EQ(clip(h, p3)->px.evaluate(0), 0.25f);
    // Y deshacerlo deja la pista como estaba (UN solo paso).
    h.undo();
    CHECK_EQ(clip(h, p1)->px.evaluate(0), 0.f);
    CHECK_EQ(clip(h, p3)->px.evaluate(0), 0.f);

    // Un clip sin los dos vecinos pegados no se puede deslizar.
    auto g = make();
    const ClipId solo = g.addVideoClip(1, 0, 0);
    g.slideClip(solo, 5 * S);
    CHECK_EQ(clip(g, solo)->start, 0);
}

static void testDuplicateTracks() {    g_test = "duplicar";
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


// ESCRITORIO: el historial de deshacer se acota por MEMORIA, no solo por
// número de pasos. Antes guardaba 100 copias profundas del proyecto: con un
// proyecto grande, cientos de megabytes.
static void test_history_memory_bound() {
    g_test = "el historial esta acotado por memoria";
    EditSession e = makeSession();

    // Un proyecto con muchos clips y muchas claves animadas (lo que hace
    // grewcer el historial).
    e.edit([](Timeline& tl) {
        const TrackId t = tl.addVideoTrack(TrackType::Main);
        for (int i = 0; i < 200; ++i) {
            auto c = std::make_unique<Clip>();
            c->sourceType = SourceType::Video;
            c->sourceId = 1;
            c->start = TimeUs(i * S);
            c->duration = S;
            for (int k = 0; k < 50; ++k) c->opacity.setKey(TimeUs(k * 1000), float(k) / 50.f);
            tl.findTrackMut(false, t)->clips_.push_back(std::move(c));
        }
        return true;
    });
    const size_t oneShot = e.snapshot()->footprintBytes();
    CHECK(oneShot > 0);

    // 400 ediciones: sin tope de memoria, el historial guardaria 400 copias
    // profundas (cientos de MB con este proyecto).
    for (int i = 0; i < 400; ++i) {
        const int n = i;
        e.edit([&n](Timeline& tl) {
            if (tl.videoTracks().empty() || tl.videoTracks()[0]->clips_.empty()) return false;
            Clip* c = tl.videoTracks()[0]->clips_[0].get();
            c->opacity.setKey(c->start + TimeUs(n), float(n % 10) / 10.f);
            return true;
        });
    }

    // El historial no puede crecer sin limite: con el tope por pasos (100) y
    // el de memoria, se queda acotado.
    const size_t used = e.historyMemoryUsed();
    const size_t maxByCount = 100 * oneShot;
    CHECK(used <= maxByCount);
    CHECK(used > 0);

    // Y deshacer sigue funcionando (acotar el historial no rompio nada).
    int undone = 0;
    while (e.canUndo() && undone < 10) { e.undo(); ++undone; }
    CHECK(undone == 10);
    CHECK(e.canRedo());
}

static void testCameraAndLight3D() {
    g_test = "camara 3D, luz 3D y serializacion";
    EditSession e = makeSession();
    const ClipId c = e.appendVideoClip(1);
    CHECK(c != 0);

    e.setLayer3D(c, true);
    CHECK(clip(e, c)->layer3d.is3D);
    CHECK(clip(e, c)->layer3d.acceptLights);
    e.setLayerAcceptLights(c, false);
    CHECK(!clip(e, c)->layer3d.acceptLights);

    // Cámara 3D con keyframes y reset
    e.setCameraEnabled(true);
    CHECK(e.snapshot()->camera.enabled);
    CHECK(e.setCameraProperty("fov", 65.0f, 0));
    CHECK(e.toggleCameraKeyframe("fov", 0));
    CHECK(e.setCameraProperty("fov", 35.0f, S));
    CHECK(std::fabs(e.snapshot()->camera.fov.evaluate(0) - 65.0f) < 1e-3f);
    CHECK(std::fabs(e.snapshot()->camera.fov.evaluate(S) - 35.0f) < 1e-3f);
    CHECK(e.resetCameraProperty("fov"));
    CHECK(std::fabs(e.snapshot()->camera.fov.evaluate(0) - 50.0f) < 1e-3f);

    // Profundidad de campo: un paso de deshacer, y se guarda.
    CHECK(e.setCameraDof(true, 6));
    CHECK(!e.setCameraDof(true, 6));   // sin cambio, sin paso
    CHECK(e.snapshot()->camera.dofEnabled && e.snapshot()->camera.irisSides == 6);
    CHECK(e.setCameraProperty("dof_focus", 800.0f, 0));
    CHECK(e.setCameraProperty("dof_aperture", 40.0f, 0));
    CHECK(e.setCameraProperty("dof_blur", 150.0f, 0));
    CHECK(e.setCameraProperty("iris_rotation", 30.0f, 0));
    {
        auto back = fromJson(toJson(*e.snapshot(), {}));
        CHECK(back && back->camera.dofEnabled && back->camera.irisSides == 6);
        CHECK(back && std::fabs(back->camera.dofFocus.evaluate(0) - 800.f) < 1e-3f);
        CHECK(back && std::fabs(back->camera.dofAperture.evaluate(0) - 40.f) < 1e-3f);
        CHECK(back && std::fabs(back->camera.dofBlur.evaluate(0) - 150.f) < 1e-3f);
        CHECK(back && std::fabs(back->camera.irisRotation.evaluate(0) - 30.f) < 1e-3f);
    }
    CHECK(e.setCameraDof(false, 0));
    CHECK(!e.snapshot()->camera.dofEnabled);

    // Luz 3D con keyframes y reset
    e.setLightEnabled(true);
    CHECK(e.snapshot()->light.enabled);
    CHECK(e.setLightProperty("intensity", 1.8f, 0));
    CHECK(e.toggleLightKeyframe("intensity", 0));
    CHECK(e.setLightProperty("intensity", 0.6f, S));
    CHECK(std::fabs(e.snapshot()->light.intensity.evaluate(0) - 1.8f) < 1e-3f);
    CHECK(std::fabs(e.snapshot()->light.intensity.evaluate(S) - 0.6f) < 1e-3f);

    // Ida y vuelta JSON (toJson / fromJson) conserva acceptLights, camera y light
    const std::string json = toJson(*e.snapshot(), {});
    auto restored = fromJson(json);
    CHECK(restored != nullptr);
    CHECK(restored->camera.enabled);
    CHECK(restored->light.enabled);
    CHECK(std::fabs(restored->light.intensity.evaluate(0) - 1.8f) < 1e-3f);
    CHECK(std::fabs(restored->light.intensity.evaluate(S) - 0.6f) < 1e-3f);
    const Clip* rc = EditSession::findClip(*restored, c);
    CHECK(rc != nullptr);
    CHECK(rc->layer3d.is3D);
    CHECK(!rc->layer3d.acceptLights);

    CHECK(e.resetLightProperty("intensity"));
    CHECK(std::fabs(e.snapshot()->light.intensity.evaluate(0) - 1.0f) < 1e-3f);
}

int main() {
    std::printf("Pruebas de edición (EditSession)\n");
    testBuild();
    testSplitUndo();
    testGesture();
    testTrimRemove();
    testRollSlide();
    testDuplicateTracks();
    testProperties();
    test_history_memory_bound();
    testCameraAndLight3D();
    std::printf("%d comprobaciones, %d fallidas\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
