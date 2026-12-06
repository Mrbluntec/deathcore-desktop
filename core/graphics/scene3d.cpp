#include "scene3d.h"
#include "../serialize/json.h"
#include "../timeline/transform_world.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace dcore {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.f;
constexpr const char* kModelPrefix = "model3d:";

float parseHexByte(const char* p) {
    auto hex = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return 0;
    };
    return float((hex(p[0]) << 4) | hex(p[1])) / 255.f;
}

void parseHexColor(const std::string& s, float rgba[4]) {
    if (s.size() == 7 && s[0] == '#') {
        rgba[0] = parseHexByte(&s[1]);
        rgba[1] = parseHexByte(&s[3]);
        rgba[2] = parseHexByte(&s[5]);
        rgba[3] = 1.f;
    } else if (s.size() == 9 && s[0] == '#') {
        // #AARRGGBB (convención QColor::HexArgb)
        rgba[3] = parseHexByte(&s[1]);
        rgba[0] = parseHexByte(&s[3]);
        rgba[1] = parseHexByte(&s[5]);
        rgba[2] = parseHexByte(&s[7]);
    }
}

std::array<float, 16> buildCameraViewProjVulkan(const SceneCamera3D& cam) {
    // Coordenadas de cámara compatibles con projectToCam:
    //   cx_rel = dot(wp - pos, right)
    //   cy_rel = dot(wp - pos, up)
    //   cz_rel = dot(wp - pos, fwd)  (> 0 delante de la cámara)
    // En Vulkan clip space: x ∈ [-1, 1], y apunta ABAJO (-cy_rel), z ∈ [0, 1].
    const float zNear = 12.f;
    const float zFar = 25000.f;
    const float sx = cam.focalD / std::max(1.f, cam.halfW);
    const float sy = cam.focalD / std::max(1.f, cam.halfH);
    const float q = zFar / (zFar - zNear);
    const float qb = -zNear * q;

    const Vec3f& R = cam.right;
    const Vec3f& U = cam.up;
    const Vec3f& F = cam.fwd;
    const Vec3f& P = cam.pos;

    const float tR = -dot3(R, P);
    const float tU = -dot3(U, P);
    const float tF = -dot3(F, P);

    // Orden por columnas (column-major para GLSL mat4)
    return {
        sx * R.x,  -sy * U.x,  q * F.x,   F.x,
        sx * R.y,  -sy * U.y,  q * F.y,   F.y,
        sx * R.z,  -sy * U.z,  q * F.z,   F.z,
        sx * tR,   -sy * tU,   q * tF + qb, tF
    };
}

} // namespace

bool parseModel3DClip(const Clip& c, Model3DParams* out) {
    if (c.text.bitmapPath.rfind(kModelPrefix, 0) != 0) return false;
    if (!out) return true;
    Model3DParams p;
    try {
        const json::Value v = json::parse(c.text.bitmapPath.substr(std::strlen(kModelPrefix)));
        if (v.type != json::Value::Type::Obj) return false;
        auto num = [&](const char* k, double& dst) {
            if (const auto* n = v.find(k); n && n->type == json::Value::Type::Num) dst = n->asNum();
        };
        if (const auto* s = v.find("source")) p.source = s->asStr();
        num("rotX", p.rotX);
        num("rotY", p.rotY);
        num("rotZ", p.rotZ);
        if (const auto* sp = v.find("spinSpeed")) p.spinSpeed = std::clamp(sp->asNum(), -360.0, 360.0);
        if (const auto* sc = v.find("scale")) p.scale = std::clamp(sc->asNum(), 0.05, 10.0);
        if (const auto* fv = v.find("fov")) p.fov = std::clamp(fv->asNum(), 15.0, 110.0);
        num("lightAzimuth", p.lightAzimuth);
        if (const auto* le = v.find("lightElevation")) p.lightElevation = std::clamp(le->asNum(), -85.0, 85.0);
        if (const auto* li = v.find("lightIntensity")) p.lightIntensity = std::clamp(li->asNum(), 0.0, 4.0);
        if (const auto* ri = v.find("rimIntensity")) p.rimIntensity = std::clamp(ri->asNum(), 0.0, 3.0);
        if (const auto* mt = v.find("metallic")) p.metallic = std::clamp(mt->asNum(), -1.0, 1.0);
        if (const auto* rg = v.find("roughness")) p.roughness = std::clamp(rg->asNum(), -1.0, 1.0);
        if (const auto* tn = v.find("tint")) parseHexColor(tn->asStr(), p.tint);
        if (const auto* wf = v.find("wireframe")) p.wireframe = wf->asNum() >= 0.5;
    } catch (...) {
        return false;
    }
    *out = std::move(p);
    return true;
}

bool buildScene3DFrame(
    const Timeline& tl,
    ClipId targetClipId,
    TimeUs evalT,
    uint32_t W, uint32_t H,
    const std::function<std::shared_ptr<const PreparedMeshAsset>(const std::string& source)>& assetLoader,
    Scene3DFrame* out) {
    if (!out || W == 0 || H == 0 || !assetLoader) return false;
    *out = Scene3DFrame{};

    const float halfH = 540.f;
    const float halfW = halfH * (float(W) / std::max(1.f, float(H)));

    for (const auto& track : tl.videoTracks()) {
        if (track->muted) continue;
        for (const auto& cp : track->clips_) {
            if (!cp || cp->hidden || !cp->isVolumetric3D() || !cp->covers(evalT)) continue;
            Model3DParams st;
            if (!parseModel3DClip(*cp, &st)) continue;

            auto getP = [&](const char* k, double& outVal) {
                auto it = cp->customProps.find(k);
                if (it != cp->customProps.end()) outVal = double(it->second.evaluate(evalT));
            };
            getP("m3d_rot_x", st.rotX);
            getP("m3d_rot_y", st.rotY);
            getP("m3d_rot_z", st.rotZ);
            getP("m3d_spin", st.spinSpeed);
            getP("m3d_scale", st.scale);
            getP("m3d_light_az", st.lightAzimuth);
            getP("m3d_light_el", st.lightElevation);
            getP("m3d_light_int", st.lightIntensity);
            getP("m3d_metallic", st.metallic);
            getP("m3d_roughness", st.roughness);
            getP("m3d_rim", st.rimIntensity);
            double wf = st.wireframe ? 1.0 : 0.0;
            getP("m3d_wireframe", wf);
            st.wireframe = wf >= 0.5;
            double tr = st.tint[0], tg = st.tint[1], tb = st.tint[2];
            getP("m3d_tint_r", tr);
            getP("m3d_tint_g", tg);
            getP("m3d_tint_b", tb);
            st.tint[0] = std::clamp(float(tr), 0.f, 1.f);
            st.tint[1] = std::clamp(float(tg), 0.f, 1.f);
            st.tint[2] = std::clamp(float(tb), 0.f, 1.f);

            auto asset = assetLoader(st.source);
            if (!asset || asset->mesh.vertices.empty() || asset->mesh.indices.size() < 3) continue;

            const double localSec = double(evalT - cp->start) / 1e6;
            const float basePx = 460.f * float(st.scale);
            const Quat qLocal = quatFromEuler(
                float(st.rotX) * kDeg2Rad,
                float(st.rotY + st.spinSpeed * localSec) * kDeg2Rad,
                float(st.rotZ) * kDeg2Rad);
            const Mat4 localM = mat4Mul(mat4FromQuat(qLocal), mat4Scale(basePx, basePx, basePx));
            const Mat4 clipM = worldModelMatrix3D(tl, *cp, evalT, halfW, halfH);
            const Mat4 worldM = mat4Mul(clipM, localM);

            if (cp->id == targetClipId) out->targetIndex = int(out->objects.size());
            out->objects.push_back({cp->id, std::move(asset), std::move(st), worldM, cp->layer3d.acceptLights});
        }
    }
    if (out->targetIndex < 0) return false;

    // Cámara 3D activa de After Effects (idéntica a projectModelMatrix3D)
    const auto activeCam = activeCamera3D(tl, evalT, halfW, halfH);
    const Camera3DData& cam = activeCam;
    SceneCamera3D sc;
    sc.halfW = halfW;
    sc.halfH = halfH;
    sc.fovY = std::clamp(cam.fov.evaluate(evalT), 5.f, 160.f);
    sc.focalD = halfH / std::tan(sc.fovY * 0.5f * kDeg2Rad);
    sc.pos = {0.f, 0.f, -sc.focalD};
    if (cam.enabled) {
        const Camera3D cc = cam.camera(evalT);
        sc.pos = {cc.x, cc.y, cc.z};
        const Mat4 R = mat4FromQuat(cc.rot);
        sc.right = {-R.at(0, 0), -R.at(0, 1), -R.at(0, 2)};
        sc.up    = { R.at(1, 0),  R.at(1, 1),  R.at(1, 2)};
        sc.fwd   = {-R.at(2, 0), -R.at(2, 1), -R.at(2, 2)};
    }
    sc.viewProj = buildCameraViewProjVulkan(sc);
    out->camera = sc;

    // Todas las luces 3D activas (composición + capas de luz)
    const auto rawLights = activeLights3D(tl, evalT);
    out->lights.reserve(rawLights.size() + 1);
    for (const Light3DData* l : rawLights) {
        SceneLight3D el;
        el.type = std::clamp(int(std::lround(l->lightType.evaluate(evalT))), 0, 3);
        el.pos = {l->posX.evaluate(evalT), -l->posY.evaluate(evalT), l->posZ.evaluate(evalT)};
        el.poi = {l->poiX.evaluate(evalT), -l->poiY.evaluate(evalT), l->poiZ.evaluate(evalT)};
        el.color = {std::clamp(l->colorR.evaluate(evalT), 0.f, 1.f),
                    std::clamp(l->colorG.evaluate(evalT), 0.f, 1.f),
                    std::clamp(l->colorB.evaluate(evalT), 0.f, 1.f)};
        el.intensity = std::max(0.f, l->intensity.evaluate(evalT));
        el.ambient = std::clamp(l->ambient.evaluate(evalT), 0.f, 1.f);
        el.specular = std::clamp(l->specular.evaluate(evalT), 0.f, 2.f);
        el.shininess = std::clamp(l->shininess.evaluate(evalT), 1.f, 256.f);
        el.coneAngleDeg = std::clamp(l->coneAngle.evaluate(evalT), 5.f, 160.f);
        el.coneFeather = std::clamp(l->coneFeather.evaluate(evalT), 0.f, 100.f);
        el.fillIntensity = std::max(0.f, l->fillIntensity.evaluate(evalT));
        el.castsShadows = l->castsShadows.evaluate(evalT) >= 0.5f;
        el.shadowDarkness = std::clamp(l->shadowDarkness.evaluate(evalT), 0.f, 100.f) / 100.f;
        out->lights.push_back(el);
    }
    if (out->lights.empty()) {
        const auto& st = out->objects[size_t(out->targetIndex)].params;
        const float az = float(st.lightAzimuth) * kDeg2Rad;
        const float elv = float(st.lightElevation) * kDeg2Rad;
        SceneLight3D def;
        def.type = 0;
        def.pos = {900.f * std::cos(elv) * std::sin(az),
                   900.f * std::sin(elv),
                  -900.f * std::cos(elv) * std::cos(az)};
        def.intensity = float(st.lightIntensity);
        def.ambient = 0.22f;
        def.specular = 0.75f;
        def.fillIntensity = 0.30f;
        def.castsShadows = out->objects.size() > 1;
        def.shadowDarkness = 0.65f;
        out->lights.push_back(def);
    }
    return true;
}

bool sceneItemInvZRange(const Scene3DDrawItem& item, const SceneCamera3D& cam,
                        float& outUMin, float& outUMax) {
    if (!item.asset) return false;
    const float* mn = item.asset->boundsMin;
    const float* mx = item.asset->boundsMax;
    float uMin = 1e30f;
    float uMax = -1e30f;
    bool any = false;
    for (int corner = 0; corner < 8; ++corner) {
        const float lx = (corner & 1) ? mx[0] : mn[0];
        const float ly = (corner & 2) ? mx[1] : mn[1];
        const float lz = (corner & 4) ? mx[2] : mn[2];
        float wx, wy, wz;
        mat4MulPoint(item.worldModel, lx, ly, lz, wx, wy, wz);
        const Vec3f rel{wx - cam.pos.x, wy - cam.pos.y, wz - cam.pos.z};
        const float z = dot3(rel, cam.fwd);
        if (z > 12.f) {
            const float u = 1.f / z;
            uMin = std::min(uMin, u);
            uMax = std::max(uMax, u);
            any = true;
        }
    }
    if (!any) return false;
    outUMin = uMin;
    outUMax = uMax;
    return true;
}

} // namespace dcore
