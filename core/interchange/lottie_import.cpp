#include "lottie_import.h"
#include "../serialize/json.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace dcore::lottie {

namespace {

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
// Una tangente de Lottie es un punto (x, y) normalizado del segmento. Si el
// bezier es el lineal por defecto, el modo es lineal; si la clave es "hold",
// el modo es mantener; el resto se acerca a "suave".
Interp interpFromLottie(const Value* keyframe, bool isHold) {
    if (isHold) return Interp::Hold;
    if (!keyframe) return Interp::Linear;
    const Value* i = keyframe->find("i");
    const Value* o = keyframe->find("o");
    if (!i || !o || i->arr.empty() || o->arr.empty()) return Interp::Linear;
    const double ix = i->arr[0].asNum(1.0 / 3.0);
    const double ox = o->arr[0].asNum(2.0 / 3.0);
    const double iy = i->arr[0].asNum(0.0);
    const double oy = o->arr[0].asNum(0.0);
    // Bezier por defecto (lineal): i = (1/3, 0), o = (2/3, 0).
    const bool linear = std::abs(ix - 1.0 / 3.0) < 1e-3 && std::abs(iy) < 1e-3 &&
                       std::abs(ox - 2.0 / 3.0) < 1e-3 && std::abs(oy) < 1e-3;
    if (linear) return Interp::Linear;
    // Tangentes "hacia dentro y hacia fuera" → entrada suave.
    if (iy < 0.05 && oy > 0.95) return Interp::EaseInOut;
    if (iy < 0.05) return Interp::EaseIn;
    if (oy > 0.95) return Interp::EaseOut;
    return Interp::EaseInOut;
}

// Una propiedad de Lottie ("k") → las claves de nuestra Property.
// staticVal: el valor cuando no hay animación. times: el origen de tiempos
// (el "in" de la capa) en segundos.
void lottieToProperty(const Value* k, Property<float>& prop, double frameToSec, double layerStartSec) {
    if (!k) return;
    if (k->type == Value::Type::Arr && !k->arr.empty()) {
        // Valor estático: puede ser un número o un array [x, y].
        const Value& v = k->arr[0];
        prop.setKey(TimeUs(std::llround(layerStartSec * 1e6)), float(v.asNum()));
        return;
    }
    if (k->type != Value::Type::Obj) return;
    const Value* keys = k->find("k");
    if (!keys || keys->type != Value::Type::Arr) return;
    for (const Value& kf : keys->arr) {
        const double t = kf.find("t") ? kf.find("t")->asNum() : 0.0;
        double value = 0.0;
        const Value* s = kf.find("s");
        if (s && s->type == Value::Type::Arr && !s->arr.empty()) value = s->arr[0].asNum();
        else if (s && s->type == Value::Type::Num) value = s->asNum();
        else {
            const Value* e = kf.find("e");
            if (e && e->type == Value::Type::Arr && !e->arr.empty()) value = e->arr[0].asNum();
        }
        const bool hold = kf.find("h") && kf.find("h")->asNum() != 0;
        const Interp mode = interpFromLottie(&kf, hold);
        prop.setKey(TimeUs(std::llround((layerStartSec + t * frameToSec) * 1e6)), float(value), mode);
    }
}

// Lottie cuenta en fotogramas; nosotros en microsegundos.
double frameToSec(double frames, double fps) { return fps > 0 ? frames / fps : frames; }

std::string assetFileName(const std::string& id) {
    std::string out = "lottie_";
    for (char c : id) out += (std::isalnum((unsigned char)c) ? c : '_');
    return out + ".png";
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
    const uint32_t w = uint32_t(std::max(1.0, doc.find("w") ? doc.find("w")->asNum(1920) : 1920));
    const uint32_t h = uint32_t(std::max(1.0, doc.find("h") ? doc.find("h")->asNum(1080) : 1080));
    const double ip = doc.find("ip") ? doc.find("ip")->asNum(0) : 0;
    const double op = doc.find("op") ? doc.find("op")->asNum(0) : 0;
    res.width = w;
    res.height = h;
    res.fps = fps;
    res.durationUs = TimeUs(std::llround((op - ip) * 1e6 / (fps > 0 ? fps : 30)));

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

    const Value* layers = doc.find("layers");
    if (!layers || layers->type != Value::Type::Arr) {
        res.warnings.push_back("El documento no tiene capas.");
    } else {
        // En Lottie la PRIMERA capa de la lista es la de encima; en nuestro
        // modelo, la primera pista es la de abajo → se recorre al revés.
        for (auto it = layers->arr.rbegin(); it != layers->arr.rend(); ++it) {
            const Value& L = *it;
            const int ty = L.find("ty") ? int(L.find("ty")->asNum()) : 0;
            const double lIp = L.find("ip") ? L.find("ip")->asNum(ip) : ip;
            const double lOp = L.find("op") ? L.find("op")->asNum(op) : op;
            if (lOp <= lIp) continue;

            if (ty == 1) {
                res.warnings.push_back("Una capa sólida no se puede importar (no hay fuente sólida): se ha omitido.");
                continue;
            }
            if (ty == 4) {
                res.warnings.push_back("Una capa de formas vectoriales no se puede importar: se ha omitido.");
                continue;
            }
            if (ty == 0) {
                res.warnings.push_back("Una precomposición no se puede importar: se ha omitido.");
                continue;
            }

            auto clip = std::make_unique<Clip>();
            clip->start = TimeUs(std::llround(frameToSec(lIp - ip, fps) * 1e6));
            clip->duration = TimeUs(std::llround(frameToSec(lOp - lIp, fps) * 1e6));
            clip->in = 0;

            // Transformación.
            const Value* ks = L.find("ks");
            if (ks) {
                const Value* p = ks->find("p");
                if (p) {
                    double x = 0, y = 0;
                    if (p->type == Value::Type::Obj) {
                        const Value* k = p->find("k");
                        if (k && k->type == Value::Type::Arr && !k->arr.empty()) {
                            const Value& v = k->arr[0];
                            if (v.type == Value::Type::Arr && v.arr.size() >= 2) { x = v.arr[0].asNum(); y = v.arr[1].asNum(); }
                        }
                    } else if (p->type == Value::Type::Arr && p->arr.size() >= 2) {
                        x = p->arr[0].asNum(); y = p->arr[1].asNum();
                    }
                    // Lottie: origen arriba-izquierda, en píxeles. Nosotros:
                    // offset NDC (-1..1) con el centro en 0.
                    clip->px.setKey(clip->start, float(x / double(w) * 2.0 - 1.0));
                    clip->py.setKey(clip->start, float(y / double(h) * 2.0 - 1.0));
                }
                const Value* s = ks->find("s");
                if (s) {
                    double sx = 100, sy = 100;
                    if (s->type == Value::Type::Obj) {
                        const Value* k = s->find("k");
                        if (k && k->type == Value::Type::Arr && !k->arr.empty()) {
                            const Value& v = k->arr[0];
                            if (v.type == Value::Type::Arr && v.arr.size() >= 2) { sx = v.arr[0].asNum(); sy = v.arr[1].asNum(); }
                        }
                    } else if (s->type == Value::Type::Arr && s->arr.size() >= 2) {
                        sx = s->arr[0].asNum(); sy = s->arr[1].asNum();
                    }
                    clip->sx.setKey(clip->start, float(sx / 100.0));
                    clip->sy.setKey(clip->start, float(sy / 100.0));
                }
                const Value* r = ks->find("r");
                if (r) {
                    double rot = 0;
                    if (r->type == Value::Type::Obj) {
                        const Value* k = r->find("k");
                        if (k && k->type == Value::Type::Arr && !k->arr.empty()) rot = k->arr[0].asNum();
                    } else if (r->type == Value::Type::Num) rot = r->asNum();
                    clip->rot.setKey(clip->start, float(rot * M_PI / 180.0));
                }
                const Value* o = ks->find("o");
                if (o) {
                    double op2 = 100;
                    if (o->type == Value::Type::Obj) {
                        const Value* k = o->find("k");
                        if (k && k->type == Value::Type::Arr && !k->arr.empty()) op2 = k->arr[0].asNum();
                    } else if (o->type == Value::Type::Num) op2 = o->asNum();
                    clip->opacity.setKey(clip->start, float(op2 / 100.0));
                }
            }

            // Contenido de la capa.
            if (ty == 5) {
                clip->sourceType = SourceType::Text;
                const Value* t = L.find("t");
                const Value* d = t ? t->find("d") : nullptr;
                const Value* k = d ? d->find("k") : nullptr;
                if (k && k->type == Value::Type::Arr && !k->arr.empty()) {
                    const Value* s = k->arr[0].find("s");
                    if (s) {
                        // El contenido puede venir como texto plano o como
                        // objeto con los campos de estilo.
                        if (s->type == Value::Type::Str) {
                            clip->text.text = s->asStr();
                        } else {
                            if (const Value* txt = s->find("s")) clip->text.text = txt->asStr();
                            if (const Value* f = s->find("f")) clip->text.fontFamily = f->asStr();
                            if (const Value* sz = s->find("sz"))
                                clip->text.fontSize.setKey(clip->start, float(sz->asNum(48)));
                        }
                    }
                }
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
            } else {
                res.warnings.push_back("Un tipo de capa que no se conoce (" + std::to_string(ty) + "): se ha omitido.");
                continue;
            }

            if (L.find("bm") && L.find("bm")->asNum() != 0)
                res.warnings.push_back("El modo de fusión de una capa no se ha importado.");

            // En Lottie, cada capa es independiente y puede solaparse con las
            // demás. En nuestro modelo, las capas son PISTAS: por eso cada
            // una va a la suya (si compartieran pista, se pisarían).
            const TrackType tt = (ty == 5) ? TrackType::Text : TrackType::Secondary;
            const TrackId track = tl->addVideoTrack(tt);
            if (track < 0) {
                res.warnings.push_back("No se pudo crear la pista de una capa: se ha omitido.");
                continue;
            }
            tl->addClip(track, std::move(clip), /*audio*/false, /*overwrite*/false);
            ++res.layers;
        }
    }

    res.timeline = std::move(tl);
    return res;
}

} // namespace dcore::lottie
