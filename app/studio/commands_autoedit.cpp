// ESCRITORIO · Estudio: órdenes de auto-edición determinista.
//
// Editar el material con reglas, no con un modelo: quitar repeticiones,
// recortar cada plano a su mejor momento, poner cada corte en el beat y
// cerrar los huecos. Todo se decide con la medida del material, así que el
// resultado es el mismo siempre que se ejecute sobre el mismo proyecto.
//
// LA MEDIDA. El vídeo se mide con las miniaturas que ya están en caché
// (MediaStrips): aquí no se decodifica vídeo. El audio se mide con la onda,
// que el visor también tiene calculada. Pero la caché se puede estar
// llenando, y una fuente a medio medir NO vale: el accessor entrega su
// última miniatura para los instantes de más tarde, así que la medida sería
// inventada. Por eso sólo entran en las reglas de material las fuentes
// MEDIDAS ENTERAS, y la orden dice cuáles son: el plan es condicional y su
// alcance se publica.
//
// LA MECÁNICA. El plan se calcula en el núcleo, paso a paso, con la misma
// mecánica que el motor (el recorte propaga a los vecinos y las demás pistas
// siguen el movimiento): lo que la orden anuncia es lo que sale. En modo
// "apply" se aplica entero dentro de UN gesto: un paso de deshacer.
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
constexpr double kEnvelopeStep = 0.01; // la envolvente: un pico cada 10 ms

CommandParam P(
    const char* name, const char* type, const QString& desc, bool required = false, QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required, std::move(choices), {}};
}

// Un clip de la línea de tiempo tal y como la publica el motor.
struct ClipInfo {
    quint32 id = 0;
    quint32 sourceId = 0;
    QString kind;
    double start = 0;    // s, en la línea de tiempo
    double duration = 0; // s, en la línea de tiempo
    double in = 0;       // s, en la fuente
};

struct TrackInfo {
    int index = 0;
    bool audio = false;
    bool locked = false;
    QString kind; // "main", "layer", "text", "fx"…
    std::vector<ClipInfo> clips;
};

struct MediaInfo {
    quint32 id = 0;
    QString name;
    QString kind;
    QString path;
    qint64 durationUs = 0;
};

std::vector<TrackInfo> readTracks(const QVariantList& tracks) {
    std::vector<TrackInfo> out;
    for (const QVariant& tv : tracks) {
        const QVariantMap t = tv.toMap();
        TrackInfo ti;
        ti.index = t.value(QStringLiteral("index")).toInt();
        ti.audio = t.value(QStringLiteral("isAudio")).toBool();
        ti.locked = t.value(QStringLiteral("locked")).toBool();
        ti.kind = t.value(QStringLiteral("kind")).toString();
        for (const QVariant& cv : t.value(QStringLiteral("clips")).toList()) {
            const QVariantMap c = cv.toMap();
            ClipInfo ci;
            ci.id = quint32(c.value(QStringLiteral("id")).toInt());
            ci.sourceId = quint32(c.value(QStringLiteral("source")).toInt());
            ci.kind = c.value(QStringLiteral("kind")).toString();
            ci.start = c.value(QStringLiteral("start")).toDouble() / kUs;
            ci.duration = c.value(QStringLiteral("duration")).toDouble() / kUs;
            ci.in = c.value(QStringLiteral("in")).toDouble() / kUs;
            ti.clips.push_back(ci);
        }
        out.push_back(std::move(ti));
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

// La línea de tiempo sobre la que decide el planificador: TODAS las pistas
// (vídeo y audio), con su bloqueo y su tipo. La proyección tiene que ser
// idéntica al motor, porque el recorte de una pista arrastra a las demás.
dcore::Timeline buildProjection(const std::vector<TrackInfo>& tracks) {
    dcore::Timeline tl;
    int videoCount = 0;
    int audioCount = 0;
    for (const TrackInfo& t : tracks) {
        if (t.audio)
            audioCount = std::max(audioCount, t.index + 1);
        else
            videoCount = std::max(videoCount, t.index + 1);
    }
    std::vector<dcore::TrackId> videoIds;
    std::vector<dcore::TrackId> audioIds;
    for (int i = 0; i < videoCount; ++i)
        videoIds.push_back(tl.addVideoTrack(i == 0 ? dcore::TrackType::Main : dcore::TrackType::Secondary));
    for (int i = 0; i < audioCount; ++i) audioIds.push_back(tl.addAudioTrack());
    for (const TrackInfo& t : tracks) {
        const dcore::TrackId id = t.audio ? audioIds.at(size_t(t.index)) : videoIds.at(size_t(t.index));
        if (t.audio)
            tl.audioTracks()[size_t(t.index)]->locked = t.locked;
        else
            tl.videoTracks()[size_t(t.index)]->locked = t.locked;
        for (const ClipInfo& c : t.clips) {
            if (c.duration <= 0 || c.start < 0 || c.in < 0) continue;
            auto cp = std::make_unique<dcore::Clip>();
            cp->id = c.id;
            cp->sourceId = c.sourceId;
            cp->sourceType = dcore::SourceType::Video;
            if (c.kind == QStringLiteral("text"))
                cp->sourceType = dcore::SourceType::Text;
            else if (c.kind != QStringLiteral("video"))
                cp->sourceType = dcore::SourceType::Image;
            cp->start = dcore::TimeUs(std::llround(c.start * kUs));
            cp->in = dcore::TimeUs(std::llround(c.in * kUs));
            cp->duration = dcore::TimeUs(std::llround(c.duration * kUs));
            try {
                tl.addClip(id, std::move(cp), t.audio, false);
            } catch (const std::exception&) {
                // Un clip con tiempos imposibles no puede estar en el plan.
            }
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
    constexpr double kProbe = 0.025; // más fino que el paso de las miniaturas
    quint64 lastKey = 0;
    bool haveLast = false;
    bool havePrev = false;
    double prevLuma = 0.0;
    for (double t = fromSec; t <= toSec + kProbe; t += kProbe) {
        const QImage img = strips->thumbAt(sourceId, dcore::TimeUs(std::llround(t * kUs)));
        if (img.isNull()) continue;
        const quint64 key = img.cacheKey();
        if (haveLast && key == lastKey) continue; // la misma miniatura: ya está medida
        lastKey = key;
        haveLast = true;
        const Measure m = measureThumb(img);
        if (!m.ok) continue;
        dcore::media::Sample s;
        s.t = t; // el tiempo de la FUENTE
        s.luma = m.luma;
        s.contrast = m.contrast;
        s.motion = havePrev ? std::fabs(m.luma - prevLuma) : 0.0;
        prevLuma = m.luma;
        havePrev = true;
        out.push_back(s);
    }
    return out;
}

// La envolvente de amplitud de un tramo de fuente: el pico cada 10 ms.
// Sale de la onda que el visor ya tiene calculada; aquí no se decodifica nada.
std::vector<double> envelopeOf(quint32 sourceId, double fromSec, double toSec) {
    std::vector<double> out;
    MediaStrips* strips = MediaStrips::instance();
    if (!strips || sourceId == 0 || toSec <= fromSec) return out;
    for (double t = fromSec; t < toSec; t += kEnvelopeStep) {
        const float p = strips->peak(
            sourceId, dcore::TimeUs(std::llround(t * kUs)), dcore::TimeUs(std::llround((t + kEnvelopeStep) * kUs)));
        if (p < 0) return {}; // sin datos: no hay envolvente
        out.push_back(double(p));
    }
    return out;
}

// Las tomas de voz: los tramos entre los silencios. El valor de cada uno es
// lo que llueve (su energía media sobre el pico), para poder quitar la toma
// mala. Los tiempos son de la FUENTE.
std::vector<Shot> takesOf(const std::vector<double>& envelope, double sourceStart) {
    std::vector<Shot> takes;
    if (envelope.size() < 8) return takes;
    double peak = 0.0;
    for (double v : envelope) peak = std::max(peak, v);
    if (peak <= 0.0) return takes;
    const double silence = 0.02 * peak;                                   // el suelo del silencio
    const size_t minSilence = size_t(std::max(1.0, 0.2 / kEnvelopeStep)); // 200 ms
    size_t i = 0;
    while (i < envelope.size()) {
        while (i < envelope.size() && envelope[i] <= silence) ++i;
        if (i >= envelope.size()) break;
        const size_t begin = i;
        double sum = 0.0;
        size_t count = 0;
        while (i < envelope.size()) {
            if (envelope[i] <= silence) {
                size_t j = i;
                while (j < envelope.size() && envelope[j] <= silence) ++j;
                if (j - i >= minSilence) break; // un silencio largo: la toma acaba
                i = j;                          // un hueco corto: la toma sigue
                continue;
            }
            sum += envelope[i];
            ++count;
            ++i;
        }
        if (count == 0) break;
        Shot s;
        s.start = sourceStart + double(begin) * kEnvelopeStep;
        s.end = sourceStart + double(i) * kEnvelopeStep;
        s.score = std::clamp((sum / double(count)) / peak, 0.0, 1.0);
        s.bestFrom = s.start;
        s.bestTo = s.end;
        takes.push_back(s);
    }
    return takes;
}

QString kindName(EditAction::Kind k) {
    switch (k) {
    case EditAction::Kind::Trim:
        return QStringLiteral("trim");
    case EditAction::Kind::Remove:
        return QStringLiteral("remove");
    case EditAction::Kind::CloseGap:
        return QStringLiteral("close_gap");
    case EditAction::Kind::SnapToBeat:
        return QStringLiteral("snap_to_beat");
    case EditAction::Kind::KeepOrder:
        return QStringLiteral("keep");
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
        rules = QStringList{QStringLiteral("dedupe"), QStringLiteral("weak"), QStringLiteral("trim"),
            QStringLiteral("gaps"), QStringLiteral("beat")};

    const std::vector<TrackInfo> tracks = readTracks(S.tracks());
    const std::map<quint32, MediaInfo> media = readMedia(S.media());
    size_t clipCount = 0;
    for (const TrackInfo& t : tracks) clipCount += t.clips.size();
    if (clipCount == 0) return Commands::fail(QStringLiteral("La línea de tiempo está vacía."));

    // La MÚSICA: la referencia. Marca el beat, así que no se toca; el resto
    // de lo que suena sí (una toma mala se quita, un hueco se cierra).
    // La música es el clip de audio que viene de un fichero de audio; si no
    // hay ninguno, el clip de audio más largo.
    const ClipInfo* longestAudio = nullptr;
    const ClipInfo* audioFile = nullptr;
    for (const TrackInfo& t : tracks) {
        for (const ClipInfo& c : t.clips) {
            if (!t.audio || c.duration <= 0) continue;
            if (!longestAudio || c.duration > longestAudio->duration) longestAudio = &c;
            const auto it = media.find(c.sourceId);
            if (it != media.end() && it->second.kind == QStringLiteral("audio") && !audioFile) audioFile = &c;
        }
    }
    const ClipInfo* music = audioFile ? audioFile : longestAudio;

    // Los BEATS: desfases desde el inicio de la música, para que si la
    // música se mueve (el recorte arrastra las pistas) los cortes van con
    // ella. Sin lista ni tempo, se detectan en la onda de la música.
    std::vector<double> beatOffsets;
    QString beatNote;
    MediaStrips* strips = MediaStrips::instance();
    if (a.contains(QStringLiteral("beats"))) {
        for (const QVariant& v : a.value(QStringLiteral("beats")).toList()) {
            const double abs = v.toDouble();
            beatOffsets.push_back(music ? abs - music->start : abs);
        }
    } else {
        const double bpm = a.value(QStringLiteral("bpm")).toDouble();
        if (bpm > 0.0 && music) {
            const double period = 60.0 / bpm;
            for (double t = 0.0; t < music->duration; t += period) beatOffsets.push_back(t);
            beatNote = QStringLiteral("tempo dado: %1 lpm").arg(bpm);
        } else if (music) {
            const std::vector<double> env = envelopeOf(music->sourceId, music->in, music->in + music->duration);
            const std::vector<double> detected = dcore::media::detectBeats(env, kEnvelopeStep);
            if (detected.empty())
                beatNote = QStringLiteral("no se han podido detectar los beats (la onda de la música "
                                          "aún no está calculada)");
            else
                beatNote = QStringLiteral("%1 beats detectados").arg(detected.size());
            for (double t : detected) beatOffsets.push_back(t);
        }
    }

    // La medida del material: primero se pide el análisis de cada fuente
    // (es idempotente), luego se comprueba cuáles están MEDIDAS ENTERAS.
    // Sólo esas entran en las reglas de material del vídeo.
    std::map<uint32_t, qint64> sourceDurations;
    std::set<quint32> measured, unmeasured;
    for (const TrackInfo& t : tracks) {
        for (const ClipInfo& c : t.clips) {
            if (c.sourceId == 0 || measured.count(c.sourceId) || unmeasured.count(c.sourceId)) continue;
            const auto it = media.find(c.sourceId);
            // 0 = duración desconocida: el motor no acota el recorte (igual que
            // aquí). Adivinarla sería mentir sobre el material.
            const qint64 durUs = it == media.end() ? 0 : it->second.durationUs;
            if (strips && it != media.end() && !it->second.path.isEmpty())
                strips->analyze(c.sourceId, it->second.path, durUs);
            sourceDurations[c.sourceId] = durUs;
            if (c.kind != QStringLiteral("video")) continue; // una imagen no tiene plano
            if (coverageOf(c.sourceId, durUs).complete)
                measured.insert(c.sourceId);
            else
                unmeasured.insert(c.sourceId);
        }
    }

    // Los planos de cada clip: del vídeo, de las miniaturas; del audio, de
    // la onda (las tomas de voz). Todo en tiempo de FUENTE.
    std::vector<ClipShots> clipShots;
    for (const TrackInfo& t : tracks) {
        for (const ClipInfo& c : t.clips) {
            if (c.sourceId == 0) continue;
            if (t.audio) {
                const std::vector<double> env = envelopeOf(c.sourceId, c.in, c.in + c.duration);
                const std::vector<Shot> takes = takesOf(env, c.in);
                if (takes.empty()) continue;
                ClipShots cs;
                cs.clipId = c.id;
                cs.in = c.in;
                cs.span = c.duration;
                cs.shots = takes;
                clipShots.push_back(std::move(cs));
                continue;
            }
            if (!measured.count(c.sourceId)) continue;
            const std::vector<dcore::media::Sample> s = samplesOf(c.sourceId, c.in, c.in + c.duration);
            if (s.size() < 2) continue;
            const std::vector<dcore::media::Cut> cuts = dcore::media::detectMotionCuts(s, 0.10);
            ClipShots cs;
            cs.clipId = c.id;
            cs.in = c.in;
            cs.span = c.duration;
            cs.shots = dcore::media::scoreShotsByMotion(s, dcore::media::cutTimes(cuts));
            clipShots.push_back(std::move(cs));
        }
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
    r.musicClipId = music ? music->id : 0;

    dcore::Timeline proj = buildProjection(tracks);
    const dcore::media::EditPlan plan = dcore::media::planAutoEdit(proj, clipShots, beatOffsets, r, sourceDurations);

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
    for (const std::string& w : plan.warnings) warnings << QString::fromStdString(w);
    if (!unmeasured.empty()) {
        QStringList names;
        for (quint32 id : unmeasured) {
            const auto it = media.find(id);
            names << (it != media.end() && !it->second.name.isEmpty() ? it->second.name : QString::number(id));
        }
        warnings << QStringLiteral("Fuente(s) sin medir enteras (%1): sus clips no entran en las reglas de "
                                   "material (plano débil ni recorte). Vuelve a pedir el plan cuando termine "
                                   "el análisis.")
                        .arg(names.join(QStringLiteral(", ")));
    }
    if (r.beat && beatOffsets.empty())
        warnings << QStringLiteral("No hay beats (ni lista, ni música con tempo, ni onda calculada): "
                                   "la regla del beat no se aplica.");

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
        measuredNames << (it != media.end() && !it->second.name.isEmpty() ? it->second.name : QString::number(id));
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
    extra["music"] = music ? music->id : 0;
    extra["beats"] = int(beatOffsets.size());
    extra["beat_note"] = beatNote;
    extra["measured_sources"] = QVariantList([&] {
        QVariantList v;
        for (const QString& s : measuredNames) v << s;
        return v;
    }());
    extra["unmeasured_sources"] = QVariantList([&] {
        QVariantList v;
        for (quint32 id : unmeasured) {
            const auto it = media.find(id);
            v << (it != media.end() && !it->second.name.isEmpty() ? it->second.name : QString::number(id));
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
        "los huecos. Cubre TODAS las pistas: en el vídeo, las reglas de material; en el audio, "
        "las tomas malas y los huecos — menos la música, que es la referencia del beat y no se "
        "toca. mode=plan sólo devuelve el plan (con el motivo de cada acción y el alcance de "
        "la medida); mode=apply lo aplica entero en un paso de deshacer.",
        {P("mode", "string", "plan (sólo devuelve el plan) o apply (lo aplica)", false,
             QStringList{QStringLiteral("plan"), QStringLiteral("apply")}),
            P("beats", "array", "instantes del beat, en segundos (relativos a la música si la hay)"),
            P("bpm", "number", "tempo de la música de la línea de tiempo (si no hay lista de beats)"),
            P("rules", "array", "reglas a aplicar: dedupe, weak, trim, gaps, beat"),
            P("min_score", "number", "puntuación mínima de un plano (0.25 por defecto)"),
            P("tolerance", "number", "tolerancia del beat, en segundos (0.12 por defecto)"),
            P("window", "number", "duración máxima del recorte, en segundos (2.0 por defecto)")},
        CmdTraits::Mutating | CmdTraits::Agent | CmdTraits::Palette,
        [s](const QVariantMap& a) { return runAutoEdit(*s, a); }});
}

} // namespace dcore::studio
