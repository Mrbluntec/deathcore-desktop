// ESCRITORIO · Estudio: órdenes de auto-edición determinista.
//
// Editar el material con reglas, no con un modelo: quitar repeticiones,
// recortar cada plano a su mejor momento, poner cada corte en el beat y
// cerrar los huecos. Todo se decide con la medida del material, así que el
// resultado es el mismo siempre que se ejecute sobre el mismo proyecto.
//
// LA MEDIDA. Sale de las miniaturas que ya están en caché (MediaStrips): aquí
// no se decodifica vídeo. Pero la caché se puede estar llenando, y una fuente
// a medio medir NO vale: el accessor entrega su última miniatura para los
// instantes de más tarde, así que la medida sería inventada. Por eso sólo
// entran en las reglas de material las fuentes MEDIDAS ENTERAS, y la orden
// dice cuáles son: el plan es condicional y su alcance se publica.
//
// LA MECÁNICA. El plan se calcula en el núcleo, paso a paso, con la misma
// mecánica que el motor (el recorte propaga a los vecinos): lo que la orden
// anuncia es lo que sale. En modo "apply" se aplica entero dentro de UN
// gesto: un paso de deshacer.
#include "commands.h"
#include "media_strips.h"
#include "studio_controller.h"

#include "../../core/media/auto_edit.h"
#include "../../core/timeline/timeline.h"

#include <QImage>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace dcore::studio {
namespace {

using dcore::media::ClipShots;
using dcore::media::EditAction;
using dcore::media::Shot;

constexpr double kUs = 1e6;

CommandParam P(const char* name, const char* type, const QString& desc, bool required = false,
               QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required,
                        std::move(choices), {}};
}

// Un clip de la línea de tiempo tal y como la publica el motor.
struct ClipInfo {
    quint32 id = 0;
    quint32 sourceId = 0;
    QString kind;
    double start = 0;     // s, en la línea de tiempo
    double duration = 0;  // s, en la línea de tiempo
    double in = 0;        // s, en la fuente
    int track = 0;
    bool audio = false;
};

struct TrackInfo {
    int index = 0;
    bool audio = false;
    bool locked = false;
    int clips = 0;
    QString kind;   // "main", "layer", "text", "fx"…
};

struct MediaInfo {
    quint32 id = 0;
    QString name;
    QString kind;
    QString path;
    qint64 durationUs = 0;
};

std::vector<ClipInfo> readClips(const QVariantList& tracks, std::vector<TrackInfo>* trackInfos) {
    std::vector<ClipInfo> out;
    for (const QVariant& tv : tracks) {
        const QVariantMap t = tv.toMap();
        TrackInfo ti;
        ti.index = t.value(QStringLiteral("index")).toInt();
        ti.audio = t.value(QStringLiteral("isAudio")).toBool();
        ti.locked = t.value(QStringLiteral("locked")).toBool();
        ti.kind = t.value(QStringLiteral("kind")).toString();
        const QVariantList clipList = t.value(QStringLiteral("clips")).toList();
        ti.clips = int(clipList.size());
        if (trackInfos) trackInfos->push_back(ti);
        for (const QVariant& cv : clipList) {
            const QVariantMap c = cv.toMap();
            ClipInfo ci;
            ci.id = quint32(c.value(QStringLiteral("id")).toInt());
            ci.sourceId = quint32(c.value(QStringLiteral("source")).toInt());
            ci.kind = c.value(QStringLiteral("kind")).toString();
            ci.start = c.value(QStringLiteral("start")).toDouble() / kUs;
            ci.duration = c.value(QStringLiteral("duration")).toDouble() / kUs;
            ci.in = c.value(QStringLiteral("in")).toDouble() / kUs;
            ci.track = ti.index;
            ci.audio = ti.audio;
            out.push_back(ci);
        }
    }
    return out;
}

std::map<quint32, MediaInfo> readMedia(const QVariantList& media) {
    std::map<quint32, MediaInfo> out;
    for (const QVariant& mv : media) {
        const QVariantMap m = mv.toMap();
        MediaInfo mi;
        mi.id = quint32(m.value(QStringLiteral("id")).toInt());
        mi.name = m.value(QStringLiteral("name")).toString();
        mi.kind = m.value(QStringLiteral("kind")).toString();
        mi.path = m.value(QStringLiteral("path")).toString();
        mi.durationUs = qint64(m.value(QStringLiteral("duration")).toDouble());
        out[mi.id] = mi;
    }
    return out;
}

// La pista de imagen: la PRINCIPAL del motor si tiene clips; si no, la de
// vídeo con más clips. El plan se decide sobre ella: es la que se monta, y
// las capas y la música las coloca la persona.
int pictureTrack(const std::vector<TrackInfo>& tracks) {
    int main = -1;
    int best = -1;
    int bestClips = 0;
    for (const TrackInfo& t : tracks) {
        if (t.audio || t.clips <= 0) continue;
        if (t.kind == QStringLiteral("main")) {
            main = t.index;
            break;
        }
        if (t.clips > bestClips) {
            bestClips = t.clips;
            best = t.index;
        }
    }
    return main >= 0 ? main : best;
}

// La línea de tiempo sobre la que decide el planificador: una sola pista de
// vídeo con los clips de la pista de imagen.
dcore::Timeline buildProjection(const std::vector<ClipInfo>& clips) {
    dcore::Timeline tl;
    const dcore::TrackId tr = tl.addVideoTrack(dcore::TrackType::Main);
    for (const ClipInfo& c : clips) {
        if (c.duration <= 0 || c.start < 0 || c.in < 0) continue;
        auto cp = std::make_unique<dcore::Clip>();
        cp->id = c.id;
        cp->sourceId = c.sourceId;
        // El tipo importa: el motor acota el recorte al material disponible
        // sólo en las fuentes de vídeo.
        if (c.kind == QStringLiteral("text")) cp->sourceType = dcore::SourceType::Text;
        else if (c.kind == QStringLiteral("video")) cp->sourceType = dcore::SourceType::Video;
        else cp->sourceType = dcore::SourceType::Image;
        cp->start = dcore::TimeUs(std::llround(c.start * kUs));
        cp->in = dcore::TimeUs(std::llround(c.in * kUs));
        cp->duration = dcore::TimeUs(std::llround(c.duration * kUs));
        try {
            tl.addClip(tr, std::move(cp), false, false);
        } catch (const std::exception&) {
            // Un clip con tiempos imposibles no puede estar en el plan.
        }
    }
    return tl;
}

// ¿Está la fuente MEDIDA ENTERA? El analizador deja una miniatura cada
// `step`; si faltan, el accessor entrega la ÚLTIMA para los instantes de más
// tarde y la medida sería una invención. Medida entera = todas las
// miniaturas están.
struct Coverage {
    int expected = 0;
    int seen = 0;
    bool complete = false;
};

Coverage coverageOf(quint32 sourceId, qint64 durUs) {
    Coverage c;
    MediaStrips* strips = MediaStrips::instance();
    if (!strips || durUs <= 0) return c;
    const qint64 step = std::clamp<qint64>(durUs / 120, 100'000, 2'000'000);
    const qint64 first = step / 2;
    if (first >= durUs) return c;
    c.expected = int((durUs - first + step - 1) / step);
    std::vector<quint64> keys;
    keys.reserve(size_t(c.expected));
    for (int k = 0; k < c.expected; ++k) {
        const QImage img = strips->thumbAt(sourceId, dcore::TimeUs(first + qint64(k) * step));
        if (img.isNull()) continue;
        keys.push_back(img.cacheKey());
    }
    std::sort(keys.begin(), keys.end());
    c.seen = int(std::unique(keys.begin(), keys.end()) - keys.begin());
    c.complete = c.expected > 0 && c.seen >= c.expected;
    return c;
}

// La medida de una miniatura: la luminancia media y su dispersión.
struct Measure {
    double luma = 0;
    double contrast = 0;
    bool ok = false;
};

Measure measureThumb(const QImage& img) {
    Measure m;
    if (img.isNull()) return m;
    const QImage g = img.convertToFormat(QImage::Format_Grayscale8);
    const int w = g.width(), h = g.height();
    if (w <= 0 || h <= 0) return m;
    const double n = double(w) * double(h);
    double sum = 0.0, sum2 = 0.0;
    for (int y = 0; y < h; ++y) {
        const uchar* line = g.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const double v = double(line[x]) / 255.0;
            sum += v;
            sum2 += v * v;
        }
    }
    m.luma = sum / n;
    const double var = std::max(0.0, sum2 / n - m.luma * m.luma);
    m.contrast = std::clamp(std::sqrt(var) / 0.25, 0.0, 1.0);
    m.ok = true;
    return m;
}

// Las muestras del material que usa un clip: de las miniaturas en caché.
// NO se decodifica vídeo. Cada miniatura se mide una sola vez (el accessor
// entrega la misma imagen para un trozo entero).
std::vector<dcore::media::Sample> samplesOf(quint32 sourceId, double fromSec, double toSec) {
    std::vector<dcore::media::Sample> out;
    if (sourceId == 0 || toSec <= fromSec) return out;
    MediaStrips* strips = MediaStrips::instance();
    if (!strips) return out;
    constexpr double kProbe = 0.025;   // más fino que el paso de las miniaturas
    quint64 lastKey = 0;
    bool haveLast = false;
    bool havePrev = false;
    double prevLuma = 0.0;
    for (double t = fromSec; t <= toSec + kProbe; t += kProbe) {
        const QImage img = strips->thumbAt(sourceId, dcore::TimeUs(std::llround(t * kUs)));
        if (img.isNull()) continue;
        const quint64 key = img.cacheKey();
        if (haveLast && key == lastKey) continue;   // la misma miniatura: ya está medida
        lastKey = key;
        haveLast = true;
        const Measure m = measureThumb(img);
        if (!m.ok) continue;
        dcore::media::Sample s;
        s.t = t;              // el tiempo de la FUENTE
        s.luma = m.luma;
        s.contrast = m.contrast;
        s.motion = havePrev ? std::fabs(m.luma - prevLuma) : 0.0;
        prevLuma = m.luma;
        havePrev = true;
        out.push_back(s);
    }
    return out;
}

QString kindName(EditAction::Kind k) {
    switch (k) {
    case EditAction::Kind::Trim: return QStringLiteral("trim");
    case EditAction::Kind::Remove: return QStringLiteral("remove");
    case EditAction::Kind::CloseGap: return QStringLiteral("close_gap");
    case EditAction::Kind::SnapToBeat: return QStringLiteral("snap_to_beat");
    case EditAction::Kind::KeepOrder: return QStringLiteral("keep");
    }
    return QStringLiteral("keep");
}

QVariantMap runAutoEdit(StudioController& S, const QVariantMap& a) {
    const QString mode = a.value(QStringLiteral("mode"), QStringLiteral("plan")).toString();
    if (mode != QStringLiteral("plan") && mode != QStringLiteral("apply"))
        return Commands::fail(QStringLiteral("El modo debe ser \"plan\" o \"apply\"."));

    const double minScore = a.value(QStringLiteral("min_score"), 0.25).toDouble();
    const double tolerance = a.value(QStringLiteral("tolerance"), 0.12).toDouble();
    const double window = a.value(QStringLiteral("window"), 2.0).toDouble();
    QStringList rules = a.value(QStringLiteral("rules")).toStringList();
    if (rules.isEmpty())
        rules = QStringList{ QStringLiteral("dedupe"), QStringLiteral("weak"),
                             QStringLiteral("trim"), QStringLiteral("gaps"),
                             QStringLiteral("beat") };

    std::vector<TrackInfo> trackInfos;
    const std::vector<ClipInfo> clips = readClips(S.tracks(), &trackInfos);
    if (clips.empty())
        return Commands::fail(QStringLiteral("La línea de tiempo está vacía."));

    const std::map<quint32, MediaInfo> media = readMedia(S.media());
    const int picture = pictureTrack(trackInfos);
    if (picture < 0)
        return Commands::fail(QStringLiteral("No hay pista de vídeo con clips."));

    // Los clips de la pista de imagen (y sólo ellos: el plan se decide sobre
    // el montaje, no sobre las capas ni sobre la música).
    std::vector<ClipInfo> pictureClips;
    for (const ClipInfo& c : clips)
        if (!c.audio && c.track == picture) pictureClips.push_back(c);

    // Los beats: los que da quien llama, o los que salen del tempo de la
    // música que ya está en la línea de tiempo.
    std::vector<double> beats;
    if (a.contains(QStringLiteral("beats"))) {
        for (const QVariant& v : a.value(QStringLiteral("beats")).toList())
            beats.push_back(v.toDouble());
    } else {
        const double bpm = a.value(QStringLiteral("bpm")).toDouble();
        const ClipInfo* music = nullptr;
        for (const ClipInfo& c : clips)
            if (c.audio && c.duration > 0 && (!music || c.duration > music->duration)) music = &c;
        if (bpm > 0.0 && music) {
            const double period = 60.0 / bpm;
            for (double t = music->start; t < music->start + music->duration; t += period)
                beats.push_back(t);
        }
    }

    // La medida del material: primero se pide el análisis de cada fuente
    // (es idempotente), luego se comprueba cuáles están MEDIDAS ENTERAS.
    // Sólo esas entran en las reglas de material.
    std::map<uint32_t, qint64> sourceDurations;
    std::set<quint32> measured, unmeasured;
    MediaStrips* strips = MediaStrips::instance();
    for (const ClipInfo& c : pictureClips) {
        if (c.sourceId == 0 || measured.count(c.sourceId) || unmeasured.count(c.sourceId)) continue;
        // Una imagen no tiene plano ni movimiento: las reglas de material no
        // le aplican (y no hay miniaturas que medir).
        if (c.kind != QStringLiteral("video")) continue;
        const auto it = media.find(c.sourceId);
        // 0 = duración desconocida: el motor no acota el recorte (igual que
        // aquí). Adivinarla sería mentir sobre el material.
        const qint64 durUs = it == media.end() ? 0 : it->second.durationUs;
        if (strips && it != media.end() && !it->second.path.isEmpty())
            strips->analyze(c.sourceId, it->second.path, durUs);
        sourceDurations[c.sourceId] = durUs;
        if (coverageOf(c.sourceId, durUs).complete) measured.insert(c.sourceId);
        else unmeasured.insert(c.sourceId);
    }

    // Los planos de cada clip medido, en tiempo de fuente.
    std::vector<ClipShots> clipShots;
    for (const ClipInfo& c : pictureClips) {
        if (!measured.count(c.sourceId)) continue;
        const std::vector<dcore::media::Sample> s =
            samplesOf(c.sourceId, c.in, c.in + c.duration);
        if (s.size() < 2) continue;
        const std::vector<dcore::media::Cut> cuts = dcore::media::detectMotionCuts(s, 0.10);
        ClipShots cs;
        cs.clipId = c.id;
        cs.in = c.in;
        cs.span = c.duration;
        cs.shots = dcore::media::scoreShotsByMotion(s, dcore::media::cutTimes(cuts));
        clipShots.push_back(std::move(cs));
    }

    // El plan: cada regla ve el resultado de la anterior, y cada acción se
    // calcula sobre el estado que deja la anterior.
    dcore::media::AutoEditRules r;
    r.dedupe = rules.contains(QStringLiteral("dedupe"));
    r.weak = rules.contains(QStringLiteral("weak"));
    r.trim = rules.contains(QStringLiteral("trim"));
    r.gaps = rules.contains(QStringLiteral("gaps"));
    r.beat = rules.contains(QStringLiteral("beat"));
    r.minScore = minScore;
    r.beatTolerance = tolerance;
    r.windowSeconds = window;

    dcore::Timeline proj = buildProjection(pictureClips);
    const dcore::media::EditPlan plan =
        dcore::media::planAutoEdit(proj, clipShots, beats, r, sourceDurations);

    // Lo que el plan dice, acción por acción, con su motivo.
    QVariantList planOut;
    for (const EditAction& act : plan.actions) {
        QVariantMap m;
        m["kind"] = kindName(act.kind);
        m["clip"] = int(act.clipId);
        m["from"] = act.from;
        m["to"] = act.to;
        m["at"] = act.at;
        m["score"] = act.score;
        m["reason"] = QString::fromStdString(act.reason);
        planOut << m;
    }

    QStringList warnings;
    for (const std::string& w : plan.warnings)
        warnings << QString::fromStdString(w);
    if (!unmeasured.empty()) {
        QStringList names;
        for (quint32 id : unmeasured) {
            const auto it = media.find(id);
            names << (it != media.end() && !it->second.name.isEmpty() ? it->second.name
                                                                       : QString::number(id));
        }
        warnings << QStringLiteral(
                        "Fuente(s) sin medir enteras (%1): sus clips no entran en las reglas de "
                        "material (plano débil ni recorte). Vuelve a pedir el plan cuando termine "
                        "el análisis.")
                        .arg(names.join(QStringLiteral(", ")));
    }
    if (r.beat && beats.empty())
        warnings << QStringLiteral("No hay beats (ni lista ni música con tempo): la regla del beat no se aplica.");
    // La música suelta: el motor arrastra las demás pistas al recortar, así que
    // el beat se va de sitio. Con la pista bloqueada, la música se queda.
    if (r.beat && !beats.empty()) {
        for (const TrackInfo& t : trackInfos) {
            if (!t.audio || t.locked) continue;
            warnings << QStringLiteral(
                            "La pista de audio no está bloqueada: al recortar, el motor arrastra las "
                            "demás pistas y el beat se desplaza. Bloquea la pista de música para que "
                            "el plan sea exacto.");
            break;
        }
    }

    if (mode == QStringLiteral("apply") && !plan.actions.empty()) {
        // UN gesto: todo el plan es un paso de deshacer.
        S.beginGesture();
        for (const EditAction& act : plan.actions) {
            switch (act.kind) {
            case EditAction::Kind::Remove:
                // Sin propagar: el hueco lo cierra la regla de huecos.
                S.removeClip(int(act.clipId), false);
                break;
            case EditAction::Kind::Trim:
                S.trimClip(int(act.clipId), true, act.from * kUs);
                S.trimClip(int(act.clipId), false, act.to * kUs);
                break;
            case EditAction::Kind::CloseGap:
                S.moveClip(int(act.clipId), act.from * kUs);
                break;
            case EditAction::Kind::SnapToBeat:
                S.trimClip(int(act.clipId), false, act.to * kUs);
                break;
            case EditAction::Kind::KeepOrder:
                break;
            }
        }
        S.endGesture(true);
    }

    QStringList measuredNames;
    for (quint32 id : measured) {
        const auto it = media.find(id);
        measuredNames << (it != media.end() && !it->second.name.isEmpty() ? it->second.name
                                                                         : QString::number(id));
    }

    QVariantMap extra;
    extra["mode"] = mode;
    extra["plan"] = planOut;
    extra["actions"] = int(plan.actions.size());
    extra["removed_seconds"] = plan.removedSeconds;
    extra["warnings"] = QVariantList([&] {
        QVariantList w;
        for (const QString& s : warnings) w << s;
        return w;
    }());
    extra["picture_track"] = picture;
    extra["measured_sources"] = QVariantList([&] {
        QVariantList v;
        for (const QString& s : measuredNames) v << s;
        return v;
    }());
    extra["unmeasured_sources"] = QVariantList([&] {
        QVariantList v;
        for (quint32 id : unmeasured) {
            const auto it = media.find(id);
            v << (it != media.end() && !it->second.name.isEmpty() ? it->second.name
                                                                  : QString::number(id));
        }
        return v;
    }());
    extra["applied"] = (mode == QStringLiteral("apply"));
    return Commands::ok(extra);
}

} // namespace

void registerAutoEditCommands(Commands& R, StudioController& S) {
    StudioController* s = &S;
    R.add({"auto_edit", "Auto-edición por reglas", "Línea de tiempo",
           "Edita el material con reglas medibles, sin modelo: quita los repetidos y los planos "
           "débiles, recorta cada plano a su mejor momento, pone cada corte en el beat y cierra "
           "los huecos. mode=plan sólo devuelve el plan (con el motivo de cada acción y el "
           "alcance de la medida); mode=apply lo aplica entero en un paso de deshacer.",
           {P("mode", "string", "plan (sólo devuelve el plan) o apply (lo aplica)", false,
              QStringList{ QStringLiteral("plan"), QStringLiteral("apply") }),
            P("beats", "array", "instantes del beat, en segundos"),
            P("bpm", "number", "tempo de la música de la línea de tiempo (si no hay lista de beats)"),
            P("rules", "array", "reglas a aplicar: dedupe, weak, trim, gaps, beat"),
            P("min_score", "number", "puntuación mínima de un plano (0.25 por defecto)"),
            P("tolerance", "number", "tolerancia del beat, en segundos (0.12 por defecto)"),
            P("window", "number", "duración máxima del recorte, en segundos (2.0 por defecto)")},
           CmdTraits::Mutating | CmdTraits::Ai | CmdTraits::Palette,
           [s](const QVariantMap& a) { return runAutoEdit(*s, a); }});
}

} // namespace dcore::studio
