#include "preset_loader.h"
#include "../timeline/effect_factory.h"
#include <algorithm>
#include <fstream>
#include <sstream>

namespace dcore {

using json::Value;

namespace {

std::string readFile(const std::string& path, bool* ok) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (ok) *ok = false; return {}; }
    std::ostringstream ss;
    ss << f.rdbuf();
    if (ok) *ok = true;
    return ss.str();
}

// Busca (o crea) el EffectNode de tipo `typeName` dentro de clip.fxChain.
// Re-aplicar el mismo preset no debe duplicar efectos.
EffectNode* getOrCreateEffect(Clip& clip, const std::string& typeName) {
    for (auto& fx : clip.fxChain) {
        if (fx->typeName() == typeName) return fx.get();
    }
    EffectFactory* factory = effectFactory();
    if (!factory) return nullptr;                       // núcleo sin dibujo
    auto node = factory->create(typeName);
    if (!node || !node->isValid()) return nullptr; // no registrado o pipeline inválida
    EffectNode* raw = node.get();
    clip.fxChain.push_back(std::move(node));
    return raw;
}

// Aplica los keyframes {t,v,m} de una track a un Property<float> destino,
// con un rescale/clamp opcional porque las unidades de MogaPlay para varios
// uniforms (blur, warp) no están documentadas — solo se conoce el nombre y
// el rango observado empíricamente sobre los 688 templates reales.
void applyTrackToProperty(const Value& track, Property<float>& target,
                           float scale, float clampMin, float clampMax) {
    const Value* keys = track.find("keys");
    if (!keys || keys->type != Value::Type::Arr || keys->arr.empty()) return;
    std::vector<Property<float>::Key> out;
    out.reserve(keys->arr.size());
    for (auto& kv : keys->arr) {
        auto* t = kv.find("t");
        auto* v = kv.find("v");
        auto* m = kv.find("m");
        if (!t || !v) continue;
        Property<float>::Key k;
        k.t = (TimeUs)t->asNum();
        float val = (float)v->asNum() * scale;
        val = std::clamp(val, clampMin, clampMax);
        k.value = val;
        // Bajo (auditoría): cast de double a Interp sin clamp — un valor
        // fuera de rango (preset .xyt editado a mano) produce un enum con
        // valor inválido → UB al compararlo/usarlo en switch.
        k.mode = (Interp)(uint8_t)std::clamp(m ? m->asNum() : 0.0, 0.0, 2.0);
        out.push_back(k);
    }
    if (!out.empty()) target.setKeys(std::move(out));
}

} // namespace

std::vector<PresetSummary> listXytPresets(const std::string& presetDir) {
    std::vector<PresetSummary> out;
    bool ok = false;
    std::string text = readFile(presetDir + "/index.json", &ok);
    if (!ok) return out;

    Value index;
    try {
        index = json::parse(text);
    } catch (...) {
        return out; // índice corrupto -> lista vacía, no crashea la app
    }
    if (index.type != Value::Type::Arr) return out;

    out.reserve(index.arr.size());
    for (auto& entry : index.arr) {
        PresetSummary s;
        if (auto* v = entry.find("id"))       s.id = v->asStr();
        if (auto* v = entry.find("file"))     s.file = v->asStr();
        if (auto* v = entry.find("category")) s.category = v->asStr();
        if (auto* v = entry.find("passCount"))    s.passCount = (int)v->asNum();
        if (auto* v = entry.find("uniformCount")) s.uniformCount = (int)v->asNum();
        out.push_back(std::move(s));
    }
    return out;
}

PresetApplyReport applyXytPreset(const std::string& presetDir, const std::string& presetId,
                                  Clip& clip) {
    PresetApplyReport report;

    bool ok = false;
    std::string text = readFile(presetDir + "/" + presetId + ".json", &ok);
    if (!ok) return report;

    Value preset;
    try {
        preset = json::parse(text);
    } catch (...) {
        return report;
    }

    const Value* params = preset.find("params");
    if (!params || params->type != Value::Type::Arr) return report;

    for (auto& track : params->arr) {
        const Value* nameV = track.find("name");
        if (!nameV) continue;
        const std::string& name = nameV->asStr();

        if (name == "u_opacityA") {
            applyTrackToProperty(track, clip.opacity, 1.f, 0.f, 1.f);
            report.opacityApplied = true;

        } else if (name == "u_blurDesc" || name == "u_blurStep") {
            if (auto* fx = getOrCreateEffect(clip, "gaussian_blur")) {
                auto it = fx->params().find("radius");
                // Escala aproximada: los valores crudos de MogaPlay para blur
                // rondan 0..1 en los templates muestreados; nuestro "radius"
                // es en píxeles de blur separable, rango útil ~0..20.
                if (it != fx->params().end()) applyTrackToProperty(track, *it->second, 20.f, 0.f, 20.f);
                report.effectsAdded.push_back("gaussian_blur");
            } else {
                report.unsupportedTracks.push_back(name);
            }

        } else if (name.rfind("u_uvParam", 0) == 0 || name == "u_TexuvDist") {
            if (auto* fx = getOrCreateEffect(clip, "uv_warp")) {
                auto it = fx->params().find("strength");
                if (it != fx->params().end()) applyTrackToProperty(track, *it->second, 1.f, -1.f, 1.f);
                report.effectsAdded.push_back("uv_warp");
            } else {
                report.unsupportedTracks.push_back(name);
            }

        } else if (name == "u_glowParam") {
            if (auto* fx = getOrCreateEffect(clip, "glow")) {
                auto it = fx->params().find("intensity");
                if (it != fx->params().end()) applyTrackToProperty(track, *it->second, 1.f, 0.f, 2.f);
                report.effectsAdded.push_back("glow");
            } else {
                report.unsupportedTracks.push_back(name);
            }

        } else if (name == "u_edgeDesc") {
            if (auto* fx = getOrCreateEffect(clip, "sharpen")) {
                auto it = fx->params().find("amount");
                if (it != fx->params().end()) applyTrackToProperty(track, *it->second, 1.f, 0.f, 2.f);
                report.effectsAdded.push_back("sharpen");
            } else {
                report.unsupportedTracks.push_back(name);
            }

        } else {
            report.unsupportedTracks.push_back(name);
        }
    }

    return report;
}

} // namespace dcore
