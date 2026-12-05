#include "extrude3d.h"
#include "shape_render.h"
#include <QFont>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPolygonF>
#include <QTransform>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace dcore::studio {

namespace {

struct P2 {
    float x = 0.f, y = 0.f;
};

using Ring = std::vector<P2>;

float signedArea(const Ring& r) {
    double a = 0.0;
    const size_t n = r.size();
    for (size_t i = 0; i < n; ++i) {
        const P2& p = r[i];
        const P2& q = r[(i + 1) % n];
        a += double(p.x) * double(q.y) - double(q.x) * double(p.y);
    }
    return float(a * 0.5);
}

bool pointInRing(const P2& pt, const Ring& r) {
    bool inside = false;
    const size_t n = r.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const float yi = r[i].y, yj = r[j].y;
        const float xi = r[i].x, xj = r[j].x;
        const bool intersect = ((yi > pt.y) != (yj > pt.y)) &&
                               (pt.x < (xj - xi) * (pt.y - yi) / ((yj - yi) + 1e-12f) + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

float cross2(const P2& a, const P2& b, const P2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool pointInTri(const P2& p, const P2& a, const P2& b, const P2& c) {
    const float c1 = cross2(a, b, p);
    const float c2 = cross2(b, c, p);
    const float c3 = cross2(c, a, p);
    return (c1 >= -1e-6f && c2 >= -1e-6f && c3 >= -1e-6f);
}

Ring cleanRing(const QPolygonF& poly, float minDist) {
    Ring out;
    out.reserve(size_t(poly.size()));
    for (const QPointF& qp : poly) {
        // Invertir Y para que +Y apunte hacia arriba en 3D
        P2 p{float(qp.x()), float(-qp.y())};
        if (!out.empty()) {
            const float dx = p.x - out.back().x;
            const float dy = p.y - out.back().y;
            if (dx * dx + dy * dy < minDist * minDist) continue;
        }
        out.push_back(p);
    }
    while (out.size() >= 2) {
        const float dx = out.front().x - out.back().x;
        const float dy = out.front().y - out.back().y;
        if (dx * dx + dy * dy < minDist * minDist) out.pop_back();
        else break;
    }
    return out;
}

// Puentea un hueco (CW) al polígono exterior (CCW) buscando el vértice más a la derecha del hueco
// y conectándolo al vértice visible más cercano del contorno exterior.
void bridgeHole(Ring& outer, const Ring& hole) {
    if (outer.size() < 3 || hole.size() < 3) return;
    // Vértice con mayor X en el hueco
    size_t hi = 0;
    for (size_t i = 1; i < hole.size(); ++i)
        if (hole[i].x > hole[hi].x) hi = i;
    const P2 hp = hole[hi];

    // Vértice más cercano del exterior (preferiblemente con x >= hp.x)
    size_t bestOi = 0;
    float bestDist = std::numeric_limits<float>::infinity();
    for (size_t i = 0; i < outer.size(); ++i) {
        const float dx = outer[i].x - hp.x;
        const float dy = outer[i].y - hp.y;
        const float d = dx * dx + dy * dy + (dx < 0.f ? 1e4f : 0.f);
        if (d < bestDist) {
            bestDist = d;
            bestOi = i;
        }
    }

    Ring merged;
    merged.reserve(outer.size() + hole.size() + 2);
    for (size_t i = 0; i <= bestOi; ++i) merged.push_back(outer[i]);
    for (size_t k = 0; k <= hole.size(); ++k) merged.push_back(hole[(hi + k) % hole.size()]);
    for (size_t i = bestOi; i < outer.size(); ++i) merged.push_back(outer[i]);
    outer = std::move(merged);
}

// Triangulación Ear-Clipping sobre un anillo simple CCW.
void triangulateCCW(const Ring& poly, std::vector<uint32_t>& outIdx) {
    const size_t n = poly.size();
    if (n < 3) return;
    std::vector<uint32_t> idx(n);
    for (size_t i = 0; i < n; ++i) idx[i] = uint32_t(i);

    size_t guard = n * n + 16;
    while (idx.size() > 3 && guard-- > 0) {
        bool clipped = false;
        const size_t m = idx.size();
        for (size_t i = 0; i < m; ++i) {
            const uint32_t ia = idx[(i + m - 1) % m];
            const uint32_t ib = idx[i];
            const uint32_t ic = idx[(i + 1) % m];
            const P2& a = poly[ia];
            const P2& b = poly[ib];
            const P2& c = poly[ic];
            if (cross2(a, b, c) <= 1e-6f) continue; // cóncavo o colineal

            bool containsOther = false;
            for (size_t j = 0; j < m; ++j) {
                const uint32_t ij = idx[j];
                if (ij == ia || ij == ib || ij == ic) continue;
                const P2& p = poly[ij];
                // Ignorar vértices coincidentes de puentes
                if ((std::fabs(p.x - a.x) < 1e-5f && std::fabs(p.y - a.y) < 1e-5f) ||
                    (std::fabs(p.x - b.x) < 1e-5f && std::fabs(p.y - b.y) < 1e-5f) ||
                    (std::fabs(p.x - c.x) < 1e-5f && std::fabs(p.y - c.y) < 1e-5f))
                    continue;
                if (pointInTri(p, a, b, c)) {
                    containsOther = true;
                    break;
                }
            }
            if (containsOther) continue;

            outIdx.push_back(ia);
            outIdx.push_back(ib);
            outIdx.push_back(ic);
            idx.erase(idx.begin() + ptrdiff_t(i));
            clipped = true;
            break;
        }
        if (!clipped) {
            // Fallback seguro para polígonos degenerados: abanico del resto
            for (size_t i = 1; i + 1 < idx.size(); ++i) {
                outIdx.push_back(idx[0]);
                outIdx.push_back(idx[i]);
                outIdx.push_back(idx[i + 1]);
            }
            return;
        }
    }
    if (idx.size() == 3) {
        outIdx.push_back(idx[0]);
        outIdx.push_back(idx[1]);
        outIdx.push_back(idx[2]);
    }
}

// Extrae un QPainterPath del contorno opaco de una imagen (para Logos/Gráficos PNG → 3D).
// Usa unión de rectángulos horizontales (run-length) sobre una rejilla limpia: 100% robusto,
// soporta múltiples islas, texto en PNG y agujeros sin artefactos.
QPainterPath alphaMaskToPath(const QImage& img) {
    QPainterPath path;
    if (img.isNull()) return path;
    const int maxDim = 96;
    QImage scaled = img.convertToFormat(QImage::Format_RGBA8888);
    if (scaled.width() > maxDim || scaled.height() > maxDim) {
        scaled = scaled.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    const int W = scaled.width();
    const int H = scaled.height();
    // Si la imagen no tiene transparencia (foto rectangular), extruir su rectángulo completo
    bool hasAlphaHole = false;
    for (int y = 0; y < H && !hasAlphaHole; ++y) {
        const uint8_t* row = scaled.constScanLine(y);
        for (int x = 0; x < W; ++x) {
            if (row[x * 4 + 3] < 120) { hasAlphaHole = true; break; }
        }
    }
    if (!hasAlphaHole) {
        path.addRoundedRect(QRectF(0, 0, W, H), W * 0.04, H * 0.04);
        return path;
    }

    // Construir unión de corridas horizontales de píxeles opacos (QPainterPath::simplified() fusiona el contorno exacto!)
    QPainterPath acc;
    for (int y = 0; y < H; ++y) {
        const uint8_t* row = scaled.constScanLine(y);
        int x = 0;
        while (x < W) {
            while (x < W && row[x * 4 + 3] < 120) ++x;
            if (x >= W) break;
            const int x0 = x;
            while (x < W && row[x * 4 + 3] >= 120) ++x;
            acc.addRect(QRectF(x0, y, x - x0, 1.02));
        }
    }
    return acc.simplified();
}

} // namespace

std::shared_ptr<PreparedModel3D> extrudePainterPathToModel3D(
    const QPainterPath& path,
    float depth,
    const QColor& frontColor,
    const QColor& sideColor,
    const QString& displayName,
    const QImage& frontTexture)
{
    auto prep = std::make_shared<PreparedModel3D>();
    prep->displayName = displayName;

    const QRectF bounds = path.boundingRect();
    if (bounds.width() < 1e-4 || bounds.height() < 1e-4) return nullptr;

    const float scaleBase = float(std::max(bounds.width(), bounds.height()));
    const float minDist = std::max(0.25f, scaleBase * 0.0015f);
    const float halfD = std::clamp(depth, 0.02f, 2.0f) * scaleBase * 0.35f;

    // Convertir a polígonos cerrados
    const QList<QPolygonF> polys = path.toSubpathPolygons();
    std::vector<Ring> rings;
    rings.reserve(size_t(polys.size()));
    for (const QPolygonF& qp : polys) {
        Ring r = cleanRing(qp, minDist);
        if (r.size() >= 3 && std::fabs(signedArea(r)) > minDist * minDist)
            rings.push_back(std::move(r));
    }
    if (rings.empty()) return nullptr;

    // Clasificar exteriores vs huecos por profundidad de anidamiento
    const size_t rc = rings.size();
    std::vector<int> depthNest(rc, 0);
    std::vector<int> parentIdx(rc, -1);
    std::vector<float> absAreas(rc, 0.f);
    for (size_t i = 0; i < rc; ++i) absAreas[i] = std::fabs(signedArea(rings[i]));

    for (size_t i = 0; i < rc; ++i) {
        float smallestParentArea = std::numeric_limits<float>::infinity();
        for (size_t j = 0; j < rc; ++j) {
            if (i == j || absAreas[j] <= absAreas[i]) continue;
            if (pointInRing(rings[i][0], rings[j])) {
                depthNest[i]++;
                if (absAreas[j] < smallestParentArea) {
                    smallestParentArea = absAreas[j];
                    parentIdx[i] = int(j);
                }
            }
        }
    }

    // Asegurar orientación: exteriores = CCW (área > 0), huecos = CW (área < 0)
    for (size_t i = 0; i < rc; ++i) {
        const bool isHole = (depthNest[i] % 2) == 1;
        const float a = signedArea(rings[i]);
        if ((!isHole && a < 0.f) || (isHole && a > 0.f))
            std::reverse(rings[i].begin(), rings[i].end());
    }

    // Materiales: 0 = Frente/Espalda, 1 = Canto lateral
    dcore::MeshMaterial matFront;
    matFront.name = "front";
    matFront.baseColor[0] = float(frontColor.redF());
    matFront.baseColor[1] = float(frontColor.greenF());
    matFront.baseColor[2] = float(frontColor.blueF());
    matFront.baseColor[3] = 1.f;
    matFront.metallic = 0.25f;
    matFront.roughness = 0.32f;

    dcore::MeshMaterial matSide;
    matSide.name = "side";
    matSide.baseColor[0] = float(sideColor.redF());
    matSide.baseColor[1] = float(sideColor.greenF());
    matSide.baseColor[2] = float(sideColor.blueF());
    matSide.baseColor[3] = 1.f;
    matSide.metallic = 0.45f;
    matSide.roughness = 0.28f;

    prep->mesh.materials = {matFront, matSide};
    prep->textures.resize(2);
    if (!frontTexture.isNull()) {
        prep->textures[0] = frontTexture.convertToFormat(QImage::Format_RGBA8888);
    }

    auto uvOf = [&](const P2& p) -> std::pair<float, float> {
        const float u = float((p.x - bounds.left()) / std::max(1e-5, bounds.width()));
        const float v = float((-p.y - bounds.top()) / std::max(1e-5, bounds.height()));
        return {std::clamp(u, 0.f, 1.f), std::clamp(v, 0.f, 1.f)};
    };

    auto& verts = prep->mesh.vertices;
    auto& indices = prep->mesh.indices;

    // 1. Paredes laterales extruidas para TODOS los anillos (submesh material 1)
    const uint32_t sideFirst = uint32_t(indices.size());
    for (size_t i = 0; i < rc; ++i) {
        const Ring& r = rings[i];
        const size_t n = r.size();
        for (size_t e = 0; e < n; ++e) {
            const P2& a = r[e];
            const P2& b = r[(e + 1) % n];
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-6f) continue;
            const float nx = dy / len;
            const float ny = -dx / len;
            const uint32_t base = uint32_t(verts.size());
            verts.push_back({a.x, a.y, +halfD, nx, ny, 0.f, 0.f, 0.f});
            verts.push_back({b.x, b.y, +halfD, nx, ny, 0.f, 1.f, 0.f});
            verts.push_back({b.x, b.y, -halfD, nx, ny, 0.f, 1.f, 1.f});
            verts.push_back({a.x, a.y, -halfD, nx, ny, 0.f, 0.f, 1.f});

            indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 1);
            indices.push_back(base + 0); indices.push_back(base + 3); indices.push_back(base + 2);
        }
    }
    const uint32_t sideCount = uint32_t(indices.size()) - sideFirst;
    if (sideCount > 0) prep->mesh.submeshes.push_back({sideFirst, sideCount, 1});

    // 2. Tapas frontal (+halfD) y trasera (-halfD) (submesh material 0)
    const uint32_t capFirst = uint32_t(indices.size());
    for (size_t i = 0; i < rc; ++i) {
        if ((depthNest[i] % 2) != 0) continue; // solo exteriores
        Ring poly = rings[i];
        std::vector<size_t> holes;
        for (size_t j = 0; j < rc; ++j)
            if (parentIdx[j] == int(i) && (depthNest[j] % 2) == 1) holes.push_back(j);
        std::sort(holes.begin(), holes.end(), [&](size_t a, size_t b) {
            float maxA = -1e30f, maxB = -1e30f;
            for (const auto& p : rings[a]) maxA = std::max(maxA, p.x);
            for (const auto& p : rings[b]) maxB = std::max(maxB, p.x);
            return maxA > maxB;
        });
        for (size_t hIdx : holes) bridgeHole(poly, rings[hIdx]);

        std::vector<uint32_t> localTris;
        triangulateCCW(poly, localTris);
        if (localTris.empty()) continue;

        // Tapa frontal (z = +halfD, normal +Z)
        const uint32_t fBase = uint32_t(verts.size());
        for (const P2& p : poly) {
            auto [u, v] = uvOf(p);
            verts.push_back({p.x, p.y, +halfD, 0.f, 0.f, 1.f, u, v});
        }
        for (size_t t = 0; t + 2 < localTris.size(); t += 3) {
            indices.push_back(fBase + localTris[t]);
            indices.push_back(fBase + localTris[t + 1]);
            indices.push_back(fBase + localTris[t + 2]);
        }

        // Tapa trasera (z = -halfD, normal -Z, winding invertido)
        const uint32_t bBase = uint32_t(verts.size());
        for (const P2& p : poly) {
            auto [u, v] = uvOf(p);
            verts.push_back({p.x, p.y, -halfD, 0.f, 0.f, -1.f, u, v});
        }
        for (size_t t = 0; t + 2 < localTris.size(); t += 3) {
            indices.push_back(bBase + localTris[t]);
            indices.push_back(bBase + localTris[t + 2]);
            indices.push_back(bBase + localTris[t + 1]);
        }
    }
    const uint32_t capCount = uint32_t(indices.size()) - capFirst;
    if (capCount > 0) prep->mesh.submeshes.push_back({capFirst, capCount, 0});

    if (prep->mesh.empty()) return nullptr;
    dcore::normalizeMesh3D(prep->mesh);
    return prep;
}

std::shared_ptr<PreparedModel3D> loadExtrudedModel3D(const QString& source, QString* error) {
    auto parseJson = [&](const QString& prefix) -> QJsonObject {
        const QByteArray raw = source.mid(prefix.size()).toUtf8();
        return QJsonDocument::fromJson(raw).object();
    };

    if (source.startsWith(QLatin1String("text3d:"))) {
        const QJsonObject o = parseJson(QStringLiteral("text3d:"));
        const QString txt = o.value(QStringLiteral("text")).toString(QStringLiteral("DEATHCORE"));
        const QString fontName = o.value(QStringLiteral("font")).toString(QStringLiteral("Manrope"));
        const float depth = float(o.value(QStringLiteral("depth")).toDouble(0.28));
        const QColor front(o.value(QStringLiteral("frontColor")).toString(QStringLiteral("#f5f7fb")));
        const QColor side(o.value(QStringLiteral("sideColor")).toString(QStringLiteral("#8b5cf6")));

        QFont font(fontName);
        font.setPixelSize(160);
        font.setBold(o.value(QStringLiteral("bold")).toBool(true));

        QPainterPath path;
        const QStringList lines = txt.split(QLatin1Char('\n'));
        double y = 0.0;
        for (const QString& line : lines) {
            QPainterPath lp;
            lp.addText(0, 0, font, line);
            const QRectF lb = lp.boundingRect();
            lp.translate(-lb.center().x(), y);
            path.addPath(lp);
            y += 185.0;
        }
        auto res = extrudePainterPathToModel3D(path, depth, front, side,
                                               QObject::tr("Texto 3D: %1").arg(txt.left(18)));
        if (!res && error) *error = QObject::tr("No se pudo extruir el texto 3D.");
        return res;
    }

    if (source.startsWith(QLatin1String("shape3d:"))) {
        const QJsonObject o = parseJson(QStringLiteral("shape3d:"));
        const QVariantMap shapeMap = o.value(QStringLiteral("shape")).toObject().toVariantMap();
        const ShapeStyle ss = ShapeStyle::fromMap(shapeMap);
        const float depth = float(o.value(QStringLiteral("depth")).toDouble(0.28));
        const QColor front(o.value(QStringLiteral("frontColor")).toString(ss.fillColor.name()));
        const QColor side(o.value(QStringLiteral("sideColor")).toString(front.darker(145).name()));

        QPainterPath path = shapeOutline(ss, 1000, 1000);
        auto res = extrudePainterPathToModel3D(path, depth, front, side, QObject::tr("Figura 3D"));
        if (!res && error) *error = QObject::tr("No se pudo extruir la forma 3D.");
        return res;
    }

    if (source.startsWith(QLatin1String("image3d:"))) {
        const QJsonObject o = parseJson(QStringLiteral("image3d:"));
        const QString imgPath = o.value(QStringLiteral("path")).toString();
        const float depth = float(o.value(QStringLiteral("depth")).toDouble(0.22));
        const QColor side(o.value(QStringLiteral("sideColor")).toString(QStringLiteral("#3b4256")));

        QImage img(imgPath);
        if (img.isNull()) {
            if (error) *error = QObject::tr("No se pudo cargar la imagen para extruir a 3D.");
            return nullptr;
        }
        QPainterPath path = alphaMaskToPath(img);
        auto res = extrudePainterPathToModel3D(path, depth, Qt::white, side,
                                               QObject::tr("3D: %1").arg(QFileInfo(imgPath).fileName()),
                                               img);
        if (!res && error) *error = QObject::tr("No se pudo generar el volumen 3D de la imagen.");
        return res;
    }

    return nullptr;
}

} // namespace dcore::studio
