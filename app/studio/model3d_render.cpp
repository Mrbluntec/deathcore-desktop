#include "model3d_render.h"
#include "extrude3d.h"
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
        const QString kind = source.mid(10);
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
            if (std::fabs(area) < 0.25f) continue;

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

} // namespace dcore::studio
