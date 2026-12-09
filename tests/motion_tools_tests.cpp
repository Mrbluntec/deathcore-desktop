// Herramientas de movimiento: secuencia, claves, anclaje y profundidad.
#include "../core/resilience/project_io.h"
#include "../core/timeline/motion_tools.h"

#include <cmath>
#include <cstdio>
#include <memory>

using namespace dcore;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FALLA %s:%d  %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static Clip* add(Timeline& tl, size_t track, ClipId id, TimeUs start, TimeUs duration) {
    auto c = std::make_unique<Clip>();
    c->id = id;
    c->start = start;
    c->duration = duration;
    return tl.videoTracks()[track]->insert(std::move(c));
}

int main() {
    Timeline tl;
    tl.addVideoTrack();
    tl.addVideoTrack(TrackType::Secondary);
    tl.addVideoTrack(TrackType::Secondary);
    Clip* bottom = add(tl, 0, 1, 2'000'000, 1'000'000);
    add(tl, 1, 2, 500'000, 2'000'000);
    add(tl, 2, 3, 900'000, 3'000'000);
    const std::vector<ClipId> ids{1, 2, 3};

    // De arriba abajo, desde el inicio más temprano.
    auto down = motion::sequencePlan(tl, ids, motion::Order::Down, 100'000, 1);
    CHECK(down.size() == 3 && down[0].id == 3 && down[1].id == 2 && down[2].id == 1);
    CHECK(down[0].start == 500'000 && down[2].start == 700'000);
    auto up = motion::sequencePlan(tl, ids, motion::Order::Up, 100'000, 2);
    CHECK(up[0].id == 1 && up[1].start == 500'000 && up[2].start == 600'000);
    auto chain = motion::chainPlan(tl, ids);
    CHECK(chain[0].start == 900'000 && chain[1].start == 3'900'000 && chain[2].start == 5'900'000);

    // Claves.
    bottom->px.setKey(1'000'000, 0.f, Interp::EaseIn);
    bottom->px.setKey(1'500'000, 1.f);
    CHECK(motion::cloneKeys(*bottom, 3'000'000, true));
    CHECK(bottom->px.keys().size() == 4);
    CHECK(bottom->px.keys()[2].value == 1.f && bottom->px.keys()[2].mode == Interp::EaseOut);
    CHECK(bottom->px.keys()[3].t == 3'500'000 && bottom->px.keys()[3].value == 0.f);
    CHECK(motion::setInterp(*bottom, Interp::Bounce));
    CHECK(!motion::setInterp(*bottom, Interp::Bounce));
    bottom->py.setKey(1'010'000, 0.f);
    CHECK(motion::snapKeys(*bottom, {30, 1}));
    CHECK(bottom->py.keys()[0].t == 1'000'000);

    // El anclaje no mueve la capa, ni con escala y giro.
    Clip c;
    c.sx = Property<float>{0.5f};
    c.sy = Property<float>{2.f};
    c.rot = Property<float>{0.7f};
    c.px = Property<float>{0.2f};
    const Mat3 before = c.buildTransform(0, 0.5625f);
    CHECK(motion::setAnchorKeepingPlace(c, -1.f, 1.f, 0, 0.5625f));
    const Mat3 after = c.buildTransform(0, 0.5625f);
    for (int i = 0; i < 9; ++i) CHECK(std::fabs(before.m[i] - after.m[i]) < 1e-5f);

    // La de delante se queda, las de debajo se alejan.
    CHECK(motion::distributeZ(tl, ids, 200.f));
    CHECK(bottom->layer3d.is3D && bottom->layer3d.posZ.evaluate(0) == 400.f);

    // Ease con influencia: simétrico pasa por la mitad; más salida, más lento al empezar.
    CHECK(std::fabs(bezierEase(0.5f, 0.7f, 0.7f) - 0.5f) < 1e-4f);
    CHECK(bezierEase(0.25f, 0.9f, 0.1f) < bezierEase(0.25f, 0.1f, 0.9f));
    Clip e;
    e.duration = 5'000'000;
    e.px.setKey(0, 0.f);
    e.px.setKey(1'000'000, 1.f);
    CHECK(motion::setBezier(e, 0.9f, 0.1f));
    CHECK(e.px.evaluate(250'000) < 0.25f);
    e.px.setKey(0, 0.f, Interp::Bezier);
    CHECK(e.px.keys()[0].outInf == 0.9f);

    // Loops sobre una rampa 0 → 1 de un segundo en un clip de cinco.
    auto looped = [](motion::Loop mode) {
        Clip l;
        l.duration = 5'000'000;
        l.px.setKey(0, 0.f);
        l.px.setKey(1'000'000, 1.f);
        CHECK(motion::loopKeys(l, mode));
        CHECK(!motion::loopKeys(l, mode));
        return l.px;
    };
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };
    CHECK(near(looped(motion::Loop::Cycle).evaluate(1'500'000), 0.5f));
    CHECK(near(looped(motion::Loop::Cycle).evaluate(4'250'000), 0.25f));
    CHECK(near(looped(motion::Loop::PingPong).evaluate(1'250'000), 0.75f));
    CHECK(near(looped(motion::Loop::PingPong).evaluate(2'250'000), 0.25f));
    CHECK(near(looped(motion::Loop::Offset).evaluate(2'500'000), 2.5f));
    CHECK(near(looped(motion::Loop::Continue).evaluate(3'000'000), 3.f));

    // Copiar el clip (copiar/pegar, duplicar) conserva la influencia.
    CHECK(motion::setBezier(*bottom, 0.6f, 0.4f));
    CHECK(bottom->deepCopy()->px.keys()[0].outInf == 0.6f);

    // La influencia sobrevive a guardar y abrir el proyecto.
    CHECK(motion::setBezier(*bottom, 0.8f, 0.2f));
    const auto back = fromJson(toJson(tl));
    CHECK(back != nullptr);
    if (back) {
        const Clip* b = back->videoTracks()[0]->find(1);
        CHECK(b && !b->px.keys().empty() && b->px.keys()[0].mode == Interp::Bezier);
        CHECK(b && std::fabs(b->px.keys()[0].outInf - 0.8f) < 1e-5f && std::fabs(b->px.keys()[0].inInf - 0.2f) < 1e-5f);
    }

    std::printf("motion_tools: %d fallos\n", failures);
    return failures ? 1 : 0;
}
