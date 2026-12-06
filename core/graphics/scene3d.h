#pragma once
// NÚCLEO PURO · Escena 3D unificada (cámara AE, multi-luz RGB, sombras y mallas).
// Sin dependencias de Qt ni Vulkan: contrato único compartido por render/ GPU y respaldos CPU.
#include "mesh3d.h"
#include "../timeline/clip.h"
#include "../timeline/timeline.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dcore {

struct Vec3f {
    float x = 0.f, y = 0.f, z = 0.f;
    Vec3f operator+(const Vec3f& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3f operator-(const Vec3f& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3f operator*(float s) const { return {x * s, y * s, z * s}; }
};

inline float dot3(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3f cross3(const Vec3f& a, const Vec3f& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3f norm3(const Vec3f& v) {
    const float l = std::sqrt(dot3(v, v));
    return l > 1e-6f ? Vec3f{v.x / l, v.y / l, v.z / l} : Vec3f{0.f, 0.f, 1.f};
}

struct Model3DParams {
    std::string source;
    double rotX = 12.0;
    double rotY = -25.0;
    double rotZ = 0.0;
    double spinSpeed = 0.0;
    double scale = 1.0;
    double fov = 38.0;
    double lightAzimuth = 40.0;
    double lightElevation = 42.0;
    double lightIntensity = 1.35;
    double rimIntensity = 0.45;
    double metallic = -1.0;
    double roughness = -1.0;
    float tint[4] = {1.f, 1.f, 1.f, 1.f};
    bool wireframe = false;
};

struct Scene3DTexture {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;  // RGBA8888 sin premultiplicar
};

struct PreparedMeshAsset {
    Mesh3D mesh;
    std::vector<Scene3DTexture> textures;
    std::string displayName;
    uint64_t signature = 0;
    float boundsMin[3] = {-0.5f, -0.5f, -0.5f};
    float boundsMax[3] = { 0.5f,  0.5f,  0.5f};
};

struct SceneLight3D {
    int type = 0; // 0=Puntual, 1=Foco (Spot), 2=Direccional, 3=Ambiente
    Vec3f pos{400.f, -400.f, -800.f};
    Vec3f poi{0.f, 0.f, 0.f};
    Vec3f color{1.f, 0.98f, 0.95f};
    float intensity = 1.25f;
    float ambient = 0.22f;
    float specular = 0.75f;
    float shininess = 36.f;
    float coneAngleDeg = 45.f;
    float coneFeather = 50.f;
    float fillIntensity = 0.30f;
    bool castsShadows = true;
    float shadowDarkness = 0.65f;
};

struct SceneCamera3D {
    Vec3f pos{0.f, 0.f, -1567.7f};
    Vec3f right{1.f, 0.f, 0.f};
    Vec3f up{0.f, 1.f, 0.f};
    Vec3f fwd{0.f, 0.f, 1.f};
    float fovY = 38.f;
    float focalD = 1567.7f;
    float halfW = 960.f;
    float halfH = 540.f;
    std::array<float, 16> viewProj{}; // Matriz VP Vulkan (clip Y-abajo, z en [0, 1])
};

struct Scene3DDrawItem {
    ClipId clipId = 0;
    std::shared_ptr<const PreparedMeshAsset> asset;
    Model3DParams params;
    Mat4 worldModel{};
    bool acceptLights = true;
};

struct Scene3DFrame {
    SceneCamera3D camera;
    std::vector<SceneLight3D> lights;
    std::vector<Scene3DDrawItem> objects;
    int targetIndex = -1;
};

// Parsea "model3d:{...}" desde `c.text.bitmapPath` sin depender de Qt.
bool parseModel3DClip(const Clip& c, Model3DParams* out);

// Construye la escena 3D completa de `tl` en `evalT` centrada en `targetClipId`.
bool buildScene3DFrame(
    const Timeline& tl,
    ClipId targetClipId,
    TimeUs evalT,
    uint32_t W, uint32_t H,
    const std::function<std::shared_ptr<const PreparedMeshAsset>(const std::string& source)>& assetLoader,
    Scene3DFrame* out);

// Rango de 1/Z_cam de un elemento 3D respecto a la cámara (para mapear el Z-buffer compartido).
bool sceneItemInvZRange(const Scene3DDrawItem& item, const SceneCamera3D& cam,
                        float& outUMin, float& outUMax);

} // namespace dcore
