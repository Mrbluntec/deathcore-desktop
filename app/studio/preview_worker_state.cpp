// ESCRITORIO · Serialización del estado del timeline/medios hacia la interfaz QML.
#include "preview_worker.h"
#include "model3d_render.h"
#include "text_render.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

namespace dcore::studio {

using namespace dcore::desktop;

namespace {

QVariantMap describeProp(const Property<float>& p) {
    QVariantList keys;
    for (auto& k : p.keys()) keys << QVariant(QVariantList{double(k.t), double(k.value), int(k.mode), double(k.outInf), double(k.inInf)});
    return QVariantMap{{"def", double(p.defaultValue())}, {"keys", keys}};
}

std::tuple<double, double, double> paramRange(const std::string& n, float def) {
    auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    if (n == "type" || n == "mode" || n == "segments") return {0, std::max(8.0, double(def) * 2), 1};
    if (n == "echoes") return {1, 8, 1};
    if (n == "operatorMode") return {0, 6, 1};
    if (n == "inverted" || n == "absolute") return {0, 1, 1};
    if (n == "shape") return {0, 6, 1};
    if (n == "mirrorEdges" || n == "horizontalPhase") return {0, 1, 1};
    if (n == "tileWidth" || n == "tileHeight") return {5, 200, 1};
    if (n == "phase") return {-360, 360, 1};
    if (n == "animateFps") return {0, 30, 1};
    if (n == "strokeAngle" || n == "bend") return {-180, 180, 1};
    if (n == "width") return {0.01, 0.6, 0.005};
    if (n == "length" || n == "distance") return {0.0, 0.15, 0.002};
    if (n == "samples") return {3, 32, 1};
    if (n == "softness") return {0.0, 0.08, 0.001};
    if (n == "shadowOnly" || n == "unmult") return {0, 1, 0.01};
    if (n == "thresholdSmooth") return {0.0, 1.0, 0.01};
    if (n == "falloff") return {0.2, 4.0, 0.05};
    if (n == "aspectRatio") return {-1.0, 1.0, 0.02};
    if (n == "chromaticAb") return {0.0, 1.0, 0.01};
    if (n == "tintR" || n == "tintG" || n == "tintB") return {0.0, 2.0, 0.02};
    if (n == "radius" && std::fabs(def - 64.f) < 0.01f) return {0.0, 300.0, 1.0};
    if (n == "exposure" && std::fabs(def - 1.25f) < 0.01f) return {0.0, 5.0, 0.05};
    if (n == "completion" || n == "startX" || n == "startY" || n == "endX" || n == "endY" ||
        n == "colorR" || n == "colorG" || n == "colorB") return {0.0, 1.0, 0.01};
    if (n == "edgeIntensity") return {0.0, 2.5, 0.02};
    if (n == "edgeThickness") return {0.002, 0.08, 0.002};
    if (n == "offsetX" || n == "offsetY") return {-0.2, 0.2, 0.005};
    if (n.rfind("lift_", 0) == 0 || n.rfind("gamma_", 0) == 0 || n.rfind("gain_", 0) == 0 || n.rfind("offset_", 0) == 0) return {-1, 1, 0.01};
    if ((has("saturation") || has("contrast")) && def == 1) return {0, 2, 0.01};
    if (has("Deg") || ((has("angle") || has("rotation")) && std::fabs(def) > 6.3f)) return {-180, 180, 1};
    if (has("angle") || has("rotation")) return {-3.14159, 3.14159, 0.01};
    if (def == 0 && (has("temperature") || has("tint") || has("exposure") || has("contrast") || has("saturation") ||
                     has("shadows") || has("highlights") || has("offset") || has("center") || has("curvature")))
        return {-1, 1, 0.01};
    if (def >= 0 && def <= 1) return {0, 1, 0.01};
    if (def < 0 && def >= -1) return {-1, 1, 0.01};
    const double hi = std::max(1.0, std::fabs(double(def)) * 2);
    return {def < 0 ? -hi : 0, hi, hi > 20 ? 1 : 0.01};
}

QString trackKind(TrackType t) {
    switch (t) {
    case TrackType::Main: return QStringLiteral("main");
    case TrackType::Effects: case TrackType::ColorAdjust: return QStringLiteral("fx");
    case TrackType::Text: return QStringLiteral("text");
    case TrackType::Audio: return QStringLiteral("audio");
    case TrackType::Camera: return QStringLiteral("camera");
    default: return QStringLiteral("layer");
    }
}

} // namespace

QVariantList PreviewWorker::describeTracks(const Timeline& tl) const {
    auto describeClip = [&](const Clip& c, bool audioTrack) {
        QStringList fx;
        QVariantList fxDetail;
        for (auto& e : c.fxChain) {
            fx << QString::fromStdString(e->typeName());
            QVariantList params;
            std::vector<std::string> names;
            for (auto& [n, p] : e->params()) names.push_back(n);
            std::sort(names.begin(), names.end());
            for (auto& n : names) {
                const Property<float>& p = *e->params().at(n);
                const auto [lo, hi, step] = paramRange(n, p.defaultValue());
                QVariantMap pm = describeProp(p);
                pm["name"] = QString::fromStdString(n);
                pm["min"] = lo; pm["max"] = hi; pm["step"] = step;
                params << pm;
            }
            QVariantMap fd{{"name", QString::fromStdString(e->typeName())}, {"params", params}};
            {
                QVariantList chans;
                bool any = false;
                for (int ch = 0; ch < 4; ++ch) {
                    std::vector<std::pair<float, float>> pts;
                    QVariantList l;
                    if (e->getCurvePoints(ch, &pts)) { any = true; for (auto& [x, y] : pts) l << QVariant(QVariantList{double(x), double(y)}); }
                    chans << QVariant(l);
                }
                if (any) fd["curves"] = chans;
            }
            if (!e->assetPath.empty()) fd["asset"] = QString::fromStdString(e->assetPath);
            fxDetail << fd;
        }
        std::set<TimeUs> keys;
        for (const Property<float>* p : EditSession::allAnimProps(c))
            if (p->keys().size() > 1) for (auto& k : p->keys()) if (k.t >= c.start && k.t <= c.end()) keys.insert(k.t);
        QVariantList keyList;
        for (TimeUs k : keys) keyList << double(k);
        auto src = sources_.find(c.sourceId);
        QString kind = c.sourceType == SourceType::Video ? QStringLiteral("video") : QStringLiteral("image");
        if (src != sources_.end() && (src->second.kind == QLatin1String("audio") || src->second.kind == QLatin1String("comp")))
            kind = src->second.kind;
        if (audioTrack) kind = QStringLiteral("audio");
        TextStyle ts;
        const bool isText = TextStyle::fromClip(c, &ts);
        if (isText) kind = QStringLiteral("text");
        const bool isCam = c.isCameraLayer();
        if (isCam) kind = QStringLiteral("camera");
        const bool isLight = c.isLightLayer();
        if (isLight) kind = QStringLiteral("light");
        AnimSpec anim;
        if (isText) anim = ts.anim; else AnimSpec::fromClip(c, &anim);
        QString name = src != sources_.end() ? src->second.name : tr("Clip %1").arg(c.id);
        if (isText) name = ts.text.section(QLatin1Char('\n'), 0, 0).left(40);
        if (isCam) name = tr("Cámara");
        if (isLight) {
            const int lt = int(std::lround(c.light->lightType.evaluate(position_)));
            static const char* kLightNames[] = {"Luz Puntual", "Luz Foco (Spot)", "Luz Direccional", "Luz Ambiente"};
            name = QString::fromUtf8(kLightNames[std::clamp(lt, 0, 3)]);
        }
        QVariantMap m{
            {"id", c.id}, {"name", name}, {"source", c.sourceId}, {"start", double(c.start)}, {"duration", double(c.duration)},
            {"in", double(c.in)}, {"kind", kind},
            {"effects", fx}, {"keyframes", keyList}, {"hidden", c.hidden}, {"muted", c.muted},
            {"speed", c.timeMap.segments().empty() ? 1.0 : std::fabs(c.timeMap.segments().front().speed)},
            {"reversed", !c.timeMap.segments().empty() && c.timeMap.segments().front().speed < 0.0},
            {"speedRamp", c.timeMap.segments().size() > 1},
            {"fx", fxDetail},
            {"is3D", c.layer3d.is3D}, {"acceptLights", c.layer3d.acceptLights}, {"posZ", double(c.layer3d.posZ.evaluate(0))},
            {"posterizeFps", c.posterizeFps},
            {"transitionOut", c.transitionOutType}, {"transitionDur", double(c.transitionOutDurationUs)}, {"transitionAlign", int(c.transitionAlign)}, {"blend", int(c.blend)},
            {"anim", anim.toMap()}, {"fillScale", fillRatio(c)},
            {"props", QVariantMap{{"opacity", describeProp(c.opacity)}, {"scale_x", describeProp(c.sx)},
                                  {"scale_y", describeProp(c.sy)}, {"pos_x", describeProp(c.px)},
                                  {"pos_y", describeProp(c.py)}, {"rotation", describeProp(c.rot)},
                                  {"anchor_x", describeProp(c.ax)}, {"anchor_y", describeProp(c.ay)},
                                  {"pos_z", describeProp(c.layer3d.posZ)}, {"rot_x", describeProp(c.layer3d.rotX)},
                                  {"rot_y", describeProp(c.layer3d.rotY)}, {"rot_z", describeProp(c.layer3d.rotZ)},
                                  {"anchor_z", describeProp(c.layer3d.anchorZ)},
                                  {"volume", describeProp(c.volume)},
                                  {"eq_low", describeProp(c.eqLowDb)}, {"eq_mid", describeProp(c.eqMidDb)},
                                  {"eq_high", describeProp(c.eqHighDb)}, {"pitch", describeProp(c.pitchSemitones)},
                                  {"reverb_room", describeProp(c.reverbRoomSize)}, {"reverb_wet", describeProp(c.reverbWetDry)},
                                  {"gate_amount", describeProp(c.noiseGateAmount)},
                                  {"fade_in", describeProp(c.audioFadeInMs)}, {"fade_out", describeProp(c.audioFadeOutMs)},
                                  {"duck_attack", describeProp(c.duckAttackMs)}, {"duck_release", describeProp(c.duckReleaseMs)}}}};
        if (!c.customProps.empty()) {
            QVariantMap cp = m["props"].toMap();
            for (const auto& kv : c.customProps)
                cp[QString::fromStdString(kv.first)] = describeProp(kv.second);
            m["props"] = cp;
        }
        if (c.parentId) {
            m["parent"] = c.parentId;
            m["parentInv"] = QVariantList{c.parentInv[0], c.parentInv[1], c.parentInv[2], c.parentInv[3], c.parentInv[4], c.parentInv[5]};
        }
        if (c.motionBlur) m["motionBlur"] = true;
        m["track"] = QVariantMap{{"cx", c.tracker.cx}, {"cy", c.tracker.cy}, {"w", c.tracker.w}, {"h", c.tracker.h}};
        if (c.reverbEnabled) m["reverbOn"] = true;
        if (c.noiseGateEnabled) m["gateOn"] = true;
        if (c.duckRole != 0) m["duckRole"] = c.duckRole;
        if (c.sidechainSourceId != 0) m["sidechainSource"] = int(c.sidechainSourceId);
        {
            double sw = 0, sh = 0;
            if (const VideoInfo* vi = renderer_ ? renderer_->videoInfo(c.sourceId) : nullptr) {
                sw = vi->displayWidth(); sh = vi->displayHeight();
                if (vi->rotationDeg == 90 || vi->rotationDeg == 270) std::swap(sw, sh);
            } else if (uint32_t iw = 0, ih = 0; renderer_ && renderer_->imageSize(c.sourceId, &iw, &ih)) { sw = iw; sh = ih; }
            else if (comps_.count(c.sourceId) || (renderer_ && renderer_->isGenerator(c.sourceId))) { sw = w_; sh = h_; }
            m["srcW"] = sw; m["srcH"] = sh;
        }
        if (isText) {
            m["text"] = ts.toMap();
            if (auto u = textUv_.find(c.sourceId); u != textUv_.end() && u->second.width() > 0)
                m["contentRect"] = QVariantList{u->second.left() * 2 - 1, u->second.top() * 2 - 1, u->second.right() * 2 - 1, u->second.bottom() * 2 - 1};
        }
        ShapeStyle ss;
        if (ShapeStyle::fromClip(c, &ss) && w_ && h_) {
            const double sh = std::min(w_, h_), pad = ss.stroke || ss.draw != QLatin1String("none") ? ss.strokeWidth / 1080.0 * sh : 0;
            if (ss.type == QLatin1String("path")) {
                const QRectF b = shapeBounds(ss, int(w_), int(h_));
                const double px = pad / w_, py = pad / h_;
                m["contentRect"] = QVariantList{2 * b.left() - 1 - px, 2 * b.top() - 1 - py,
                                                2 * b.right() - 1 + px, 2 * b.bottom() - 1 + py};
            } else {
                const bool thin = ss.type == QLatin1String("line") || ss.type == QLatin1String("arrow");
                const double hx = (ss.w * sh + pad) / w_, hy = ((thin ? std::max(0.06, ss.h * 0.4) : ss.h) * sh + pad) / h_;
                m["contentRect"] = QVariantList{-hx, -hy, hx, hy};
            }
        }
        if (ShapeStyle::fromClip(c, &ss)) { m["kind"] = QStringLiteral("shape"); m["shape"] = ss.toMap(); m["anim"] = ss.anim.toMap(); m["name"] = sources_.count(c.sourceId) ? sources_.at(c.sourceId).name : tr("Forma"); }
        Model3DStyle m3d;
        if (Model3DStyle::fromClip(c, &m3d)) { m["kind"] = QStringLiteral("model3d"); m["model3d"] = m3d.toMap(); m["name"] = sources_.count(c.sourceId) ? sources_.at(c.sourceId).name : tr("Modelo 3D"); }
        if (isLight) {
            const Light3DData& l = *c.light;
            m["light"] = QVariantMap{
                {"enabled", l.enabled},
                {"light_type", int(std::lround(l.lightType.evaluate(position_)))},
                {"pos_x", double(l.posX.evaluate(position_))},
                {"pos_y", double(l.posY.evaluate(position_))},
                {"pos_z", double(l.posZ.evaluate(position_))},
                {"poi_x", double(l.poiX.evaluate(position_))},
                {"poi_y", double(l.poiY.evaluate(position_))},
                {"poi_z", double(l.poiZ.evaluate(position_))},
                {"intensity", double(l.intensity.evaluate(position_))},
                {"ambient", double(l.ambient.evaluate(position_))},
                {"specular", double(l.specular.evaluate(position_))},
                {"cone_angle", double(l.coneAngle.evaluate(position_))},
                {"cone_feather", double(l.coneFeather.evaluate(position_))},
                {"color_r", double(l.colorR.evaluate(position_))},
                {"color_g", double(l.colorG.evaluate(position_))},
                {"color_b", double(l.colorB.evaluate(position_))},
                {"casts_shadows", l.castsShadows.evaluate(position_) >= 0.5f},
                {"shadow_darkness", double(l.shadowDarkness.evaluate(position_))},
                {"fill_intensity", double(l.fillIntensity.evaluate(position_))},
                {"props", QVariantMap{
                    {"pos_x", describeProp(l.posX)}, {"pos_y", describeProp(l.posY)}, {"pos_z", describeProp(l.posZ)},
                    {"poi_x", describeProp(l.poiX)}, {"poi_y", describeProp(l.poiY)}, {"poi_z", describeProp(l.poiZ)},
                    {"intensity", describeProp(l.intensity)}, {"ambient", describeProp(l.ambient)},
                    {"specular", describeProp(l.specular)}, {"shininess", describeProp(l.shininess)},
                    {"light_type", describeProp(l.lightType)}, {"cone_angle", describeProp(l.coneAngle)},
                    {"cone_feather", describeProp(l.coneFeather)}, {"fill_intensity", describeProp(l.fillIntensity)},
                    {"color_r", describeProp(l.colorR)}, {"color_g", describeProp(l.colorG)}, {"color_b", describeProp(l.colorB)},
                    {"casts_shadows", describeProp(l.castsShadows)}, {"shadow_darkness", describeProp(l.shadowDarkness)}
                }}
            };
        }
        if (c.text.bitmapPath.rfind("solid:", 0) == 0) {
            const QString hex = QString::fromStdString(c.text.bitmapPath.substr(6));
            m["kind"] = QStringLiteral("solid");
            m["solidColor"] = hex;
            m["name"] = tr("Sólido %1").arg(hex.toUpper());
        } else if (c.text.bitmapPath == "null:") {
            m["kind"] = QStringLiteral("null");
            m["name"] = tr("Objeto Nulo");
        } else if (c.text.bitmapPath == "adj:") {
            m["kind"] = QStringLiteral("adjustment");
            m["name"] = tr("Capa de Ajuste");
        }
        if (!c.behaviors.empty()) m["behaviors"] = describeBehaviors(c);
        if (!c.masks.empty()) {
            QVariantList ms;
            const auto keysOf = [](const Property<float>& p) {
                QVariantList ks;
                for (const auto& k : p.keys()) ks << double(k.t) / 1e6;
                return ks;
            };
            for (const Mask& mk : c.masks) {
                QVariantList pts;
                for (const PathVertex& v : mk.path.vertices)
                    pts << QVariantMap{{"x", double(v.x)}, {"y", double(v.y)},
                                       {"inX", double(v.inX)}, {"inY", double(v.inY)},
                                       {"outX", double(v.outX)}, {"outY", double(v.outY)},
                                       {"closed", v.closed}};
                QVariantMap mm{{"mode", int(mk.mode)}, {"feather", mk.feather}, {"expansion", mk.expansion},
                               {"opacity", mk.opacity}, {"inverted", mk.inverted},
                               {"points", int(mk.path.vertices.size())}, {"path", pts}};
                if (!mk.px.keys().empty()) mm["px_keys"] = keysOf(mk.px);
                if (!mk.py.keys().empty()) mm["py_keys"] = keysOf(mk.py);
                mm["followsTrack"] = mk.followsTrack;
                if (!mk.track.empty()) mm["trackSamples"] = int(mk.track.size());
                if (!mk.posZ.keys().empty()) {
                    mm["posZ"] = mk.posZ.evaluate(position_);
                    mm["posZ_keys"] = keysOf(mk.posZ);
                }
                if (!mk.rotX.keys().empty()) {
                    mm["rotX"] = mk.rotX.evaluate(position_);
                    mm["rotX_keys"] = keysOf(mk.rotX);
                }
                if (!mk.rotY.keys().empty()) {
                    mm["rotY"] = mk.rotY.evaluate(position_);
                    mm["rotY_keys"] = keysOf(mk.rotY);
                }
                ms << mm;
            }
            m["masks"] = ms;
        }
        if (c.maskClipId && c.matteMode) m["matte"] = QVariantMap{{"mode", int(c.matteMode)}, {"clip", c.maskClipId}};
        if (isCam) {
            QVariantMap cp;
            for (const char* n : {"pos_x", "pos_y", "pos_z", "poi_x", "poi_y", "poi_z",
                                  "rot_x", "rot_y", "rot_z", "fov",
                                  "dof_focus", "dof_aperture", "dof_blur", "iris_rotation"}) {
                auto props = EditSession::resolveAnimProps(const_cast<Clip&>(c), -1, n);
                if (!props.empty() && props.front()) cp[n] = describeProp(*props.front());
            }
            m["props"] = cp;
        }
        return m;
    };
    QVariantList tracks;
    const auto& v = tl.videoTracks();
    for (size_t i = v.size(); i-- > 0;) {
        const Track& t = *v[i];
        QVariantList clips;
        for (auto& c : t.clips_) clips << describeClip(*c, false);
        tracks << QVariantMap{{"index", int(i)}, {"label", QStringLiteral("V%1").arg(i + 1)},
                              {"name", i == 0 ? tr("Principal") : tr("Capa %1").arg(i)},
                              {"kind", trackKind(t.type())}, {"muted", t.muted}, {"locked", t.locked}, {"ducked", t.ducked},
                              {"tpx", describeProp(t.tpx)}, {"tpy", describeProp(t.tpy)},
                              {"tsx", describeProp(t.tsx)}, {"tsy", describeProp(t.tsy)},
                              {"trot", describeProp(t.trot)}, {"topacity", describeProp(t.topacity)},
                              {"tax", describeProp(t.tax)}, {"tay", describeProp(t.tay)},
                              {"layerIn", int(t.layerIn)}, {"layerInS", double(t.layerInUs) / 1e6},
                              {"layerOut", int(t.layerOut)}, {"layerOutS", double(t.layerOutUs) / 1e6},
                              {"isAudio", false}, {"clips", clips}};
    }
    const auto& a = tl.audioTracks();
    for (size_t i = 0; i < a.size(); ++i) {
        QVariantList clips;
        for (auto& c : a[i]->clips_) clips << describeClip(*c, true);
        tracks << QVariantMap{{"index", int(i)}, {"label", QStringLiteral("A%1").arg(i + 1)},
                              {"name", i == 0 ? tr("Música y voz") : tr("Audio %1").arg(i + 1)},
                              {"kind", "audio"}, {"muted", a[i]->muted}, {"locked", a[i]->locked}, {"ducked", a[i]->ducked},
                              {"tpx", describeProp(a[i]->tpx)}, {"tpy", describeProp(a[i]->tpy)},
                              {"tsx", describeProp(a[i]->tsx)}, {"tsy", describeProp(a[i]->tsy)},
                              {"trot", describeProp(a[i]->trot)}, {"topacity", describeProp(a[i]->topacity)},
                              {"tax", describeProp(a[i]->tax)}, {"tay", describeProp(a[i]->tay)},
                              {"isAudio", true}, {"clips", clips}};
    }
    return tracks;
}

QVariantList PreviewWorker::describeMedia(const Timeline& tl) const {
    std::set<SourceId> used;
    for (auto* tracks : {&tl.videoTracks(), &tl.audioTracks()})
        for (auto& t : *tracks) for (auto& c : t->clips_) used.insert(c->sourceId);
    QVariantList media;
    for (auto& [id, s] : sources_)
        if (s.kind != QLatin1String("text") && s.kind != QLatin1String("shape"))
        media << QVariantMap{{"id", id}, {"name", s.name}, {"kind", s.kind}, {"duration", double(s.durationUs)},
                             {"detail", s.detail}, {"inTimeline", used.count(id) > 0},
                             {"path", s.path.startsWith(QLatin1String("generated:")) ? QString() : s.path}};
    return media;
}

} // namespace dcore::studio
