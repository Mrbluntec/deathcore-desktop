#include "lottie.h"
#include "../util/pi.h"
#include "../serialize/json.h"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace dcore::lottie {

namespace {

using json::Value;

// ── Modos de fusión ───────────────────────────────────────────────────────
// Lottie define 18. Los nuestros son 32: los que no tienen equivalente se
// avisan y se exportan como "normal".
int lottieBlendMode(BlendMode m, bool* known) {
    *known = true;
    switch (m) {
        case BlendMode::Normal: return 0;
        case BlendMode::Multiply: return 1;
        case BlendMode::Screen: return 2;
        case BlendMode::Overlay: return 3;
        case BlendMode::Darken: return 4;
        case BlendMode::Lighten: return 5;
        case BlendMode::ColorDodge: return 6;
        case BlendMode::ColorBurn: return 7;
        case BlendMode::HardLight: return 8;
        case BlendMode::SoftLight: return 9;
        case BlendMode::Difference: return 10;
        case BlendMode::Exclusion: return 11;
        case BlendMode::Hue: return 12;
        case BlendMode::Saturation: return 13;
        case BlendMode::Color: return 14;
        case BlendMode::Luminosity: return 15;
        default: *known = false; return 0;
    }
}

// ── Curvas de easing ──────────────────────────────────────────────────────
// Lottie interpola con un bezier cubicodefined por las tangentes "i" (in) y
// "o" (out), en coordenadas normalizadas del segmento. Cada modo de easing
// se traduce a su tangente equivalente; los que Lottie no puede expresar
// (Back, Elastic, Bounce) se aproximan con la curva suave y se avisa.
struct Tangent { double ix, iy, ox, oy; };

// "o" es la tangente de salida (cerca de 0) e "i" la de entrada (cerca de 1).
// Con x en 1/3 y 2/3 el bezier reproduce EXACTAS nuestras curvas cúbicas.
Tangent tangentFor(Interp mode) {
    constexpr double a = 1.0 / 3.0, b = 2.0 / 3.0;
    switch (mode) {
        case Interp::Linear:  return {b, b, a, a};
        case Interp::EaseIn:  return {b, 0.0, a, 0.0};
        case Interp::EaseOut: return {b, 1.0, a, 1.0};
        default:              return {b, 1.0, a, 0.0};   // suave (smoothstep)
    }
}

// "o" sale de la primera clave y "i" entra en la segunda: se exporta exacto.
Tangent bezierTangent(const Property<float>::Key& k) {
    return {1.0 - k.inInf, 1.0, k.outInf, 0.0};
}

bool interpIsHold(Interp mode) { return mode == Interp::Hold; }

bool interpIsLossy(Interp mode) {
    return mode == Interp::Back || mode == Interp::Elastic || mode == Interp::Bounce;
}

// ── Utilidades ────────────────────────────────────────────────────────────
Value vec(double a) { Value v = Value::makeArr(); v.push(Value::makeNum(a)); return v; }
Value vec(double a, double b) { Value v = Value::makeArr(); v.push(Value::makeNum(a)); v.push(Value::makeNum(b)); return v; }
Value vec3(double a, double b, double c) { Value v = Value::makeArr(); v.push(Value::makeNum(a)); v.push(Value::makeNum(b)); v.push(Value::makeNum(c)); return v; }

double frameOf(TimeUs t, double fps) { return double(t) / 1e6 * fps; }

// Una propiedad animable → el bloque "k" de Lottie.
// Una operación de color de Lottie: {"k":[r,g,b,1]}.
Value lottieColor(uint32_t rgb) {
    Value arr = Value::makeArr();
    arr.push(Value::makeNum(double((rgb >> 16) & 0xFF) / 255.0));
    arr.push(Value::makeNum(double((rgb >> 8) & 0xFF) / 255.0));
    arr.push(Value::makeNum(double(rgb & 0xFF) / 255.0));
    arr.push(Value::makeNum(1.0));
    Value c = Value::makeObj();
    c.set("k", std::move(arr));
    return c;
}

// Un valor fijo de Lottie: {"k":valor}.
Value lottieNum(double v) {
    Value k = Value::makeObj();
    k.set("k", Value::makeNum(v));
    return k;
}

// Un trazado de Lottie: {"ty":"sh","ks":{"k":{"c":cerrado,"v":[...],"i":[...],"o":[...]}}}
Value lottiePath(const ShapePath& path) {
    Value ks = Value::makeObj();
    Value k = Value::makeObj();
    k.set("c", Value::makeNum(path.vertices.empty() ? 0.0 : (path.vertices[0].closed ? 1.0 : 0.0)));
    Value v = Value::makeArr(), i = Value::makeArr(), o = Value::makeArr();
    for (const ShapeVertex& vtx : path.vertices) {
        Value p = Value::makeArr();
        p.push(Value::makeNum(vtx.x));
        p.push(Value::makeNum(vtx.y));
        v.push(std::move(p));
        Value tin = Value::makeArr();
        tin.push(Value::makeNum(vtx.inX));
        tin.push(Value::makeNum(vtx.inY));
        i.push(std::move(tin));
        Value tout = Value::makeArr();
        tout.push(Value::makeNum(vtx.outX));
        tout.push(Value::makeNum(vtx.outY));
        o.push(std::move(tout));
    }
    k.set("v", std::move(v));
    k.set("i", std::move(i));
    k.set("o", std::move(o));
    ks.set("k", std::move(k));
    Value sh = Value::makeObj();
    sh.set("ty", Value::makeStr("sh"));
    sh.set("ks", std::move(ks));
    return sh;
}

// El degradado, como lo esperan Lottie y el importador: las paradas de
// color (pos, r, g, b) y, si alguna lleva alfa, la cola de opacidad
// (pos, alfa) después ✓ (el mismo formato que gradientOf lee ✓).
Value lottieGradient(const Gradient& g) {
    Value stops = Value::makeArr();
    bool anyAlpha = false;
    for (const GradientStop& st : g.stops) anyAlpha = anyAlpha || st.alpha < 0.999;
    for (const GradientStop& st : g.stops) {
        stops.push(Value::makeNum(st.pos));
        stops.push(Value::makeNum(double((st.color >> 16) & 0xFF) / 255.0));
        stops.push(Value::makeNum(double((st.color >> 8) & 0xFF) / 255.0));
        stops.push(Value::makeNum(double(st.color & 0xFF) / 255.0));
    }
    if (anyAlpha)
        for (const GradientStop& st : g.stops) {
            stops.push(Value::makeNum(st.pos));
            stops.push(Value::makeNum(st.alpha));
        }
    Value gk = Value::makeObj();
    gk.set("a", Value::makeNum(0));
    gk.set("k", std::move(stops));
    Value gv = Value::makeObj();
    gv.set("p", Value::makeNum(double(g.stops.size())));
    gv.set("k", std::move(gk));
    return gv;
}

// Los puntos de un degradado (el "s" de inicio y el "e" final ✓): los
// necesita el importador para saber DÓNDE va el degradado ✓.
void lottieGradientPoints(Value& v, const Gradient& g) {
    Value sArr = Value::makeArr();
    sArr.push(Value::makeNum(g.x0));
    sArr.push(Value::makeNum(g.y0));
    Value sv = Value::makeObj();
    sv.set("k", std::move(sArr));
    v.set("s", std::move(sv));
    Value eArr = Value::makeArr();
    eArr.push(Value::makeNum(g.x1));
    eArr.push(Value::makeNum(g.y1));
    Value ev = Value::makeObj();
    ev.set("k", std::move(eArr));
    v.set("e", std::move(ev));
}

// El estilo de RELLENO de un draw (el "fl", o el "gf" si lleva degradado ✓).
Value lottieFillStyle(const ShapeDraw& d) {
    if (d.kind == ShapeDraw::Kind::GradientFill) {
        Value gf = Value::makeObj();
        gf.set("ty", Value::makeStr("gf"));
        gf.set("o", lottieNum(d.opacity * 100.0));
        gf.set("g", lottieGradient(d.gradient));
        gf.set("t", Value::makeNum(d.gradient.kind == Gradient::Kind::Radial ? 2 : 1));
        lottieGradientPoints(gf, d.gradient);
        return gf;
    }
    Value fl = Value::makeObj();
    fl.set("ty", Value::makeStr("fl"));
    fl.set("c", lottieColor(d.color));
    fl.set("o", lottieNum(d.opacity * 100.0));
    return fl;
}

// El estilo de TRAZO de un draw (el "st", o el "gs" si lleva degradado ✓).
Value lottieStrokeStyle(const ShapeDraw& d) {
    if (d.kind == ShapeDraw::Kind::GradientStroke) {
        Value gs = Value::makeObj();
        gs.set("ty", Value::makeStr("gs"));
        gs.set("o", lottieNum(d.opacity * 100.0));
        gs.set("w", lottieNum(d.strokeWidth));
        gs.set("g", lottieGradient(d.gradient));
        gs.set("t", Value::makeNum(d.gradient.kind == Gradient::Kind::Radial ? 2 : 1));
        lottieGradientPoints(gs, d.gradient);
        return gs;
    }
    Value st = Value::makeObj();
    st.set("ty", Value::makeStr("st"));
    st.set("c", lottieColor(d.color));
    st.set("o", lottieNum(d.opacity * 100.0));
    st.set("w", lottieNum(d.strokeWidth));
    return st;
}

// Los elementos de UN grupo del árbol (recursivo ✓: los hijos, como grupos
// "gr" debajo ✓ — los de encima al dibujar ✓). El estilo va ANTES: es como
// lo exporta After Effects (lo de arriba se aplica a lo de abajo ✓); el
// recorte y la fusión de CADA grupo, en su propio grupo ✓.
Value lottieGroupItems(const ShapeGroup& group) {
    Value it = Value::makeArr();
    // El recorte de trazados es un modificador del grupo: va lo primero
    // (en Lottie, lo de arriba se aplica a lo de abajo). El de la PRIMERA
    // draw con recorte: en el árbol del editor cada nodo sale en su grupo
    // (y lleva el SUYO ✓), así que esto es "el del grupo" ✓.
    for (const ShapeDraw& d : group.draws) {
        if (!d.hasTrim) continue;
        Value tm = Value::makeObj();
        tm.set("ty", Value::makeStr("tm"));
        tm.set("s", lottieNum(d.trimStart));
        tm.set("e", lottieNum(d.trimEnd));
        tm.set("o", lottieNum(d.trimOffsetDeg));
        tm.set("m", Value::makeNum(1));
        it.push(std::move(tm));
        break;
    }
    // La FUSIÓN de caminos ("mm"): sus operandos son trazados del grupo y el
    // resultado lleva el estilo del draw ✓ (como lo lee Lottie: el
    // modificador arriba, después el estilo y los trazados que une ✓).
    for (const ShapeDraw& d : group.draws) {
        if (d.kind != ShapeDraw::Kind::Merge || d.operands.empty()) continue;
        Value mm = Value::makeObj();
        mm.set("ty", Value::makeStr("mm"));
        switch (d.mergeOp) {
            case ShapeDraw::MergeOp::Subtract:  mm.set("mm", Value::makeNum(2)); break;
            case ShapeDraw::MergeOp::Intersect: mm.set("mm", Value::makeNum(3)); break;
            case ShapeDraw::MergeOp::Exclude:   mm.set("mm", Value::makeNum(4)); break;
            default:                            mm.set("mm", Value::makeNum(1)); break;
        }
        it.push(std::move(mm));
        if (d.hasFill)   it.push(lottieFillStyle(d));
        if (d.hasStroke) it.push(lottieStrokeStyle(d));
        for (const ShapePath& op : d.operands) it.push(lottiePath(op));
    }
    // Los trazados, con los estilos que les tocan. El relleno y el trazo de
    // la misma forma comparten trazado: se escriben juntos y el trazado, una
    // sola vez y detrás de los estilos (que es como lo lee Lottie).
    {
        Value styles = Value::makeArr();
        ShapePath group2;
        auto flush = [&]() {
            if (group2.vertices.empty()) return;
            for (const Value& st : styles.arr) it.push(st);
            styles = Value::makeArr();
            it.push(lottiePath(group2));
            group2 = ShapePath();
        };
        for (const ShapeDraw& d : group.draws) {
            if (d.kind == ShapeDraw::Kind::Merge || d.path.vertices.empty()) continue;
            const bool same = !group2.vertices.empty() &&
                              group2.vertices.size() == d.path.vertices.size() &&
                              std::abs(group2.vertices.front().x - d.path.vertices.front().x) < 0.01f &&
                              std::abs(group2.vertices.front().y - d.path.vertices.front().y) < 0.01f;
            if (!same) {
                flush();
                group2 = d.path;
            }
            // El estilo va al grupo: relleno, trazo o degradado.
            switch (d.kind) {
                case ShapeDraw::Kind::Fill:
                case ShapeDraw::Kind::GradientFill:
                    styles.push(lottieFillStyle(d));
                    break;
                case ShapeDraw::Kind::Stroke:
                case ShapeDraw::Kind::GradientStroke:
                    styles.push(lottieStrokeStyle(d));
                    break;
                default:
                    break;
            }
        }
        flush();
    }
    // Los grupos de ENCIMA (los hijos del árbol ✓).
    for (const ShapeGroup& child : group.children) {
        Value gr = Value::makeObj();
        gr.set("ty", Value::makeStr("gr"));
        gr.set("it", lottieGroupItems(child));
        it.push(std::move(gr));
    }
    return it;
}

// El árbol de formas de una capa: UN grupo por cada grupo del editor (el
// propio nodo y los de sus partes ✓).
Value lottieShapeTrees(const std::vector<ShapeGroup>& groups) {
    Value shapes = Value::makeArr();
    for (const ShapeGroup& group : groups) {
        Value gr = Value::makeObj();
        gr.set("ty", Value::makeStr("gr"));
        gr.set("it", lottieGroupItems(group));
        shapes.push(std::move(gr));
    }
    return shapes;
}

// Una propiedad de DOS componentes (posición, escala) como la quiere Lottie:
// una sola lista de keyframes con los dos valores en cada uno ("multidimensional").
// La posición de la capa se compone con la del lienzo (el centro más el
// desplazamiento en fracción del ancho): por eso los valores salen con una
// base y un factor (0 y 1 si no hay nada que componer).
Value propertyToLottie2D(const Property<float>& a, const Property<float>& b, double fps, double layerStartSec,
                         std::vector<std::string>& warnings, const char* what,
                         double baseA = 0, double factorA = 1, double baseB = 0, double factorB = 1) {
    const auto& ka = a.keys();
    const auto& kb = b.keys();
    if (ka.empty() && kb.empty()) {
        Value arr = Value::makeArr();
        arr.push(Value::makeNum(baseA + a.defaultValue() * factorA));
        arr.push(Value::makeNum(baseB + b.defaultValue() * factorB));
        Value out = Value::makeObj();
        out.set("a", Value::makeNum(0));
        out.set("k", std::move(arr));
        return out;
    }
    // Los instantes de las dos: la unión de los dos conjuntos de claves.
    std::vector<double> times;
    for (const auto& k : ka) times.push_back(double(k.t));
    for (const auto& k : kb) times.push_back(double(k.t));
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());

    Value arr = Value::makeArr();
    for (size_t i = 0; i < times.size(); ++i) {
        const TimeUs t = TimeUs(times[i]);
        Value kf = Value::makeObj();
        kf.set("t", Value::makeNum(frameOf(t, fps) - layerStartSec * fps));
        Value sv = Value::makeArr();
        sv.push(Value::makeNum(baseA + a.evaluate(t) * factorA));
        sv.push(Value::makeNum(baseB + b.evaluate(t) * factorB));
        kf.set("s", std::move(sv));
        if (i + 1 < times.size()) {
            // La curva: se toma la de la primera de las dos que la tenga.
            const Interp mode = ka.empty() ? (kb.empty() ? Interp::Linear : kb[0].mode)
                                           : (ka[0].mode);
            if (interpIsHold(mode)) {
                kf.set("h", Value::makeNum(1));
            } else {
                const Property<float>::Key* key = !ka.empty() ? &ka[0] : (!kb.empty() ? &kb[0] : nullptr);
                const Tangent tg = mode == Interp::Bezier ? bezierTangent(*key) : tangentFor(mode);
                if (interpIsLossy(mode))
                    warnings.push_back(std::string("La curva de easing de «") + what +
                                       "» no existe en Lottie: se ha aproximado por la suave.");
                Value iv = Value::makeObj();
                iv.set("x", vec(tg.ix));
                iv.set("y", vec(tg.iy));
                Value ov = Value::makeObj();
                ov.set("x", vec(tg.ox));
                ov.set("y", vec(tg.oy));
                kf.set("i", std::move(iv));
                kf.set("o", std::move(ov));
            }
        }
        arr.push(std::move(kf));
    }
    Value out = Value::makeObj();
    out.set("a", Value::makeNum(1));
    out.set("k", std::move(arr));
    return out;
}

Value propertyToLottie(const Property<float>& p, double fps, double layerStartSec,
                        std::vector<std::string>& warnings, const char* what) {
    const auto& keys = p.keys();
    if (keys.empty()) {
        Value k = Value::makeArr();
        k.push(Value::makeNum(p.defaultValue()));
        Value out = Value::makeObj();
        out.set("a", Value::makeNum(0));
        out.set("k", std::move(k));
        return out;
    }
    Value arr = Value::makeArr();
    for (size_t i = 0; i < keys.size(); ++i) {
        Value kf = Value::makeObj();
        // Los tiempos de Lottie son LOCALES a la capa (en fotogramas desde su
        // "st"), no absolutos: es lo que dice el formato.
        kf.set("t", Value::makeNum(frameOf(keys[i].t, fps) - layerStartSec * fps));
        Value s = Value::makeArr();
        s.push(Value::makeNum(keys[i].value));
        kf.set("s", std::move(s));
        if (i + 1 < keys.size()) {
            if (interpIsHold(keys[i].mode)) {
                kf.set("h", Value::makeNum(1));
            } else {
                const Tangent t = keys[i].mode == Interp::Bezier ? bezierTangent(keys[i]) : tangentFor(keys[i].mode);
                if (interpIsLossy(keys[i].mode))
                    warnings.push_back(std::string("La curva de easing de «") + what +
                                       "» no existe en Lottie: se ha aproximado por la suave.");
                Value i = Value::makeObj();
                i.set("x", vec(t.ix));
                i.set("y", vec(t.iy));
                Value o = Value::makeObj();
                o.set("x", vec(t.ox));
                o.set("y", vec(t.oy));
                kf.set("i", std::move(i));
                kf.set("o", std::move(o));
            }
        }
        arr.push(std::move(kf));
    }
    Value out = Value::makeObj();
    out.set("a", Value::makeNum(1));
    out.set("k", std::move(arr));
    return out;
}

} // namespace

ExportResult exportTimeline(const Timeline& tl, const ExportOptions& opt) {
    ExportResult res;
    const double fps = opt.fps > 0 ? opt.fps : 30.0;
    const double totalFrames = frameOf(tl.duration(), fps);

    Value root = Value::makeObj();
    root.set("v", Value::makeStr("5.7.4"));
    root.set("fr", Value::makeNum(fps));
    root.set("ip", Value::makeNum(0));
    root.set("op", Value::makeNum(totalFrames));
    root.set("w", Value::makeNum(double(opt.width)));
    root.set("h", Value::makeNum(double(opt.height)));
    root.set("nm", Value::makeStr(opt.name));
    root.set("ddd", Value::makeNum(0));

    Value assets = Value::makeArr();
    Value layers = Value::makeArr();
    int index = 1;
    uint32_t assetId = 0;

    // Las pistas de video, de la de arriba a la de abajo: en Lottie la
    // primera capa de la lista es la de ENCIMA. Las capas de cámara (fase
    // B1) no tienen dibujo: Lottie no lleva la cámara de la composición
    // así, así que el proyecto sale sin ellas.
    for (auto it = tl.videoTracks().rbegin(); it != tl.videoTracks().rend(); ++it) {
        const Track& track = **it;
        if (track.type() == TrackType::Camera) continue;
        for (const auto& clip : track.clips_) {
            if (clip->hidden) continue;
            const Clip& c = *clip;

            Value layer = Value::makeObj();
            layer.set("ddd", Value::makeNum(0));
            layer.set("ind", Value::makeNum(index++));
            layer.set("nm", Value::makeStr(c.text.text.empty() ? ("Capa " + std::to_string(c.id)) : c.text.text));
            layer.set("ip", Value::makeNum(frameOf(c.start, fps)));
            layer.set("op", Value::makeNum(frameOf(c.end(), fps)));
            layer.set("st", Value::makeNum(0));

            bool blendKnown = false;
            const int bm = lottieBlendMode(c.blend, &blendKnown);
            if (!blendKnown)
                res.warnings.push_back("El modo de fusión de la capa \"" + c.text.text +
                                       "\" no existe en Lottie: se ha exportado como normal.");
            layer.set("bm", Value::makeNum(bm));

            // Transformación: se compone a mano (Lottie separa posición,
            // escala y ancla; nosotros tenemos un offset único).
            {
                const double W = double(opt.width), H = double(opt.height);
                const double layerStartSec = double(c.start) / 1e6;
                const double cx = W / 2.0 + c.px.evaluate(c.start) * W / 2.0;
                const double cy = H / 2.0 + c.py.evaluate(c.start) * H / 2.0;
                const double ax = c.ax.evaluate(c.start) * W / 2.0;
                const double ay = c.ay.evaluate(c.start) * H / 2.0;
                Value ks = Value::makeObj();
                ks.set("a", vec(ax, ay));
                ks.set("p", vec(cx, cy));
                ks.set("s", vec(c.sx.evaluate(c.start) * 100.0, c.sy.evaluate(c.start) * 100.0));
                ks.set("r", vec(c.rot.evaluate(c.start) * 180.0 / M_PI));
                ks.set("o", vec(c.opacity.evaluate(c.start) * 100.0));
                // Si algo está animado, el bloque pasa a ser una lista de
                // keyframes (Lottie lo llama "multi-dimensional").
                const bool animated = !c.px.keys().empty() || !c.py.keys().empty() ||
                                      !c.sx.keys().empty() || !c.sy.keys().empty() ||
                                      !c.rot.keys().empty() || !c.opacity.keys().empty() ||
                                      !c.ax.keys().empty() || !c.ay.keys().empty();
                if (animated) {
                    // Con animación, la posición y la escala son listas
                    // multidimensionales (los dos componentes en la misma
                    // clave), como las espera Lottie.
                    ks.set("p", propertyToLottie2D(c.px, c.py, fps, layerStartSec, res.warnings, "posición",
                                                  W / 2.0, W / 2.0, H / 2.0, H / 2.0));
                    ks.set("s", propertyToLottie2D(c.sx, c.sy, fps, layerStartSec, res.warnings, "escala"));
                    ks.set("r", propertyToLottie(c.rot, fps, layerStartSec, res.warnings, "giro"));
                    ks.set("o", propertyToLottie(c.opacity, fps, layerStartSec, res.warnings, "opacidad"));
                }
                layer.set("ks", std::move(ks));
            }

            // Una capa de formas se exporta como vectores (tipo 4), no como
            // una imagen rasterizada: pesa menos y se puede editar. El clip
            // de una forma es de tipo "video" ✗, así que esto va antes del
            // switch.
            std::vector<ShapeGroup> shapeGroups;
            const bool isShape = opt.shape && opt.shape(c, shapeGroups) && !shapeGroups.empty();
            if (isShape) {
                layer.set("ty", Value::makeNum(4));   // capa de formas
                layer.set("shapes", lottieShapeTrees(shapeGroups));
            } else
            switch (c.sourceType) {
                case SourceType::Text: {
                    layer.set("ty", Value::makeNum(5));   // capa de texto
                    Value t = Value::makeObj();
                    Value d = Value::makeObj();
                    Value kk = Value::makeArr();
                    Value s = Value::makeObj();
                    s.set("s", Value::makeStr(c.text.text));
                    s.set("f", Value::makeStr(c.text.fontFamily));
                    s.set("t", Value::makeStr(c.text.text));
                    s.set("j", Value::makeNum(0));
                    s.set("tr", Value::makeNum(0));
                    s.set("lh", Value::makeNum(c.text.fontSize.evaluate(c.start) * 1.2));
                    s.set("ls", Value::makeNum(0));
                    s.set("fc", vec3(c.text.color[0], c.text.color[1], c.text.color[2]));
                    kk.push(std::move(s));
                    d.set("k", std::move(kk));
                    t.set("d", std::move(d));
                    t.set("p", Value::makeObj());
                    Value m = Value::makeObj();
                    m.set("g", Value::makeNum(1));
                    t.set("m", std::move(m));
                    layer.set("t", std::move(t));
                    // Márgenes de la composición (grupo 1 = el de la capa).
                    Value lm = Value::makeObj();
                    lm.set("g", Value::makeNum(1));
                    layer.set("m", std::move(lm));
                    break;
                }
                case SourceType::Image: {
                    std::vector<uint8_t> png;
                    std::string ext = "png";
                    if (opt.image && opt.image(c.sourceId, png, ext) && !png.empty()) {
                        layer.set("ty", Value::makeNum(2));   // capa de imagen
                        std::string b64;
                        static const char* kB64 =
                            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
                        for (size_t i = 0; i < png.size(); i += 3) {
                            const uint32_t b0 = png[i], b1 = (i + 1 < png.size() ? png[i + 1] : 0),
                                         b2 = (i + 2 < png.size() ? png[i + 2] : 0);
                            const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
                            b64 += kB64[(triple >> 18) & 63];
                            b64 += kB64[(triple >> 12) & 63];
                            b64 += (i + 1 < png.size()) ? kB64[(triple >> 6) & 63] : '=';
                            b64 += (i + 2 < png.size()) ? kB64[triple & 63] : '=';
                        }
                        Value asset = Value::makeObj();
                        asset.set("id", Value::makeStr("img_" + std::to_string(assetId)));
                        asset.set("w", Value::makeNum(double(opt.width)));
                        asset.set("h", Value::makeNum(double(opt.height)));
                        asset.set("u", Value::makeStr("data:image/" + ext + ";base64," + b64));
                        asset.set("e", Value::makeNum(1));
                        assets.push(std::move(asset));
                        layer.set("refId", Value::makeStr("img_" + std::to_string(assetId)));
                        layer.set("ty", Value::makeNum(2));
                        ++assetId;
                    } else {
                        res.warnings.push_back("Una capa de imagen no se pudo embeber (no se encontraron sus bytes): se ha omitido.");
                        continue;
                    }
                    break;
                }
                case SourceType::Video: {
                    // Lottie no lleva vídeo: la capa se sustituye por un
                    // sólido del tamaño del lienzo y se avisa.
                    res.warnings.push_back("Lottie no admite vídeo: la capa de vídeo se ha exportado como un sólido.");
                    layer.set("ty", Value::makeNum(1));   // capa sólida
                    Value sw = Value::makeNum(double(opt.width));
                    Value sh = Value::makeNum(double(opt.height));
                    Value sc = Value::makeStr("#808080");
                    layer.set("sw", std::move(sw));
                    layer.set("sh", std::move(sh));
                    layer.set("sc", std::move(sc));
                    break;
                }
            }

            if (!c.fxChain.empty())
                res.warnings.push_back("Los efectos de la capa \"" + c.text.text +
                                       "\" no se pueden exportar a Lottie: se han omitido.");
            if (c.maskClipId)
                res.warnings.push_back("Las máscaras de la capa \"" + c.text.text +
                                       "\" no se pueden exportar a Lottie: se han omitido.");

            layers.push(std::move(layer));
            ++res.layers;
        }
    }

    root.set("layers", std::move(layers));
    root.set("assets", std::move(assets));
    res.json = json::dump(root, /*pretty=*/false);
    return res;
}

} // namespace dcore::lottie
