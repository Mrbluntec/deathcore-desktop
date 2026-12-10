#include "color_tools.h"
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QPainter>
#include <QRegularExpression>
#include <QTextStream>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

namespace {
constexpr double kPi = 3.14159265358979323846;
// Densidad → brillo (curva log: lo poco también se ve).
inline int glow(uint32_t n, double norm) { return int(std::min(255.0, std::log1p(double(n)) * norm)); }
}

Scopes computeScopes(const QImage& in) {
    Scopes s;
    if (in.isNull()) return s;
    const QImage f = in.format() == QImage::Format_RGBA8888_Premultiplied || in.format() == QImage::Format_RGBA8888 ? in
                     : in.convertToFormat(QImage::Format_RGBA8888);
    const int W = f.width(), H = f.height();
    const int step = std::max(1, std::min(W, H) / 360);          // ~360 muestras por lado
    constexpr int WW = 256, WH = 128, VS = 160;
    std::vector<uint32_t> wave(WW * WH), par(3 * WW * WH), vec(VS * VS);
    std::vector<uint32_t> hist(3 * 256), histY(256);
    double sumY = 0, sumSat = 0, sumCb = 0, sumCr = 0;
    uint64_t n = 0, lo = 0, hi = 0;
    for (int y = 0; y < H; y += step) {
        const uchar* row = f.constScanLine(y);
        for (int x = 0; x < W; x += step) {
            const uchar* p = row + x * 4;
            const int a = p[3];
            if (a < 8) continue;
            const double r = std::min(1.0, p[0] / double(a)), g = std::min(1.0, p[1] / double(a)), b = std::min(1.0, p[2] / double(a));
            const double Y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            const double cb = (b - Y) / 1.8556, cr = (r - Y) / 1.5748;   // Rec.709, ±0.5
            const int col = x * WW / W;
            ++wave[size_t((WH - 1 - std::clamp(int(Y * (WH - 1) + 0.5), 0, WH - 1)) * WW + col)];
            const double ch[3] = {r, g, b};
            for (int k = 0; k < 3; ++k) {
                const int rr = WH - 1 - std::clamp(int(ch[k] * (WH - 1) + 0.5), 0, WH - 1);
                ++par[size_t(k) * WW * WH + size_t(rr) * WW + size_t(col)];
                ++hist[size_t(k) * 256 + size_t(std::clamp(int(ch[k] * 255 + 0.5), 0, 255))];
            }
            ++histY[size_t(std::clamp(int(Y * 255 + 0.5), 0, 255))];
            const int vx = std::clamp(int((cb * 2 * 0.9 + 1) * 0.5 * (VS - 1) + 0.5), 0, VS - 1);
            const int vy = std::clamp(int((1 - (cr * 2 * 0.9 + 1) * 0.5) * (VS - 1) + 0.5), 0, VS - 1);
            ++vec[size_t(vy * VS + vx)];
            sumY += Y; sumCb += cb; sumCr += cr;
            sumSat += std::sqrt(cb * cb + cr * cr) * 2;
            if (Y <= 0.02) ++lo;
            if (Y >= 0.98) ++hi;
            ++n;
        }
    }
    if (n == 0) return s;
    const double norm = 255.0 / std::log1p(double(n) / WW * 0.25 + 1);
    // forma de onda
    s.waveform = QImage(WW, WH, QImage::Format_RGBA8888);
    s.waveform.fill(QColor(12, 13, 16));
    for (int y = 0; y < WH; ++y) for (int x = 0; x < WW; ++x)
        if (const uint32_t c = wave[size_t(y * WW + x)]) { const int v = glow(c, norm); s.waveform.setPixel(x, y, qRgb(v * 3 / 4, std::min(255, v + 30), v * 3 / 4)); }
    // desfile RGB
    s.parade = QImage(WW * 3 + 8, WH, QImage::Format_RGBA8888);
    s.parade.fill(QColor(12, 13, 16));
    for (int k = 0; k < 3; ++k)
        for (int y = 0; y < WH; ++y) for (int x = 0; x < WW; ++x)
            if (const uint32_t c = par[size_t(k) * WW * WH + size_t(y) * WW + size_t(x)]) {
                const int v = glow(c, norm);
                s.parade.setPixel(k * (WW + 4) + x, y, k == 0 ? qRgb(std::min(255, v + 40), v / 4, v / 4) : k == 1 ? qRgb(v / 4, std::min(255, v + 40), v / 4) : qRgb(v / 3, v / 2, std::min(255, v + 60)));
            }
    // vectorscopio, con dianas de los colores primarios y la línea de piel
    s.vectorscope = QImage(VS, VS, QImage::Format_RGBA8888);
    s.vectorscope.fill(QColor(12, 13, 16));
    const double vnorm = 255.0 / std::log1p(double(n) / (VS * 4.0) + 1);
    for (int y = 0; y < VS; ++y) for (int x = 0; x < VS; ++x)
        if (const uint32_t c = vec[size_t(y * VS + x)]) { const int v = glow(c, vnorm); s.vectorscope.setPixel(x, y, qRgb(std::min(255, v + 20), std::min(255, v + 20), std::min(255, v + 20))); }
    {
        QPainter pt(&s.vectorscope);
        pt.setRenderHint(QPainter::Antialiasing);
        const QPointF c0(VS / 2.0, VS / 2.0);
        pt.setPen(QPen(QColor(255, 255, 255, 40), 1));
        pt.drawEllipse(c0, VS * 0.45, VS * 0.45);
        pt.drawLine(QPointF(c0.x(), 4), QPointF(c0.x(), VS - 4));
        pt.drawLine(QPointF(4, c0.y()), QPointF(VS - 4, c0.y()));
        // línea de tono de piel (~123° en el vectorscopio clásico, hacia rojo-amarillo)
        pt.setPen(QPen(QColor(255, 190, 140, 110), 1, Qt::DashLine));
        const double sk = 123.0 * kPi / 180.0;
        pt.drawLine(c0, c0 + QPointF(std::cos(sk) * -VS * 0.45, -std::sin(sk) * VS * 0.45));
        auto target = [&](double r, double g, double b, QColor col) {
            const double Y = 0.2126 * r + 0.7152 * g + 0.0722 * b, cb = (b - Y) / 1.8556, cr = (r - Y) / 1.5748;
            const QPointF p((cb * 2 * 0.9 + 1) * 0.5 * (VS - 1), (1 - (cr * 2 * 0.9 + 1) * 0.5) * (VS - 1));
            pt.setPen(QPen(col, 1)); pt.setBrush(Qt::NoBrush); pt.drawRect(QRectF(p.x() - 3, p.y() - 3, 6, 6));
        };
        target(0.75, 0, 0, QColor(255, 80, 80)); target(0, 0.75, 0, QColor(80, 255, 80)); target(0, 0, 0.75, QColor(90, 120, 255));
        target(0.75, 0.75, 0, QColor(255, 230, 80)); target(0, 0.75, 0.75, QColor(80, 230, 255)); target(0.75, 0, 0.75, QColor(255, 90, 255));
    }
    // histograma RGB superpuesto
    constexpr int HH = 100;
    s.histogram = QImage(256, HH, QImage::Format_RGBA8888);
    s.histogram.fill(QColor(12, 13, 16));
    uint32_t mx = 1;
    for (int i = 1; i < 255; ++i) for (int k = 0; k < 3; ++k) mx = std::max(mx, hist[size_t(k) * 256 + size_t(i)]);
    for (int x = 0; x < 256; ++x) {
        int hk[3];
        for (int k = 0; k < 3; ++k) hk[k] = std::min(HH, int(double(hist[size_t(k) * 256 + size_t(x)]) / mx * (HH - 2)));
        for (int y = 0; y < HH; ++y) {
            const int h = HH - y;
            const int r = h <= hk[0] ? 200 : 0, g = h <= hk[1] ? 200 : 0, b = h <= hk[2] ? 220 : 0;
            if (r || g || b) s.histogram.setPixel(x, y, qRgb(std::max(r, 30), std::max(g, 30), std::max(b, 30)));
        }
    }
    // cifras
    auto pct = [&](double q) { uint64_t acc = 0; const uint64_t target = uint64_t(q * double(n)); for (int i = 0; i < 256; ++i) { acc += histY[size_t(i)]; if (acc >= target) return i / 255.0; } return 1.0; };
    // percentil q (0..1) del canal k (0 = R, 1 = G, 2 = B): la huella que usa Color Match
    auto chPct = [&](int k, double q) {
        const uint64_t target = uint64_t(q * double(n));
        uint64_t acc = 0;
        for (int i = 0; i < 256; ++i) { acc += hist[size_t(k) * 256 + size_t(i)]; if (acc >= target) return std::round(i / 255.0 * 1000) / 1000; }
        return 1.0;
    };
    const double cb = sumCb / n, cr = sumCr / n;
    QString cast = QObject::tr("neutra");
    const double castAmt = std::sqrt(cb * cb + cr * cr);
    if (castAmt > 0.012) {
        const double ang = std::atan2(cr, cb) * 180 / kPi;   // 0 = azul, 90 = rojo, 180 = amarillo, -90 = cian/verde
        cast = ang > 135 || ang < -150 ? QObject::tr("amarilla/verde") : ang > 60 ? QObject::tr("roja/naranja") : ang > 15 ? QObject::tr("magenta")
             : ang > -40 ? QObject::tr("azul") : ang > -110 ? QObject::tr("cian") : QObject::tr("verde");
    }
    s.stats = QVariantMap{
        {"black_point", std::round(pct(0.005) * 1000) / 1000}, {"white_point", std::round(pct(0.995) * 1000) / 1000},
        {"mean_luma", std::round(sumY / n * 1000) / 1000}, {"clipped_blacks_pct", std::round(double(lo) / n * 1000) / 10},
        {"clipped_whites_pct", std::round(double(hi) / n * 1000) / 10}, {"mean_saturation", std::round(sumSat / n * 1000) / 1000},
        {"color_cast", cast}, {"cast_strength", std::round(castAmt * 1000) / 1000},
        {"cast_cb", std::round(cb * 1000) / 1000}, {"cast_cr", std::round(cr * 1000) / 1000}};
    // niveles por canal (sombras p5, medios p50, luces p95): r_p05, r_p50, r_p95, g_…, b_…
    static const char* const kCh[3] = {"r", "g", "b"};
    for (int k = 0; k < 3; ++k) {
        s.stats.insert(QStringLiteral("%1_p05").arg(QLatin1String(kCh[k])), chPct(k, 0.05));
        s.stats.insert(QStringLiteral("%1_p50").arg(QLatin1String(kCh[k])), chPct(k, 0.50));
        s.stats.insert(QStringLiteral("%1_p95").arg(QLatin1String(kCh[k])), chPct(k, 0.95));
    }
    return s;
}

bool loadLut(const QString& path, std::vector<uint8_t>& hald, QString* error) {
    constexpr int G = 8, L = 64, S = G * L;   // tira 512×512, 64 niveles
    hald.assign(size_t(S) * S * 4, 255);
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext != QLatin1String("cube")) {
        QImage img(path);
        if (img.isNull()) { if (error) *error = QObject::tr("no se pudo leer la imagen"); return false; }
        if (img.width() != S || img.height() != S) { if (error) *error = QObject::tr("la imagen LUT debe ser una tira Hald de 512×512 (o use un .cube)"); return false; }
        img = img.convertToFormat(QImage::Format_RGBA8888);
        for (int y = 0; y < S; ++y) std::copy_n(img.constScanLine(y), S * 4, hald.data() + size_t(y) * S * 4);
        return true;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) { if (error) *error = QObject::tr("no se pudo abrir el archivo"); return false; }
    QTextStream ts(&f);
    int N = 0;
    float dmin[3] = {0, 0, 0}, dmax[3] = {1, 1, 1};
    std::vector<float> data;
    while (!ts.atEnd()) {
        const QString line = ts.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        const QStringList t = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (t[0] == QLatin1String("LUT_3D_SIZE")) { N = t.value(1).toInt(); data.reserve(size_t(N) * N * N * 3); continue; }
        if (t[0] == QLatin1String("LUT_1D_SIZE")) { if (error) *error = QObject::tr("las LUT 1D no se admiten; use una 3D"); return false; }
        if (t[0] == QLatin1String("DOMAIN_MIN") && t.size() >= 4) { for (int k = 0; k < 3; ++k) dmin[k] = t[k + 1].toFloat(); continue; }
        if (t[0] == QLatin1String("DOMAIN_MAX") && t.size() >= 4) { for (int k = 0; k < 3; ++k) dmax[k] = t[k + 1].toFloat(); continue; }
        if (t[0] == QLatin1String("TITLE") || t[0].at(0).isLetter()) continue;
        if (t.size() >= 3) for (int k = 0; k < 3; ++k) data.push_back(t[k].toFloat());
    }
    if (N < 2 || data.size() < size_t(N) * N * N * 3) { if (error) *error = QObject::tr("archivo .cube incompleto o sin LUT_3D_SIZE"); return false; }
    // muestreo trilineal del cubo (rojo varía más rápido) en 64 niveles
    auto at = [&](int r, int g, int b, int k) { return data[(size_t(b) * N * N + size_t(g) * N + size_t(r)) * 3 + size_t(k)]; };
    for (int ib = 0; ib < L; ++ib)
        for (int ig = 0; ig < L; ++ig)
            for (int ir = 0; ir < L; ++ir) {
                const float in[3] = {ir / float(L - 1), ig / float(L - 1), ib / float(L - 1)};
                float pos[3]; int i0[3], i1[3]; float fr[3];
                for (int k = 0; k < 3; ++k) {
                    pos[k] = std::clamp((in[k] - dmin[k]) / std::max(1e-6f, dmax[k] - dmin[k]), 0.f, 1.f) * float(N - 1);
                    i0[k] = int(std::floor(pos[k])); i1[k] = std::min(N - 1, i0[k] + 1); fr[k] = pos[k] - float(i0[k]);
                }
                uchar* px = hald.data() + (size_t((ib / G) * L + ig) * S + size_t((ib % G) * L + ir)) * 4;
                for (int k = 0; k < 3; ++k) {
                    const float c00 = at(i0[0], i0[1], i0[2], k) * (1 - fr[0]) + at(i1[0], i0[1], i0[2], k) * fr[0];
                    const float c10 = at(i0[0], i1[1], i0[2], k) * (1 - fr[0]) + at(i1[0], i1[1], i0[2], k) * fr[0];
                    const float c01 = at(i0[0], i0[1], i1[2], k) * (1 - fr[0]) + at(i1[0], i0[1], i1[2], k) * fr[0];
                    const float c11 = at(i0[0], i1[1], i1[2], k) * (1 - fr[0]) + at(i1[0], i1[1], i1[2], k) * fr[0];
                    const float v = (c00 * (1 - fr[1]) + c10 * fr[1]) * (1 - fr[2]) + (c01 * (1 - fr[1]) + c11 * fr[1]) * fr[2];
                    px[k] = uchar(std::clamp(int(v * 255.f + 0.5f), 0, 255));
                }
                px[3] = 255;
            }
    return true;
}

} // namespace dcore::studio
