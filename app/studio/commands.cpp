#include "commands.h"
#include "studio_controller.h"
#include "app_log.h"
#include "../../core/timeline/behavior.h"
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

namespace dcore::studio {

Commands* Commands::instance() {
    static Commands* self = new Commands();
    return self;
}

Commands::Commands(QObject* parent) : QObject(parent) {}

Command* Commands::add(Command c) {
    for (auto& x : list_) if (x.name == c.name) { x = std::move(c); return &x; }
    list_.push_back(std::move(c));
    return &list_.back();
}

const Command* Commands::find(const QString& name) const {
    for (const auto& c : list_) if (c.name == name) return &c;
    return nullptr;
}

QVariantMap Commands::ok(const QVariantMap& extra) { QVariantMap m = extra; m["ok"] = true; return m; }
QVariantMap Commands::fail(const QString& why) { return QVariantMap{{"ok", false}, {"error", why}}; }

void Commands::setHistoryLabels(const QString& undoLabel, const QString& redoLabel) {
    if (undoLabel_ == undoLabel && redoLabel_ == redoLabel) return;
    undoLabel_ = undoLabel;
    redoLabel_ = redoLabel;
    emit historyLabelsChanged();
}

QVariantMap Commands::run(const QString& name, const QVariantMap& argsIn) {
    const Command* c = find(name);
    if (!c) return fail(tr("No existe la orden «%1».").arg(name));
    QVariantMap args = argsIn;
    // valores por defecto desde la selección de la interfaz
    for (const auto& p : c->params) {
        if (args.contains(p.name)) continue;
        if (p.name == QLatin1String("clip") && current_ > 0) args[p.name] = current_;
        else if (p.name == QLatin1String("clips") && !selection_.isEmpty()) args[p.name] = selection_;
        else if (p.name == QLatin1String("clips") && current_ > 0) args[p.name] = QVariantList{current_};
    }
    for (const auto& p : c->params)
        if (p.required && !args.contains(p.name)) return fail(tr("Falta «%1» para %2.").arg(p.name, c->title));
    for (const auto& p : c->params)
        if (!p.choices.isEmpty() && args.contains(p.name) && !p.choices.contains(args.value(p.name).toString()))
            return fail(tr("«%1» no es válido para %2; opciones: %3.").arg(args.value(p.name).toString(), p.name, p.choices.join(QStringLiteral(", "))));
    // El nombre del paso de deshacer: lo pone la orden que se va a ejecutar.
    // "undo"/"redo" no nombran un paso nuevo (consumen uno), así que no avisan.
    const bool isUndo = (name == QLatin1String("undo"));
    const bool isRedo = (name == QLatin1String("redo"));
    const QString labelBefore = isUndo ? undoLabel_ : (isRedo ? redoLabel_ : QString());
    const bool named = bridge_ && !isUndo && !isRedo && c->mutating();
    if (named) bridge_->onAction(c->title, c->name);
    QVariantMap r;
    try { r = c->run(args); }
    catch (const std::exception& e) { r = fail(QString::fromUtf8(e.what())); }
    if (!r.contains(QStringLiteral("ok"))) r["ok"] = true;
    // La orden falló y no dejó paso: su nombre no se hereda.
    if (named && !r.value(QStringLiteral("ok")).toBool())
        bridge_->onAction(QString(), QString());
    // La orden de deshacer/rehacer devuelve además el NOMBRE de lo que ha
    // hecho ("Deshacer «Transformar»"). La orden en sí no lo dice (vive en
    // commands_builtin.cpp, que no se toca): lo pone el registro.
    if (r.value(QStringLiteral("ok")).toBool() && (isUndo || isRedo))
        r[QStringLiteral("label")] = labelBefore;
    emit executed(name, args, r);
    return r;
}

QVariantList Commands::paletteItems() const {
    QVariantList out;
    for (const auto& c : list_) {
        if (!c.palette()) continue;
        bool needsArgs = false;
        for (const auto& p : c.params)
            if (p.required && p.name != QLatin1String("clip") && p.name != QLatin1String("clips")) needsArgs = true;
        QVariantMap item{{"name", c.name}, {"title", c.title}, {"category", c.category}, {"description", c.description},
                         {"needsClip", c.needsClip()}, {"needsArgs", needsArgs}};
        // El historial con nombre: la paleta dice QUÉ se va a deshacer.
        if (c.name == QLatin1String("undo") && !undoLabel_.isEmpty())
            item["title"] = tr("Deshacer «%1»").arg(undoLabel_);
        else if (c.name == QLatin1String("redo") && !redoLabel_.isEmpty())
            item["title"] = tr("Rehacer «%1»").arg(redoLabel_);
        out << item;
    }
    return out;
}

static QJsonObject paramSchema(const CommandParam& p) {
    if (!p.schema.isEmpty()) {
        QJsonObject s = p.schema;
        if (!s.contains(QStringLiteral("description"))) s["description"] = p.description;
        return s;
    }
    QJsonObject s{{"type", p.type}, {"description", p.description}};
    if (!p.choices.isEmpty()) s["enum"] = QJsonArray::fromStringList(p.choices);
    if (p.type == QLatin1String("array")) s["items"] = QJsonObject{{"type", "integer"}};
    if (p.type == QLatin1String("object")) s["additionalProperties"] = true;
    return s;
}

QJsonArray Commands::toolSchemas() const {
    QJsonArray out;
    for (const auto& c : list_) {
        if (!c.agent()) continue;
        QJsonObject props;
        QJsonArray req;
        for (const auto& p : c.params) {
            props[p.name] = paramSchema(p);
            if (p.required) req.append(p.name);
        }
        QJsonObject params{{"type", "object"}, {"properties", props}};
        if (!req.isEmpty()) params["required"] = req;
        out.append(QJsonObject{{"name", c.name}, {"description", c.description}, {"parameters", params}});
    }
    return out;
}

QVariantMap Commands::findClipState(int clipId) const {
    for (const QVariant& tv : StudioController::instance()->tracks())
        for (const QVariant& cv : tv.toMap().value(QStringLiteral("clips")).toList()) {
            const QVariantMap c = cv.toMap();
            if (c.value(QStringLiteral("id")).toInt() == clipId) {
                QVariantMap r = c;
                r["_track"] = tv.toMap().value(QStringLiteral("label"));
                r["_isAudio"] = tv.toMap().value(QStringLiteral("isAudio"));
                return r;
            }
        }
    return {};
}

// ── estado del proyecto para la IA (segundos, grados, factor) ─────────
static double r2(double v) { return std::round(v * 100.0) / 100.0; }
static double s2(const QVariant& us) { return r2(us.toDouble() / 1e6); }

// Valor fijo o resumen de la animación de una propiedad descrita por describeProp.
static QJsonValue propSummary(const QVariantMap& p, double scale) {
    const QVariantList keys = p.value(QStringLiteral("keys")).toList();
    if (keys.isEmpty()) return r2(p.value(QStringLiteral("def")).toDouble() * scale);
    if (keys.size() == 1) return r2(keys[0].toList().value(1).toDouble() * scale);
    QJsonArray ks;
    for (const QVariant& k : keys) {
        const QVariantList kv = k.toList();
        ks.append(QJsonArray{s2(kv.value(0)), r2(kv.value(1).toDouble() * scale), kv.value(2).toInt()});
    }
    return QJsonObject{{"keys_[t_s,value,curve]", ks}};
}

// El desplazamiento animable de una máscara (el seguimiento que la hace
// perseguir a un rasgo ✓): claves en segundos y píxeles del lienzo ✓
// (la publica la tarea del motor ✓); sin claves, 0 = estática ✓.
static QJsonValue offsetSummary(const QVariant& v) {
    const QVariantList ks = v.toList();
    if (ks.isEmpty()) return 0;
    QJsonArray a;
    for (const QVariant& kv : ks) {
        const QVariantMap k = kv.toMap();
        if (k.isEmpty()) continue;
        a.append(QJsonArray{r2(k.value("t").toDouble()), r2(k.value("v").toDouble()), k.value("c").toInt()});
    }
    return a.isEmpty() ? QJsonValue(0) : QJsonValue(QJsonObject{{"offset_px_[t_s,value,curve]", a}});
}

QJsonObject Commands::projectState() const {
    auto* S = StudioController::instance();
    QJsonArray tracks;
    for (const QVariant& tv : S->tracks()) {
        const QVariantMap t = tv.toMap();
        QJsonArray clips;
        for (const QVariant& cv : t.value(QStringLiteral("clips")).toList()) {
            const QVariantMap c = cv.toMap();
            QJsonObject o{{"id", c.value("id").toInt()}, {"kind", c.value("kind").toString()}, {"name", c.value("name").toString()},
                          {"start", s2(c.value("start"))}, {"end", r2((c.value("start").toDouble() + c.value("duration").toDouble()) / 1e6)},
                          {"source", c.value("source").toInt()}};
            if (c.value("hidden").toBool()) o["hidden"] = true;
            // Qué parte del ARCHIVO muestra (s): tras cortes, cada trozo es un clip.
            if (const QString k = c.value("kind").toString(); k == QLatin1String("video") || k == QLatin1String("audio")) {
                const double in = c.value("in").toDouble(), sp = std::max(0.01, c.value("speed", 1.0).toDouble());
                o["src_in"] = r2(in / 1e6);
                o["src_out"] = r2((in + c.value("duration").toDouble() * sp) / 1e6);
            }
            if (std::fabs(c.value("speed").toDouble() - 1) > 0.01) o["speed"] = r2(c.value("speed").toDouble());
            const QVariantMap pr = c.value("props").toMap();
            QJsonObject tf{{"x", propSummary(pr.value("pos_x").toMap(), 1)}, {"y", propSummary(pr.value("pos_y").toMap(), 1)},
                           {"scale", propSummary(pr.value("scale_x").toMap(), 1)},
                           {"rotation_deg", propSummary(pr.value("rotation").toMap(), 180.0 / M_PI)},
                           {"opacity", propSummary(pr.value("opacity").toMap(), 1)}};
            o["transform"] = tf;
            // Las máscaras de la capa: sus props y, si el seguimiento las
            // anima, el desplazamiento (píxeles del lienzo ✓).
            const QVariantList mk = c.value("masks").toList();
            if (!mk.isEmpty()) {
                QJsonArray ma;
                for (const QVariant& mv : mk) {
                    const QVariantMap m = mv.toMap();
                    ma.append(QJsonObject{{"mode", m.value("mode").toInt()},
                                          {"feather_px", r2(m.value("feather").toDouble())},
                                          {"expansion_px", r2(m.value("expansion").toDouble())},
                                          {"opacity", r2(m.value("opacity").toDouble())},
                                          {"inverted", m.value("inverted").toBool()},
                                          {"offset_x", offsetSummary(m.value("px_keys"))},
                                          {"offset_y", offsetSummary(m.value("py_keys"))},
                                          // La ROTOSCOPIA ✓: el interruptor va en el
                                          // estado ✓ (sale del MODELO ✓, no se
                                          // deduce de las claves ✗): quien
                                          // conduce la app (un agente por MCP ✓)
                                          // tiene que PODER VER si la máscara
                                          // sigue al rasgo ✓.
                                          {"followsTrack", m.value("followsTrack").toBool()},
                                          {"track_samples", m.value("trackSamples").toInt()}});
                }
                o["masks"] = ma;
            }
            const QStringList fx = c.value("effects").toStringList();
            if (!fx.isEmpty()) o["effects"] = QJsonArray::fromStringList(fx);
            const QVariantMap a = c.value("anim").toMap();
            if (!a.isEmpty() && (a.value("animIn").toString() != "none" || a.value("animOut").toString() != "none" || a.value("loop").toString() != "none"))
                o["animation"] = QJsonObject{{"in", a.value("animIn").toString()}, {"in_duration", r2(a.value("inDur").toDouble())},
                                             {"out", a.value("animOut").toString()}, {"out_duration", r2(a.value("outDur").toDouble())},
                                             {"loop", a.value("loop").toString()}, {"loop_amount", r2(a.value("loopAmt").toDouble())}};
            const QVariantList beh = c.value("behaviors").toList();
            if (!beh.isEmpty()) {
                QJsonArray bs;
                for (const QVariant& bv : beh) {
                    const QVariantMap b = bv.toMap();
                    bs.append(QJsonObject{{"type", b.value("type").toString()}, {"target", b.value("target").toString()},
                                          {"amount", r2(b.value("amount").toDouble())}, {"speed", r2(b.value("speed").toDouble())},
                                          {"enabled", b.value("enabled").toBool()}});
                }
                o["behaviors"] = bs;
            }
            if (c.contains("text")) {
                const QVariantMap ts = c.value("text").toMap();
                o["text"] = QJsonObject{{"text", ts.value("text").toString()}, {"font", ts.value("family").toString()},
                                        {"size", ts.value("size").toDouble()}, {"weight", ts.value("weight").toInt()},
                                        {"color", ts.value("color").toString()}, {"stroke", ts.value("stroke").toBool()},
                                        {"shadow", ts.value("shadow").toBool()}, {"box", ts.value("box").toBool()}};
                if (ts.contains("letters")) {
                    const QVariantMap L = ts.value("letters").toMap();
                    QJsonObject t = o["text"].toObject();
                    t["letters"] = QJsonObject{{"in", L.value("in").toString()}, {"out", L.value("out").toString()}, {"by", L.value("by").toString()},
                                               {"stagger", r2(L.value("stagger").toDouble())}, {"duration", r2(L.value("dur").toDouble())},
                                               {"loop", L.value("loop").toString()}};
                    o["text"] = t;
                }
            }
            if (c.contains("shape")) {
                const QVariantMap sh = c.value("shape").toMap();
                o["shape"] = QJsonObject{{"type", sh.value("type").toString()}, {"w", r2(sh.value("w").toDouble())}, {"h", r2(sh.value("h").toDouble())},
                                         {"fill", sh.value("fill").toBool()}, {"fillColor", sh.value("fillColor").toString()},
                                         {"stroke", sh.value("stroke").toBool()}, {"strokeColor", sh.value("strokeColor").toString()},
                                         {"draw", sh.value("draw").toString()}};
            }
            if (c.contains("matte")) {
                static const char* mm[] = {"none", "alpha", "alpha_inverted", "luma", "luma_inverted"};
                const QVariantMap mt = c.value("matte").toMap();
                o["track_matte"] = QJsonObject{{"mode", mm[std::clamp(mt.value("mode").toInt(), 0, 4)]}, {"matte_clip", mt.value("clip").toInt()}};
            }
            if (c.value("transitionOut").toInt() > 0)
                o["transition_to_next"] = QJsonObject{{"type", c.value("transitionOut").toInt()}, {"duration", s2(c.value("transitionDur"))},
                                                      {"align", c.value("transitionAlign").toInt() ? "center" : "end"}};
            if (const int b = c.value("blend").toInt(); b > 0) {
                // 32 modos de After Effects, en el orden del enum BlendMode.
                static const char* bm[] = {"normal", "add", "multiply", "screen", "darken", "lighten", "overlay", "hard_light",
                                           "soft_light", "color_dodge", "color_burn", "difference", "exclusion",
                                           "darker_color", "lighter_color", "linear_burn", "classic_color_burn", "classic_color_dodge",
                                           "linear_dodge", "linear_light", "vivid_light", "pin_light", "hard_mix", "classic_difference",
                                           "subtract", "divide", "dissolve", "dancing_dissolve", "hue", "saturation", "color", "luminosity"};
                o["blend_mode"] = bm[std::clamp(b, 0, 31)];
            }
            clips.append(o);
        }
        QJsonObject to{{"track", t.value("label").toString()}, {"index", t.value("index").toInt()}, {"name", t.value("name").toString()},
                       {"audio", t.value("isAudio").toBool()}, {"clips", clips}};
        if (t.value("locked").toBool()) to["locked"] = true;
        tracks.append(to);
    }
    QJsonArray media;
    for (const QVariant& mv : S->media()) {
        const QVariantMap m = mv.toMap();
        media.append(QJsonObject{{"source", m.value("id").toInt()}, {"name", m.value("name").toString()}, {"kind", m.value("kind").toString()},
                                 {"duration", s2(m.value("duration"))}, {"in_timeline", m.value("inTimeline").toBool()}});
    }
    QJsonArray comp;
    for (const QVariant& v : S->compPath()) comp.append(v.toMap().value("name").toString());
    QJsonObject out{{"canvas", QJsonObject{{"width", S->frameWidth()}, {"height", S->frameHeight()}, {"fps", S->fps()}}},
                    {"duration", s2(S->duration())}, {"playhead", s2(S->position())},
                    {"editing", comp}, {"selected_clip", current_},
                    {"tracks_top_to_bottom", tracks}, {"media_library", media}};
    if (S->workEnd() > 0) out["work_area"] = QJsonArray{s2(S->workStart()), s2(S->workEnd())};
    QJsonArray marks;
    for (const QVariant& v : S->markers()) { const QVariantMap m = v.toMap(); marks.append(QJsonObject{{"time", s2(m.value("t"))}, {"name", m.value("name").toString()}}); }
    if (!marks.isEmpty()) out["markers"] = marks;
    return out;
}

QJsonObject Commands::catalog() const {
    QJsonArray beh;
    for (const auto& t : behaviorTypes())
        beh.append(QJsonObject{{"type", QString::fromLatin1(t.id)}, {"name", QString::fromUtf8(t.name)}, {"what", QString::fromUtf8(t.hint)},
                               {"default_target", QString::fromLatin1(t.defaultTarget)}, {"default_speed", t.defaultSpeed}});
    return QJsonObject{
        {"effects", QJsonArray::fromStringList(StudioController::instance()->effectNames())},
        {"animation_in", QJsonArray{"none", "fade", "rise", "pop", "stamp", "elastic", "slide_up", "slide_down", "slide_left", "slide_right", "zoom", "drop", "flip", "spin", "typewriter (solo títulos)"}},
        {"animation_out", QJsonArray{"none", "fade", "rise", "pop", "slide_up", "slide_down", "slide_left", "slide_right", "zoom", "drop", "flip", "spin", "typewriter (solo títulos)"}},
        {"animation_loop", QJsonArray{"none", "float", "breathe", "pulse", "swing", "wiggle", "kenburns", "spin"}},
        {"animation_styles", QJsonObject{{"comercial", "pop + latido + encoger"}, {"elegante", "elevar + flotar + desvanecer"},
                                          {"impacto", "sello + temblor + zoom"}, {"precio", "muelle + latido + caer"},
                                          {"historia", "deslizar + Ken Burns"}, {"maquina", "escritura letra a letra (títulos)"}}},
        {"text_letters_in_out", QJsonArray{"none", "fade", "rise", "cascade", "pop", "drop", "flip", "spin", "spread", "scramble", "typewriter"}},
        {"text_letters_loop", QJsonArray{"none", "wave", "bounce", "jitter"}},
        {"behaviors", beh},
        {"behavior_targets", QJsonArray{"pos_x", "pos_y", "scale", "rotation", "opacity"}},
        {"keyframe_curves", QJsonObject{{"0", "lineal"}, {"1", "mantener"}, {"2", "suave (Easy Ease)"}, {"3", "acelerar"},
                                         {"4", "frenar"}, {"5", "pasarse (back)"}, {"6", "muelle (elastic)"}, {"7", "rebote (bounce)"}}},
        {"canvas_formats", QJsonArray{"16:9", "9:16", "1:1", "4:5"}},
        {"transitions", transitionCatalog()},
    };
}

} // namespace dcore::studio
