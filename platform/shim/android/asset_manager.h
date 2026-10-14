// ESCRITORIO: sustituto de <android/asset_manager.h>. En Android los shaders
// compilados viajan dentro del APK; aquí "los assets" son una carpeta en disco.
// Implementa solo las funciones que usa el motor, con la misma firma, para que
// catalog.cpp y effect_node.cpp se compilen sin cambios.
#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <sys/types.h>

struct AAssetManager { std::string root; };       // carpeta raíz (la que contiene "shaders/")
struct AAsset { std::vector<unsigned char> data; size_t pos = 0; };

enum { AASSET_MODE_UNKNOWN = 0, AASSET_MODE_RANDOM, AASSET_MODE_STREAMING, AASSET_MODE_BUFFER };

inline AAsset* AAssetManager_open(AAssetManager* am, const char* name, int /*mode*/) {
    if (!am || !name) return nullptr;
    std::string path = am->root;
    if (!path.empty() && path.back() != '/' && path.back() != '\\') path += '/';
    path += name;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return nullptr;
    auto* a = new AAsset();
    unsigned char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) a->data.insert(a->data.end(), buf, buf + n);
    std::fclose(f);
    return a;
}
inline off_t AAsset_getLength(AAsset* a) { return a ? static_cast<off_t>(a->data.size()) : 0; }
inline int AAsset_read(AAsset* a, void* out, size_t count) {
    if (!a || !out) return -1;
    const size_t left = a->data.size() - a->pos;
    const size_t n = count < left ? count : left;
    if (n) std::memcpy(out, a->data.data() + a->pos, n);
    a->pos += n;
    return static_cast<int>(n);
}
inline void AAsset_close(AAsset* a) { delete a; }
