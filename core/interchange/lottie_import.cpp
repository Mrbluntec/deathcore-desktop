#include "lottie_import.h"
#include "../util/pi.h"
#include "lottie_shapes.h"
#include "../serialize/json.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstdio>
#include <functional>
#include <unordered_map>

namespace dcore::lottie {

namespace {

// Los números vienen de un archivo ajeno: el tiempo se acota a ±31 años y el
// lado de un lienzo a lo que una GPU puede tener.
TimeUs usOf(double seconds) {
    const double us = seconds * 1e6;
    if (!(us == us)) return 0;
    return TimeUs(std::llround(std::clamp(us, -1e15, 1e15)));
}
uint32_t sideOf(double v) { return v == v ? uint32_t(std::clamp(v, 1.0, 16384.0)) : 1u; }

using json::Value;

// ── Decodificación base64 ──────────────────────────────────────────────────
int b64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool decodeBase64(const std::string& in, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(in.size() * 3 / 4);
    int buf = 0, bits = 0;
    for (char c : in) {
        if (c == '=' ) break;
        const int v = b64Value(c);
        if (v < 0) continue;   // saltos de línea y espacios
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t((buf >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

// ── Curvas: de Lottie (bezier) a nuestros modos ───────────────────────────
// Una tangente de Lottie es {x, y} (número o lista) normalizado del segmento:
// "o" sale de la clave y "i" entra en la siguiente.
struct Ease { Interp mode = Interp::Linear; float outInf = kDefaultInfluence, inInf = kDefaultInfluence; };

Ease easeFromLottie(const Value* keyframe, bool isHold) {
    if (isHold) return {Interp::Hold};
    const Value* i = keyframe ? keyframe->find("i") : nullptr;
    const Value* o = keyframe ? keyframe->find("o") : nullptr;
    if (!i || !o) return {};
    auto axis = [](const Value* tangent, const char* name, double fallback) {
        const Value* v = tangent->find(name);
        if (!v) return fallback;
        if (v->type != Value::Type::Arr) return v->asNum(fallback);
        return v->arr.empty() ? fallback : v->arr[0].asNum(fallback);
    };
    const double ox = axis(o, "x", 1.0 / 3.0), oy = axis(o, "y", ox);
    const double ix = axis(i, "x", 2.0 / 3.0), iy = axis(i, "y", ix);
    auto is = [](double a, double b) { return std::abs(a - b) < 1e-3; };
    if (is(ox, oy) && is(ix, iy)) return {};
    if (is(ox, 1.0 / 3.0) && is(ix, 2.0 / 3.0)) {
        if (is(oy, 0) && is(iy, 1)) return {Interp::EaseInOut};
        if (is(oy, 0) && is(iy, 0)) return {Interp::EaseIn};
        if (is(oy, 1) && is(iy, 1)) return {Interp::EaseOut};
    }
    // Velocidad cero en las dos claves: es nuestro ease con influencia.
    if (is(oy, 0) && is(iy, 1))
        return {Interp::Bezier, float(std::clamp(ox, 0.0, 1.0)), float(std::clamp(1.0 - ix, 0.0, 1.0))};
    // El resto no tiene equivalente: la curva más parecida.
    if (oy < 0.05 && iy < 0.95) return {Interp::EaseIn};
    if (iy > 0.95 && oy > 0.05) return {Interp::EaseOut};
    return {Interp::EaseInOut};
}

// Una propiedad de Lottie ("k") → las claves de nuestra Property.
//
// `map` convierte el valor de Lottie (un array [x, y] o un número) al
// valor de nuestra propiedad (que es escalar: px, py, sx… van por separado).
//
// Los tiempos de Lottie son LOCALES a la capa (en fotogramas, contados desde
// su "st"), no absolutos: es lo que dice el formato y lo que hacen After
// Effects y LottieFiles. Por eso se resta el arranque de la capa.
void lottieToProperty(const Value* k, Property<float>& prop, double layerStartSec, double fps,
                      double layerStFrames, int component, float scale, float offset) {
    if (!k) return;
    auto valueOf = [&](const Value& v) {
        double x = 0;
        if (v.type == Value::Type::Arr) x = (component < int(v.arr.size())) ? v.arr[size_t(component)].asNum() : 0.0;
        else if (component == 0) x = v.asNum();
        return float(x * scale + offset);
    };
    if (k->type == Value::Type::Arr && !k->arr.empty()) {
        // Valor estático: puede ser un número o un array [x, y].
        prop.setKey(usOf(layerStartSec), valueOf(*k));
        return;
    }
    if (k->type != Value::Type::Obj) return;
    const Value* keys = k->find("k");
    if (!keys) return;
    // Valor ESTÁTICO (no una lista de claves). Lottie lo escribe como
    // {"k":0} para escalares y {"k":[x,y]} para vectores; sin esto no se
    // generaba ninguna clave y la capa se quedaba en el centro, con la Y a 0.
    if (keys->type == Value::Type::Num ||
        (keys->type == Value::Type::Arr && (!keys->arr.empty() &&
                                            keys->arr[0].type != Value::Type::Obj))) {
        prop.setKey(usOf(layerStartSec), valueOf(*keys));
        return;
    }
    if (keys->type != Value::Type::Arr) return;
    for (const Value& kf : keys->arr) {
        const double t = kf.find("t") ? kf.find("t")->asNum() : 0.0;
        const Value* sv = kf.find("s");
        if (!sv) continue;
        const bool hold = kf.find("h") && kf.find("h")->asNum() != 0;
        const Ease ease = easeFromLottie(&kf, hold);
        const double local = (t - layerStFrames) / (fps > 0 ? fps : 30.0);
        const TimeUs at = usOf(layerStartSec + local);
        prop.setKey(at, valueOf(*sv), ease.mode);
        if (ease.mode == Interp::Bezier) {
            auto all = prop.keys();
            for (auto& k : all)
                if (k.t == at) { k.outInf = ease.outInf; k.inInf = ease.inInf; }
            prop.setKeys(std::move(all));
        }
    }
}

// El primer valor de una propiedad de Lottie (estático o el de su primer
// keyframe), en unidades crudas. Se usa para componer transformadas.
// El primer valor de una propiedad de Lottie, en su componente (0 = x, 1 = y).
//
// Una propiedad ("k") puede ser:
//   · un número:            "k": 0
//   · un array de valores:  "k": [960, 540]
//   · una lista de claves:  "k": [{"t":0,"s":[960,540]}, …]
// y en los tres casos el componente indexa donde toca.
double staticComponent(const Value* k, int component) {
    if (!k) return 0.0;
    if (k->type == Value::Type::Num) return component == 0 ? k->asNum() : 0.0;
    if (k->type == Value::Type::Arr) {
        if (!k->arr.empty() && k->arr[0].type == Value::Type::Obj) {
            // Lista de keyframes: el valor del primero ("s").
            const Value* sv = k->arr[0].find("s");
            if (!sv) return 0.0;
            if (sv->type == Value::Type::Arr)
                return (component < int(sv->arr.size())) ? sv->arr[size_t(component)].asNum() : 0.0;
            return component == 0 ? sv->asNum() : 0.0;
        }
        // Array de valores: el componente indexa en el array.
        return (component < int(k->arr.size())) ? k->arr[size_t(component)].asNum() : 0.0;
    }
    if (k->type != Value::Type::Obj) return 0.0;
    const Value* keys = k->find("k");
    if (!keys) return 0.0;
    return staticComponent(keys, component);
}


std::string assetFileName(const std::string& id) {
    std::string out = "lottie_";
    for (char c : id) out += (std::isalnum((unsigned char)c) ? c : '_');
    return out + ".png";
}


// ── Transformada afín 2D (para aplanar precomposiciones) ──────────────────
// Lottie compone cada capa con posición, ancla, escala, giro y opacidad. Al
// aplanar una precomposición hay que aplicar la transformada de la capa
// precomp a la de cada capa que contiene.
struct Affine {
    // x' = a*x + c*y + e ;  y' = b*x + d*y + f
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    static Affine translate(double x, double y) { Affine m; m.e = x; m.f = y; return m; }
    static Affine scale(double sx, double sy) { Affine m; m.a = sx; m.d = sy; return m; }
    static Affine rotate(double deg) {
        const double r = deg * M_PI / 180.0;
        Affine m; m.a = std::cos(r); m.b = std::sin(r); m.c = -std::sin(r); m.d = std::cos(r);
        return m;
    }
    // Esta ∘ otra: primero "a", luego "esta".
    Affine then(const Affine& o) const {
        Affine m;
        m.a = a * o.a + c * o.b;  m.b = b * o.a + d * o.b;
        m.c = a * o.c + c * o.d;  m.d = b * o.c + d * o.d;
        m.e = a * o.e + c * o.f + e;  m.f = b * o.e + d * o.f + f;
        return m;
    }
    void apply(double& x, double& y) const {
        const double nx = a * x + c * y + e;
        const double ny = b * x + d * y + f;
        x = nx; y = ny;
    }
    bool isIdentity() const {
        return std::abs(a - 1.0) < 1e-12 && std::abs(b) < 1e-12 &&
               std::abs(c) < 1e-12 && std::abs(d - 1.0) < 1e-12 &&
               std::abs(e) < 1e-9 && std::abs(f) < 1e-9;
    }
};

// Componer la transformada del PADRE sobre un clip ya construido.
//
// El clip aplica T(p)·R(r)·S(s)·T(-a) (ver Clip::buildTransform). La
// composición Q·(...)+t del padre se puede repartir así sin tocar el ancla:
//
//   p' = Q·p + t              (la posición, ya en píxeles)
//   r' = r + giro(Q)          (el giro se suma)
//   s' = s · escala(Q)        (la escala se multiplica)
//
// Es exacto cuando el padre gira o escala de forma uniforme, que es el caso
// normal de una precomposición; con giro y escala no uniforme a la vez queda
// una cizalla que nuestro modelo (sin skew) no puede representar y se
// descarta. Las claves conservan su tiempo y su curva.
//
// `positionBaked`: las capas de FORMA ya llevan su posición fundida en los
// vértices (la imagen es del tamaño del lienzo), así que solo se les compone
// la opacidad; mover también su p/giro/escala las desplazaría dos veces.
void composeParent(Clip& clip, const Affine& parent, double parentOpacity,
                   double w, double h, bool positionBaked) {
    if (!positionBaked && !parent.isIdentity() && w > 0 && h > 0) {
        auto keyAt = [](const Property<float>& prop, TimeUs t, float value) {
            Property<float>::Key out{t, value};
            for (const auto& k : prop.keys())
                if (k.t == t) { out = k; out.value = value; }
            return out;
        };
        std::vector<TimeUs> times;
        for (const auto& k : clip.px.keys()) times.push_back(k.t);
        for (const auto& k : clip.py.keys()) times.push_back(k.t);
        if (times.empty()) times.push_back(clip.start);
        std::sort(times.begin(), times.end());
        times.erase(std::unique(times.begin(), times.end()), times.end());
        std::vector<Property<float>::Key> nx, ny;
        nx.reserve(times.size());
        ny.reserve(times.size());
        for (TimeUs t : times) {
            // NDC → píxeles (la misma conversión que lottieToProperty).
            double x = (double(clip.px.evaluate(t)) + 1.0) * w / 2.0;
            double y = (double(clip.py.evaluate(t)) + 1.0) * h / 2.0;
            parent.apply(x, y);
            nx.push_back(keyAt(clip.px, t, float(x * 2.0 / w - 1.0)));
            ny.push_back(keyAt(clip.py, t, float(y * 2.0 / h - 1.0)));
        }
        clip.px.setKeys(std::move(nx));
        clip.py.setKeys(std::move(ny));

        const double parentRot = std::atan2(parent.b, parent.a);
        const double parentSx = std::hypot(parent.a, parent.b);
        const double parentSy = parentSx > 1e-12
            ? (parent.a * parent.d - parent.b * parent.c) / parentSx : 1.0;

        auto addRotation = [&](Property<float>& prop) {
            auto keys = prop.keys();
            if (keys.empty()) {
                if (std::abs(parentRot) > 1e-9)
                    keys.push_back({clip.start, prop.evaluate(clip.start) + float(parentRot), Interp::Linear});
            } else {
                for (auto& k : keys) k.value += float(parentRot);
            }
            prop.setKeys(std::move(keys));
        };
        auto mulScale = [&](Property<float>& prop, double factor) {
            if (std::abs(factor - 1.0) < 1e-9) return;
            auto keys = prop.keys();
            if (keys.empty())
                keys.push_back({clip.start, float(double(prop.evaluate(clip.start)) * factor), Interp::Linear});
            else
                for (auto& k : keys) k.value = float(double(k.value) * factor);
            prop.setKeys(std::move(keys));
        };
        addRotation(clip.rot);
        mulScale(clip.sx, parentSx);
        mulScale(clip.sy, parentSy);
    }

    // La opacidad se multiplica siempre (una precomp al 50 % apaga a sus
    // hijos, tengan o no su propia opacidad).
    if (parentOpacity < 1.0 - 1e-9) {
        auto keys = clip.opacity.keys();
        if (keys.empty())
            keys.push_back({clip.start, float(std::clamp(parentOpacity, 0.0, 1.0)), Interp::Linear});
        else
            for (auto& k : keys)
                k.value = float(std::clamp(double(k.value) * parentOpacity, 0.0, 1.0));
        clip.opacity.setKeys(std::move(keys));
    }
}

} // namespace

ImportResult importLottie(const std::string& jsonText, const ImportOptions& opt) {
    ImportResult res;

    Value doc;
    try {
        doc = json::parse(jsonText);
    } catch (const std::exception& e) {
        res.warnings.push_back(std::string("El archivo no es JSON válido: ") + e.what());
        return res;
    }
    if (doc.type != Value::Type::Obj) {
        res.warnings.push_back("El archivo no es un documento Lottie.");
        return res;
    }

    const double fps = doc.find("fr") ? doc.find("fr")->asNum(30) : 30.0;
    const uint32_t w = sideOf(doc.find("w") ? doc.find("w")->asNum(1920) : 1920);
    const uint32_t h = sideOf(doc.find("h") ? doc.find("h")->asNum(1080) : 1080);
    const double ip = doc.find("ip") ? doc.find("ip")->asNum(0) : 0;
    const double op = doc.find("op") ? doc.find("op")->asNum(0) : 0;
    res.width = w;
    res.height = h;
    res.fps = fps;
    res.durationUs = usOf((op - ip) / (fps > 0 ? fps : 30));

    // Los assets embebidos: "u" es un data URI.
    std::vector<std::pair<std::string, std::string>> assetFiles;   // id de Lottie → ruta
    if (const Value* assets = doc.find("assets")) {
        for (const Value& a : assets->arr) {
            const Value* id = a.find("id");
            const Value* u = a.find("u");
            if (!id || !u || u->type != Value::Type::Str) continue;
            const std::string& uri = u->asStr();
            const size_t comma = uri.find(',');
            if (comma == std::string::npos) continue;
            std::vector<uint8_t> bytes;
            if (!decodeBase64(uri.substr(comma + 1), bytes)) continue;
            if (opt.assetDir.empty() || !opt.registerSource) continue;
            const std::string path = opt.assetDir + "/" + assetFileName(id->asStr());
            std::ofstream f(path, std::ios::binary);
            if (!f) continue;
            f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            f.close();
            assetFiles.emplace_back(id->asStr(), path);
        }
    }

    auto tl = std::make_unique<Timeline>();

    // Las precomposiciones: sus capas se importan en el espacio del padre
    // (APLANADAS). Nuestro modelo de comp es del lado de la aplicación, no
    // del núcleo, así que aplanar es la única forma de meter su contenido.
    std::unordered_map<std::string, const Value*> precomps;   // id → asset con "layers"
    if (const Value* assets = doc.find("assets")) {
        for (const Value& a : assets->arr) {
            const Value* id = a.find("id");
            const Value* ls = a.find("layers");
            if (id && ls && ls->type == Value::Type::Arr) precomps[id->asStr()] = &a;
        }
    }

    // Importa un conjunto de capas, con la transformada del padre (identity
    // en la raíz). Recursivo: una precomposición llama a esta función con
    // sus propias capas.
    std::function<void(const Value& layers, const Affine& parent, double parentOpacity)> importLayers =
        [&](const Value& layers, const Affine& parent, double parentOpacity) {
        for (auto it = layers.arr.rbegin(); it != layers.arr.rend(); ++it) {
            const Value& L = *it;
            const int ty = L.find("ty") ? L.find("ty")->asInt<int>() : 0;
            const double lIp = L.find("ip") ? L.find("ip")->asNum(ip) : ip;
            const double lOp = L.find("op") ? L.find("op")->asNum(op) : op;
            if (lOp <= lIp) continue;

            // La transformada de la capa, en el espacio de su padre.
            const Value* ks = L.find("ks");
            const Value* kp = ks ? ks->find("p") : nullptr;
            const Value* ka = ks ? ks->find("a") : nullptr;
            const Value* ksc = ks ? ks->find("s") : nullptr;
            const Value* kr = ks ? ks->find("r") : nullptr;
            const Value* ko = ks ? ks->find("o") : nullptr;
            const double tx = staticComponent(kp, 0), ty2 = staticComponent(kp, 1);
            const double tanx = staticComponent(ka, 0), tany = staticComponent(ka, 1);
            // Lottie da la escala y la opacidad en PORCENTAJE (100 = 1).
            const double tsx = ksc ? staticComponent(ksc, 0) : 100.0;
            const double tsy = ksc ? staticComponent(ksc, 1) : 100.0;
            const double trot = staticComponent(kr, 0);
            const double topa = ko ? staticComponent(ko, 0) / 100.0 : 1.0;
            // La transformada completa de la capa, compuesta con la del padre
            // (para las precomposiciones aplanadas).
            const Affine local = Affine::translate(tx, ty2)
                                   .then(Affine::rotate(trot))
                                   .then(Affine::scale(tsx / 100.0, tsy / 100.0))
                                   .then(Affine::translate(-tanx, -tany));
            const Affine world = parent.then(local);
            // El origen de la capa (su punto 0,0 en su espacio) lleva al
            // sitio en el padre: se aplica la transformada al ORIGEN, no a la
            // posición (que ya está dentro de la transformada: aplicarla dos
            // veces desplazaba la capa al doble).
            double px = 0, py = 0;
            world.apply(px, py);
            const double opacity = parentOpacity * topa;

            // ── precomposición: se aplana ───────────────────────────────
            if (ty == 0) {
                const Value* refId = L.find("refId");
                auto pit = refId ? precomps.find(refId->asStr()) : precomps.end();
                if (pit == precomps.end()) {
                    res.warnings.push_back("Una precomposición no se ha encontrado en el documento: se ha omitido.");
                    continue;
                }
                const Value* sub = pit->second->find("layers");
                if (!sub) continue;
                // Las capas de dentro se mueven en el espacio del padre: su
                // transformada completa es la que acabamos de calcular.
                importLayers(*sub, world, opacity);
                continue;
            }

            auto clip = std::make_unique<Clip>();
            // Una capa puede empezar antes que la composición: el clip se
            // recorta en el cero y las claves conservan su instante real.
            const TimeUs layerStart = usOf((lIp - ip) / (fps > 0 ? fps : 30));
            const TimeUs layerEnd = usOf((lOp - ip) / (fps > 0 ? fps : 30));
            clip->start = std::max<TimeUs>(0, layerStart);
            clip->duration = layerEnd - clip->start;
            if (clip->duration <= 0) continue;   // nunca llega a verse
            clip->in = 0;
            // Lottie: posición en píxeles del padre; nosotros: offset NDC.
            // Con keyframes: la animación de la capa se conserva.
            const double startSec = double(layerStart) / 1e6;
            const double lSt = L.find("st") ? L.find("st")->asNum(lIp) : lIp;
            lottieToProperty(kp, clip->px, startSec, fps, lSt, 0, float(2.0 / double(w)), -1.f);
            lottieToProperty(kp, clip->py, startSec, fps, lSt, 1, float(2.0 / double(h)), -1.f);
            // El ancla es un DESPLAZAMIENTO respecto de la posición, no una
            // coordenada: va sin el -1 (0 = sin desplazamiento). Con el -1,
            // un ancla 0 en una capa escalada la movía media pantalla.
            lottieToProperty(ka, clip->ax, startSec, fps, lSt, 0, float(2.0 / double(w)), 0.f);
            lottieToProperty(ka, clip->ay, startSec, fps, lSt, 1, float(2.0 / double(h)), 0.f);
            lottieToProperty(ksc, clip->sx, startSec, fps, lSt, 0, 0.01f, 0.f);
            lottieToProperty(ksc, clip->sy, startSec, fps, lSt, 1, 0.01f, 0.f);
            lottieToProperty(kr, clip->rot, startSec, fps, lSt, 0, float(M_PI / 180.0), 0.f);
            lottieToProperty(ko, clip->opacity, startSec, fps, lSt, 0, 0.01f, 0.f);
            // Una precomposición aplanada deja su transformada en las capas
            // que contiene. Las capas de forma ya llevan la posición fundida
            // en los vértices: solo se les compone la opacidad.
            composeParent(*clip, parent, parentOpacity, double(w), double(h), ty == 4);

            if (ty == 1) {
                // Sólida: un rectángulo de color. Nuestro modelo no tiene
                // "sólida", así que se genera la imagen y se importa como
                // imagen (la app lo hace con makeSolid).
                uint32_t r = 0, g = 0, b = 0;
                double sw = double(w), sh = double(h);
                if (const Value* sc = L.find("sc")) {
                    if (sc->type == Value::Type::Str) {
                        // "#rrggbb" (Lottie también admite "rgb(r,g,b)").
                        const std::string col = sc->asStr();
                        if (col.size() >= 7 && col[0] == '#') {
                            auto hex = [&](size_t i) {
                                auto d = [](char x) { return (x >= '0' && x <= '9') ? int(x - '0') : int((x | 32) - 'a' + 10); };
                                return uint32_t(d(col[i]) * 16 + d(col[i + 1]));
                            };
                            r = hex(1); g = hex(3); b = hex(5);
                        }
                    }
                }
                if (const Value* swv = L.find("sw")) sw = swv->asNum(sw);
                if (const Value* shv = L.find("sh")) sh = shv->asNum(sh);
                if (!opt.makeSolid) {
                    res.warnings.push_back("Una capa sólida necesita generar su imagen: se ha omitido.");
                    continue;
                }
                const uint32_t src = opt.makeSolid(r, g, b, sideOf(sw), sideOf(sh));
                if (!src) {
                    res.warnings.push_back("No se pudo crear la imagen de una capa sólida: se ha omitido.");
                    continue;
                }
                clip->sourceType = SourceType::Image;
                clip->sourceId = src;
            } else if (ty == 2) {
                clip->sourceType = SourceType::Image;
                const Value* refId = L.find("refId");
                if (!refId) {
                    res.warnings.push_back("Una capa de imagen no tiene asset: se ha omitido.");
                    continue;
                }
                bool found = false;
                for (const auto& [id, path] : assetFiles) {
                    if (id != refId->asStr()) continue;
                    found = true;
                    if (opt.registerSource) {
                        clip->sourceId = opt.registerSource(path);
                        if (!clip->sourceId) {
                            res.warnings.push_back("No se pudo registrar la imagen de una capa: se ha omitido.");
                            found = false;
                        }
                    } else {
                        res.warnings.push_back("Las capas de imagen necesitan registrar el archivo: se han omitido.");
                        found = false;
                    }
                    break;
                }
                if (!found) continue;
            } else if (ty == 4) {
                // Formas vectoriales: se parsean y se las dibuja (la app lo
                // hace con QPainter y devuelve el medio creado).
                const Value* shapes = L.find("shapes");
                if (!shapes || shapes->type != Value::Type::Arr) {
                    res.warnings.push_back("Una capa de formas no tiene trazados: se ha omitido.");
                    continue;
                }
                if (!opt.makeShape) {
                    res.warnings.push_back("Las formas vectoriales necesitan dibujarse: se han omitido.");
                    continue;
                }
                ShapeSet set = parseShapes(*shapes);
                if (set.draws.empty()) {
                    res.warnings.push_back("Una capa de formas no tiene nada que dibujar: se ha omitido.");
                    continue;
                }
                if (set.hasUnsupported)
                    res.warnings.push_back("Una capa de formas usa un operador que no se admite todavía («" +
                                           set.unsupportedName + "»): se dibuja sin él.");
                // La posición de la capa se HORNEA en el dibujo: en Lottie las
                // formas viven en el espacio de la capa y la transformada de la
                // capa las lleva al sitio. Como aquí el dibujo se rasteriza
                // en una imagen del tamaño de la composición, la posición se
                // aplica a los vértices y el clip se deja en el centro (si se
                // aplicara también como desplazamiento, saldría dos veces).
                for (auto& d : set.draws) {
                    for (auto& v : d.path.vertices) { v.x += float(px); v.y += float(py); }
                    // La fusión de caminos lleva sus operandos aparte: también
                    // tienen que moverse con la capa.
                    for (auto& op : d.operands)
                        for (auto& v : op.vertices) { v.x += float(px); v.y += float(py); }
                    // Y el degradado, que vive en el espacio de la capa.
                    d.gradient.x0 += float(px); d.gradient.y0 += float(py);
                    d.gradient.x1 += float(px); d.gradient.y1 += float(py);
                }
                const uint32_t src = opt.makeShape(set, sideOf(double(w)), sideOf(double(h)));
                if (!src) {
                    res.warnings.push_back("No se pudieron dibujar las formas de una capa: se ha omitido.");
                    continue;
                }
                clip->sourceType = SourceType::Image;
                clip->sourceId = src;
                // El clip queda centrado: la posición ya está en el dibujo.
                clip->px.setKeys({{clip->start, 0.f, Interp::Linear}});
                clip->py.setKeys({{clip->start, 0.f, Interp::Linear}});
                clip->ax.setKeys({{clip->start, 0.f, Interp::Linear}});
                clip->ay.setKeys({{clip->start, 0.f, Interp::Linear}});
            } else if (ty == 5) {
                clip->sourceType = SourceType::Text;
                const Value* t = L.find("t");
                const Value* d = t ? t->find("d") : nullptr;
                const Value* k = d ? d->find("k") : nullptr;
                if (k && k->type == Value::Type::Arr && !k->arr.empty()) {
                    const Value* sv = k->arr[0].find("s");
                    if (sv) {
                        if (sv->type == Value::Type::Str) {
                            clip->text.text = sv->asStr();
                        } else {
                            if (const Value* txt = sv->find("s")) clip->text.text = txt->asStr();
                            if (const Value* f = sv->find("f")) clip->text.fontFamily = f->asStr();
                            if (const Value* sz = sv->find("sz"))
                                clip->text.fontSize.setKey(clip->start, float(sz->asNum(48)));
                        }
                    }
                }
            } else {
                res.warnings.push_back("Un tipo de capa que no se conoce (" + std::to_string(ty) + "): se ha omitido.");
                continue;
            }

            if (L.find("bm") && L.find("bm")->asNum() != 0)
                res.warnings.push_back("El modo de fusión de una capa no se ha importado.");

            // Cada capa importada va a su propia pista (como las capas de
            // Lottie, que son independientes y pueden solaparse).
            const TrackType tt = (ty == 5) ? TrackType::Text : TrackType::Secondary;
            const TrackId track = tl->addVideoTrack(tt);   // siempre crea la pista
            tl->addClip(track, std::move(clip), /*audio*/false, /*overwrite*/false);
            ++res.layers;
        }
    };

    const Value* layers = doc.find("layers");
    if (!layers || layers->type != Value::Type::Arr) {
        res.warnings.push_back("El documento no tiene capas.");
    } else {
        // En Lottie la PRIMERA capa de la lista es la de encima; en nuestro
        // modelo, la primera pista es la de abajo → se recorre al revés.
        importLayers(*layers, Affine{}, 1.0);
    }

    res.timeline = std::move(tl);
    return res;
}

} // namespace dcore::lottie
