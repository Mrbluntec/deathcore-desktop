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

Tangent tangentFor(Interp mode) {
    switch (mode) {
        case Interp::Linear:     return {1.0 / 3.0, 0.0, 2.0 / 3.0, 0.0};
        case Interp::EaseInOut: return {0.42, 0.0, 0.58, 1.0};
        case Interp::EaseIn:    return {0.42, 0.0, 1.0, 1.0};
        case Interp::EaseOut:   return {0.0, 0.0, 0.58, 1.0};
        default:                return {0.42, 0.0, 0.58, 1.0};
    }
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
                const Tangent t = tangentFor(keys[i].mode);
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
    // primera capa de la lista es la de ENCIMA.
    for (auto it = tl.videoTracks().rbegin(); it != tl.videoTracks().rend(); ++it) {
        const Track& track = **it;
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
                    // Con animación, cada componente es su propia lista de
                    // keyframes dentro de un array multidimensional.
                    ks.set("p", propertyToLottie(c.px, fps, layerStartSec, res.warnings, "posición"));
                    ks.set("s", propertyToLottie(c.sx, fps, layerStartSec, res.warnings, "escala"));
                    ks.set("r", propertyToLottie(c.rot, fps, layerStartSec, res.warnings, "giro"));
                    ks.set("o", propertyToLottie(c.opacity, fps, layerStartSec, res.warnings, "opacidad"));
                }
                layer.set("ks", std::move(ks));
            }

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
