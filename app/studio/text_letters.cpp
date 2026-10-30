// ESCRITORIO · Estudio: títulos animados POR LETRA (o palabra, o línea).
// Mismo dibujo que renderText (fuente, contorno, sombra, caja, ajuste al 90 %
// del ancho), pero cada grupo lleva su propia pose en el instante t. Lo pinta
// el motor en cada fotograma como fuente generada (DesktopRenderer::setGenerator).
#include "text_render.h"
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

QVariantMap LetterAnim::toMap() const {
    QVariantMap m{{"in", in}, {"out", out}, {"by", by}, {"loop", loop}, {"stagger", stagger}, {"dur", dur},
                       {"outDur", outDur}, {"loopAmt", loopAmt}, {"rangeStart", rangeStart}, {"rangeEnd", rangeEnd},
                       {"clipDur", clipDur}};
    if (!series.isEmpty()) m["series"] = series;
    return m;
}

LetterAnim LetterAnim::fromMap(const QVariantMap& m, const LetterAnim& b) {
    LetterAnim a = b;
    auto str = [&](const char* k, QString& v) { if (m.contains(k)) v = m.value(k).toString(); };
    auto num = [&](const char* k, double& v, double lo, double hi) { if (m.contains(k)) v = std::clamp(m.value(k).toDouble(), lo, hi); };
    str("in", a.in); str("out", a.out); str("by", a.by); str("loop", a.loop);
    num("stagger", a.stagger, 0.0, 2.0); num("dur", a.dur, 0.02, 5.0); num("outDur", a.outDur, 0.02, 5.0);
    num("loopAmt", a.loopAmt, 0.0, 3.0); num("clipDur", a.clipDur, 0.05, 36000.0);
    num("rangeStart", a.rangeStart, 0.0, 1.0); num("rangeEnd", a.rangeEnd, 0.0, 1.0);
    if (m.contains("series")) {
        a.series.clear();
        for (const QVariant& v : m.value("series").toList()) {
            if (a.series.size() >= 8) break;
            if (v.canConvert<QVariantMap>()) a.series << v.toMap();
        }
    }
    return a;
}

namespace {

constexpr double kPi = 3.14159265358979323846;
double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
double easeOut(double f) { const double g = 1 - f; return 1 - g * g * g; }
double easeIn(double f) { return f * f * f; }
double easeBack(double f) { const double c1 = 1.70158, c3 = c1 + 1, g = f - 1; return 1 + c3 * g * g * g + c1 * g * g; }
double easeBounce(double f) {
    const double n1 = 7.5625, d1 = 2.75;
    if (f < 1 / d1) return n1 * f * f;
    if (f < 2 / d1) { f -= 1.5 / d1; return n1 * f * f + 0.75; }
    if (f < 2.5 / d1) { f -= 2.25 / d1; return n1 * f * f + 0.9375; }
    f -= 2.625 / d1; return n1 * f * f + 0.984375;
}
double hash01(uint32_t a, uint32_t b) {
    uint64_t x = uint64_t(a) * 0x9E3779B97F4A7C15ull ^ (uint64_t(b) * 0xBF58476D1CE4E5B9ull);
    x ^= x >> 31; x *= 0x94D049BB133111EBull; x ^= x >> 29;
    return double(x >> 11) / double(1ull << 53);
}

// Pose de un grupo respecto a su sitio. em = tamaño de letra en px.
struct Pose { double dx = 0, dy = 0, s = 1, sx = 1, rot = 0, o = 1; bool scramble = false; };

// p: 0 = aún fuera, 1 = en su sitio. spreadDx = cuánto se aleja del centro en "spread".
Pose poseFor(const QString& id, double p, double em, double spreadDx) {
    Pose q;
    if (id == QLatin1String("none") || p >= 1) return q;
    const double e = easeOut(p);
    if (id == QLatin1String("fade")) q.o = p;
    else if (id == QLatin1String("rise")) { q.dy = 0.7 * em * (1 - e); q.o = clamp01(p * 1.6); }
    else if (id == QLatin1String("cascade")) { q.dy = -0.8 * em * (1 - easeBack(p)); q.o = clamp01(p * 2.5); }
    else if (id == QLatin1String("pop")) { q.s = std::max(0.0, easeBack(p)); q.o = clamp01(p * 3); }
    else if (id == QLatin1String("drop")) { q.dy = -1.4 * em * (1 - easeBounce(p)); q.o = clamp01(p * 4); }
    else if (id == QLatin1String("flip")) { q.sx = std::max(0.0, easeBack(p)); q.o = clamp01(p * 3); }
    else if (id == QLatin1String("spin")) { q.rot = -120 * (1 - e); q.s = 0.4 + 0.6 * e; q.o = clamp01(p * 2); }
    else if (id == QLatin1String("spread")) { q.dx = spreadDx * (1 - e); q.o = p; }
    else if (id == QLatin1String("scramble")) { q.scramble = p > 0 && p < 1; q.o = p > 0 ? 1 : 0; }
    else if (id == QLatin1String("typewriter")) q.o = p > 0 ? 1 : 0;
    else q.o = p;                                               // desconocido: fundido
    return q;
}

struct Glyph {
    QString ch;
    double x = 0, baseline = 0, w = 0;   // posición sin animar (px)
    int group = 0;                       // el grupo de la animación por letra
    int word = 0;                        // su palabra (para «palabra a palabra» ✓)
};

// La pose de la animación del SUBTÍTULO: el bloque entero entra y sale con
// una pose (desplazamiento, escala, giro y opacidad ✓). Los preajustes
// "typewriter" y "words" son por grupo (cada letra o cada palabra aparece
// por su cuenta ✓) y el "wipe" va por columna (el texto se revela de
// izquierda a derecha ✓).
struct SubPose {
    double dx = 0, dy = 0, s = 1, rot = 0, o = 1;
    bool perGroup = false, byWord = false, wipe = false;
};

// p: 0 = fuera, 1 = en su sitio (la salida usa 1-p ✓). em = el tamaño de
// letra en px; w = el ancho del lienzo (el "lateral" entra desde un lado ✓).
SubPose subtitlePose(const QString& id, double p, double em, double w, double t) {
    SubPose q;
    if (id == QLatin1String("none")) return q;
    const double e = easeOut(p);
    if (id == QLatin1String("fade")) q.o = p;
    else if (id == QLatin1String("rise")) { q.dy = 0.55 * em * (1 - e); q.o = clamp01(p * 1.8); }
    else if (id == QLatin1String("sink")) { q.dy = -0.55 * em * (1 - e); q.o = clamp01(p * 1.8); }
    else if (id == QLatin1String("grow")) { q.s = 0.55 + 0.45 * e; q.o = clamp01(p * 1.8); }
    else if (id == QLatin1String("shrink")) { q.s = 1.45 - 0.45 * e; q.o = clamp01(p * 1.8); }
    else if (id == QLatin1String("bounce")) { q.dy = -0.9 * em * (1 - easeBounce(p)); q.o = clamp01(p * 3); }
    else if (id == QLatin1String("pop")) { q.s = std::max(0.0, easeBack(p)); q.o = clamp01(p * 3); }
    else if (id == QLatin1String("slide")) { q.dx = 0.30 * w * (1 - e); q.o = clamp01(p * 1.8); }
    else if (id == QLatin1String("shake")) {
        const uint32_t step = uint32_t(std::floor(t * 24));
        q.dx += (hash01(11, step) * 2 - 1) * 0.035 * em;
        q.dy += (hash01(12, step) * 2 - 1) * 0.035 * em;
        q.o = clamp01(p * 1.8);
    }
    else if (id == QLatin1String("typewriter")) { q.perGroup = true; q.o = p; }
    else if (id == QLatin1String("words")) { q.perGroup = true; q.byWord = true; q.o = p; }
    else if (id == QLatin1String("wipe")) { q.wipe = true; q.o = p; }
    else q.o = p;
    return q;
}

} // namespace

bool renderTextFrame(const TextStyle& s, double t, int w, int h, uint8_t* rgba) {
    if (w <= 0 || h <= 0 || !rgba) return false;
    QImage img(rgba, w, h, w * 4, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    const LetterAnim& a = s.letters;

    // ── composición (igual que renderText) ──
    double k = double(std::min(w, h)) / 1080.0;
    // Sobre un camino se compone UNA línea (los saltos pasan a espacios).
    const QString joined = QString(s.text).replace(QLatin1Char('\n'), QLatin1Char(' '));
    const QStringList lines = s.onPath ? QStringList{joined} : wrapByChars(s.text, s.maxCharsPerLine, s.maxLines);
    QFont font(s.family);
    font.setWeight(QFont::Weight(s.weight));
    font.setHintingPreference(QFont::PreferNoHinting);
    auto setScale = [&](double kk) {
        font.setPixelSize(std::max(4, int(std::lround(s.size * kk))));
        font.setLetterSpacing(QFont::AbsoluteSpacing, s.tracking * kk);
    };
    auto widest = [&] { const QFontMetricsF m(font); double bw = 0; for (const QString& l : lines) bw = std::max(bw, m.horizontalAdvance(l)); return bw; };
    setScale(k);
    const TextPathLayout onPath = s.onPath ? textPathLayout(s, w, h) : TextPathLayout{};
    if (s.onPath && onPath.valid()) {
        if (const double bw = widest(), maxW = onPath.length * 0.95; bw > maxW && bw > 0) { k *= maxW / bw; setScale(k); }
    } else if (const double bw = widest(), maxW = w * 0.90; bw > maxW) {
        k *= maxW / bw;
        setScale(k);
    }
    const QFontMetricsF fm(font);
    const double lineH = fm.height() * s.lineHeight;
    const double blockW = widest(), blockH = lineH * lines.size();
    const double x0 = (w - blockW) / 2, y0 = (h - blockH) / 2;
    const double em = font.pixelSize();

    // ── glifos y grupos ──
    std::vector<Glyph> glyphs;
    int letterIdx = 0, wordIdx = 0;
    for (int li = 0; li < lines.size(); ++li) {
        const QString& line = lines[li];
        const double lw = fm.horizontalAdvance(line);
        // Sobre un camino el reparto lo manda la curva: la alineación no aplica.
        const double lx = s.onPath ? x0 : s.align == 0 ? x0 : s.align == 2 ? x0 + blockW - lw : x0 + (blockW - lw) / 2;
        const double base = y0 + li * lineH + fm.ascent() + (lineH - fm.height()) / 2;
        bool prevSpace = true;
        for (int i = 0; i < line.size(); ++i) {
            const QString ch = line.mid(i, 1);
            const bool space = ch.at(0).isSpace();
            if (!space && prevSpace && !glyphs.empty()) ++wordIdx;
            prevSpace = space;
            if (space) continue;
            Glyph g;
            g.ch = ch;
            g.x = lx + fm.horizontalAdvance(line.left(i));
            g.w = fm.horizontalAdvance(ch);
            g.baseline = base;
            g.group = a.by == QLatin1String("word") ? wordIdx : a.by == QLatin1String("line") ? li : letterIdx;
            g.word = wordIdx;
            ++letterIdx;
            glyphs.push_back(g);
        }
        prevSpace = true;
        if (!glyphs.empty()) ++wordIdx;
    }
    if (glyphs.empty()) return true;
    int groups = 0;
    for (const auto& g : glyphs) groups = std::max(groups, g.group + 1);

    // ── pases apilados, rango y tiempos ──
    // El pase base es este LetterAnim; "series" añade más pases que se
    // aplican a la vez. Cada pase elige sus grupos y lleva su propio reloj;
    // el retardo se cuenta dentro de su rango (empezar en la palabra 2 no
    // deja medio segundo en blanco).
    std::vector<LetterAnim> passes;
    passes.push_back(a);
    for (const QVariant& v : a.series) {
        if (passes.size() >= 9) break;                       // 1 + 8 pases
        if (!v.canConvert<QVariantMap>()) continue;
        LetterAnim p = LetterAnim::fromMap(v.toMap(), LetterAnim{});
        p.clipDur = a.clipDur;
        passes.push_back(p);
    }
    struct PassState { std::vector<int> rank; int selected = 0; double inEnd = 0, outStart = 0; };
    std::vector<PassState> pst(passes.size());
    for (size_t pk = 0; pk < passes.size(); ++pk) {
        const LetterAnim& pa = passes[pk];
        PassState& st = pst[pk];
        st.rank.assign(size_t(groups), -1);
        const double lo = std::min(pa.rangeStart, pa.rangeEnd), hi = std::max(pa.rangeStart, pa.rangeEnd);
        for (int gi = 0; gi < groups; ++gi) {
            const double f = groups > 1 ? double(gi) / double(groups - 1) : 0.5;
            if (f >= lo - 1e-9 && f <= hi + 1e-9) st.rank[size_t(gi)] = st.selected++;
        }
        st.inEnd = pa.in == QLatin1String("none") || st.selected == 0 ? 0 : (st.selected - 1) * pa.stagger + pa.dur;
        st.outStart = std::max(st.inEnd, pa.clipDur - (pa.out == QLatin1String("none") || st.selected == 0
                                                        ? 0 : (st.selected - 1) * pa.stagger + pa.outDur));
    }
    const double cx = w / 2.0;
    static const QString kScramble = QStringLiteral("ABCDEFGHJKLMNPQRSTUVWXYZ0123456789#$%&*@");

    // La animación del SUBTÍTULO: la entrada al principio del clip y la salida
    // al final ✓ (el bloque entero; el texto se dibuja en cada fotograma).
    const bool hasSub = s.subAnim != QLatin1String("none");
    double subIn = 1.0, subOut = 0.0;
    if (hasSub) {
        const double dur = std::max(0.05, s.subAnimDur);
        subIn = clamp01(t / dur);
        const double outStart = std::max(0.0, s.clipDur - dur);
        subOut = t > outStart ? clamp01((t - outStart) / dur) : 0.0;
    }

    struct Placed { QPainterPath path; QTransform tf; double o; };
    std::vector<Placed> placed;
    placed.reserve(glyphs.size());
    double maxO = 0;
    int typedCount = 0;
    for (const auto& g : glyphs) {
        Pose p;
        bool baseTyped = false;
        const double gcx = g.x + g.w / 2;
        if (hasSub) {
            SubPose sp = subtitlePose(s.subAnim, subIn, em, w, t);
            if (subOut > 0) {   // la salida es la misma pose al revés ✓
                const SubPose so = subtitlePose(s.subAnim, 1 - easeIn(subOut), em, w, t);
                sp.dx += so.dx; sp.dy += so.dy; sp.s *= so.s; sp.rot += so.rot; sp.o *= so.o;
            }
            if (sp.perGroup) {
                // Cada letra (o cada palabra) aparece por su cuenta: el
                // retardo se reparte entre el principio y el final de la
                // entrada ✓.
                const int grp = sp.byWord ? g.word : g.group;
                const double share = groups > 1 ? double(grp) / double(groups) : 0.0;
                const double delay = share * 0.55;
                sp.o *= clamp01((subIn - delay) / std::max(0.05, 1.0 - delay));
            }
            if (sp.wipe) {
                // El texto se revela de izquierda a derecha ✓ (y al salir, se
                // va por la derecha ✓).
                const double lo = x0 + blockW * subOut, hi = x0 + blockW * subIn;
                if (g.x + g.w < lo || g.x > hi) sp.o = 0;
            }
            p.dx += sp.dx; p.dy += sp.dy; p.s *= sp.s; p.rot += sp.rot; p.o *= sp.o;
        }
        for (size_t pk = 0; pk < passes.size(); ++pk) {
            const LetterAnim& pa = passes[pk];
            const PassState& st = pst[pk];
            const int r = st.rank[size_t(g.group)];
            const bool sel = r >= 0;
            const double delay = sel ? r * pa.stagger : 0;
            const double gin = !sel || pa.in == QLatin1String("none") ? 1 : clamp01((t - delay) / pa.dur);
            const double gout = !sel || pa.out == QLatin1String("none") ? 0 : clamp01((t - st.outStart - delay) / pa.outDur);
            Pose pi = poseFor(pa.in, gin, em, (gcx - cx) * 1.6);
            Pose po = pa.out == QLatin1String("none") ? Pose{} : poseFor(pa.out, 1 - easeIn(gout), em, (gcx - cx) * 1.6);
            if (pa.out == QLatin1String("typewriter") || pa.out == QLatin1String("scramble")) po = poseFor(pa.out, 1 - gout, em, 0);
            p.dx += pi.dx + po.dx; p.dy += pi.dy + po.dy; p.s *= pi.s * po.s; p.sx *= pi.sx * po.sx;
            p.rot += pi.rot + po.rot; p.o *= pi.o * po.o; p.scramble = p.scramble || pi.scramble || po.scramble;
            if (sel && pa.loop == QLatin1String("wave")) p.dy += std::sin(2 * kPi * (t * 0.8 - r * 0.11)) * 0.12 * em * pa.loopAmt;
            else if (sel && pa.loop == QLatin1String("bounce")) p.dy -= std::fabs(std::sin(kPi * (t * 1.2 - r * 0.09))) * 0.16 * em * pa.loopAmt;
            else if (sel && pa.loop == QLatin1String("jitter")) {
                const uint32_t step = uint32_t(std::floor(t * 12));
                p.dx += (hash01(uint32_t(r) * 2 + 1, step) * 2 - 1) * 0.035 * em * pa.loopAmt;
                p.dy += (hash01(uint32_t(r) * 2 + 2, step) * 2 - 1) * 0.035 * em * pa.loopAmt;
            }
            if (pk == 0 && sel && pa.in == QLatin1String("typewriter") && gin > 0) baseTyped = true;
        }
        if (p.o <= 0.002) continue;
        if (baseTyped) ++typedCount;
        QString ch = g.ch;
        if (p.scramble) ch = kScramble.mid(int(hash01(uint32_t(g.group) + 7, uint32_t(std::floor(t * 20))) * kScramble.size()) % kScramble.size(), 1);
        QPainterPath path;
        path.addText(QPointF(-g.w / 2, 0), font, ch);         // origen: centro de la base del glifo
        const double midY = -fm.ascent() * 0.35;               // gira y escala por el centro óptico
        QTransform tf;
        QPointF anchor(gcx, g.baseline);
        double pathAngle = 0;
        if (s.onPath && onPath.valid()) {
            // La letra va donde el camino manda (su centro, no su caja) y
            // gira con la tangente; la pose de la animación se aplica encima.
            if (!onPath.place(s.pathStart * onPath.length + (g.x + g.w / 2 - x0), &anchor, &pathAngle)) continue;
        }
        tf.translate(anchor.x() + p.dx, anchor.y() + p.dy);
        tf.rotate(pathAngle);
        tf.translate(0, midY);
        tf.rotate(p.rot);
        tf.scale(p.s * p.sx, p.s);
        tf.translate(0, -midY);
        placed.push_back({path, tf, std::clamp(p.o, 0.0, 1.0)});
        maxO = std::max(maxO, p.o);
    }

    QPainter pt(&img);
    pt.setRenderHint(QPainter::Antialiasing, true);
    pt.setRenderHint(QPainter::TextAntialiasing, true);
    // caja de fondo: aparece con la primera letra
    if (s.box && maxO > 0) {
        QRectF bounds(x0, y0, blockW, blockH);
        if (s.onPath && onPath.valid()) {
            bounds = QRectF();
            for (const auto& g : placed) bounds = bounds.united(g.tf.map(g.path).boundingRect());
            if (bounds.isEmpty()) bounds = QRectF(x0, y0, blockW, blockH);
        }
        const double pad = s.boxPad * k;
        pt.setOpacity(std::clamp(maxO, 0.0, 1.0));
        pt.setPen(Qt::NoPen);
        pt.setBrush(s.boxColor);
        pt.drawRoundedRect(bounds.adjusted(-pad, -pad * 0.7, pad, pad * 0.7), s.boxRadius * k, s.boxRadius * k);
    }
    // sombra, contorno y relleno en pasadas, como el título fijo
    if (s.shadow && !s.box) {
        const double d = s.shadowDist * k;
        pt.setPen(Qt::NoPen);
        for (const auto& g : placed)
            for (int i = 3; i >= 1; --i) {
                QColor c = s.shadowColor;
                c.setAlphaF(c.alphaF() * (i == 1 ? 0.6 : 0.25));
                pt.setOpacity(g.o);
                pt.setBrush(c);
                pt.drawPath(g.tf.map(g.path).translated(d * 0.6, d + i * k * 1.5));
            }
    }
    if (s.stroke && s.strokeWidth > 0) {
        pt.setPen(QPen(s.strokeColor, s.strokeWidth * k * 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        pt.setBrush(Qt::NoBrush);
        for (const auto& g : placed) { pt.setOpacity(g.o); pt.drawPath(g.tf.map(g.path)); }
    }
    pt.setPen(Qt::NoPen);
    pt.setBrush(s.color);
    for (const auto& g : placed) { pt.setOpacity(g.o); pt.drawPath(g.tf.map(g.path)); }
    // cursor de la máquina de escribir mientras escribe
    if (!s.onPath && a.in == QLatin1String("typewriter") && t < pst[0].inEnd + 0.6 && typedCount < int(glyphs.size()) + 1 && std::fmod(t, 0.8) < 0.5) {
        const Glyph& last = glyphs[size_t(std::clamp(typedCount - 1, 0, int(glyphs.size()) - 1))];
        const double x = typedCount == 0 ? last.x : last.x + last.w + 2 * k;
        pt.setOpacity(1);
        pt.fillRect(QRectF(x, last.baseline - fm.ascent() * 0.9, std::max(2.0, 4 * k), fm.ascent() * 1.05), s.color);
    }
    pt.end();
    return true;
}

} // namespace dcore::studio
