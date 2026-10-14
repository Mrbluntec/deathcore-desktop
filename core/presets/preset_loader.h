#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// preset_loader.h — segunda mitad de la tubería de importación .xyt.
//
// tools/xyt_import (host, standalone) convierte .xyt → JSON con el vocabulario
// de deathcore. Este archivo SÍ es parte del motor (se compila en el target
// `deathcore`, corre en el device): lee esos JSON y los aplica de verdad a un
// Clip, instanciando EffectNode reales del catálogo existente.
//
// Honestidad de scope: no todos los uniforms de un preset .xyt tienen un
// mapeo 1:1 confiable a nuestros efectos (la semántica exacta de varios
// uniforms de MogaPlay no está documentada, solo su nombre). Por eso
// aplicamos solo los mapeos verificados contra datos reales (ver
// ROADMAP.md) y reportamos el resto como "no soportado" en vez de adivinar
// silenciosamente — mejor un efecto ausente que uno mal aplicado.
// ─────────────────────────────────────────────────────────────────────────────
#include "../timeline/clip.h"
#include "../serialize/json.h"
#include <string>
#include <vector>

namespace dcore {

class VulkanContext;

// Metadata resumida de un preset, para listar en UI sin parsear todo el JSON.
struct PresetSummary {
    std::string id;
    std::string file;      // nombre del .json dentro del directorio de presets
    std::string category;  // "simple" | "complex" | "transition" | "unknown"
    int passCount = 0;
    int uniformCount = 0;
};

// Resultado de aplicar un preset — para que la UI le diga al usuario qué
// tanto de ese "efecto" realmente se aplicó.
struct PresetApplyReport {
    bool opacityApplied = false;
    std::vector<std::string> effectsAdded;      // typeName de cada EffectNode agregado/actualizado
    std::vector<std::string> unsupportedTracks; // nombres de uniform sin mapeo conocido
};

// Lee index.json (generado por xyt_import) de un directorio de presets ya
// convertidos. No lanza: directorio inexistente o índice corrupto → lista vacía.
std::vector<PresetSummary> listXytPresets(const std::string& presetDir);

// Lee <presetDir>/<presetId>.json y lo aplica sobre `clip`:
//   - track "u_opacityA"            → keyframes directos en clip.opacity
//   - track "u_blurDesc"/"u_blurStep" → EffectNode "gaussian_blur", param "radius"
//   - track "u_uvParam*"/"u_TexuvDist" → EffectNode "uv_warp", param "strength"
//   - track "u_glowParam"           → EffectNode "glow", param "intensity"
//   - track "u_edgeDesc"            → EffectNode "sharpen", param "amount"
//   - cualquier otro nombre         → reportado en unsupportedTracks, no aplicado
// Los EffectNode se buscan por typeName en clip.fxChain antes de crear uno
// nuevo (no duplica si el preset se re-aplica).
PresetApplyReport applyXytPreset(const std::string& presetDir, const std::string& presetId,
                                  Clip& clip, VulkanContext& ctx);

} // namespace dcore
