#include "text_render.h"
#include "path_painter.h"
#include "../../render/effects/effect_registry.h"
#include <QFont>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QTransform>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

AnimSpec AnimSpec::fromMap(const QVariantMap& m) { return fromMap(m, AnimSpec()); }
TextStyle TextStyle::fromMap(const QVariantMap& m) { return fromMap(m, TextStyle()); }

static QString colorStr(const QColor& c) { return c.name(QColor::HexArgb); }

QVariantMap AnimSpec::toMap() const {
    return QVariantMap{{"animIn", in}, {"animOut", out}, {"inDur", inDur}, {"outDur", outDur}, {"loop", loop}, {"loopAmt", loopAmt}};
}

AnimSpec AnimSpec::fromMap(const QVariantMap& m, const AnimSpec& b) {
    AnimSpec a = b;
    if (m.contains("animIn")) a.in = m.value("animIn").toString();
    if (m.contains("animOut")) a.out = m.value("animOut").toString();
    if (m.contains("inDur")) a.inDur = std::clamp(m.value("inDur").toDouble(), 0.0, 5.0);
    if (m.contains("outDur")) a.outDur = std::clamp(m.value("outDur").toDouble(), 0.0, 5.0);
    if (m.contains("loop")) a.loop = m.value("loop").toString();
    if (m.contains("loopAmt")) a.loopAmt = std::clamp(m.value("loopAmt").toDouble(), 0.0, 3.0);
    return a;
}

std::string AnimSpec::toClipString() const {
    return "anim:" + QJsonDocument(QJsonObject::fromVariantMap(toMap())).toJson(QJsonDocument::Compact).toStdString();
}

bool AnimSpec::fromClip(const Clip& c, AnimSpec* out) {
    const std::string& p = c.text.bitmapPath;
    if (p.rfind("anim:", 0) != 0) return false;
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString(p.substr(5)));
    if (!d.isObject()) return false;
    if (out) *out = fromMap(d.object().toVariantMap());
    return true;
}

QVariantMap TextStyle::toMap() const {
    QVariantMap m{
        {"text", text}, {"family", family}, {"size", size}, {"weight", weight}, {"color", colorStr(color)},
        {"align", align}, {"lineHeight", lineHeight}, {"tracking", tracking},
        {"stroke", stroke}, {"strokeColor", colorStr(strokeColor)}, {"strokeWidth", strokeWidth},
        {"shadow", shadow}, {"shadowColor", colorStr(shadowColor)}, {"shadowDist", shadowDist},
        {"box", box}, {"boxColor", colorStr(boxColor)}, {"boxPad", boxPad}, {"boxRadius", boxRadius},
        {"onPath", onPath}, {"path", pathToVariant(path)}, {"pathStart", pathStart},
        // Los subtítulos: el ancho de línea, el máximo de líneas, la
        // velocidad de lectura y la animación ✓.
        {"maxCharsPerLine", maxCharsPerLine}, {"maxLines", maxLines},
        {"readingSpeed", readingSpeed}, {"subAnim", subAnim}, {"subAnimDur", subAnimDur}};
    m.insert(anim.toMap());
    if (!letters.isNone()) m["letters"] = letters.toMap();      // solo si hay: estilos viejos no cambian
    return m;
}

TextStyle TextStyle::fromMap(const QVariantMap& m, const TextStyle& b) {
    TextStyle s = b;
    auto str = [&](const char* k, QString& v) { if (m.contains(k)) v = m.value(k).toString(); };
    auto num = [&](const char* k, double& v) { if (m.contains(k)) v = m.value(k).toDouble(); };
    auto in = [&](const char* k, int& v) { if (m.contains(k)) v = m.value(k).toInt(); };
    auto bo = [&](const char* k, bool& v) { if (m.contains(k)) v = m.value(k).toBool(); };
    auto col = [&](const char* k, QColor& v) { if (m.contains(k)) { QColor c(m.value(k).toString()); if (c.isValid()) v = c; } };
    str("text", s.text); str("family", s.family); num("size", s.size); in("weight", s.weight); col("color", s.color);
    in("align", s.align); num("lineHeight", s.lineHeight); num("tracking", s.tracking);
    bo("stroke", s.stroke); col("strokeColor", s.strokeColor); num("strokeWidth", s.strokeWidth);
    bo("shadow", s.shadow); col("shadowColor", s.shadowColor); num("shadowDist", s.shadowDist);
    bo("box", s.box); col("boxColor", s.boxColor); num("boxPad", s.boxPad); num("boxRadius", s.boxRadius);
    bo("onPath", s.onPath);
    if (m.contains("path")) s.path = pathFromVariant(m.value("path"));
    if (m.contains("pathStart")) s.pathStart = std::clamp(m.value("pathStart").toDouble(), 0.0, 1.0);
    // Al activarlo sin trazado, nace el arco de fábrica (editable en el visor).
    if (s.onPath && s.path.vertices.size() < 2) s.path = defaultTextPath();
    in("maxCharsPerLine", s.maxCharsPerLine); in("maxLines", s.maxLines);
    num("readingSpeed", s.readingSpeed); str("subAnim", s.subAnim); num("subAnimDur", s.subAnimDur);
    s.anim = AnimSpec::fromMap(m, s.anim);
    if (m.contains("letters")) s.letters = LetterAnim::fromMap(m.value("letters").toMap(), s.letters);
    s.size = std::clamp(s.size, 8.0, 600.0);
    s.weight = std::clamp(s.weight, 100, 900);
    s.maxCharsPerLine = std::clamp(s.maxCharsPerLine, 0, 200);
    s.maxLines = std::clamp(s.maxLines, 0, 10);
    s.readingSpeed = std::clamp(s.readingSpeed, 0.0, 60.0);
    s.subAnimDur = std::clamp(s.subAnimDur, 0.05, 3.0);
    return s;
}

QStringList wrapByChars(const QString& text, int maxChars, int maxLines) {
    QStringList lines = text.split(QLatin1Char('\n'));
    if (maxChars <= 0) {
        if (maxLines > 0 && lines.size() > maxLines) lines = lines.mid(0, maxLines);
        return lines;
    }
    QStringList out;
    for (const QString& l : lines) {
        if (l.size() <= maxChars) { out << l; continue; }
        QString rest = l;
        while (rest.size() > maxChars) {
            int cut = rest.lastIndexOf(QLatin1Char(' '), maxChars);   // el último espacio que cabe
            if (cut <= 0) cut = maxChars;                              // palabra larga: corte seco
            out << rest.left(cut).trimmed();
            rest = rest.mid(cut).trimmed();
        }
        out << rest;
    }
    if (maxLines > 0 && out.size() > maxLines) out = out.mid(0, maxLines);
    return out;
}

QStringList subtitleAnimations() {
    return {QStringLiteral("none"), QStringLiteral("fade"), QStringLiteral("rise"), QStringLiteral("sink"),
            QStringLiteral("grow"), QStringLiteral("shrink"), QStringLiteral("bounce"), QStringLiteral("pop"),
            QStringLiteral("typewriter"), QStringLiteral("words"), QStringLiteral("wipe"), QStringLiteral("slide"),
            QStringLiteral("shake")};
}

TextStyle defaultSubtitleStyle() {
    TextStyle s;
    s.size = 54;
    s.weight = 600;
    s.align = 1;
    s.shadow = true;
    s.maxCharsPerLine = 42;      // lo que se lee de un vistazo ✓
    s.maxLines = 2;
    s.readingSpeed = 17.0;        // caracteres por segundo (la littered ✓)
    s.subAnim = QStringLiteral("fade");
    s.subAnimDur = 0.2;
    s.anim = AnimSpec{QStringLiteral("fade"), QStringLiteral("fade"), 0.15, 0.15,
                      QStringLiteral("none"), 1.0};
    return s;
}

std::string TextStyle::toClipString() const {
    return "style:" + QJsonDocument(QJsonObject::fromVariantMap(toMap())).toJson(QJsonDocument::Compact).toStdString();
}

bool TextStyle::fromClip(const Clip& c, TextStyle* out) {
    const std::string& p = c.text.bitmapPath;
    if (p.rfind("style:", 0) != 0) return false;
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString(p.substr(6)));
    if (!d.isObject()) return false;
    if (out) *out = fromMap(d.object().toVariantMap());
    return true;
}

dcore::Path defaultTextPath() {
    dcore::Path p;
    p.vertices.push_back({-0.46f, 0.12f, 0.0f, 0.0f, 0.20f, -0.15f, false});
    p.vertices.push_back({0.0f, -0.06f, -0.20f, 0.0f, 0.20f, 0.0f, false});
    p.vertices.push_back({0.46f, 0.12f, -0.20f, -0.15f, 0.0f, 0.0f, false});
    return p;
}

TextPathLayout textPathLayout(const TextStyle& s, int w, int h) {
    TextPathLayout out;
    const dcore::Path& p = s.path.vertices.size() >= 2 ? s.path : defaultTextPath();
    out.outline = painterPath(p, w / 2.0, h / 2.0, std::min(w, h));
    out.length = out.outline.length();
    out.closed = !p.vertices.empty() && p.vertices.front().closed;
    return out;
}

bool TextPathLayout::place(double along, QPointF* at, double* angleDeg) const {
    if (!valid()) return false;
    double d = along;
    if (closed) {
        d = std::fmod(d, length);
        if (d < 0) d += length;
    } else if (d < 0 || d > length) {
        return false;
    }
    const double pct = std::clamp(d / length, 0.0, 1.0);
    const double a = std::max(0.0, pct - 0.001), b = std::min(1.0, pct + 0.001);
    const QPointF pa = outline.pointAtPercent(a), pb = outline.pointAtPercent(b);
    if (at) *at = outline.pointAtPercent(pct);
    if (angleDeg) *angleDeg = std::atan2(pb.y() - pa.y(), pb.x() - pa.x()) * 180.0 / M_PI;
    return true;
}

RenderedText renderText(const TextStyle& s, int canvasW, int canvasH, int longSide) {
    const double aspect = double(std::max(1, canvasW)) / std::max(1, canvasH);
    const int w = aspect >= 1 ? longSide : std::max(16, int(std::lround(longSide * aspect)));
    const int h = aspect >= 1 ? std::max(16, int(std::lround(longSide / aspect))) : longSide;
    // Tamaños pensados para el lado corto de 1080: el mismo título mide lo
    // mismo en 16:9 que en 9:16 (en vertical, 1080 es el ancho).
    double k = double(std::min(w, h)) / 1080.0;
    QImage img(w, h, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);

    // Sobre un camino el título es UNA línea (los saltos pasan a espacios).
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
        // El título se ajusta al camino (95 % de su longitud) igual que se
        // ajusta al ancho del lienzo cuando va recto.
        if (const double bw = widest(), maxW = onPath.length * 0.95; bw > maxW && bw > 0) { k *= maxW / bw; setScale(k); }
    } else if (const double bw = widest(), maxW = w * 0.90; bw > maxW) {
        // Margen seguro: si una línea no cabe en el 90 % del ancho, se reduce
        // el título entero (como el "ajuste automático" de Premiere/CapCut).
        k *= maxW / bw;
        setScale(k);
    }
    const QFontMetricsF fm(font);
    const double lineH = fm.height() * s.lineHeight;
    double blockW = widest();
    const double blockH = lineH * lines.size();
    const double x0 = (w - blockW) / 2, y0 = (h - blockH) / 2;

    QPainterPath path;
    if (s.onPath && onPath.valid()) {
        double along = s.pathStart * onPath.length;
        for (int i = 0; i < joined.size(); ++i) {
            const QString ch = joined.mid(i, 1);
            const double adv = fm.horizontalAdvance(joined.left(i + 1)) - fm.horizontalAdvance(joined.left(i));
            QPointF at;
            double ang = 0;
            if (onPath.place(along + adv / 2, &at, &ang)) {
                QPainterPath glyph;
                glyph.addText(QPointF(-adv / 2, 0), font, ch);
                QTransform tf;
                tf.translate(at.x(), at.y());
                tf.rotate(ang);
                path.addPath(tf.map(glyph));
            }
            along += adv;
        }
    } else {
        for (int i = 0; i < lines.size(); ++i) {
            const double lw = fm.horizontalAdvance(lines[i]);
            const double lx = s.align == 0 ? x0 : s.align == 2 ? x0 + blockW - lw : x0 + (blockW - lw) / 2;
            path.addText(QPointF(lx, y0 + i * lineH + fm.ascent() + (lineH - fm.height()) / 2), font, lines[i]);
        }
    }
    QRectF bounds = path.boundingRect();
    if (bounds.isEmpty()) bounds = QRectF(w / 2.0, h / 2.0, 1, 1);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    QRectF area = bounds;
    if (s.box) {
        const double pad = s.boxPad * k;
        area = bounds.adjusted(-pad, -pad * 0.7, pad, pad * 0.7);
        p.setPen(Qt::NoPen);
        p.setBrush(s.boxColor);
        p.drawRoundedRect(area, s.boxRadius * k, s.boxRadius * k);
    }
    if (s.shadow && !s.box) {
        // Sombra suave: varias pasadas desplazadas con poca opacidad.
        const double d = s.shadowDist * k;
        p.setPen(Qt::NoPen);
        for (int i = 3; i >= 1; --i) {
            QColor c = s.shadowColor;
            c.setAlphaF(c.alphaF() * (i == 1 ? 0.6 : 0.25));
            p.setBrush(c);
            p.drawPath(path.translated(d * 0.6, d + i * k * 1.5));
        }
        area = area.united(bounds.translated(d, d * 1.6));
    }
    if (s.stroke && s.strokeWidth > 0) {
        QPen pen(s.strokeColor, s.strokeWidth * k * 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);                               // la mitad interior la tapa el relleno
        area = area.adjusted(-s.strokeWidth * k, -s.strokeWidth * k, s.strokeWidth * k, s.strokeWidth * k);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(s.color);
    p.drawPath(path);
    p.end();
    return {img, QRectF(area.x() / w, area.y() / h, area.width() / w, area.height() / h)};
}

// ── animación ─────────────────────────────────────────────────────────
static void setFixed(Property<float>& p, float v) { p.setKeys({{0, v, Interp::Linear}}); }

static bool isOurMask(const EffectNode& fx) {
    if (fx.typeName() != "mask_shape") return false;
    auto it = fx.params().find("feather");
    auto ty = fx.params().find("type");
    return it != fx.params().end() && ty != fx.params().end() &&
           it->second->evaluate(0) < 0.0015f && std::lround(ty->second->evaluate(0)) == 1;
}

// Añade claves sin borrar las que ya hay (dos tramos pueden tocar la misma propiedad).
static void addKeys(Property<float>& p, std::initializer_list<Property<float>::Key> ks) {
    std::vector<Property<float>::Key> keys = p.keys();
    if (keys.size() == 1 && keys[0].t == 0) keys.clear();   // era un valor fijo
    keys.insert(keys.end(), ks);
    p.setKeys(std::move(keys));
}

void applyAnimation(Clip& c, const AnimSpec& a, VulkanContext* ctx, const QRectF& uv, int letters) {
    const TimeUs st = c.start, en = c.end(), mid = (st + en) / 2;
    const TimeUs dur = std::max<TimeUs>(1, en - st);
    // Valores base: los del centro del clip (allí no hay entrada ni salida).
    const float bx = c.px.evaluate(mid), by = c.py.evaluate(mid);
    const float bsx = c.sx.evaluate(mid), bsy = c.sy.evaluate(mid), br = c.rot.evaluate(mid);
    float bo = c.opacity.evaluate(mid);
    if (bo <= 0.001f) bo = 1.f;
    const TimeUs inD = a.in == QLatin1String("none") ? 0 : std::min<TimeUs>(TimeUs(a.inDur * 1e6), dur * 45 / 100);
    const TimeUs outD = a.out == QLatin1String("none") ? 0 : std::min<TimeUs>(TimeUs(a.outDur * 1e6), dur * 45 / 100);
    setFixed(c.px, bx); setFixed(c.py, by); setFixed(c.sx, bsx); setFixed(c.sy, bsy);
    setFixed(c.opacity, bo); setFixed(c.rot, br);
    const Interp out_ = Interp::EaseOut, in_ = Interp::EaseIn;   // llegar frenando, irse acelerando (como Easy Ease)

    // ── entrada ──
    if (inD > 0) {
        const TimeUs s = st, e = st + inD;
        const QString& in = a.in;
        auto fade = [&](TimeUs until) { addKeys(c.opacity, {{s, 0, out_}, {until, bo, Interp::Linear}}); };
        if (in == QLatin1String("fade")) fade(e);
        else if (in == QLatin1String("slide_up")) { addKeys(c.py, {{s, by + 0.14f, out_}, {e, by}}); fade(e); }
        else if (in == QLatin1String("slide_down")) { addKeys(c.py, {{s, by - 0.14f, out_}, {e, by}}); fade(e); }
        else if (in == QLatin1String("slide_left")) { addKeys(c.px, {{s, bx + 0.3f, out_}, {e, bx}}); fade(e); }
        else if (in == QLatin1String("slide_right")) { addKeys(c.px, {{s, bx - 0.3f, out_}, {e, bx}}); fade(e); }
        else if (in == QLatin1String("pop")) {           // rebote: pasa un poco de su tamaño y vuelve
            addKeys(c.sx, {{s, bsx * 0.3f, Interp::Back}, {e, bsx}});
            addKeys(c.sy, {{s, bsy * 0.3f, Interp::Back}, {e, bsy}});
            fade(s + inD * 40 / 100);
        }
        else if (in == QLatin1String("elastic")) {
            addKeys(c.sx, {{s, bsx * 0.2f, Interp::Elastic}, {e, bsx}});
            addKeys(c.sy, {{s, bsy * 0.2f, Interp::Elastic}, {e, bsy}});
            fade(s + inD * 25 / 100);
        }
        else if (in == QLatin1String("zoom")) {
            addKeys(c.sx, {{s, bsx * 1.4f, out_}, {e, bsx}}); addKeys(c.sy, {{s, bsy * 1.4f, out_}, {e, bsy}}); fade(e);
        }
        else if (in == QLatin1String("drop")) {          // cae y rebota contra su sitio
            addKeys(c.py, {{s, by - 0.35f, Interp::Bounce}, {e, by}}); fade(s + inD / 4);
        }
        else if (in == QLatin1String("spin")) {
            addKeys(c.rot, {{s, br - 3.14159f, out_}, {e, br}});
            addKeys(c.sx, {{s, bsx * 0.2f, out_}, {e, bsx}}); addKeys(c.sy, {{s, bsy * 0.2f, out_}, {e, bsy}}); fade(e);
        }
        else if (in == QLatin1String("rise")) {          // elegante: sube poco y crece apenas (Material "emphasized")
            addKeys(c.py, {{s, by + 0.05f, out_}, {e, by}});
            addKeys(c.sx, {{s, bsx * 0.94f, out_}, {e, bsx}}); addKeys(c.sy, {{s, bsy * 0.94f, out_}, {e, bsy}});
            fade(s + inD * 70 / 100);
        }
        else if (in == QLatin1String("stamp")) {         // sello: cae desde grande y se aplasta un poco al llegar
            addKeys(c.sx, {{s, bsx * 2.2f, Interp::Back}, {e, bsx}}); addKeys(c.sy, {{s, bsy * 2.2f, Interp::Back}, {e, bsy}});
            fade(s + inD * 30 / 100);
        }
        else if (in == QLatin1String("flip")) {          // voltear: se abre como una tarjeta
            addKeys(c.sx, {{s, bsx * 0.02f, Interp::Back}, {e, bsx}}); fade(s + inD * 30 / 100);
        }
        else if (in == QLatin1String("typewriter")) { /* máscara, abajo */ }
    }
    // ── salida ──
    if (outD > 0) {
        const TimeUs s = en - outD, e = en;
        const QString& out = a.out;
        auto fade = [&](TimeUs from) { addKeys(c.opacity, {{from, bo, in_}, {e, 0}}); };
        if (out == QLatin1String("fade")) fade(s);
        else if (out == QLatin1String("slide_up")) { addKeys(c.py, {{s, by, in_}, {e, by - 0.14f}}); fade(s); }
        else if (out == QLatin1String("slide_down")) { addKeys(c.py, {{s, by, in_}, {e, by + 0.14f}}); fade(s); }
        else if (out == QLatin1String("slide_left")) { addKeys(c.px, {{s, bx, in_}, {e, bx - 0.3f}}); fade(s); }
        else if (out == QLatin1String("slide_right")) { addKeys(c.px, {{s, bx, in_}, {e, bx + 0.3f}}); fade(s); }
        else if (out == QLatin1String("pop") || out == QLatin1String("elastic")) {
            addKeys(c.sx, {{s, bsx, in_}, {e, bsx * 0.2f}}); addKeys(c.sy, {{s, bsy, in_}, {e, bsy * 0.2f}}); fade(s + outD / 2);
        }
        else if (out == QLatin1String("zoom")) {
            addKeys(c.sx, {{s, bsx, in_}, {e, bsx * 1.4f}}); addKeys(c.sy, {{s, bsy, in_}, {e, bsy * 1.4f}}); fade(s);
        }
        else if (out == QLatin1String("drop")) { addKeys(c.py, {{s, by, in_}, {e, by + 0.4f}}); fade(s); }
        else if (out == QLatin1String("rise")) {
            addKeys(c.py, {{s, by, in_}, {e, by - 0.05f}});
            addKeys(c.sx, {{s, bsx, in_}, {e, bsx * 0.96f}}); addKeys(c.sy, {{s, bsy, in_}, {e, bsy * 0.96f}}); fade(s);
        }
        else if (out == QLatin1String("flip")) { addKeys(c.sx, {{s, bsx, in_}, {e, bsx * 0.02f}}); fade(s + outD * 60 / 100); }
        else if (out == QLatin1String("spin")) {
            addKeys(c.rot, {{s, br, in_}, {e, br + 3.14159f}});
            addKeys(c.sx, {{s, bsx, in_}, {e, bsx * 0.2f}}); addKeys(c.sy, {{s, bsy, in_}, {e, bsy * 0.2f}}); fade(s);
        }
    }
    // ── movimiento continuo entre la entrada y la salida ──
    const TimeUs ls = st + inD, le = en - outD;
    const float amt = float(a.loopAmt);
    if (le - ls > 200'000 && amt > 0) {
        if (a.loop == QLatin1String("wiggle")) {
            // Como wiggle() de After Effects: posición y giro con ruido suave, 8 veces por segundo.
            uint32_t seed = uint32_t(c.id) * 2654435761u + 12345u;
            auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1 << 24) * 2.f - 1.f; };
            std::vector<Property<float>::Key> kx, ky, kr;
            for (TimeUs t = ls; t <= le; t += 125'000) {
                const bool edge = t == ls || t + 125'000 > le;
                kx.push_back({t, bx + (edge ? 0 : rnd() * 0.02f * amt), Interp::EaseInOut});
                ky.push_back({t, by + (edge ? 0 : rnd() * 0.02f * amt), Interp::EaseInOut});
                kr.push_back({t, br + (edge ? 0 : rnd() * 0.025f * amt), Interp::EaseInOut});
            }
            for (auto [p, ks] : {std::pair{&c.px, &kx}, std::pair{&c.py, &ky}, std::pair{&c.rot, &kr}}) {
                std::vector<Property<float>::Key> keys = p->keys();
                if (keys.size() == 1 && keys[0].t == 0) keys.clear();
                keys.insert(keys.end(), ks->begin(), ks->end());
                p->setKeys(std::move(keys));
            }
        } else if (a.loop == QLatin1String("pulse")) {
            // Latido: crece y vuelve, dos veces por segundo.
            std::vector<Property<float>::Key> sx, sy;
            bool up = false;
            for (TimeUs t = ls; t <= le; t += 250'000, up = !up) {
                const float f = up ? 1.f + 0.06f * amt : 1.f;
                sx.push_back({t, bsx * f, Interp::EaseInOut}); sy.push_back({t, bsy * f, Interp::EaseInOut});
            }
            for (auto [p, ks] : {std::pair{&c.sx, &sx}, std::pair{&c.sy, &sy}}) {
                std::vector<Property<float>::Key> keys = p->keys();
                if (keys.size() == 1 && keys[0].t == 0) keys.clear();
                keys.insert(keys.end(), ks->begin(), ks->end());
                p->setKeys(std::move(keys));
            }
        } else if (a.loop == QLatin1String("kenburns")) {
            // Acercamiento lento con un leve desplazamiento: fotos y planos fijos.
            addKeys(c.sx, {{ls, bsx, Interp::Linear}, {le, bsx * (1.f + 0.12f * amt)}});
            addKeys(c.sy, {{ls, bsy, Interp::Linear}, {le, bsy * (1.f + 0.12f * amt)}});
            addKeys(c.px, {{ls, bx, Interp::Linear}, {le, bx - 0.04f * amt}});
        } else if (a.loop == QLatin1String("float")) {
            // Flotar: sube y baja despacio.
            std::vector<Property<float>::Key> ky;
            bool up = false;
            for (TimeUs t = ls; t <= le; t += 1'000'000, up = !up) ky.push_back({t, by + (up ? -0.02f * amt : 0.f), Interp::EaseInOut});
            std::vector<Property<float>::Key> keys = c.py.keys();
            if (keys.size() == 1 && keys[0].t == 0) keys.clear();
            keys.insert(keys.end(), ky.begin(), ky.end());
            c.py.setKeys(std::move(keys));
        } else if (a.loop == QLatin1String("swing") || a.loop == QLatin1String("breathe")) {
            // Péndulo (giro ± cada 0,6 s) o respiración (escala y opacidad suaves cada 1,2 s).
            const bool swing = a.loop == QLatin1String("swing");
            const TimeUs step = swing ? 600'000 : 1'200'000;
            std::vector<Property<float>::Key> k1, k2, k3;
            int i = 0;
            for (TimeUs t = ls; t <= le; t += step, ++i) {
                const bool edge = t == ls || t + step > le;
                if (swing) k1.push_back({t, br + (edge ? 0.f : (i % 2 ? 1.f : -1.f) * 0.06f * amt), Interp::EaseInOut});
                else {
                    const float f = edge || i % 2 == 0 ? 1.f : 1.f + 0.025f * amt;
                    k1.push_back({t, bsx * f, Interp::EaseInOut}); k2.push_back({t, bsy * f, Interp::EaseInOut});
                    k3.push_back({t, edge || i % 2 == 0 ? bo : bo * (1.f - 0.12f * std::min(amt, 2.f)), Interp::EaseInOut});
                }
            }
            auto merge = [](Property<float>& p, const std::vector<Property<float>::Key>& ks) {
                if (ks.empty()) return;
                std::vector<Property<float>::Key> keys = p.keys();
                if (keys.size() == 1 && keys[0].t == 0) keys.clear();
                keys.insert(keys.end(), ks.begin(), ks.end());
                p.setKeys(std::move(keys));
            };
            if (swing) merge(c.rot, k1);
            else { merge(c.sx, k1); merge(c.sy, k2); merge(c.opacity, k3); }
        } else if (a.loop == QLatin1String("spin")) {
            addKeys(c.rot, {{ls, br, Interp::Linear}, {le, br + 6.28318f * amt * float(le - ls) / 4e6f}});   // una vuelta cada 4 s
        }
    }

    // "Escribir" (solo textos): máscara lineal que avanza a saltos, letra a letra.
    for (size_t i = c.fxChain.size(); i-- > 0;) if (isOurMask(*c.fxChain[i])) c.fxChain.erase(c.fxChain.begin() + ptrdiff_t(i));
    const bool typeIn = a.in == QLatin1String("typewriter") && inD > 0 && letters > 0;
    const bool typeOut = a.out == QLatin1String("typewriter") && outD > 0 && letters > 0;
    if ((typeIn || typeOut) && ctx) {
        auto fx = EffectRegistry::create("mask_shape", *ctx);
        if (fx && fx->isValid()) {
            auto& prm = fx->params();
            auto set = [&](const char* n, float v) { if (auto it = prm.find(n); it != prm.end()) setFixed(*it->second, v); };
            set("type", 1); set("feather", 0.001f); set("inverted", 0); set("rotation", 0);
            set("scaleX", 1); set("scaleY", 1); set("centerY", 0.5f);
            const float l = float(uv.left()) - 0.002f, r = float(uv.right()) + 0.01f;
            const int n = std::clamp(letters, 1, 80);
            std::vector<Property<float>::Key> keys;
            if (typeIn) for (int i = 0; i <= n; ++i) keys.push_back({st + inD * i / n, l + (r - l) * float(i) / float(n), Interp::Hold});
            else keys.push_back({st, r, Interp::Hold});
            if (typeOut) for (int i = 0; i <= n; ++i) keys.push_back({en - outD + outD * i / n, r - (r - l) * float(i) / float(n), Interp::Hold});
            if (auto it = prm.find("centerX"); it != prm.end()) it->second->setKeys(std::move(keys));
            c.fxChain.push_back(std::move(fx));
        }
    }
}

} // namespace dcore::studio
