#include "model3d_render.h"
#include "extrude3d.h"
#include "../../core/timeline/transform_world.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace dcore::studio {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.f;
constexpr const char* kModelPrefix = "model3d:";

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 normalize(const Vec3& v) {
    const float l = std::sqrt(dot(v, v));
    return l > 1e-6f ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0.f, 0.f, 1.f};
}

inline uint8_t toU8(float v) {
    return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
}

struct Mat3 {
    float m[9];
    Vec3 mul(const Vec3& v) const {
        return {
            m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z,
        };
    }
};

// Rotación Euler Z * Y * X (grados).
Mat3 eulerMat3(float rxDeg, float ryDeg, float rzDeg) {
    const float cx = std::cos(rxDeg * kDeg2Rad), sx = std::sin(rxDeg * kDeg2Rad);
    const float cy = std::cos(ryDeg * kDeg2Rad), sy = std::sin(ryDeg * kDeg2Rad);
    const float cz = std::cos(rzDeg * kDeg2Rad), sz = std::sin(rzDeg * kDeg2Rad);
    // R = Rz * Ry * Rx
    return {{
        cz * cy,  cz * sy * sx - sz * cx,  cz * sy * cx + sz * sx,
        sz * cy,  sz * sy * sx + cz * cx,  sz * sy * cx - cz * sx,
        -sy,      cy * sx,                 cy * cx
    }};
}

QString primitiveLabel(const QString& kind) {
    if (kind == QLatin1String("sphere"))   return QObject::tr("Esfera 3D");
    if (kind == QLatin1String("torus"))    return QObject::tr("Toroide 3D");
    if (kind == QLatin1String("cylinder")) return QObject::tr("Cilindro 3D");
    if (kind == QLatin1String("cone"))     return QObject::tr("Cono 3D");
    if (kind == QLatin1String("pyramid"))  return QObject::tr("Pirámide 3D");
    if (kind == QLatin1String("plane"))    return QObject::tr("Plano / Suelo 3D");
    return QObject::tr("Cubo 3D");
}

void drawLineAlpha(uint8_t* dst, uint32_t W, uint32_t H,
                   float x0, float y0, float x1, float y1,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const float dx = x1 - x0, dy = y1 - y0;
    const int steps = std::max(1, int(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
    for (int i = 0; i <= steps; ++i) {
        const float t = float(i) / float(steps);
        const int x = int(std::lround(x0 + dx * t));
        const int y = int(std::lround(y0 + dy * t));
        if (x < 0 || y < 0 || x >= int(W) || y >= int(H)) continue;
        uint8_t* p = dst + (size_t(y) * W + size_t(x)) * 4;
        p[0] = r; p[1] = g; p[2] = b; p[3] = a;
    }
}

} // namespace

QVariantMap Model3DStyle::toMap() const {
    return QVariantMap{
        {QStringLiteral("source"), source},
        {QStringLiteral("rotX"), rotX},
        {QStringLiteral("rotY"), rotY},
        {QStringLiteral("rotZ"), rotZ},
        {QStringLiteral("spinSpeed"), spinSpeed},
        {QStringLiteral("scale"), scale},
        {QStringLiteral("fov"), fov},
        {QStringLiteral("lightAzimuth"), lightAzimuth},
        {QStringLiteral("lightElevation"), lightElevation},
        {QStringLiteral("lightIntensity"), lightIntensity},
        {QStringLiteral("rimIntensity"), rimIntensity},
        {QStringLiteral("metallic"), metallic},
        {QStringLiteral("roughness"), roughness},
        {QStringLiteral("tint"), tint.name(QColor::HexArgb)},
        {QStringLiteral("wireframe"), wireframe},
    };
}

Model3DStyle Model3DStyle::fromMap(const QVariantMap& m, const Model3DStyle& base) {
    Model3DStyle s = base;
    if (m.contains(QStringLiteral("source"))) s.source = m.value(QStringLiteral("source")).toString();
    if (m.contains(QStringLiteral("rotX"))) s.rotX = m.value(QStringLiteral("rotX")).toDouble();
    if (m.contains(QStringLiteral("rotY"))) s.rotY = m.value(QStringLiteral("rotY")).toDouble();
    if (m.contains(QStringLiteral("rotZ"))) s.rotZ = m.value(QStringLiteral("rotZ")).toDouble();
    if (m.contains(QStringLiteral("spinSpeed"))) s.spinSpeed = std::clamp(m.value(QStringLiteral("spinSpeed")).toDouble(), -360.0, 360.0);
    if (m.contains(QStringLiteral("scale"))) s.scale = std::clamp(m.value(QStringLiteral("scale")).toDouble(), 0.05, 10.0);
    if (m.contains(QStringLiteral("fov"))) s.fov = std::clamp(m.value(QStringLiteral("fov")).toDouble(), 15.0, 110.0);
    if (m.contains(QStringLiteral("lightAzimuth"))) s.lightAzimuth = m.value(QStringLiteral("lightAzimuth")).toDouble();
    if (m.contains(QStringLiteral("lightElevation"))) s.lightElevation = std::clamp(m.value(QStringLiteral("lightElevation")).toDouble(), -85.0, 85.0);
    if (m.contains(QStringLiteral("lightIntensity"))) s.lightIntensity = std::clamp(m.value(QStringLiteral("lightIntensity")).toDouble(), 0.0, 4.0);
    if (m.contains(QStringLiteral("rimIntensity"))) s.rimIntensity = std::clamp(m.value(QStringLiteral("rimIntensity")).toDouble(), 0.0, 3.0);
    if (m.contains(QStringLiteral("metallic"))) s.metallic = std::clamp(m.value(QStringLiteral("metallic")).toDouble(), -1.0, 1.0);
    if (m.contains(QStringLiteral("roughness"))) s.roughness = std::clamp(m.value(QStringLiteral("roughness")).toDouble(), -1.0, 1.0);
    if (m.contains(QStringLiteral("tint"))) {
        const QColor c(m.value(QStringLiteral("tint")).toString());
        if (c.isValid()) s.tint = c;
    }
    if (m.contains(QStringLiteral("wireframe"))) s.wireframe = m.value(QStringLiteral("wireframe")).toBool();
    return s;
}

std::string Model3DStyle::toClipString() const {
    const QJsonObject obj = QJsonObject::fromVariantMap(toMap());
    return std::string(kModelPrefix) + QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString();
}

bool Model3DStyle::fromClip(const dcore::Clip& c, Model3DStyle* out) {
    if (c.text.bitmapPath.rfind(kModelPrefix, 0) != 0) return false;
    if (!out) return true;
    const QByteArray json = QByteArray::fromStdString(c.text.bitmapPath.substr(std::strlen(kModelPrefix)));
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject()) return false;
    *out = fromMap(doc.object().toVariantMap());
    return true;
}

std::shared_ptr<const PreparedModel3D> loadPreparedModel3D(const QString& source, QString* error) {
    auto prep = std::make_shared<PreparedModel3D>();
    if (source.startsWith(QLatin1String("text3d:")) ||
        source.startsWith(QLatin1String("shape3d:")) ||
        source.startsWith(QLatin1String("image3d:"))) {
        return loadExtrudedModel3D(source, error);
    } else if (source.startsWith(QLatin1String("primitive:"))) {
        QString kind = source.mid(10).trimmed().toLower();
        if (kind == QLatin1String("cubo")) kind = QStringLiteral("cube");
        else if (kind == QLatin1String("esfera")) kind = QStringLiteral("sphere");
        else if (kind == QLatin1String("toroide") || kind == QLatin1String("toro")) kind = QStringLiteral("torus");
        else if (kind == QLatin1String("cilindro")) kind = QStringLiteral("cylinder");
        else if (kind == QLatin1String("cono")) kind = QStringLiteral("cone");
        else if (kind == QLatin1String("piramide") || kind == QLatin1String("pirámide")) kind = QStringLiteral("pyramid");
        else if (kind == QLatin1String("plano") || kind == QLatin1String("suelo")) kind = QStringLiteral("plane");
        prep->mesh = dcore::makePrimitiveMesh(kind.toStdString());
        prep->displayName = primitiveLabel(kind);
    } else {
        std::string err;
        if (!dcore::loadMesh3D(source.toStdString(), &prep->mesh, &err)) {
            if (error) *error = QString::fromStdString(err);
            return nullptr;
        }
        prep->displayName = QFileInfo(source).fileName();
    }

    prep->textures.resize(prep->mesh.materials.size());
    for (size_t i = 0; i < prep->mesh.materials.size(); ++i) {
        const auto& mat = prep->mesh.materials[i];
        QImage img;
        if (!mat.embeddedTexture.empty()) {
            img.loadFromData(mat.embeddedTexture.data(), int(mat.embeddedTexture.size()));
        } else if (!mat.texturePath.empty()) {
            img.load(QString::fromStdString(mat.texturePath));
        }
        if (!img.isNull()) {
            prep->textures[i] = img.convertToFormat(QImage::Format_RGBA8888);
        }
    }
    return prep;
}

bool renderModel3DFrame(const PreparedModel3D& model, const Model3DStyle& style,
                        double tSec, uint32_t W, uint32_t H, uint8_t* dst) {
    if (!dst || W == 0 || H == 0 || model.mesh.empty()) return false;
    std::memset(dst, 0, size_t(W) * H * 4);
    std::vector<float> zbuf(size_t(W) * H, std::numeric_limits<float>::infinity());

    const float rx = float(style.rotX);
    const float ry = float(style.rotY + style.spinSpeed * tSec);
    const float rz = float(style.rotZ);
    const Mat3 R = eulerMat3(rx, ry, rz);
    const float sc = float(style.scale);

    // Cámara centrada en z = +2.35 mirando hacia el origen (0, 0, 0)
    const float camZ = 2.35f;
    const float focal = 0.5f * float(std::min(W, H)) / std::tan(float(style.fov) * 0.5f * kDeg2Rad);
    const float cx = 0.5f * float(W);
    const float cy = 0.5f * float(H);

    // Luces de estudio (clave + relleno frío + contraluz Fresnel)
    const float az = float(style.lightAzimuth) * kDeg2Rad;
    const float el = float(style.lightElevation) * kDeg2Rad;
    const Vec3 keyDir = normalize({std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)});
    const Vec3 fillDir = normalize({-0.65f, 0.25f, 0.55f});
    const float keyInt = float(style.lightIntensity);
    const float rimInt = float(style.rimIntensity);
    const float tintR = float(style.tint.redF());
    const float tintG = float(style.tint.greenF());
    const float tintB = float(style.tint.blueF());

    // Transformar y proyectar vértices
    struct ProjVert {
        float sx, sy, invZ, zCam;
        Vec3 worldPos;
        Vec3 normal;
        float u, v;
        bool valid;
    };
    const size_t nv = model.mesh.vertices.size();
    std::vector<ProjVert> pv(nv);
    for (size_t i = 0; i < nv; ++i) {
        const auto& v = model.mesh.vertices[i];
        const Vec3 wp = R.mul({v.px * sc, v.py * sc, v.pz * sc});
        const Vec3 wn = normalize(R.mul({v.nx, v.ny, v.nz}));
        const float zCam = camZ - wp.z;
        if (zCam <= 0.15f) {
            pv[i].valid = false;
            continue;
        }
        const float invZ = 1.f / zCam;
        pv[i].sx = cx + wp.x * focal * invZ;
        pv[i].sy = cy - wp.y * focal * invZ;
        pv[i].invZ = invZ;
        pv[i].zCam = zCam;
        pv[i].worldPos = wp;
        pv[i].normal = wn;
        pv[i].u = v.u;
        pv[i].v = v.v;
        pv[i].valid = true;
    }

    auto edgeFn = [](float ax, float ay, float bx, float by, float px, float py) {
        return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
    };

    for (const auto& sm : model.mesh.submeshes) {
        const size_t mi = (sm.materialIndex >= 0 && size_t(sm.materialIndex) < model.mesh.materials.size())
                              ? size_t(sm.materialIndex) : 0;
        const auto& mat = model.mesh.materials[mi];
        const QImage& tex = (mi < model.textures.size()) ? model.textures[mi] : QImage{};
        const bool hasTex = !tex.isNull();
        const int tw = hasTex ? tex.width() : 0;
        const int th = hasTex ? tex.height() : 0;
        const uint8_t* tbits = hasTex ? tex.constBits() : nullptr;
        const int tstride = hasTex ? int(tex.bytesPerLine()) : 0;

        const float metallic = style.metallic >= 0.0 ? float(style.metallic) : mat.metallic;
        const float roughness = std::clamp(style.roughness >= 0.0 ? float(style.roughness) : mat.roughness, 0.06f, 0.98f);
        const float shininess = std::max(4.f, (1.f - roughness) * (1.f - roughness) * 160.f);
        const float specStrength = 0.25f + 0.75f * (1.f - roughness);

        const uint32_t endIdx = std::min<uint32_t>(uint32_t(model.mesh.indices.size()), sm.firstIndex + sm.indexCount);
        for (uint32_t idx = sm.firstIndex; idx + 2 < endIdx; idx += 3) {
            const auto& v0 = pv[model.mesh.indices[idx]];
            const auto& v1 = pv[model.mesh.indices[idx + 1]];
            const auto& v2 = pv[model.mesh.indices[idx + 2]];
            if (!v0.valid || !v1.valid || !v2.valid) continue;

            const float area = edgeFn(v0.sx, v0.sy, v1.sx, v1.sy, v2.sx, v2.sy);
            if (std::fabs(area) < 1e-4f) continue;

            if (style.wireframe) {
                drawLineAlpha(dst, W, H, v0.sx, v0.sy, v1.sx, v1.sy, toU8(tintR), toU8(tintG), toU8(tintB), 235);
                drawLineAlpha(dst, W, H, v1.sx, v1.sy, v2.sx, v2.sy, toU8(tintR), toU8(tintG), toU8(tintB), 235);
                drawLineAlpha(dst, W, H, v2.sx, v2.sy, v0.sx, v0.sy, toU8(tintR), toU8(tintG), toU8(tintB), 235);
                continue;
            }

            // Backface culling (con soporte para winding CCW o CW: si area > 0 en pantalla Y-abajo)
            const bool flip = area < 0.f;
            const float invArea = 1.f / area;

            const int minX = std::max(0, int(std::floor(std::min({v0.sx, v1.sx, v2.sx}))));
            const int maxX = std::min(int(W) - 1, int(std::ceil(std::max({v0.sx, v1.sx, v2.sx}))));
            const int minY = std::max(0, int(std::floor(std::min({v0.sy, v1.sy, v2.sy}))));
            const int maxY = std::min(int(H) - 1, int(std::ceil(std::max({v0.sy, v1.sy, v2.sy}))));

            for (int y = minY; y <= maxY; ++y) {
                const float py = float(y) + 0.5f;
                uint8_t* row = dst + size_t(y) * W * 4;
                float* zrow = zbuf.data() + size_t(y) * W;
                for (int x = minX; x <= maxX; ++x) {
                    const float px = float(x) + 0.5f;
                    const float w0 = edgeFn(v1.sx, v1.sy, v2.sx, v2.sy, px, py) * invArea;
                    if (w0 < 0.f) continue;
                    const float w1 = edgeFn(v2.sx, v2.sy, v0.sx, v0.sy, px, py) * invArea;
                    if (w1 < 0.f) continue;
                    const float w2 = 1.f - w0 - w1;
                    if (w2 < 0.f) continue;

                    const float invZ = w0 * v0.invZ + w1 * v1.invZ + w2 * v2.invZ;
                    const float z = 1.f / invZ;
                    if (z >= zrow[x]) continue;
                    zrow[x] = z;

                    // Interpolación con corrección de perspectiva
                    const float p0 = w0 * v0.invZ * z;
                    const float p1 = w1 * v1.invZ * z;
                    const float p2 = w2 * v2.invZ * z;

                    Vec3 N = normalize({
                        v0.normal.x * p0 + v1.normal.x * p1 + v2.normal.x * p2,
                        v0.normal.y * p0 + v1.normal.y * p1 + v2.normal.y * p2,
                        v0.normal.z * p0 + v1.normal.z * p1 + v2.normal.z * p2,
                    });
                    if (flip && N.z < 0.f) N = N * -1.f;

                    float baseR = mat.baseColor[0] * tintR;
                    float baseG = mat.baseColor[1] * tintG;
                    float baseB = mat.baseColor[2] * tintB;
                    float alpha = mat.baseColor[3];

                    if (hasTex) {
                        const float u = v0.u * p0 + v1.u * p1 + v2.u * p2;
                        const float v = v0.v * p0 + v1.v * p1 + v2.v * p2;
                        float fu = u - std::floor(u);
                        float fv = v - std::floor(v);
                        const int tx = std::clamp(int(fu * float(tw)), 0, tw - 1);
                        const int ty = std::clamp(int(fv * float(th)), 0, th - 1);
                        const uint8_t* tp = tbits + size_t(ty) * tstride + size_t(tx) * 4;
                        baseR *= tp[0] / 255.f;
                        baseG *= tp[1] / 255.f;
                        baseB *= tp[2] / 255.f;
                        alpha *= tp[3] / 255.f;
                    }

                    const Vec3 wp{
                        v0.worldPos.x * p0 + v1.worldPos.x * p1 + v2.worldPos.x * p2,
                        v0.worldPos.y * p0 + v1.worldPos.y * p1 + v2.worldPos.y * p2,
                        v0.worldPos.z * p0 + v1.worldPos.z * p1 + v2.worldPos.z * p2,
                    };
                    const Vec3 V = normalize({-wp.x, -wp.y, camZ - wp.z});
                    const float ndotl = std::max(0.f, dot(N, keyDir));
                    const float ndotf = std::max(0.f, dot(N, fillDir));
                    const Vec3 Hvec = normalize(keyDir + V);
                    const float spec = std::pow(std::max(0.f, dot(N, Hvec)), shininess) * specStrength * keyInt;
                    const float fresnel = std::pow(1.f - std::max(0.f, dot(N, V)), 3.0f) * rimInt;

                    const float diffMix = 1.f - 0.72f * metallic;
                    const float ambient = 0.20f;
                    const float diff = ambient + ndotl * keyInt * 0.85f + ndotf * 0.32f;

                    const float specR = (1.f - metallic) + metallic * baseR;
                    const float specG = (1.f - metallic) + metallic * baseG;
                    const float specB = (1.f - metallic) + metallic * baseB;

                    float r = baseR * diff * diffMix + specR * spec + (0.65f * fresnel);
                    float g = baseG * diff * diffMix + specG * spec + (0.78f * fresnel);
                    float b = baseB * diff * diffMix + specB * spec + (1.00f * fresnel);

                    // Tone-mapping suave (Reinhard) para evitar quemados en metales
                    r = r / (1.f + 0.35f * r);
                    g = g / (1.f + 0.35f * g);
                    b = b / (1.f + 0.35f * b);

                    uint8_t* p = row + size_t(x) * 4;
                    p[0] = toU8(r * alpha);
                    p[1] = toU8(g * alpha);
                    p[2] = toU8(b * alpha);
                    p[3] = toU8(alpha);
                }
            }
        }
    }
    return true;
}

// ── Motor 3D Unificado Real (After Effects Advanced 3D) ────────────────────
namespace {

inline Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vec3 mulMat4Point(const dcore::Mat4& m, const Vec3& v) {
    return {
        m.at(0, 0) * v.x + m.at(1, 0) * v.y + m.at(2, 0) * v.z + m.at(3, 0),
        m.at(0, 1) * v.x + m.at(1, 1) * v.y + m.at(2, 1) * v.z + m.at(3, 1),
        m.at(0, 2) * v.x + m.at(1, 2) * v.y + m.at(2, 2) * v.z + m.at(3, 2)
    };
}

inline Vec3 mulMat4Dir(const dcore::Mat4& m, const Vec3& v) {
    return {
        m.at(0, 0) * v.x + m.at(1, 0) * v.y + m.at(2, 0) * v.z,
        m.at(0, 1) * v.x + m.at(1, 1) * v.y + m.at(2, 1) * v.z,
        m.at(0, 2) * v.x + m.at(1, 2) * v.y + m.at(2, 2) * v.z
    };
}

struct EvalLight3D {
    int type = 0; // 0=Point, 1=Spot, 2=Directional, 3=Ambient
    Vec3 pos{400.f, -400.f, -800.f};
    Vec3 poi{0.f, 0.f, 0.f};
    Vec3 color{1.f, 0.98f, 0.95f};
    float intensity = 1.25f;
    float ambient = 0.28f;
    float specular = 0.55f;
    float shininess = 36.f;
    float coneAngleDeg = 45.f;
    float coneFeather = 50.f;
    float fillIntensity = 0.25f;
    bool castsShadows = true;
    float shadowDarkness = 0.72f;
};

struct ShadowCam {
    static constexpr int kSize = 512;
    bool active = false;
    float darkness = 0.72f;
    Vec3 pos, right, up, fwd;
    float orthoHalf = 900.f;
    std::vector<float> depth;

    void init(const EvalLight3D& l) {
        active = l.castsShadows && l.type != 3 && l.intensity > 0.01f;
        if (!active) return;
        darkness = std::clamp(l.shadowDarkness, 0.f, 1.f);
        pos = l.pos;
        Vec3 target = (l.type == 1) ? l.poi : Vec3{0.f, 0.f, 0.f};
        Vec3 dir = target - pos;
        if (dot(dir, dir) < 1e-4f) dir = {0.f, 0.f, 1.f};
        fwd = normalize(dir);
        Vec3 worldUp = std::fabs(fwd.y) > 0.95f ? Vec3{0.f, 0.f, 1.f} : Vec3{0.f, 1.f, 0.f};
        right = normalize(cross3(worldUp, fwd));
        up = normalize(cross3(fwd, right));
        orthoHalf = 950.f;
        depth.assign(size_t(kSize) * size_t(kSize), std::numeric_limits<float>::infinity());
    }

    inline bool project(const Vec3& wp, float& sx, float& sy, float& sz) const {
        const Vec3 rel = wp - pos;
        const float x = dot(rel, right);
        const float y = dot(rel, up);
        const float z = dot(rel, fwd);
        sx = (0.5f + x / (2.f * orthoHalf)) * float(kSize);
        sy = (0.5f - y / (2.f * orthoHalf)) * float(kSize);
        sz = z;
        return z > 1.f;
    }

    inline float samplePCF(const Vec3& wp) const {
        if (!active) return 1.f;
        float sx, sy, sz;
        if (!project(wp, sx, sy, sz)) return 1.f;
        const int ix = int(std::floor(sx));
        const int iy = int(std::floor(sy));
        if (ix < 1 || iy < 1 || ix >= kSize - 1 || iy >= kSize - 1) return 1.f;
        const float bias = 16.f;
        int lit = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            const float* row = depth.data() + size_t(iy + dy) * kSize;
            for (int dx = -1; dx <= 1; ++dx) {
                if (sz - bias <= row[ix + dx]) ++lit;
            }
        }
        const float vis = float(lit) / 9.f;
        return 1.f - darkness * (1.f - vis);
    }
};

struct SceneObj {
    dcore::ClipId clipId = 0;
    std::shared_ptr<const PreparedModel3D> model;
    Model3DStyle style;
    dcore::Mat4 worldModel;
    bool acceptLights = true;
};

void rasterDepthTri(float* zbuf, int W, int H,
                    float x0, float y0, float z0,
                    float x1, float y1, float z1,
                    float x2, float y2, float z2) {
    const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (std::fabs(area) < 1e-4f) return;
    const float invArea = 1.f / area;
    const int minX = std::max(0, int(std::floor(std::min({x0, x1, x2}))));
    const int maxX = std::min(W - 1, int(std::ceil(std::max({x0, x1, x2}))));
    const int minY = std::max(0, int(std::floor(std::min({y0, y1, y2}))));
    const int maxY = std::min(H - 1, int(std::ceil(std::max({y0, y1, y2}))));
    for (int y = minY; y <= maxY; ++y) {
        const float py = float(y) + 0.5f;
        float* zrow = zbuf + size_t(y) * W;
        for (int x = minX; x <= maxX; ++x) {
            const float px = float(x) + 0.5f;
            const float w0 = ((x2 - x1) * (py - y1) - (y2 - y1) * (px - x1)) * invArea;
            const float w1 = ((x0 - x2) * (py - y2) - (y0 - y2) * (px - x2)) * invArea;
            const float w2 = 1.f - w0 - w1;
            if (w0 < 0.f || w1 < 0.f || w2 < 0.f) continue;
            const float z = w0 * z0 + w1 * z1 + w2 * z2;
            if (z < zrow[x]) zrow[x] = z;
        }
    }
}

} // namespace

bool renderUnifiedModel3DFrame(
    const dcore::Timeline& tl,
    dcore::ClipId targetClipId,
    dcore::TimeUs evalT,
    uint32_t W, uint32_t H,
    const std::function<std::shared_ptr<const PreparedModel3D>(const QString&)>& modelLoader,
    uint8_t* dst) {
    if (!dst || W == 0 || H == 0 || !modelLoader) return false;
    std::memset(dst, 0, size_t(W) * size_t(H) * 4);

    const float halfH = 540.f;
    const float halfW = halfH * (float(W) / std::max(1.f, float(H)));

    // 1. Recolectar TODOS los modelos 3D volumétricos activos en `evalT`
    std::vector<SceneObj> objects;
    int targetIdx = -1;
    for (const auto& track : tl.videoTracks()) {
        if (track->muted) continue;
        for (const auto& cp : track->clips_) {
            if (!cp || cp->hidden || !cp->isVolumetric3D() || !cp->covers(evalT)) continue;
            Model3DStyle st;
            if (!Model3DStyle::fromClip(*cp, &st)) continue;
            // Evaluar propiedades animadas m3d_* si existen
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
            double tr = st.tint.redF(), tg = st.tint.greenF(), tb = st.tint.blueF();
            getP("m3d_tint_r", tr);
            getP("m3d_tint_g", tg);
            getP("m3d_tint_b", tb);
            st.tint = QColor::fromRgbF(std::clamp(float(tr), 0.f, 1.f),
                                       std::clamp(float(tg), 0.f, 1.f),
                                       std::clamp(float(tb), 0.f, 1.f),
                                       float(st.tint.alphaF()));

            auto prep = modelLoader(st.source);
            if (!prep || prep->mesh.vertices.empty() || prep->mesh.indices.size() < 3) continue;

            // Matriz local del modelo (escala en píxeles AE + rotación propia + spin)
            const double localSec = double(evalT - cp->start) / 1e6;
            const float basePx = 460.f * float(st.scale);
            const dcore::Quat qLocal = dcore::quatFromEuler(
                float(st.rotX) * kDeg2Rad,
                float(st.rotY + st.spinSpeed * localSec) * kDeg2Rad,
                float(st.rotZ) * kDeg2Rad);
            const dcore::Mat4 localM = dcore::mat4Mul(dcore::mat4FromQuat(qLocal),
                                                      dcore::mat4Scale(basePx, basePx, basePx));
            // Componer con la transformación 3D real del clip (Capa 3D + padre + anclaje)
            const dcore::Mat4 clipM = dcore::worldModelMatrix3D(tl, *cp, evalT, halfW, halfH);
            const dcore::Mat4 worldM = dcore::mat4Mul(clipM, localM);

            if (cp->id == targetClipId) targetIdx = int(objects.size());
            objects.push_back({cp->id, prep, st, worldM, cp->layer3d.acceptLights});
        }
    }
    if (targetIdx < 0) return true;

    // 2. Cámara 3D activa de After Effects (misma base ortonormal que projectModelMatrix3D)
    const auto activeCam = dcore::activeCamera3D(tl, evalT, halfW, halfH);
    const dcore::Camera3DData& cam = activeCam;
    const float fovY = std::clamp(cam.fov.evaluate(evalT), 5.f, 160.f);
    const float D = halfH / std::tan(fovY * 0.5f * kDeg2Rad);
    Vec3 camPos{0.f, 0.f, -D};
    Vec3 camRight{1.f, 0.f, 0.f};
    Vec3 camUp{0.f, 1.f, 0.f};
    Vec3 camFwd{0.f, 0.f, 1.f};
    if (cam.enabled) {
        const dcore::Camera3D cc = cam.camera(evalT);
        camPos = {cc.x, cc.y, cc.z};
        const dcore::Mat4 R = dcore::mat4FromQuat(cc.rot);
        camRight = {-R.at(0, 0), -R.at(0, 1), -R.at(0, 2)};
        camUp    = { R.at(1, 0),  R.at(1, 1),  R.at(1, 2)};
        camFwd   = {-R.at(2, 0), -R.at(2, 1), -R.at(2, 2)};
    }

    // 3. Recolectar TODAS las Luces 3D activas de After Effects
    const auto rawLights = dcore::activeLights3D(tl, evalT);
    std::vector<EvalLight3D> lights;
    lights.reserve(rawLights.size() + 1);
    for (const dcore::Light3DData* l : rawLights) {
        EvalLight3D el;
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
        lights.push_back(el);
    }
    if (lights.empty()) {
        // Luz de estudio por defecto (basada en azimut/elevación del modelo objetivo)
        const auto& st = objects[size_t(targetIdx)].style;
        const float az = float(st.lightAzimuth) * kDeg2Rad;
        const float elv = float(st.lightElevation) * kDeg2Rad;
        EvalLight3D def;
        def.type = 0;
        def.pos = {900.f * std::cos(elv) * std::sin(az),
                   900.f * std::sin(elv),
                  -900.f * std::cos(elv) * std::cos(az)};
        def.intensity = float(st.lightIntensity);
        def.ambient = 0.22f;
        def.specular = 0.75f;
        def.fillIntensity = 0.30f;
        def.castsShadows = objects.size() > 1;
        def.shadowDarkness = 0.65f;
        lights.push_back(def);
    }

    // 4. Shadow Map Pass (sombras reales proyectadas entre objetos 3D)
    ShadowCam shadow;
    if (objects.size() > 1) {
        for (const auto& l : lights) {
            if (l.castsShadows && l.type != 3 && l.intensity > 0.01f) {
                shadow.init(l);
                break;
            }
        }
    }
    if (shadow.active) {
        for (const auto& obj : objects) {
            const auto& mesh = obj.model->mesh;
            const size_t nv = mesh.vertices.size();
            std::vector<float> sx(nv), sy(nv), sz(nv);
            std::vector<uint8_t> ok(nv, 0);
            for (size_t i = 0; i < nv; ++i) {
                const auto& v = mesh.vertices[i];
                const Vec3 wp = mulMat4Point(obj.worldModel, {v.px, v.py, v.pz});
                ok[i] = shadow.project(wp, sx[i], sy[i], sz[i]) ? 1 : 0;
            }
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                const uint32_t i0 = mesh.indices[t], i1 = mesh.indices[t + 1], i2 = mesh.indices[t + 2];
                if (i0 >= nv || i1 >= nv || i2 >= nv || !ok[i0] || !ok[i1] || !ok[i2]) continue;
                rasterDepthTri(shadow.depth.data(), ShadowCam::kSize, ShadowCam::kSize,
                               sx[i0], sy[i0], sz[i0],
                               sx[i1], sy[i1], sz[i1],
                               sx[i2], sy[i2], sz[i2]);
            }
        }
    }

    // 5. Z-Buffer Unificado Compartido (intersección real por píxel entre todos los objetos 3D)
    std::vector<float> sceneZ(size_t(W) * size_t(H), std::numeric_limits<float>::infinity());
    const float scaleX = float(W) / (2.f * halfW);
    const float scaleY = float(H) / (2.f * halfH);
    const float cxScreen = 0.5f * float(W);
    const float cyScreen = 0.5f * float(H);

    auto projectToCam = [&](const Vec3& wp, float& outSx, float& outSy, float& outZ) -> bool {
        const Vec3 rel = wp - camPos;
        const float z = dot(rel, camFwd);
        if (z <= 12.f) return false;
        const float invZ = D / z;
        outSx = cxScreen + dot(rel, camRight) * invZ * scaleX;
        outSy = cyScreen - dot(rel, camUp) * invZ * scaleY;
        outZ = z;
        return true;
    };

    if (objects.size() > 1) {
        for (size_t oi = 0; oi < objects.size(); ++oi) {
            if (int(oi) == targetIdx) continue;
            const auto& obj = objects[oi];
            const auto& mesh = obj.model->mesh;
            const size_t nv = mesh.vertices.size();
            std::vector<float> sx(nv), sy(nv), sz(nv);
            std::vector<uint8_t> ok(nv, 0);
            for (size_t i = 0; i < nv; ++i) {
                const auto& v = mesh.vertices[i];
                const Vec3 wp = mulMat4Point(obj.worldModel, {v.px, v.py, v.pz});
                ok[i] = projectToCam(wp, sx[i], sy[i], sz[i]) ? 1 : 0;
            }
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                const uint32_t i0 = mesh.indices[t], i1 = mesh.indices[t + 1], i2 = mesh.indices[t + 2];
                if (i0 >= nv || i1 >= nv || i2 >= nv || !ok[i0] || !ok[i1] || !ok[i2]) continue;
                rasterDepthTri(sceneZ.data(), int(W), int(H),
                               sx[i0], sy[i0], sz[i0],
                               sx[i1], sy[i1], sz[i1],
                               sx[i2], sy[i2], sz[i2]);
            }
        }
    }

    // 6. Sombreado PBR del objeto objetivo con Z-test unificado + Shadow Map + Multi-Luz AE
    const auto& obj = objects[size_t(targetIdx)];
    const auto& model = *obj.model;
    const auto& style = obj.style;
    const size_t nv = model.mesh.vertices.size();

    struct ProjV {
        float sx, sy, invZ, zCam;
        Vec3 worldPos, normal;
        float u, v;
        bool valid;
    };
    std::vector<ProjV> pv(nv);
    for (size_t i = 0; i < nv; ++i) {
        const auto& v = model.mesh.vertices[i];
        const Vec3 wp = mulMat4Point(obj.worldModel, {v.px, v.py, v.pz});
        const Vec3 wn = normalize(mulMat4Dir(obj.worldModel, {v.nx, v.ny, v.nz}));
        float sx, sy, zc;
        if (!projectToCam(wp, sx, sy, zc)) {
            pv[i].valid = false;
            continue;
        }
        pv[i] = {sx, sy, 1.f / zc, zc, wp, wn, v.u, v.v, true};
    }

    const float tintR = float(style.tint.redF());
    const float tintG = float(style.tint.greenF());
    const float tintB = float(style.tint.blueF());
    const float rimInt = float(style.rimIntensity);

    auto edgeFn = [](float ax, float ay, float bx, float by, float px, float py) {
        return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
    };

    for (const auto& sm : model.mesh.submeshes) {
        const size_t mi = (sm.materialIndex >= 0 && size_t(sm.materialIndex) < model.mesh.materials.size())
                              ? size_t(sm.materialIndex) : 0;
        const auto& mat = model.mesh.materials[mi];
        const QImage& tex = (mi < model.textures.size()) ? model.textures[mi] : QImage{};
        const bool hasTex = !tex.isNull();
        const int tw = hasTex ? tex.width() : 0;
        const int th = hasTex ? tex.height() : 0;
        const uint8_t* tbits = hasTex ? tex.constBits() : nullptr;
        const int tstride = hasTex ? int(tex.bytesPerLine()) : 0;

        const float metallic = style.metallic >= 0.0 ? float(style.metallic) : mat.metallic;
        const float roughness = std::clamp(style.roughness >= 0.0 ? float(style.roughness) : mat.roughness, 0.06f, 0.98f);
        const float shininess = std::max(4.f, (1.f - roughness) * (1.f - roughness) * 160.f);
        const float specBase = 0.25f + 0.75f * (1.f - roughness);

        const uint32_t endIdx = std::min<uint32_t>(uint32_t(model.mesh.indices.size()), sm.firstIndex + sm.indexCount);
        for (uint32_t ti = sm.firstIndex; ti + 2 < endIdx; ti += 3) {
            const uint32_t i0 = model.mesh.indices[ti];
            const uint32_t i1 = model.mesh.indices[ti + 1];
            const uint32_t i2 = model.mesh.indices[ti + 2];
            if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
            const auto& v0 = pv[i0];
            const auto& v1 = pv[i1];
            const auto& v2 = pv[i2];
            if (!v0.valid || !v1.valid || !v2.valid) continue;

            const float area = edgeFn(v0.sx, v0.sy, v1.sx, v1.sy, v2.sx, v2.sy);
            if (std::fabs(area) < 1e-4f) continue;

            if (style.wireframe) {
                const uint8_t wr = toU8(mat.baseColor[0] * tintR);
                const uint8_t wg = toU8(mat.baseColor[1] * tintG);
                const uint8_t wb = toU8(mat.baseColor[2] * tintB);
                drawLineAlpha(dst, W, H, v0.sx, v0.sy, v1.sx, v1.sy, wr, wg, wb, 255);
                drawLineAlpha(dst, W, H, v1.sx, v1.sy, v2.sx, v2.sy, wr, wg, wb, 255);
                drawLineAlpha(dst, W, H, v2.sx, v2.sy, v0.sx, v0.sy, wr, wg, wb, 255);
                continue;
            }

            const float invArea = 1.f / area;
            const int minX = std::max(0, int(std::floor(std::min({v0.sx, v1.sx, v2.sx}))));
            const int maxX = std::min(int(W) - 1, int(std::ceil(std::max({v0.sx, v1.sx, v2.sx}))));
            const int minY = std::max(0, int(std::floor(std::min({v0.sy, v1.sy, v2.sy}))));
            const int maxY = std::min(int(H) - 1, int(std::ceil(std::max({v0.sy, v1.sy, v2.sy}))));

            for (int y = minY; y <= maxY; ++y) {
                const float py = float(y) + 0.5f;
                float* zrow = sceneZ.data() + size_t(y) * W;
                uint8_t* crow = dst + size_t(y) * W * 4;
                for (int x = minX; x <= maxX; ++x) {
                    const float px = float(x) + 0.5f;
                    const float w0 = edgeFn(v1.sx, v1.sy, v2.sx, v2.sy, px, py) * invArea;
                    const float w1 = edgeFn(v2.sx, v2.sy, v0.sx, v0.sy, px, py) * invArea;
                    const float w2 = 1.f - w0 - w1;
                    if (w0 < 0.f || w1 < 0.f || w2 < 0.f) continue;

                    const float invZ = w0 * v0.invZ + w1 * v1.invZ + w2 * v2.invZ;
                    const float z = 1.f / std::max(invZ, 1e-6f);
                    if (z >= zrow[x]) continue;
                    zrow[x] = z;

                    const float p0 = w0 * v0.invZ * z;
                    const float p1 = w1 * v1.invZ * z;
                    const float p2 = w2 * v2.invZ * z;

                    const Vec3 wp = v0.worldPos * p0 + v1.worldPos * p1 + v2.worldPos * p2;
                    Vec3 N = normalize(v0.normal * p0 + v1.normal * p1 + v2.normal * p2);
                    const Vec3 V = normalize(camPos - wp);
                    if (dot(N, V) < 0.f) N = N * -1.f;

                    float ar = mat.baseColor[0] * tintR;
                    float ag = mat.baseColor[1] * tintG;
                    float ab = mat.baseColor[2] * tintB;
                    float aa = mat.baseColor[3];
                    if (hasTex) {
                        const float u = v0.u * p0 + v1.u * p1 + v2.u * p2;
                        const float tv = v0.v * p0 + v1.v * p1 + v2.v * p2;
                        const float fu = u - std::floor(u);
                        const float fv = tv - std::floor(tv);
                        const int tx = std::clamp(int(fu * float(tw - 1)), 0, tw - 1);
                        const int ty = std::clamp(int(fv * float(th - 1)), 0, th - 1);
                        const uint8_t* tp = tbits + size_t(ty) * tstride + size_t(tx) * 4;
                        ar *= float(tp[0]) / 255.f;
                        ag *= float(tp[1]) / 255.f;
                        ab *= float(tp[2]) / 255.f;
                        aa *= float(tp[3]) / 255.f;
                    }
                    if (aa < 0.01f) continue;

                    float outR = 0.f, outG = 0.f, outB = 0.f;
                    if (!obj.acceptLights) {
                        outR = ar; outG = ag; outB = ab;
                    } else {
                        const float shadowFactor = shadow.samplePCF(wp);
                        float ambSum = 0.f;
                        float diffR = 0.f, diffG = 0.f, diffB = 0.f;
                        float specR = 0.f, specG = 0.f, specB = 0.f;

                        for (size_t li = 0; li < lights.size(); ++li) {
                            const auto& L = lights[li];
                            ambSum = std::max(ambSum, L.ambient);
                            if (L.type == 3) {
                                diffR += L.color.x * L.intensity * 0.65f;
                                diffG += L.color.y * L.intensity * 0.65f;
                                diffB += L.color.z * L.intensity * 0.65f;
                                continue;
                            }
                            Vec3 ldir = (L.type == 2) ? normalize(L.pos) : normalize(L.pos - wp);
                            float atten = 1.f;
                            if (L.type == 1) {
                                const Vec3 aim = normalize(L.poi - L.pos);
                                const float cosAng = std::clamp(dot(ldir * -1.f, aim), -1.f, 1.f);
                                const float halfCone = L.coneAngleDeg * 0.5f * kDeg2Rad;
                                const float cosOuter = std::cos(halfCone);
                                const float cosInner = std::cos(halfCone * std::max(0.05f, 1.f - (L.coneFeather / 100.f) * 0.85f));
                                const float u = std::clamp((cosAng - cosOuter) / std::max(1e-4f, cosInner - cosOuter), 0.f, 1.f);
                                atten = u * u * (3.f - 2.f * u);
                            }
                            const float sh = (li == 0) ? shadowFactor : 1.f;
                            const float ndl = std::max(0.f, dot(N, ldir)) * L.intensity * atten * sh;
                            diffR += L.color.x * ndl;
                            diffG += L.color.y * ndl;
                            diffB += L.color.z * ndl;

                            if (ndl > 0.f && L.specular > 0.f) {
                                const Vec3 Hvec = normalize(ldir + V);
                                const float sp = std::pow(std::max(0.f, dot(N, Hvec)), std::min(shininess, L.shininess)) * specBase * L.specular * L.intensity * atten * sh;
                                specR += L.color.x * sp;
                                specG += L.color.y * sp;
                                specB += L.color.z * sp;
                            }
                            if (L.fillIntensity > 1e-3f) {
                                const Vec3 fdir = normalize(Vec3{-L.pos.x, -L.pos.y * 0.4f, L.pos.z} - wp);
                                const float fndl = std::max(0.f, dot(N, fdir)) * L.fillIntensity * 0.65f;
                                diffR += 0.65f * fndl;
                                diffG += 0.78f * fndl;
                                diffB += 1.00f * fndl;
                            }
                        }

                        const float fresnel = std::pow(1.f - std::max(0.f, dot(N, V)), 3.0f) * rimInt;
                        const float diffW = 1.f - 0.55f * metallic;
                        const float specTintR = (1.f - metallic) + metallic * ar;
                        const float specTintG = (1.f - metallic) + metallic * ag;
                        const float specTintB = (1.f - metallic) + metallic * ab;

                        outR = ar * (ambSum + diffR * diffW) + specR * specTintR + fresnel * 0.55f;
                        outG = ag * (ambSum + diffG * diffW) + specG * specTintG + fresnel * 0.70f;
                        outB = ab * (ambSum + diffB * diffW) + specB * specTintB + fresnel * 1.00f;
                    }

                    // Tone-mapping Reinhard suave
                    outR = outR / (1.f + 0.25f * outR);
                    outG = outG / (1.f + 0.25f * outG);
                    outB = outB / (1.f + 0.25f * outB);

                    uint8_t* p = crow + size_t(x) * 4;
                    p[0] = toU8(outR * aa);
                    p[1] = toU8(outG * aa);
                    p[2] = toU8(outB * aa);
                    p[3] = toU8(aa);
                }
            }
        }
    }
    return true;
}

} // namespace dcore::studio
