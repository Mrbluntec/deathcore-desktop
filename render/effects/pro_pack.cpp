#include "catalog.h"
#include "pro_pack_data.h"
#include <algorithm>

namespace dcore {
namespace {
class ProLook final : public GpuEffectNode {
    const LookPreset& preset_;
    Property<float> intensity_{1.f};
    struct Params { float intensity,time; float values[14]; };
    static_assert(sizeof(Params)==64);
public:
    ProLook(VulkanContext& ctx, const LookPreset& preset):preset_(preset) {
        init(ctx,"shaders/fullscreen.vert.spv","shaders/pro_looks.frag.spv",sizeof(Params),preset.id,0,"dc_pro_looks_v1");
        addParam("intensity",&intensity_);
    }
    void fillParams(TimeUs t,void* out) override {
        auto* p=static_cast<Params*>(out);p->intensity=std::clamp(intensity_.evaluate(t),0.f,1.f);p->time=float(t)/1000000.f;
        std::copy(preset_.values.begin(),preset_.values.end(),p->values);
    }
};
class ProFx final : public GpuEffectNode {
    int mode_;
    Property<float> intensity_{.7f};
    struct Params {float intensity,time,mode,scale;};
    static_assert(sizeof(Params)==16);
public:
    ProFx(VulkanContext& ctx,const FxPreset& preset):mode_(preset.mode){
        init(ctx,"shaders/fullscreen.vert.spv","shaders/pro_fx.frag.spv",sizeof(Params),preset.id,0,"dc_pro_fx_v1");
        addParam("intensity",&intensity_);
    }
    void fillParams(TimeUs t,void* out) override {auto* p=static_cast<Params*>(out);*p={std::clamp(intensity_.evaluate(t),0.f,1.f),float(t)/1000000.f,float(mode_),1.f};}
};
}
void registerProPack(){
    for(size_t i=0;i<kProLooks.size();++i)EffectRegistry::reg(kProLooks[i].id,[i](VulkanContext& ctx){return std::make_unique<ProLook>(ctx,kProLooks[i]);});
    for(size_t i=0;i<kProEffects.size();++i)EffectRegistry::reg(kProEffects[i].id,[i](VulkanContext& ctx){return std::make_unique<ProFx>(ctx,kProEffects[i]);});
}
}
