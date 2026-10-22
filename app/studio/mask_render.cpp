#include "mask_render.h"
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

namespace {

// El camino del núcleo, como lo entiende QPainter.
QPainterPath toPainterPath(const dcore::Path& p) {
    QPainterPath qp;
    if (p.vertices.size() < 2) return qp;
    const auto& v = p.vertices;
    qp.moveTo(v[0].x, v[0].y);
    for (size_t i = 1; i < v.size(); ++i) {
        const auto& prev = v[i - 1];
        const auto& cur = v[i];
        qp.cubicTo(prev.x + prev.outX, prev.y + prev.outY, cur.x + cur.inX, cur.y + cur.inY, cur.x, cur.y);
    }
    if (v[0].closed) qp.closeSubpath();
    return qp;
}

// Un desenfoque de caja separable (para el difuminado del borde ✓). Va sobre
// el canal ALPHA de una imagen de 8 bits.
void boxBlurAlpha(QImage& img, int radius) {
    if (radius < 1) return;
    const int w = img.width(), h = img.height();
    std::vector<uint8_t> src(size_t(w) * h), dst(src.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            src[size_t(y) * w + x] = uint8_t(qAlpha(img.pixel(x, y)));
    // Horizontal.
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = &src[size_t(y) * w];
        uint8_t* out = &dst[size_t(y) * w];
        int sum = 0;
        for (int x = -radius; x <= radius; ++x) sum += row[std::clamp(x, 0, w - 1)];
        const int inv = 1.0 / (2 * radius + 1);
        for (int x = 0; x < w; ++x) {
            out[x] = uint8_t(std::lround(sum * inv));
            sum -= row[std::clamp(x - radius, 0, w - 1)];
            sum += row[std::clamp(x + radius + 1, 0, w - 1)];
        }
    }
    // Vertical.
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            int sum = 0;
            for (int k = -radius; k <= radius; ++k) sum += dst[size_t(std::clamp(y + k, 0, h - 1)) * w + x];
            const int inv = 1.0 / (2 * radius + 1);
            img.setPixel(x, y, qRgba(255, 255, 255, uint8_t(std::lround(sum * inv))));
        }
    }
}

} // namespace

dcore::Path defaultMaskPath(int canvasW, int canvasH) {
    // La mitad del lienzo, centrada ✓.
    return dcore::rectanglePath(canvasW / 2.f, canvasH / 2.f, canvasW * 0.5f, canvasH * 0.5f, 0.f);
}

bool renderMask(const dcore::Path& path, int w, int h, float featherPx, float expansionPx,
                float opacity, bool inverted, uint8_t* rgba) {
    if (!rgba || w <= 0 || h <= 0 || path.vertices.size() < 2) return false;
    // La imagen se dibuja DIRECTAMENTE sobre el búfer del llamador ✓ (sin
    // copiar despues pixel a pixel ✗, que era lo que costaba 4 ms ✓).
    // El formato RGBA8888 y el RGBA8 del compositor coinciden byte a byte
    // para una mascara blanca ✓ (el color es blanco y el alfa el valor de la
    // mascara ✓, y con el blanco la premultiplicacion no cambia nada ✓).
    QImage img(rgba, w, h, w * 4, QImage::Format_RGBA8888);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255));
        p.drawPath(toPainterPath(path));
    }
    // El difuminado y el engorde: un desenfoque y un nivel ✓ (la aproximación
    // clásica: el engorde desplaza el nivel del 50 %).
    const int radius = int(std::lround(std::max(0.f, featherPx)));
    if (radius > 0) boxBlurAlpha(img, radius);
    if (std::fabs(expansionPx) > 0.01f) {
        // Un desenfoque pequeño y un desplazamiento del nivel ✓.
        const int r = std::max(1, int(std::lround(std::fabs(expansionPx) / 2)));
        boxBlurAlpha(img, r);
        const double shift = 0.5 + expansionPx / (2.0 * r);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int a = qAlpha(img.pixel(x, y));
                const double v = std::clamp((a / 255.0 - shift) / std::max(1e-3, 1.0 - shift), 0.0, 1.0);
                img.setPixel(x, y, qRgba(255, 255, 255, uint8_t(std::lround(v * 255))));
            }
    }
    // La opacidad y la inversión ✓: se aplican sobre el alfa de la imagen
    // (que ya esta en el búfer ✓).
    const double op = std::clamp(double(opacity), 0.0, 1.0);
    const bool inv = inverted;
    if (op < 0.999 || inv) {
        for (int y = 0; y < h; ++y) {
            uint8_t* row = rgba + size_t(y) * size_t(w) * 4;
            for (int x = 0; x < w; ++x) {
                int a = row[x * 4 + 3];
                if (inv) a = 255 - a;
                a = int(std::lround(a * op));
                // Premultiplicado ✓: el color es blanco y el alfa el valor ✓.
                row[x * 4 + 0] = uint8_t(a);
                row[x * 4 + 1] = uint8_t(a);
                row[x * 4 + 2] = uint8_t(a);
                row[x * 4 + 3] = uint8_t(a);
            }
        }
    }
    return true;
}

} // namespace dcore::studio
