// Herramientas de movimiento: secuencia, claves, anclaje y profundidad.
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

    std::printf("motion_tools: %d fallos\n", failures);
    return failures ? 1 : 0;
}
