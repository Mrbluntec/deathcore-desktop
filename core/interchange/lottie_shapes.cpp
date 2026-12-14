#include "lottie_shapes.h"
#include "../util/pi.h"
#include "path_trim.h"
#include "../serialize/json.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace dcore::lottie {

namespace {

using json::Value;

// Una transformada 2D (la de un grupo o la de un trazado).
struct Xf {
    float x = 0, y = 0;      // posición
    float ax = 0, ay = 0;    // ancla
    float sx = 1, sy = 1;    // escala
    float rot = 0;           // giro (grados)
    float op = 1;            // opacidad

    void apply(float& px, float& py) const {
        float dx = px - ax, dy = py - ay;
        dx *= sx; dy *= sy;
        const double r = rot * M_PI / 180.0;
        const double c = std::cos(r), s = std::sin(r);
        const double rx = dx * c - dy * s, ry = dx * s + dy * c;
        px = float(rx) + x;
        py = float(ry) + y;
    }
    Xf then(const Xf& o) const {
        Xf m;
        // this ∘ other: primero "other", luego "this".
        m.x = x + o.x; m.y = y + o.y;
        m.ax = ax; m.ay = ay;
        m.sx = sx * o.sx; m.sy = sy * o.sy;
        m.rot = rot + o.rot;
        m.op = op * o.op;
        return m;
    }
};

// El valor de una propiedad de Lottie ("k"), que puede ser estático o una
// lista de keyframes. Para la forma nos vale el primero.
double propValue(const Value* k, double def = 0.0) {
    if (!k) return def;
    if (k->type == Value::Type::Num) return k->asNum(def);
    if (k->type == Value::Type::Arr && !k->arr.empty()) {
        const Value& v = k->arr[0];
        if (v.type == Value::Type::Num) return v.asNum(def);
        if (v.type == Value::Type::Arr && !v.arr.empty()) return v.arr[0].asNum(def);
        return def;
    }
    if (k->type == Value::Type::Obj) {
        const Value* kk = k->find("k");
        if (kk) return propValue(kk, def);
    }
    return def;
}

Value* propRaw(const Value* k) {
    if (!k) return nullptr;
    if (k->type == Value::Type::Obj) {
        const Value* kk = k->find("k");
        if (!kk) return nullptr;
        if (kk->type == Value::Type::Obj) return propRaw(kk);
        return const_cast<Value*>(kk);
    }
    return const_cast<Value*>(k);
}

uint32_t colorOf(const Value* k) {
    if (!k) return 0;
    const Value* raw = propRaw(k);
    if (!raw || raw->type != Value::Type::Arr || raw->arr.empty()) return 0;
    // Lottie: 0..1 por canal.
    const double r = raw->arr[0].asNum(0);
    const double g = raw->arr.size() > 1 ? raw->arr[1].asNum(0) : 0;
    const double b = raw->arr.size() > 2 ? raw->arr[2].asNum(0) : 0;
    auto q = [](double v) { return uint32_t(std::clamp(v, 0.0, 1.0) * 255.0 + 0.5); };
    return (q(r) << 16) | (q(g) << 8) | q(b);
}

// El degradado de un "gf"/"gs": sus paradas de color y sus puntos.
// El formato de Lottie: "g": {"p":<n_paradas de COLOR>, "k": {"a":0, "k":[...]}}
// y el array plano lleva PRIMERO las paradas de color (pos, r, g, b) y
// DESPUÉS, si las hay, las de opacidad (pos, alfa) ✓. Sin "p" (documentos
// hechos a mano), se leen grupos de 4 y no hay cola de opacidad.
Gradient gradientOf(const Value& item) {
    Gradient g;
    const Value* gr = item.find("g");
    if (!gr) return g;
    // El tipo: 1 = lineal, 2 = radial.
    const double type = propValue(item.find("t"), 1);
    g.kind = (type == 2) ? Gradient::Kind::Radial : Gradient::Kind::Linear;
    g.opacity = float(propValue(item.find("o"), 100.0) / 100.0);
    // Las paradas.
    const Value* k = gr->find("k");
    const Value* raw = propRaw(k);
    if (raw && raw->type == Value::Type::Arr) {
        // Cuántas paradas de COLOR hay: lo dice "p" (por eso los archivos de
        // After Effects llevan la cola de opacidad sin confundirse ✓).
        const double pCount = propValue(gr->find("p"), 0.0);
        const size_t colorStops = pCount > 0.5
            ? std::min<size_t>(size_t(pCount + 0.5), raw->arr.size() / 4)
            : std::max<size_t>(raw->arr.size() / 4, 0);
        // Los colores van en un array PLANO de grupos de 4: posición, r, g, b
        // (0..1 por canal, como en el resto de Lottie).
        for (size_t i = 0; i < colorStops; i += 1) {
            const size_t at = i * 4;
            if (at + 3 >= raw->arr.size()) break;
            GradientStop st;
            st.pos = float(raw->arr[at].asNum(0));
            auto ch = [&](size_t k) {
                return uint32_t(std::clamp(raw->arr[at + k].asNum(0), 0.0, 1.0) * 255.0 + 0.5);
            };
            st.color = (ch(1) << 16) | (ch(2) << 8) | ch(3);
            g.stops.push_back(st);
        }
        // La cola de opacidad: pares (pos, alfa) con posiciones PROPIAS — no
        // emparejadas con las de color —, así que se interpola la rampa en la
        // posición de cada parada de color ✓ (como hace lottie-web ✓). Los
        // archivos sin cola dejan las paradas a alfa 1 ✓.
        struct OpStop { float pos, alpha; };
        OpStop ops[16];
        size_t m = 0;
        for (size_t j = colorStops * 4; j + 1 < raw->arr.size() && m < 16; m += 1, j += 2) {
            ops[m] = {float(std::clamp(raw->arr[j].asNum(0.0), 0.0, 1.0)),
                      float(std::clamp(raw->arr[j + 1].asNum(1.0), 0.0, 1.0))};
        }
        if (m > 0) {
            for (GradientStop& st : g.stops) {
                size_t k2 = 0;
                while (k2 < m && ops[k2].pos < st.pos) ++k2;
                st.alpha = k2 == 0 ? ops[0].alpha
                         : k2 == m ? std::clamp(ops[m - 1].alpha, 0.f, 1.f)
                         : [&] {
                             const float f = (st.pos - ops[k2 - 1].pos) / std::max(ops[k2].pos - ops[k2 - 1].pos, 1e-6f);
                             return std::clamp(ops[k2 - 1].alpha + (ops[k2].alpha - ops[k2 - 1].alpha) * f, 0.f, 1.f);
                         }();
            }
        }
    }
    // Los puntos: "s" (empiece) y "e" (fin). En un degradado radial, "s" es
    // el centro y "e" el radio (en la x).
    auto pointOf = [&](const char* key, float& x, float& y) {
        const Value* p = item.find(key);
        const Value* r = p ? propRaw(p) : nullptr;
        if (r && r->type == Value::Type::Arr && r->arr.size() >= 2) {
            x = float(r->arr[0].asNum(0));
            y = float(r->arr[1].asNum(0));
        }
    };
    pointOf("s", g.x0, g.y0);
    pointOf("e", g.x1, g.y1);
    return g;
}

Xf transformOf(const Value& item) {
    Xf x;
    if (const Value* p = item.find("p")) {
        const Value* raw = propRaw(p);
        if (raw && raw->type == Value::Type::Arr && raw->arr.size() >= 2) {
            x.x = float(raw->arr[0].asNum(0));
            x.y = float(raw->arr[1].asNum(0));
        }
    }
    if (const Value* a = item.find("a")) {
        const Value* raw = propRaw(a);
        if (raw && raw->type == Value::Type::Arr && raw->arr.size() >= 2) {
            x.ax = float(raw->arr[0].asNum(0));
            x.ay = float(raw->arr[1].asNum(0));
        }
    }
    if (const Value* s = item.find("s")) {
        const Value* raw = propRaw(s);
        if (raw && raw->type == Value::Type::Arr && raw->arr.size() >= 2) {
            x.sx = float(raw->arr[0].asNum(100)) / 100.f;
            x.sy = float(raw->arr[1].asNum(100)) / 100.f;
        }
    }
    x.rot = float(propValue(item.find("r")));
    x.op = float(propValue(item.find("o"), 100.0)) / 100.f;
    return x;
}

// Un trazado de Bézier: "v" son los puntos, "i" las tangentes de entrada y
// "o" las de salida (relativas al punto).
ShapePath pathOf(const Value& item) {
    ShapePath out;
    const Value* ks = item.find("ks");
    if (!ks) return out;
    const Value* k = ks->find("k");
    if (!k || k->type != Value::Type::Obj) return out;
    const Value* v = k->find("v");
    const Value* i = k->find("i");
    const Value* o = k->find("o");
    if (!v || v->type != Value::Type::Arr) return out;
    const bool closed = k->find("c") && k->find("c")->asNum() != 0;
    for (size_t n = 0; n < v->arr.size(); ++n) {
        const Value& p = v->arr[n];
        if (p.type != Value::Type::Arr || p.arr.size() < 2) continue;
        ShapeVertex vtx;
        vtx.x = float(p.arr[0].asNum());
        vtx.y = float(p.arr[1].asNum());
        vtx.closed = closed;
        if (i && i->type == Value::Type::Arr && n < i->arr.size() && i->arr[n].type == Value::Type::Arr && i->arr[n].arr.size() >= 2) {
            vtx.inX = float(i->arr[n].arr[0].asNum());
            vtx.inY = float(i->arr[n].arr[1].asNum());
        }
        if (o && o->type == Value::Type::Arr && n < o->arr.size() && o->arr[n].type == Value::Type::Arr && o->arr[n].arr.size() >= 2) {
            vtx.outX = float(o->arr[n].arr[0].asNum());
            vtx.outY = float(o->arr[n].arr[1].asNum());
        }
        out.vertices.push_back(vtx);
    }
    return out;
}

// Rectángulo o elipse: se convierten en un trazado de 4 (o 32) puntos.
ShapePath rectOf(const Value& item, bool ellipse) {
    ShapePath out;
    const Value* p = item.find("p");
    const Value* s = item.find("s");
    const double cx = propValue(p ? p->find("k") : nullptr, 0);
    const double cy = propValue(p ? p->find("k") : nullptr, 0);
    double w = 0, h = 0;
    if (s) {
        const Value* raw = propRaw(s);
        if (raw && raw->type == Value::Type::Arr && raw->arr.size() >= 2) {
            w = raw->arr[0].asNum(0);
            h = raw->arr[1].asNum(0);
        }
    }
    const double x0 = cx - w / 2, y0 = cy - h / 2, x1 = cx + w / 2, y1 = cy + h / 2;
    if (!ellipse) {
        // Las esquinas redondeadas no se implementan: el rectángulo va recto.
        out.vertices.push_back({float(x0), float(y0), 0, 0, 0, 0, true});
        out.vertices.push_back({float(x1), float(y0), 0, 0, 0, 0, true});
        out.vertices.push_back({float(x1), float(y1), 0, 0, 0, 0, true});
        out.vertices.push_back({float(x0), float(y1), 0, 0, 0, 0, true});
        return out;
    }
    // Elipse: 32 segmentos.
    const int N = 32;
    for (int n = 0; n < N; ++n) {
        const double a = 2.0 * M_PI * n / N;
        out.vertices.push_back({float(cx + std::cos(a) * w / 2), float(cy + std::sin(a) * h / 2), 0, 0, 0, 0, true});
    }
    return out;
}


// Un modificador de grupo (recorte de trazados, repetidor, esquinas
// redondeadas). Se aplica a los trazados que vienen DESPUÉS en la lista, que
// es como After Effects los exporta (el modificador va arriba en el grupo).
struct Modifier {
    enum class Kind { Repeater, Trim, RoundCorners, Merge };
    Kind kind = Kind::Repeater;
    // Repetidor
    int count = 1;
    double offsetDeg = 0;
    Xf transform;              // la transformada de cada copia
    // Recorte de trazados
    double trimStart = 0, trimEnd = 100, trimOffsetDeg = 0;
    // Esquinas redondeadas
    double radius = 0;
    // Fusión de caminos (operación booleana)
    int mergeOp = 1;   // 1 unión, 2 resta, 3 intersección, 4 exclusión
};

struct Style {
    bool hasFill = false, hasStroke = false;
    uint32_t fillColor = 0, strokeColor = 0;
    float fillOpacity = 1.f, strokeOpacity = 1.f, strokeWidth = 1.f;
    // Si hay degradado, sustituye al color plano del relleno o del trazo.
    bool hasFillGradient = false, hasStrokeGradient = false;
    Gradient fillGradient, strokeGradient;
};


// El repetidor: copia el trazado N veces, cada copia con su transformada
// (posición, giro y escala relativas al original).
void applyRepeater(ShapePath& path, const Modifier& mod) {
    if (mod.count <= 1) return;
    const ShapePath original = path;
    path.vertices.clear();
    for (int n = 0; n < mod.count; ++n) {
        // Cada copia gira `offset` grados más que la anterior.
        Xf xf = mod.transform;
        if (n > 0) {
            const double extra = mod.offsetDeg * n;
            xf.rot += extra;
            // Y se acumula la posición de la transformada del repetidor.
            const double a = extra * M_PI / 180.0;
            xf.x += float(std::cos(a) * mod.transform.x - std::sin(a) * mod.transform.y);
            xf.y += float(std::sin(a) * mod.transform.x + std::cos(a) * mod.transform.y);
        }
        for (ShapeVertex v : original.vertices) {
            xf.apply(v.x, v.y);
            path.vertices.push_back(v);
        }
    }
}

// Las esquinas redondeadas: cada vértice se sustituye por un arco del radio
// indicado (a lo largo de los segmentos vecinos).
void applyRoundCorners(ShapePath& path, double radius) {
    if (radius <= 0.5 || path.vertices.size() < 3) return;
    const size_t n = path.vertices.size();
    const bool closed = path.vertices[0].closed;
    ShapePath out;
    // Se trabaja sobre el polígono de control (los puntos de la curva), que
    // es lo que hacen la mayoría de las implementaciones.
    auto segLen = [](const ShapeVertex& a, const ShapeVertex& b) {
        const float dx = b.x - a.x, dy = b.y - a.y;
        return std::sqrt(dx * dx + dy * dy);
    };
    for (size_t i = 0; i < n; ++i) {
        const ShapeVertex& cur = path.vertices[i];
        const ShapeVertex& prev = path.vertices[(i + n - 1) % n];
        const ShapeVertex& next = path.vertices[(i + 1) % n];
        const float l1 = segLen(prev, cur), l2 = segLen(cur, next);
        // Si el radio no cabe en los segmentos, se deja el vértice como está.
        if (l1 < 1.f || l2 < 1.f || radius * 2 > l1 + l2) {
            out.vertices.push_back(cur);
            continue;
        }
        const float r = float(std::min(radius, std::min(l1, l2) * 0.5));
        const float t1 = std::min(1.f, r / l1), t2 = std::min(1.f, r / l2);
        ShapeVertex a = cur;   // punto de entrada del arco
        a.x = cur.x + (prev.x - cur.x) * t1;
        a.y = cur.y + (prev.y - cur.y) * t1;
        ShapeVertex b = cur;   // punto de salida del arco
        b.x = cur.x + (next.x - cur.x) * t2;
        b.y = cur.y + (next.y - cur.y) * t2;
        // El arco se aproxima con una curva cuadrática con el vértice como
        // punto de control: el resultado visual es el de un redondeo.
        a.outX = (cur.x - a.x) * 0.55f; a.outY = (cur.y - a.y) * 0.55f;
        b.inX = (cur.x - b.x) * 0.55f;  b.inY = (cur.y - b.y) * 0.55f;
        a.closed = cur.closed;
        out.vertices.push_back(a);
        out.vertices.push_back(b);
    }
    if (!out.vertices.empty()) out.vertices[0].closed = closed;
    path = std::move(out);
}

void collect(const Value& items, const Xf& parent, Style style, ShapeSet& out) {
    // En Lottie (igual que en After Effects) un relleno o un trazo se aplica
    // a los TRAZADOS que están por debajo en la lista, es decir, a los que
    // vienen DESPUÉS: el contenido se exporta en el orden de arriba abajo
    // ([relleno, trazo, trazado]) y los dos estilos se aplican al trazado.
    //
    // Por eso el estilo vigente se guarda con cada trazado en el momento en
    // que aparece, y no se aplica al final a todo el grupo.
    std::vector<std::pair<ShapePath, Style>> paths;
    // Cuántos modificadores había cuando apareció cada trazado. Con el
    // número se sabe WHICH modificador es el de cada trazado (si no, todos
    // los trazados posteriores heredarían la última fusión y no se podría
    // saber dónde acaba un grupo y empieza el siguiente).
    std::vector<size_t> pathMods;
    // Los modificadores que se han visto hasta ahora: se aplican a los
    // trazados que vienen después (como en After Effects).
    std::vector<Modifier> mods;

    for (const Value& item : items.arr) {
        if (item.type != Value::Type::Obj) continue;
        const Value* ty = item.find("ty");
        const std::string kind = ty && ty->type == Value::Type::Str ? ty->asStr() : "";

        if (kind == "gr") {
            const Value* it = item.find("it");
            if (it && it->type == Value::Type::Arr) {
                Xf g = parent;
                if (const Value* tr = item.find("tr")) g = parent.then(transformOf(*tr));
                collect(*it, g, style, out);
            }
            continue;
        }
        if (kind == "tr") {
            // Una transformada suelta afecta a los trazados que vienen
            // después en el mismo grupo. Por simplicidad se aplica a todos los
            // trazados del grupo (el caso normal es un solo trazado).
            const Xf t = parent.then(transformOf(item));
            for (ShapeDraw& d : out.draws) {
                for (ShapeVertex& v : d.path.vertices) t.apply(v.x, v.y);
            }
            continue;
        }
        if (kind == "fl") {
            style.hasFill = true;
            // Un relleno PLANO sustituye al degradado ✓ (si no, el degradado
            // del grupo de arriba se le pegaría al de abajo ✗).
            style.hasFillGradient = false;
            style.fillColor = colorOf(item.find("c"));
            style.fillOpacity = float(propValue(item.find("o"), 100.0) / 100.0);
            continue;
        }
        if (kind == "st") {
            style.hasStroke = true;
            style.hasStrokeGradient = false;
            style.strokeColor = colorOf(item.find("c"));
            style.strokeOpacity = float(propValue(item.find("o"), 100.0) / 100.0);
            style.strokeWidth = float(propValue(item.find("w"), 1.0));
            continue;
        }
        if (kind == "gf") {
            // Relleno con degradado.
            style.hasFill = true;
            style.hasFillGradient = true;
            style.fillGradient = gradientOf(item);
            style.fillOpacity = style.fillGradient.opacity;
            continue;
        }
        if (kind == "gs") {
            // Trazo con degradado.
            style.hasStroke = true;
            style.hasStrokeGradient = true;
            style.strokeGradient = gradientOf(item);
            style.strokeOpacity = style.strokeGradient.opacity;
            style.strokeWidth = float(propValue(item.find("w"), 1.0));
            continue;
        }
        if (kind == "sh") {
            paths.emplace_back(pathOf(item), style);
            pathMods.push_back(mods.size());
            continue;
        }
        if (kind == "rc" || kind == "el") {
            paths.emplace_back(rectOf(item, kind == "el"), style);
            pathMods.push_back(mods.size());
            continue;
        }
        if (kind == "rp") {
            // Repetidor: cada copia del trazado, con su transformada.
            Modifier m;
            m.kind = Modifier::Kind::Repeater;
            m.count = int(std::clamp<double>(propValue(item.find("c"), 1), 0.0, 1000.0));
            m.offsetDeg = propValue(item.find("o"), 0);
            if (const Value* tr = item.find("tr")) m.transform = transformOf(*tr);
            mods.push_back(m);
            continue;
        }
        if (kind == "rd") {
            // Esquinas redondeadas.
            Modifier m;
            m.kind = Modifier::Kind::RoundCorners;
            m.radius = propValue(item.find("r"), 0);
            mods.push_back(m);
            continue;
        }
        if (kind == "tm") {
            // Recorte de trazados ("escribir en"): se aplica a los trazos que
            // vienen después. El rango va en porcentajes de la longitud del
            // trazado y el desplazamiento en grados.
            Modifier m;
            m.kind = Modifier::Kind::Trim;
            m.trimStart = propValue(item.find("s"), 0.0);
            m.trimEnd = propValue(item.find("e"), 100.0);
            m.trimOffsetDeg = propValue(item.find("o"), 0.0);
            mods.push_back(m);
            continue;
        }
        if (kind == "mm") {
            // Fusión de caminos ("combinar trazados"): los trazados del
            // grupo se combinan con una operación booleana.
            Modifier m;
            m.kind = Modifier::Kind::Merge;
            m.mergeOp = int(std::clamp<double>(propValue(item.find("mm"), 1), 0.0, 16.0));
            mods.push_back(m);
            continue;
        }
        if (kind == "pb" || kind == "op" || kind == "tw" || kind == "zz") {
            out.hasUnsupported = true;
            if (out.unsupportedName.empty()) out.unsupportedName = kind;
            continue;
        }
    }

    // El modificador de fusión de un trazado: el ÚLTIMO de la lista (si no
    // hay ninguno, -1). El índice es el que dice de qué grupo se trata.
    auto mergeOf = [&](size_t i) -> long {
        if (i >= pathMods.size()) return -1;
        long found = -1;
        for (size_t k = 0; k < pathMods[i]; ++k)
            if (mods[k].kind == Modifier::Kind::Merge) found = long(k);
        return found;
    };
    // Los otros modificadores (repetidor, esquinas redondeadas, recorte).
    auto applyOthers = [&](ShapePath& p, size_t i, bool& hasTrim, double& trimStart, double& trimEnd, double& trimOffset) {
        hasTrim = false;
        if (i >= pathMods.size()) return;
        for (size_t k = 0; k < pathMods[i]; ++k) {
            const Modifier& m = mods[k];
            if (m.kind == Modifier::Kind::Repeater) applyRepeater(p, m);
            else if (m.kind == Modifier::Kind::RoundCorners) applyRoundCorners(p, m.radius);
            else if (m.kind == Modifier::Kind::Trim) {
                hasTrim = true;
                trimStart = m.trimStart;
                trimEnd = m.trimEnd;
                trimOffset = m.trimOffsetDeg;
            }
        }
    };

    // Cada trazado se pinta con el estilo que tenía cuando apareció.
    for (size_t pi = 0; pi < paths.size(); ++pi) {
        // Un grupo de fusión: los trazados que vienen después (hasta el
        // siguiente modificador de fusión) son los operandos de la operación
        // booleana, y el resultado se pinta con el estilo del grupo.
        const long mergeIdx = mergeOf(pi);
        if (mergeIdx >= 0) {
            const Modifier& merge = mods[size_t(mergeIdx)];
            const Style& st = paths[pi].second;
            std::vector<ShapePath> operands;
            size_t pj = pi;
            for (; pj < paths.size(); ++pj) {
                // El grupo acaba cuando aparece OTRA fusión.
                if (pj > pi && mergeOf(pj) != mergeIdx) break;
                ShapePath p = paths[pj].first;
                bool hasTrim = false;
                double ts = 0, te = 0, to = 0;
                applyOthers(p, pj, hasTrim, ts, te, to);
                for (ShapeVertex& v : p.vertices) parent.apply(v.x, v.y);
                operands.push_back(std::move(p));
            }
            ShapeDraw d;
            d.kind = ShapeDraw::Kind::Merge;
            switch (merge.mergeOp) {
                case 2: d.mergeOp = ShapeDraw::MergeOp::Subtract; break;
                case 3: d.mergeOp = ShapeDraw::MergeOp::Intersect; break;
                case 4: d.mergeOp = ShapeDraw::MergeOp::Exclude; break;
                default: d.mergeOp = ShapeDraw::MergeOp::Add; break;
            }
            d.operands = std::move(operands);
            d.hasFill = st.hasFill;
            d.hasStroke = st.hasStroke;
            d.fillColor = st.fillColor;
            d.strokeColor = st.strokeColor;
            d.fillOpacity = st.fillOpacity;
            d.strokeOpacity = st.strokeOpacity;
            d.strokeWidth = st.strokeWidth;
            d.hasGradient = st.hasFillGradient;
            d.gradient = st.fillGradient;
            out.draws.push_back(std::move(d));
            pi = pj > pi ? pj - 1 : pi;
            continue;
        }
        auto& [p, st] = paths[pi];
        // Los modificadores de ese trazado (los que había cuando apareció).
        // El recorte se guarda aparte porque puede partir el trazado en dos
        // trozos y solo afecta al TRAZO (el relleno no se recorta).
        bool hasTrim = false;
        double trimStart = 0, trimEnd = 100, trimOffset = 0;
        applyOthers(p, pi, hasTrim, trimStart, trimEnd, trimOffset);
        for (ShapeVertex& v : p.vertices) parent.apply(v.x, v.y);
        if (st.hasFill) {
            ShapeDraw d;
            d.kind = st.hasFillGradient ? ShapeDraw::Kind::GradientFill : ShapeDraw::Kind::Fill;
            d.path = p;
            d.color = st.fillColor;
            d.opacity = st.fillOpacity;
            if (st.hasFillGradient) {
                d.gradient = st.fillGradient;
                // Los puntos del degradado viven en el espacio de la capa.
                parent.apply(d.gradient.x0, d.gradient.y0);
                parent.apply(d.gradient.x1, d.gradient.y1);
            }
            out.draws.push_back(std::move(d));
        }
        if (st.hasStroke) {
            // El trazo recortado: el rango se mide sobre la longitud del
            // trazado, así que el recorte va ANTES de la transformada del
            // grupo (que aquí ya se aplicó, pero no cambia la longitud de
            // forma apreciable).
            std::vector<ShapePath> pieces;
            if (hasTrim) pieces = trimPath(p, trimStart, trimEnd, trimOffset);
            else pieces.push_back(p);
            for (ShapePath& piece : pieces) {
                ShapeDraw d;
                d.kind = st.hasStrokeGradient ? ShapeDraw::Kind::GradientStroke : ShapeDraw::Kind::Stroke;
                d.path = std::move(piece);
                d.color = st.strokeColor;
                d.opacity = st.strokeOpacity;
                d.strokeWidth = st.strokeWidth;
                if (st.hasStrokeGradient) {
                    d.gradient = st.strokeGradient;
                    parent.apply(d.gradient.x0, d.gradient.y0);
                    parent.apply(d.gradient.x1, d.gradient.y1);
                }
                out.draws.push_back(std::move(d));
            }
        }
    }
}

} // namespace

ShapeSet parseShapes(const Value& shapes) {
    ShapeSet out;
    if (shapes.type != Value::Type::Arr) return out;
    Xf identity;
    Style style;
    collect(shapes, identity, style, out);
    return out;
}

} // namespace dcore::lottie
