// ESCRITORIO · Pruebas de la exportación a FCPXML (núcleo puro).
//
// Lo que se comprueba:
//   · el documento está BIEN FORMADO: las pruebas lo parsean con un lector
//     de XML propio (el núcleo no trae ninguno y el test no puede depender
//     de nada externo), así que no basta con buscar substrings;
//   · el documento es FCPXML 1.10 con su <resources>, su <format> y su
//     <sequence>/<spine>;
//   · los clips salen con sus tiempos (offset, start, duration) y con la
//     referencia al <asset> de su medio, con la ruta completa escapada;
//   · el audio sale como asset-clip con su rol, y las pistas de encima como
//     líneas de tiempo ancladas (lane);
//   · la cadencia sale como racional exacto, también en NTSC;
//   · lo que NO se puede expresar se avisa, en vez de droppearse en silencio.
#include "../core/interchange/fcpxml.h"
#include "../core/util/pi.h"
#include <cmath>
#include <cctype>
#include <iostream>
#include <string>
#include <vector>

using namespace dcore;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string &what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

// ── Un lector de XML, mínimo pero de verdad ────────────────────────────
// El núcleo no trae un parser y esta prueba no puede depender de nada
// externo: éste construye el árbol y, sobre todo, RECHAZA lo que no está
// bien formado (las etiquetas sin cerrar, los atributos sin comillas, el
// texto de más).
struct XmlNode {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<XmlNode> children;

    const std::string *attr(const std::string &key) const {
        for (const auto &a : attrs)
            if (a.first == key) return &a.second;
        return nullptr;
    }
    std::string attrOr(const std::string &key, const std::string &def = "") const {
        const std::string *v = attr(key);
        return v ? *v : def;
    }
    const XmlNode *child(const std::string &n) const {
        for (const auto &c : children)
            if (c.name == n) return &c;
        return nullptr;
    }
    std::vector<const XmlNode *> all(const std::string &n) const {
        std::vector<const XmlNode *> out;
        for (const auto &c : children)
            if (c.name == n) out.push_back(&c);
        return out;
    }
};

class XmlReader {
  public:
    explicit XmlReader(const std::string &text) : s_(text) {}
    bool parse(XmlNode &root) {
        for (;;) {
            skipSpace();
            if (s_.compare(i_, 5, "<?xml") == 0) {
                if (!skipUntil("?>")) return false;
                continue;
            }
            if (s_.compare(i_, 9, "<!DOCTYPE") == 0) {
                if (!skipUntil(">")) return false;
                continue;
            }
            if (s_.compare(i_, 4, "<!--") == 0) {
                if (!skipUntil("-->")) return false;
                continue;
            }
            break;
        }
        if (!parseElement(root)) return false;
        skipSpace();
        if (i_ != s_.size()) return fail("sobra texto tras el elemento raíz");
        return true;
    }
    const std::string &error() const { return error_; }

  private:
    void skipSpace() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool fail(const std::string &why) {
        error_ = why + " (en " + std::to_string(i_) + ")";
        return false;
    }
    bool skipUntil(const char *end) {
        const size_t at = s_.find(end, i_);
        if (at == std::string::npos) return fail(std::string("no se encuentra ") + end);
        i_ = at + std::char_traits<char>::length(end);
        return true;
    }
    bool parseName(std::string &out) {
        const size_t start = i_;
        while (i_ < s_.size()) {
            const char c = s_[i_];
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ':' || c == '.')
                ++i_;
            else
                break;
        }
        if (i_ == start) return fail("se esperaba un nombre");
        out = s_.substr(start, i_ - start);
        return true;
    }
    bool expect(char c) {
        skipSpace();
        if (i_ >= s_.size() || s_[i_] != c) return fail(std::string("se esperaba '") + c + "'");
        ++i_;
        return true;
    }
    static std::string unescape(const std::string &v) {
        std::string o;
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] != '&') {
                o += v[i];
                continue;
            }
            const size_t semi = v.find(';', i);
            if (semi == std::string::npos) {
                o += v[i];
                continue;
            }
            const std::string e = v.substr(i + 1, semi - i - 1);
            if (e == "amp")
                o += '&';
            else if (e == "lt")
                o += '<';
            else if (e == "gt")
                o += '>';
            else if (e == "quot")
                o += '"';
            else if (e == "apos")
                o += '\'';
            else {
                o += v.substr(i, semi - i + 1);
                i = semi;
                continue;
            }
            i = semi;
        }
        return o;
    }
    bool parseElement(XmlNode &out) {
        if (!expect('<')) return false;
        if (!parseName(out.name)) return false;
        for (;;) {
            skipSpace();
            if (i_ >= s_.size()) return fail("elemento sin cerrar");
            if (s_[i_] == '/') {
                ++i_;
                if (!expect('>')) return false;
                return true; // elemento vacío
            }
            if (s_[i_] == '>') {
                ++i_;
                break;
            }
            std::string key;
            if (!parseName(key)) return false;
            if (!expect('=')) return false;
            skipSpace();
            if (i_ >= s_.size() || (s_[i_] != '"' && s_[i_] != '\''))
                return fail("el valor de un atributo va entre comillas");
            const char quote = s_[i_++];
            const size_t start = i_;
            while (i_ < s_.size() && s_[i_] != quote) ++i_;
            if (i_ >= s_.size()) return fail("atributo sin cerrar");
            out.attrs.emplace_back(key, unescape(s_.substr(start, i_ - start)));
            ++i_;
        }
        for (;;) {
            skipSpace();
            if (i_ >= s_.size()) return fail("falta </" + out.name + ">");
            if (s_[i_] != '<') { // texto: el exportador no lo produce
                while (i_ < s_.size() && s_[i_] != '<') ++i_;
                continue;
            }
            if (s_.compare(i_, 4, "<!--") == 0) {
                if (!skipUntil("-->")) return false;
                continue;
            }
            if (s_.compare(i_, 2, "</") == 0) {
                i_ += 2;
                std::string close;
                if (!parseName(close)) return false;
                if (!expect('>')) return false;
                if (close != out.name) return fail("</" + close + "> cierra <" + out.name + ">");
                return true;
            }
            XmlNode child;
            if (!parseElement(child)) return false;
            out.children.push_back(std::move(child));
        }
    }
    const std::string &s_;
    size_t i_ = 0;
    std::string error_;
};

// El documento parseado: `ok` dice si está bien formado.
struct Parsed {
    bool ok = false;
    std::string error;
    XmlNode root;
};

// El primer descendiente con ese nombre por el camino dado, o nullptr si
// el camino no existe (así el test no revienta al leer un documento roto).
const XmlNode *path(const XmlNode *from, std::initializer_list<const char *> names) {
    const XmlNode *n = from;
    for (const char *name : names) {
        if (!n) return nullptr;
        n = n->child(name);
    }
    return n;
}

Parsed parseXml(const std::string &xml) {
    Parsed p;
    XmlReader reader(xml);
    p.ok = reader.parse(p.root);
    p.error = reader.error();
    return p;
}

// El camino corto: el documento tiene que estar bien formado.
Parsed parseOk(const std::string &xml) {
    Parsed p = parseXml(xml);
    check(p.ok, "el documento está bien formado" + (p.error.empty() ? "" : ": " + p.error));
    return p;
}

// Un clip de vídeo con un medio resoluble.
std::unique_ptr<Clip> videoClip(ClipId id, SourceId source, TimeUs start, TimeUs duration) {
    auto c = std::make_unique<Clip>();
    c->id = id;
    c->sourceId = source;
    c->sourceType = SourceType::Video;
    c->start = start;
    c->in = 0;
    c->duration = duration;
    return c;
}

fcpxml::ExportOptions options(double fps = 30.0) {
    fcpxml::ExportOptions opt;
    opt.width = 1920;
    opt.height = 1080;
    opt.fps = fps;
    opt.name = "Proyecto de prueba";
    opt.source = [](uint32_t sourceId, std::string &path) -> bool {
        if (sourceId == 7) {
            path = "/Volumes/Miguel SSD/Medios/clip.mp4";
            return true;
        }
        if (sourceId == 8) {
            path = "/Volumes/Miguel SSD/Medios/musica.wav";
            return true;
        }
        return false;
    };
    return opt;
}

// El <asset-clip> de la línea principal (el primero del spine).
const XmlNode *firstClip(const XmlNode &spine) {
    const auto clips = spine.all("asset-clip");
    return clips.empty() ? nullptr : clips.front();
}

} // namespace

int main() {
    std::cout << "dcore_fcpxml_tests: exportación a FCPXML\n";

    // ── Una línea de tiempo vacía: el documento tiene su forma ─────────
    {
        Timeline tl;
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.ok(), "una línea de tiempo vacía produce un documento");
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        check(root.name == "fcpxml", "la raíz es fcpxml");
        check(root.attrOr("version") == "1.10", "la raíz declara la versión 1.10");
        const XmlNode *resources = root.child("resources");
        check(resources != nullptr, "el documento trae sus recursos");
        if (resources) {
            const XmlNode *format = resources->child("format");
            check(format != nullptr, "los recursos traen el formato");
            if (format) {
                check(format->attrOr("id") == "r1", "el formato tiene su identificador");
                check(format->attrOr("frameDuration") == "1/30s", "el formato declara la cadencia");
                check(format->attrOr("width") == "1920", "el formato declara el ancho");
                check(format->attrOr("height") == "1080", "el formato declara el alto");
            }
        }
        const XmlNode *library = root.child("library");
        check(library != nullptr, "el documento trae su biblioteca");
        const XmlNode *event = library ? library->child("event") : nullptr;
        const XmlNode *project = event ? event->child("project") : nullptr;
        const XmlNode *sequence = project ? project->child("sequence") : nullptr;
        check(sequence != nullptr, "la secuencia está dentro del proyecto");
        check(sequence && sequence->child("spine") != nullptr, "la secuencia trae la línea de tiempo");
        check(r.clips == 0, "una línea de tiempo vacía no exporta clips");
    }

    // ── Un clip de vídeo: tiempos, medio y ruta ────────────────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Main);
        tl.addClip(track, videoClip(1, 7, 0, 2'000'000), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.ok(), "el clip se exporta");
        check(r.clips == 1, "el clip cuenta como un clip exportado");
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *resources = root.child("resources");
        const auto assets = resources ? resources->all("asset") : std::vector<const XmlNode *>{};
        check(assets.size() == 1, "el medio sale como un asset");
        if (!assets.empty()) {
            const XmlNode *asset = assets.front();
            check(asset->attrOr("hasVideo") == "true", "el asset declara que tiene imagen");
            check(asset->attrOr("hasAudio") == "true", "el asset declara que tiene sonido");
            const XmlNode *rep = asset->child("media-rep");
            check(rep != nullptr, "el asset apunta a su fichero");
            if (rep)
                check(rep->attrOr("src") == "file:///Volumes/Miguel%20SSD/Medios/clip.mp4",
                      "la ruta del medio sale escapada (file:// y %20)");
        }
        const XmlNode *sequence = path(&root, {"library", "event", "project", "sequence"});
        const XmlNode *clip = firstClip(*sequence->child("spine"));
        check(clip != nullptr, "el clip sale en la línea de tiempo");
        if (clip) {
            check(clip->attrOr("ref") == "r2", "el clip referencia su asset");
            check(clip->attrOr("offset") == "0/1s", "el clip sale en su sitio (offset)");
            check(clip->attrOr("start") == "0/1s", "el clip sale con su in-point (start)");
            check(clip->attrOr("duration") == "2/1s", "el clip sale con su duración");
        }
        check(r.warnings.empty(), "un clip de vídeo limpio no avisa de nada");
    }

    // ── La cadencia NTSC: el racional exacto, no 1/29,97 ───────────────
    {
        Timeline tl;
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options(29.97));
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *format = path(&root, {"resources", "format"});
        check(format && format->attrOr("frameDuration") == "1001/30000s",
              "la cadencia 29,97 sale como el racional NTSC (1001/30000s)");
        check(format && format->attrOr("name") == "FFVideoFormat1080p2997",
              "el nombre del formato es el de Final Cut para 29,97");
    }

    // ── El in-point y el hueco del principio ────────────────────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Main);
        auto c = videoClip(1, 7, 1'000'000, 2'000'000);
        c->in = 500'000; // el clip entra medio segundo dentro del fichero
        tl.addClip(track, std::move(c), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *spine = path(&root, {"library", "event", "project", "sequence", "spine"});
        const auto gaps = spine->all("gap");
        check(gaps.size() == 1, "el hueco del principio sale como gap");
        if (!gaps.empty()) {
            check(gaps.front()->attrOr("offset") == "0/1s", "el hueco empieza en el principio");
            check(gaps.front()->attrOr("duration") == "1/1s", "el hueco dura lo que falta");
        }
        const XmlNode *clip = firstClip(*spine);
        check(clip && clip->attrOr("start") == "1/2s", "el in-point sale como racional");
        check(clip && clip->attrOr("offset") == "1/1s", "el clip sale un segundo después");
    }

    // ── El audio: su propio asset-clip, con su rol ──────────────────────
    {
        Timeline tl;
        const TrackId track = tl.addAudioTrack();
        auto c = videoClip(4, 8, 0, 3'000'000);
        c->duckRole = 2; // música
        tl.addClip(track, std::move(c), true, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.ok(), "el audio se exporta");
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *spine = path(&root, {"library", "event", "project", "sequence", "spine"});
        const XmlNode *clip = firstClip(*spine);
        check(clip && clip->attrOr("audioRole") == "music", "el audio sale con su rol");
        check(clip && clip->attrOr("srcEnable") == "audio", "el clip de audio no trae imagen");
        const XmlNode *asset = path(&root, {"resources", "asset"});
        check(asset && asset->attrOr("hasVideo") == "false", "el asset de audio no declara imagen");
        check(asset && asset->attrOr("hasAudio") == "true", "el asset de audio declara su sonido");
    }

    // ── Una pista de encima: línea de tiempo anclada ───────────────────
    {
        Timeline tl;
        const TrackId abajo = tl.addVideoTrack(TrackType::Main);
        const TrackId encima = tl.addVideoTrack(TrackType::Secondary);
        tl.addClip(abajo, videoClip(1, 7, 0, 4'000'000), false, false);
        tl.addClip(encima, videoClip(2, 7, 0, 4'000'000), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.ok(), "las dos pistas se exportan");
        check(r.clips == 2, "los dos clips se exportan");
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *spine = path(&root, {"library", "event", "project", "sequence", "spine"});
        const XmlNode *clip = firstClip(*spine);
        check(clip != nullptr, "el clip de la línea principal está");
        const XmlNode *anchored = clip ? clip->child("spine") : nullptr;
        check(anchored != nullptr, "la pista de encima sale como línea anclada");
        if (anchored) {
            check(anchored->attrOr("lane") == "1", "la línea anclada lleva su lane");
            check(anchored->child("asset-clip") != nullptr, "la línea anclada trae su clip");
        }
    }

    // ── Lo que no se puede expresar: se avisa, no se calla ──────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Main);
        auto c = videoClip(1, 7, 0, 2'000'000);
        c->layer3d.is3D = true;         // el 3D no existe en FCPXML
        c->masks.emplace_back();        // ni las máscaras
        c->blend = BlendMode::Multiply; // ni los modos de fusión
        c->opacity.setKey(0, 0.5f);     // ni la opacidad
        tl.addClip(track, std::move(c), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.ok(), "el clip sale aunque no se pueda expresar entero");
        check(r.clips == 1, "el clip se exporta igualmente");
        check(!r.warnings.empty(), "lo inexpresable se avisa");
        bool habla3d = false, hablaMascara = false, hablaFusion = false, hablaOpacidad = false;
        for (const std::string &w : r.warnings) {
            if (w.find("3D") != std::string::npos) habla3d = true;
            if (w.find("máscaras") != std::string::npos) hablaMascara = true;
            if (w.find("fusión") != std::string::npos) hablaFusion = true;
            if (w.find("opacidad") != std::string::npos) hablaOpacidad = true;
        }
        check(habla3d, "avisa del 3D");
        check(hablaMascara, "avisa de las máscaras");
        check(hablaFusion, "avisa del modo de fusión");
        check(hablaOpacidad, "avisa de la opacidad");
        const Parsed p = parseOk(r.xml);
        const XmlNode *spine = path(&p.root, {"library", "event", "project", "sequence", "spine"});
        check(spine && firstClip(*spine) != nullptr, "el clip está en el documento");
    }

    // ── Un medio que no está: se avisa y el clip se omite ──────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Main);
        tl.addClip(track, videoClip(1, 99, 0, 2'000'000), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.ok(), "el documento sale igual");
        check(r.clips == 0, "el clip sin medio no se exporta");
        check(!r.warnings.empty(), "el clip sin medio se avisa");
    }

    // ── Un clip que no sale deja su hueco detrás ───────────────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Main);
        tl.addClip(track, videoClip(1, 99, 0, 2'000'000), false, false); // sin medio
        tl.addClip(track, videoClip(2, 7, 2'000'000, 2'000'000), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        check(r.clips == 1, "sólo se exporta el clip que tiene medio");
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *spine = path(&root, {"library", "event", "project", "sequence", "spine"});
        const auto gaps = spine->all("gap");
        check(gaps.size() == 1, "el hueco del clip omitido sale como gap");
        if (!gaps.empty()) check(gaps.front()->attrOr("duration") == "2/1s", "el hueco dura lo que el clip omitido");
        const XmlNode *clip = firstClip(*spine);
        check(clip && clip->attrOr("offset") == "2/1s", "el clip que sí sale conserva su sitio");
    }

    // ── La transformación del clip ─────────────────────────────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Main);
        auto c = videoClip(1, 7, 0, 2'000'000);
        c->px.setKey(0, 0.5f); // media anchura a la derecha
        c->py.setKey(0, -0.25f);
        c->sx.setKey(0, 2.0f);
        c->sy.setKey(0, 2.0f);
        c->rot.setKey(0, M_PI / 2.0);
        tl.addClip(track, std::move(c), false, false);
        const fcpxml::ExportResult r = fcpxml::exportTimeline(tl, options());
        const Parsed p = parseOk(r.xml);
        const XmlNode &root = p.root;
        const XmlNode *spine = path(&root, {"library", "event", "project", "sequence", "spine"});
        const XmlNode *clip = firstClip(*spine);
        const XmlNode *tr = clip ? clip->child("adjust-transform") : nullptr;
        check(tr != nullptr, "la transformación sale como adjust-transform");
        if (tr) {
            check(tr->attrOr("position") == "480 -135", "la posición sale en píxeles del lienzo");
            check(tr->attrOr("scale") == "2 2", "la escala sale como factor");
            check(tr->attrOr("rotation") == "90", "el giro sale en grados");
        }
        check(!r.warnings.empty(), "la transformación animada se avisa");
    }

    // ── El lector tiene dientes: rechaza lo mal formado ────────────────
    {
        check(!parseXml("<a><b></a>").ok, "el lector rechaza un cierre que no toca");
        check(!parseXml("<a attr=sincomillas/>").ok, "el lector rechaza un atributo sin comillas");
        check(!parseXml("<a/>texto").ok, "el lector rechaza texto de más");
        check(parseXml("<a><b/></a>").ok, "el lector acepta un documento bien formado");
    }

    if (g_fail) {
        std::cerr << "dcore_fcpxml_tests: " << g_fail << " fallos de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "dcore_fcpxml_tests: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
