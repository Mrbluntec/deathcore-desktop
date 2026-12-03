// ESCRITORIO · Exportación a FCPXML 1.10 (Resolve, Premiere).
//
// FCPXML es el formato con el que DaVinci Resolve y Premiere abren una línea
// de tiempo. El documento tiene tres cosas:
//
//   <resources> · el <format> de la secuencia (resolución y cadencia) y un
//                 <asset> por cada fichero de medios, con su ruta completa
//                 (file://) para que el otro editor lo encuentre en disco;
//   <library>   · el <event> con el <project> y la <sequence>;
//   <sequence>  · el <spine> (la línea de tiempo) con un <asset-clip> por
//                 clip, y las pistas de más encima o de audio como líneas de
//                 tiempo ANCLADAS (<spine lane="n">), que es como FCPXML —que
//                 no tiene pistas— las expresa.
//
// Lo que FCPXML no sabe expresar (los efectos propios, las máscaras, el 3D,
// las transiciones, la opacidad, los modos de fusión…) NO se droppea en
// silencio: se devuelve en `warnings` (el criterio del repo, el mismo que
// sigue core/interchange/lottie.cpp).
#include "fcpxml.h"
#include "../time/frame_rate.h"
#include "../util/pi.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace dcore::fcpxml {
namespace {

// ── Utilidades de texto ────────────────────────────────────────────────
std::string escapeXml(const std::string &s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&':
            o += "&amp;";
            break;
        case '<':
            o += "&lt;";
            break;
        case '>':
            o += "&gt;";
            break;
        case '"':
            o += "&quot;";
            break;
        case '\'':
            o += "&apos;";
            break;
        default:
            o += c;
        }
    }
    return o;
}

// Un número para el XML: sin exponente y sin ceros de más.
std::string num(double v) {
    if (!std::isfinite(v)) v = 0.0;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

// El tiempo de FCPXML es un racional "N/Ds" (nunca segundos decimales).
std::string rational(uint64_t n, uint64_t d) {
    if (d == 0) d = 1;
    uint64_t a = n, b = d;
    while (b) {
        const uint64_t t = a % b;
        a = b;
        b = t;
    }
    const uint64_t g = a ? a : 1;
    return std::to_string(n / g) + "/" + std::to_string(d / g) + "s";
}

// Un instante de la línea de tiempo (microsegundos) como racional exacto.
std::string timeOf(TimeUs us) {
    const int64_t n = us > 0 ? int64_t(us) : 0;
    return rational(uint64_t(n), 1000000);
}

// La duración de un fotograma: "1/30s" (o "1001/30000s" en NTSC). La
// cadencia la pone frameRateFromFps(), que reconoce las DOS formas de las
// cadencias decimales (29,97 —lo que reporta ffprobe— y 29,97002997…) y
// devuelve el racional exacto; sin él, el 29,97 salía como "1000/29970s"
// (= 1/29,97 s) y se perdía el drop-frame.
std::string frameDurationOf(double fps) {
    const FrameRate r = frameRateFromFps(fps);
    if (!r.valid()) return rational(1, 30);
    return rational(uint64_t(r.den), uint64_t(r.num));
}

// La ruta del medio como URL de fichero, escapada (un espacio es %20: sin
// eso, Resolve no encuentra el archivo).
std::string fileUrlOf(const std::string &path) {
    std::string o = "file://";
    for (unsigned char c : path) {
        if (std::isalnum(c) || c == '/' || c == ':' || c == '-' || c == '_' || c == '.' || c == '~')
            o += char(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            o += b;
        }
    }
    return o;
}

std::string fileNameOf(const std::string &path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string extensionOf(const std::string &path) {
    const size_t dot = path.find_last_of('.');
    const size_t slash = path.find_last_of('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    std::string e = path.substr(dot + 1);
    for (char &c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

// Un medio con extensión de audio no lleva imagen.
bool isAudioExtension(const std::string &e) {
    return e == "wav" || e == "mp3" || e == "aiff" || e == "aif" || e == "m4a" || e == "flac" || e == "ogg" ||
           e == "aac" || e == "opus" || e == "caf";
}

// El nombre de un clip, para los avisos.
std::string labelOf(const Clip &c) {
    if (!c.text.text.empty()) return c.text.text;
    return "la capa " + std::to_string(c.id);
}

// ── El árbol del documento ──────────────────────────────────────────────
struct Node {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<Node> children;
    void set(std::string k, std::string v) {
        for (auto &a : attrs)
            if (a.first == k) {
                a.second = std::move(v);
                return;
            }
        attrs.emplace_back(std::move(k), std::move(v));
    }
    void setNum(std::string k, double v) { set(std::move(k), num(v)); }
};

void writeNode(std::string &out, const Node &n, int depth) {
    const std::string pad(size_t(depth) * 2, ' ');
    out += pad + "<" + n.name;
    for (const auto &a : n.attrs) out += " " + a.first + "=\"" + escapeXml(a.second) + "\"";
    if (n.children.empty()) {
        out += "/>\n";
        return;
    }
    out += ">\n";
    for (const Node &c : n.children) writeNode(out, c, depth + 1);
    out += pad + "</" + n.name + ">\n";
}

// ── Los medios del proyecto ─────────────────────────────────────────────
struct AssetInfo {
    std::string id;
    std::string name;
    std::string path;
    // La duración que se declara del asset es el TRAMO USADO del medio (el
    // mayor in-point + duración de los clips que lo usan), NO la duración
    // real del fichero: el núcleo sólo conoce la ruta, no su metraje (el
    // resolver no lo da). Declarar el tramo usado es lo correcto: el asset
    // cubre justo lo que el montaje necesita, y ningún clip puede quedar
    // fuera de su asset.
    uint64_t durationUs = 0;
    bool hasVideo = true;
    bool hasAudio = true;
};

// Un elemento de la línea de tiempo (un clip o un hueco), con sus tiempos.
struct Item {
    Node node;
    TimeUs offset = 0;    // posición en la línea de tiempo que lo contiene
    TimeUs duration = 0;  // duración en esa línea de tiempo
    TimeUs startAttr = 0; // el atributo "start" del elemento (in-point)
};

// El contexto de la exportación.
struct Ctx {
    Ctx(const ExportOptions &o, ExportResult &r) : opt(o), res(r) {}
    const ExportOptions &opt;
    ExportResult &res;
    double fps = 30.0;
    double W = 1920.0;
    double H = 1080.0;
    std::vector<AssetInfo> assets;         // en el orden en que se crearon
    std::map<SourceId, size_t> assetIndex; // sourceId → posición en la lista
    int nextAssetId = 2;                   // "r1" es el <format>
};

// El <asset> de un medio. Si la ruta no se puede resolver, avisa y devuelve
// una cadena vacía: el clip se omite (nunca en silencio).
std::string assetFor(Ctx &c, const Clip &clip) {
    auto it = c.assetIndex.find(clip.sourceId);
    if (it != c.assetIndex.end()) {
        AssetInfo &known = c.assets[it->second];
        const uint64_t need = uint64_t(clip.in > 0 ? clip.in : 0) + uint64_t(clip.duration > 0 ? clip.duration : 0);
        if (need > known.durationUs) known.durationUs = need;
        return known.id;
    }
    const std::string label = labelOf(clip);
    if (!c.opt.source) {
        c.res.warnings.push_back("No se pudo resolver el archivo de medios de " + label + ": se ha omitido.");
        return "";
    }
    std::string path;
    if (!c.opt.source(clip.sourceId, path) || path.empty()) {
        c.res.warnings.push_back("No se encontró el archivo de medios de " + label + ": se ha omitido.");
        return "";
    }
    AssetInfo a;
    a.id = "r" + std::to_string(c.nextAssetId++);
    a.name = fileNameOf(path);
    a.path = path;
    a.durationUs = uint64_t(clip.in > 0 ? clip.in : 0) + uint64_t(clip.duration > 0 ? clip.duration : 0);
    const bool audioOnly = isAudioExtension(extensionOf(path));
    if (clip.sourceType == SourceType::Image) {
        a.hasVideo = true;
        a.hasAudio = false;
    } else {
        a.hasVideo = !audioOnly;
        a.hasAudio = true;
    }
    if (a.durationUs == 0) a.durationUs = 1;
    c.assetIndex[clip.sourceId] = c.assets.size();
    c.assets.push_back(a);
    return a.id;
}

// El rol de audio del clip: FCPXML los llama "roles" (dialogue, music,
// effects). Nuestro "duckRole" dice quién manda: 1 = voz, 2 = música.
std::string audioRoleOf(const Clip &clip) {
    switch (clip.duckRole) {
    case 1:
        return "dialogue";
    case 2:
        return "music";
    default:
        return "effects";
    }
}

bool transformAnimated(const Clip &c) {
    return !c.px.keys().empty() || !c.py.keys().empty() || !c.sx.keys().empty() || !c.sy.keys().empty() ||
           !c.rot.keys().empty() || !c.ax.keys().empty() || !c.ay.keys().empty();
}

bool speedChanged(const Clip &c) {
    for (const auto &s : c.timeMap.segments())
        if (std::fabs(s.speed - 1.0) > 1e-6) return true;
    return false;
}

// Construye el <asset-clip> de un clip. Devuelve false si no se puede
// exportar (y avisa de por qué).
bool clipNode(Ctx &c, const Clip &clip, bool inAudioTrack, Item &out) {
    const std::string label = labelOf(clip);
    if (clip.sourceType == SourceType::Text) {
        c.res.warnings.push_back("El texto \"" + label +
                                 "\" no tiene equivalente en FCPXML (haría falta una "
                                 "plantilla de títulos de Final Cut): se ha omitido.");
        return false;
    }
    const std::string assetId = assetFor(c, clip);
    if (assetId.empty()) return false;

    // ── Lo que FCPXML no sabe expresar: se avisa, no se droppea ──────────
    if (!clip.fxChain.empty())
        c.res.warnings.push_back("Los efectos de " + label + " no se pueden exportar a FCPXML: se han omitido.");
    if (!clip.masks.empty())
        c.res.warnings.push_back("Las máscaras de " + label + " no se pueden exportar a FCPXML: se han omitido.");
    if (clip.layer3d.is3D)
        c.res.warnings.push_back("La capa 3D " + label +
                                 " no se puede expresar en FCPXML: se ha exportado sin "
                                 "su geometría 3D.");
    if (clip.parentId)
        c.res.warnings.push_back("El enlace de capas de " + label + " no se puede expresar en FCPXML: se ha omitido.");
    if (clip.maskClipId)
        c.res.warnings.push_back("El matte de " + label + " no se puede expresar en FCPXML: se ha omitido.");
    if (clip.transitionOutType)
        c.res.warnings.push_back("La transición de " + label + " no se puede expresar en FCPXML: se ha omitido.");
    if (speedChanged(clip))
        c.res.warnings.push_back("El cambio de velocidad de " + label +
                                 " no se puede expresar en FCPXML: se ha exportado a "
                                 "velocidad normal.");
    if (std::fabs(clip.opacity.evaluate(clip.start) - 1.f) > 1e-4f)
        c.res.warnings.push_back("La opacidad de " + label +
                                 " no se puede expresar en FCPXML: se ha exportado al 100 %.");
    if (clip.blend != BlendMode::Normal)
        c.res.warnings.push_back("El modo de fusión de " + label +
                                 " no se puede expresar en FCPXML: se ha exportado como normal.");
    if (transformAnimated(clip))
        c.res.warnings.push_back("La animación de la transformación de " + label +
                                 " no se puede expresar en FCPXML: se ha exportado su valor "
                                 "inicial.");
    if (inAudioTrack && !clip.volume.keys().empty())
        c.res.warnings.push_back("La animación del volumen de " + label +
                                 " no se puede expresar en FCPXML: se ha exportado su valor "
                                 "inicial.");

    Node n;
    n.name = "asset-clip";
    n.set("ref", assetId);
    n.set("offset", timeOf(clip.start));
    n.set("start", timeOf(clip.in));
    n.set("duration", timeOf(clip.duration));
    n.set("name", label);
    n.set("format", "r1");
    if (clip.hidden) n.set("enabled", "0");
    if (inAudioTrack) {
        n.set("srcEnable", "audio");
        n.set("audioRole", audioRoleOf(clip));
    }

    // La transformación: la posición y el ancla en píxeles del lienzo (el
    // nuestro es NDC), la escala tal cual y el giro en grados.
    const double px = clip.px.evaluate(clip.start);
    const double py = clip.py.evaluate(clip.start);
    const double sx = clip.sx.evaluate(clip.start);
    const double sy = clip.sy.evaluate(clip.start);
    const double rot = clip.rot.evaluate(clip.start);
    const double ax = clip.ax.evaluate(clip.start);
    const double ay = clip.ay.evaluate(clip.start);
    const bool identity = px == 0.0 && py == 0.0 && sx == 1.0 && sy == 1.0 && rot == 0.0 && ax == 0.0 && ay == 0.0;
    if (!identity) {
        Node tr;
        tr.name = "adjust-transform";
        tr.set("position", num(px * c.W / 2.0) + " " + num(py * c.H / 2.0));
        tr.set("anchor", num(ax * c.W / 2.0) + " " + num(ay * c.H / 2.0));
        tr.set("scale", num(sx) + " " + num(sy));
        tr.set("rotation", num(rot * 180.0 / M_PI));
        n.children.push_back(std::move(tr));
    }

    if (inAudioTrack) {
        const double vol = clip.muted ? 0.0 : clip.volume.evaluate(clip.start);
        if (vol < 1.0) {
            Node av;
            av.name = "adjust-volume";
            av.set("amount", (vol <= 0.0 ? std::string("-96") : num(20.0 * std::log10(std::max(vol, 1e-6)))) + "dB");
            n.children.push_back(std::move(av));
        }
    }

    out.node = std::move(n);
    out.offset = clip.start;
    out.duration = clip.duration;
    out.startAttr = clip.in;
    return true;
}

// Los elementos de una pista: sus clips y los huecos que los separan.
std::vector<Item> buildTrackItems(Ctx &c, const Track &tr, bool audio) {
    std::vector<Item> items;
    TimeUs cursor = 0;
    for (const auto &cp : tr.clips_) {
        const Clip &clip = *cp;
        if (clip.start > cursor) {
            Item g;
            g.node.name = "gap";
            g.node.set("name", "Hueco");
            g.node.set("offset", timeOf(cursor));
            g.node.set("duration", timeOf(clip.start - cursor));
            g.offset = cursor;
            g.duration = clip.start - cursor;
            items.push_back(std::move(g));
        }
        Item it;
        if (clipNode(c, clip, audio, it)) {
            items.push_back(std::move(it));
            // Sólo el cursor avanza con los clips EXPORTADOS: un clip
            // omitido deja su hueco, y ese hueco tiene que salir como <gap>
            // (si no, la línea de tiempo empezaría más tarde y el otro
            // editor no vería el tiempo vacío).
            cursor = std::max(cursor, clip.end());
        }
    }
    return items;
}

// Inserta `node` dentro del elemento de la línea principal que cubre el
// instante `at`. El desplazamiento del hijo es local a su padre (la línea de
// tiempo del padre), como pide el esquema: el padre es el "ancla".
void attachInto(std::vector<Item> &spine, Node node, TimeUs at) {
    if (spine.empty()) return;
    size_t idx = 0;
    bool found = false;
    for (size_t i = 0; i < spine.size(); ++i) {
        if (spine[i].offset <= at && at < spine[i].offset + spine[i].duration) {
            idx = i;
            found = true;
            break;
        }
    }
    if (!found) {
        // Sin cobertura: se ancla al último elemento que ya había empezado.
        for (size_t i = 0; i < spine.size(); ++i)
            if (spine[i].offset <= at) idx = i;
    }
    Item &parent = spine[idx];
    // El desplazamiento del hijo es local a su padre. Nunca puede ser
    // negativo: si el ancla no cubre el instante, se ancla al principio del
    // padre (un desplazamiento negativo no es un documento válido).
    const TimeUs local = std::max<TimeUs>(parent.startAttr, parent.startAttr + (at - parent.offset));
    node.set("offset", timeOf(local));
    parent.node.children.push_back(std::move(node));
}

} // namespace

// Exporta la línea de tiempo a un documento FCPXML.
ExportResult exportTimeline(const Timeline &tl, const ExportOptions &opt) {
    ExportResult res;
    Ctx c(opt, res);
    c.fps = opt.fps > 0 ? opt.fps : 30.0;
    c.W = double(opt.width ? opt.width : 1920u);
    c.H = double(opt.height ? opt.height : 1080u);
    const TimeUs total = tl.duration();

    // Las pistas de vídeo, de abajo arriba. La primera con clips es la línea
    // de tiempo PRINCIPAL; las de encima son líneas ancladas (lane 1, 2, …),
    // que es como FCPXML —que no tiene pistas— las expresa.
    struct TrackPlan {
        std::vector<Item> items;
    };
    std::vector<TrackPlan> videoPlans;
    for (const auto &tr : tl.videoTracks()) {
        if (tr->clips_.empty()) continue;
        const TrackType type = tr->type();
        if (type == TrackType::Camera) {
            res.warnings.push_back("La pista de cámara 3D no tiene equivalente en FCPXML: se ha omitido.");
            continue;
        }
        if (type == TrackType::Effects || type == TrackType::ColorAdjust) {
            res.warnings.push_back(
                "Los bloques de ajuste (pista de efectos) no se pueden expresar en FCPXML: se han omitido.");
            continue;
        }
        if (type == TrackType::Text) {
            res.warnings.push_back("La pista de texto no tiene equivalente en FCPXML (haría falta una plantilla de "
                                   "títulos de Final Cut): se ha omitido.");
            continue;
        }
        TrackPlan plan;
        plan.items = buildTrackItems(c, *tr, /*audio=*/false);
        if (!plan.items.empty()) videoPlans.push_back(std::move(plan));
    }

    // Las pistas de audio: cada clip se ancla por separado (una línea con
    // huecos se leería como vídeo).
    struct AudioPlan {
        std::vector<Item> items;
    };
    std::vector<AudioPlan> audioPlans;
    for (const auto &tr : tl.audioTracks()) {
        if (tr->clips_.empty()) continue;
        AudioPlan plan;
        plan.items = buildTrackItems(c, *tr, /*audio=*/true);
        if (!plan.items.empty()) audioPlans.push_back(std::move(plan));
    }

    // La línea principal: la primera pista de vídeo con clips. Si no hay
    // ninguna, la primera pista de audio ocupa el sitio (y se avisa).
    std::vector<Item> spineItems;
    if (!videoPlans.empty()) {
        spineItems = videoPlans.front().items;
        videoPlans.erase(videoPlans.begin());
    } else if (!audioPlans.empty()) {
        spineItems = audioPlans.front().items;
        audioPlans.erase(audioPlans.begin());
        res.warnings.push_back("El proyecto no tiene ninguna pista de vídeo: el audio se ha exportado como "
                               "la línea de tiempo principal.");
    }

    // La línea principal cubre todo el proyecto: un hueco final deja sitio
    // donde anclar lo que llega más allá.
    if (!spineItems.empty()) {
        const TimeUs covered = spineItems.back().offset + spineItems.back().duration;
        if (total > covered) {
            Item g;
            g.node.name = "gap";
            g.node.set("name", "Hueco");
            g.node.set("offset", timeOf(covered));
            g.node.set("duration", timeOf(total - covered));
            g.offset = covered;
            g.duration = total - covered;
            spineItems.push_back(std::move(g));
        }
    }

    uint32_t clipCount = 0;
    for (const Item &it : spineItems)
        if (it.node.name == "asset-clip") ++clipCount;

    // Las pistas de vídeo de encima: una línea de tiempo anclada cada una.
    int lane = 0;
    for (const TrackPlan &plan : videoPlans) {
        ++lane;
        std::vector<Item> items = plan.items;
        // El hueco inicial de la pista es el desplazamiento de la línea
        // anclada; sus clips se miden desde ahí.
        TimeUs lead = 0;
        if (!items.empty() && items.front().node.name == "gap") {
            lead = items.front().duration;
            items.erase(items.begin());
            for (Item &it : items) {
                it.offset -= lead;
                it.node.set("offset", timeOf(it.offset));
            }
        }
        if (items.empty()) continue;
        Node st;
        st.name = "spine";
        st.set("lane", std::to_string(lane));
        for (const Item &it : items) {
            st.children.push_back(it.node);
            if (it.node.name == "asset-clip") ++clipCount;
        }
        attachInto(spineItems, std::move(st), lead);
    }

    // Las pistas de audio: debajo (lane negativo), clip a clip.
    int audioLane = 0;
    for (const AudioPlan &plan : audioPlans) {
        --audioLane;
        for (const Item &it : plan.items) {
            if (it.node.name != "asset-clip") continue;
            Node n = it.node;
            n.set("lane", std::to_string(audioLane));
            attachInto(spineItems, std::move(n), it.offset);
            ++clipCount;
        }
    }

    // ── El documento ─────────────────────────────────────────────────────
    Node format;
    format.name = "format";
    format.set("id", "r1");
    {
        // El nombre del formato es el de Final Cut: "FFVideoFormat1080p30",
        // y en las cadencias decimales el rótulo va en centésimas
        // ("1080p2997" para 29,97; "1080p2398" para 23,976; "1080p5994"
        // para 59,94).
        const int h = int(std::lround(c.H));
        const int fpsInt = int(std::lround(c.fps));
        const int fpsLabel = std::fabs(c.fps - std::round(c.fps)) < 1e-6 ? fpsInt : int(std::lround(c.fps * 100.0));
        format.set("name", "FFVideoFormat" + std::to_string(h) + "p" + std::to_string(fpsLabel));
    }
    format.set("frameDuration", frameDurationOf(c.fps));
    format.set("width", num(c.W));
    format.set("height", num(c.H));
    format.set("colorSpace", "1-1-1 (Rec. 709)");

    Node resources;
    resources.name = "resources";
    resources.children.push_back(format);
    for (const AssetInfo &a : c.assets) {
        Node an;
        an.name = "asset";
        an.set("id", a.id);
        an.set("name", a.name);
        an.set("start", timeOf(0));
        an.set("duration", timeOf(TimeUs(a.durationUs)));
        an.set("hasVideo", a.hasVideo ? "true" : "false");
        an.set("hasAudio", a.hasAudio ? "true" : "false");
        an.set("format", "r1");
        Node rep;
        rep.name = "media-rep";
        rep.set("kind", "original-media");
        rep.set("src", fileUrlOf(a.path));
        an.children.push_back(std::move(rep));
        resources.children.push_back(std::move(an));
    }

    Node spine;
    spine.name = "spine";
    for (const Item &it : spineItems) spine.children.push_back(it.node);

    Node sequence;
    sequence.name = "sequence";
    sequence.set("format", "r1");
    sequence.set("duration", timeOf(total));
    sequence.set("tcStart", timeOf(0));
    sequence.set("tcFormat", "NDF");
    sequence.set("audioLayout", "stereo");
    sequence.set("audioRate", "48k");
    sequence.children.push_back(std::move(spine));

    Node project;
    project.name = "project";
    project.set("name", opt.name);
    project.children.push_back(std::move(sequence));

    Node event;
    event.name = "event";
    event.set("name", opt.name);
    event.children.push_back(std::move(project));

    Node library;
    library.name = "library";
    library.children.push_back(std::move(event));

    Node root;
    root.name = "fcpxml";
    root.set("version", "1.10");
    root.children.push_back(std::move(resources));
    root.children.push_back(std::move(library));

    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE fcpxml>\n";
    writeNode(out, root, 0);
    res.xml = std::move(out);
    res.clips = clipCount;
    return res;
}

} // namespace dcore::fcpxml
