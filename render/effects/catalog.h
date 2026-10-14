#pragma once
#include "effect_registry.h"
#include <android/asset_manager.h>

namespace dcore {

// Loader SPIR-V desde assets del APK
std::vector<uint32_t> loadSpv(AAssetManager* am, const char* name);

// Punto global de assets: set por Engine en init
void setAssetManager(AAssetManager* am);
AAssetManager* assetManager();

} // namespace dcore
