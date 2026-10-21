// Etalonaje profesional (paquete aparte del catálogo, mismo patrón que
// pro_pack.cpp): ruedas de color lift/gamma/gain/offset. Ver
// shaders/color_wheels.frag para la fórmula.
#include "catalog.h"
#include <algorithm>

namespace dcore {
namespace {
class ColorWheelsEffect final : public GpuEffectNode {
    Property<float> liftR{0}, liftG{0}, liftB{0}, liftY{0};
    Property<float> gammaR{0}, gammaG{0}, gammaB{0}, gammaY{0};
    Property<float> gainR{0}, gainG{0}, gainB{0}, gainY{0};
    Property<float> offR{0}, offG{0}, offB{0}, sat{1};
    struct Params { float v[16]; };
    static_assert(sizeof(Params) == 64);
public:
    explicit ColorWheelsEffect(VulkanContext& ctx) {
        init(ctx, "shaders/fullscreen.vert.spv", "shaders/color_wheels.frag.spv", sizeof(Params), "color_wheels");
        addParam("lift_r", &liftR); addParam("lift_g", &liftG); addParam("lift_b", &liftB); addParam("lift_y", &liftY);
        addParam("gamma_r", &gammaR); addParam("gamma_g", &gammaG); addParam("gamma_b", &gammaB); addParam("gamma_y", &gammaY);
        addParam("gain_r", &gainR); addParam("gain_g", &gainG); addParam("gain_b", &gainB); addParam("gain_y", &gainY);
        addParam("offset_r", &offR); addParam("offset_g", &offG); addParam("offset_b", &offB); addParam("saturation", &sat);
    }
    void fillParams(TimeUs t, void* out) override {
        auto* p = static_cast<Params*>(out);
        const Property<float>* all[16] = {&liftR, &liftG, &liftB, &liftY, &gammaR, &gammaG, &gammaB, &gammaY,
                                          &gainR, &gainG, &gainB, &gainY, &offR, &offG, &offB, &sat};
        for (int i = 0; i < 16; ++i) p->v[i] = all[i]->evaluate(t);
        for (int i = 0; i < 15; ++i) p->v[i] = std::clamp(p->v[i], -1.f, 1.f);
        p->v[15] = std::clamp(p->v[15], 0.f, 3.f);
    }
};
} // namespace

void registerGradePack() {
    EffectRegistry::reg("color_wheels", [](VulkanContext& c) { return std::make_unique<ColorWheelsEffect>(c); });
}
} // namespace dcore
