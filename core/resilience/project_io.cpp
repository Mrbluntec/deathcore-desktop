#include "project_io.h"
#include "../timeline/effect_factory.h"
#include "../serialize/json.h"
#include <algorithm>
#include <cmath>
#include <cerrno>
#include <climits>
#include <stdexcept>

namespace dcore {

using json::Value;

namespace {

// FIX (auditoría 2026-09-06): double→TimeUs fuera de rango es UB (AArch64
// satura, x86 es IND — la suite host y el dispositivo difieren). parseNum
// rechaza NaN/Inf pero acepta finitos enormes (1e300): clamp al rango
// seguro de int64 antes de castear. Los µs de timeline legítimos están
// órdenes de magnitud por debajo del tope.
TimeUs numToUs(const Value* v) {
    double d = v ? v->asNum() : 0.0;
    // ±1e15 µs son 31 años: de ahí para arriba es un archivo roto, y sumar dos
    // tiempos así (inicio + duración) desbordaba int64.
    if (!(d >= -1e15 && d <= 1e15)) return 0;
    return (TimeUs)d;
}

Value propToJson(const Property<float>& p) {
    Value arr = Value::makeArr();
    for (auto& k : p.keys()) {
        Value o = Value::makeObj();
        o.set("t", Value::makeNum((double)k.t));
        o.set("v", Value::makeNum((double)k.value));
        o.set("m", Value::makeNum((double)(uint8_t)k.mode));
        if (k.mode == Interp::Bezier) {
            o.set("oi", Value::makeNum((double)k.outInf));
            o.set("ii", Value::makeNum((double)k.inInf));
        }
        arr.push(std::move(o));
    }
    return arr;
}

void jsonToProp(const Value* arr, Property<float>& p) {
    if (!arr || arr->type != Value::Type::Arr || arr->arr.empty()) return;
    std::vector<Property<float>::Key> keys;
    keys.reserve(arr->arr.size());
    for (auto& kv : arr->arr) {
        auto* t = kv.find("t"); auto* v = kv.find("v"); auto* m = kv.find("m");
        if (!t || !v) continue;
        Property<float>::Key k;
        k.t = numToUs(t);
        k.value = (float)v->asNum();
        // Bajo (auditoría): mismo cast sin clamp que preset_loader.cpp —
        // un valor fuera de [0,2] (proyecto .dcproj corrupto/editado a
        // mano) produce un Interp con valor inválido (UB).
        k.mode = (Interp)(uint8_t)std::clamp(m ? m->asNum() : 0.0, 0.0, 8.0);   // ESCRITORIO: 9 curvas
        if (auto* oi = kv.find("oi")) k.outInf = (float)std::clamp(oi->asNum(), 0.0, 1.0);
        if (auto* ii = kv.find("ii")) k.inInf = (float)std::clamp(ii->asNum(), 0.0, 1.0);
        keys.push_back(k);
    }
    p.setKeys(std::move(keys));
}

Value timeMapToJson(const TimeMap& tm) {
    Value arr = Value::makeArr();
    for (auto& s : tm.segments()) {
        Value o = Value::makeObj();
        o.set("tl", Value::makeNum((double)s.tlStart));
        o.set("src", Value::makeNum((double)s.srcStart));
        o.set("speed", Value::makeNum(s.speed));
        arr.push(std::move(o));
    }
    return arr;
}

void jsonToTimeMap(const Value* arr, TimeMap& tm) {
    if (!arr || arr->type != Value::Type::Arr) return;
    std::vector<TimeMap::Seg> segs;
    segs.reserve(arr->arr.size());
    for (auto& s : arr->arr) {
        auto* tl = s.find("tl"); auto* src = s.find("src"); auto* sp = s.find("speed");
        if (!tl || !src || !sp) continue;
        segs.push_back({numToUs(tl), numToUs(src), sp->asNum()});
    }
    tm.setSegments(std::move(segs));
}

Value fxChainToJson(const std::vector<std::unique_ptr<EffectNode>>& chain) {
    Value arr = Value::makeArr();
    for (auto& fx : chain) {
        Value o = Value::makeObj();
        o.set("type", Value::makeStr(fx->typeName()));
        Value params = Value::makeObj();
        for (auto& [name, prop] : fx->params()) params.set(name, propToJson(*prop));
        o.set("params", std::move(params));
        // Fase B: solo se serializan si el efecto es una pincelada real
        // (regionId != 0) — un efecto normal (addEffectToClip) no escribe
        // estas claves, así que proyectos guardados con versiones previas
        // siguen cargando igual (jsonToFxChain deja los defaults si faltan).
        if (fx->regionId != 0) {
            o.set("regionId", Value::makeNum((double)fx->regionId));
            o.set("regionStartUs", Value::makeNum((double)fx->regionStartUs));
            o.set("regionEndUs", Value::makeNum((double)fx->regionEndUs));
        }
        // "curves" NO guarda su estado en params() (ver comentario en
        // CurvesEffect, catalog.cpp) — sin esto, la forma de la curva se
        // perdía al recargar el proyecto (volvía a la identidad por
        // defecto). Se serializa aparte vía el hook getCurvePoints, un
        // array de 4 canales (Master/R/G/B), cada uno una lista de [x,y].
        {
            Value curveChannels = Value::makeArr();
            bool anyCurvePoints = false;
            for (int ch = 0; ch < 4; ch++) {
                std::vector<std::pair<float, float>> pts;
                Value chanArr = Value::makeArr();
                if (fx->getCurvePoints(ch, &pts)) {
                    anyCurvePoints = true;
                    for (auto& [x, y] : pts) {
                        Value pt = Value::makeArr();
                        pt.push(Value::makeNum((double)x));
                        pt.push(Value::makeNum((double)y));
                        chanArr.push(std::move(pt));
                    }
                }
                curveChannels.push(std::move(chanArr));
            }
            if (anyCurvePoints) o.set("curvePoints", std::move(curveChannels));
        }
        if (!fx->assetPath.empty()) o.set("asset", Value::makeStr(fx->assetPath));
        arr.push(std::move(o));
    }
    return arr;
}

void jsonToFxChain(const Value* arr,
                    std::vector<std::unique_ptr<EffectNode>>& chain) {
    if (!arr || arr->type != Value::Type::Arr) return;
    for (auto& o : arr->arr) {
        auto* typeV = o.find("type");
        if (!typeV) continue;
        // El núcleo crea los efectos por la fábrica instalada (el lado del
        // dibujo la pone al arrancar). Aquí ya no se sabe qué es Vulkan.
        EffectFactory* factory = effectFactory();
        std::unique_ptr<EffectNode> node;
        if (factory) node = factory->create(typeV->asStr());
        if (!node && !factory) {
            // Sin fábrica (núcleo sin dibujo, p. ej. una herramienta de
            // línea de comandos): no se puede crear el efecto, pero tampoco
            // se pierde el proyecto: se conserva como desconocido.
            node = std::make_unique<UnknownEffect>(typeV->asStr().c_str());
        } else if (!node) {
            // Efecto que esta versión no conoce. Antes esto lanzaba y la
            // persona perdía el PROYECTO ENTERO por un efecto que no
            // reconocía. Ahora se conserva tal cual (patrón de EffectCraft):
            // el efecto no hace nada al renderizar, pero sigue ahí y vuelve
            // a funcionar si el proyecto se abre con una versión que lo
            // conozca.
            node = std::make_unique<UnknownEffect>(typeV->asStr().c_str());
        } else if (!node->isValid()) {
            // init() puede fallar silencioso (SPIR-V ausente/corrupto, OOM del
            // driver): cargar un nodo sin pipeline es SIGSEGV en el primer
            // frame que lo renderice. Mejor fallar la carga con error logueado.
            throw std::runtime_error("project_io: pipeline inválida: " + typeV->asStr());
        }
        if (auto* params = o.find("params")) {
            for (auto& [name, val] : params->obj) {
                auto it = node->params().find(name);
                if (it != node->params().end()) jsonToProp(&val, *it->second);
                else if (auto* unk = dynamic_cast<UnknownEffect*>(node.get())) {
                    // Parámetro que el catálogo no declara: se conserva.
                    jsonToProp(&val, unk->unknownParam(name));
                }
            }
        }
        if (auto* v = o.find("regionId")) node->regionId = v->asInt<uint32_t>();
        if (auto* v = o.find("asset")) node->assetPath = v->asStr();
        if (auto* v = o.find("regionStartUs")) node->regionStartUs = numToUs(v);
        if (auto* v = o.find("regionEndUs")) node->regionEndUs = numToUs(v);
        // Contraparte de curvePoints en fxChainToJson — no-op vía
        // setCurvePoints() para cualquier efecto que no sea "curves"
        // (default false del hook), así que es seguro intentarlo siempre
        // en vez de comparar typeV->asStr() == "curves" a mano.
        if (auto* curveChannels = o.find("curvePoints")) {
            if (curveChannels->type == Value::Type::Arr) {
                int ch = 0;
                for (auto& chanArr : curveChannels->arr) {
                    if (chanArr.type == Value::Type::Arr && !chanArr.arr.empty()) {
                        std::vector<std::pair<float, float>> pts;
                        pts.reserve(chanArr.arr.size());
                        for (auto& pt : chanArr.arr) {
                            if (pt.type == Value::Type::Arr && pt.arr.size() >= 2) {
                                pts.emplace_back((float)pt.arr[0].asNum(), (float)pt.arr[1].asNum());
                            }
                        }
                        if (pts.size() >= 2) node->setCurvePoints(ch, std::move(pts));
                    }
                    ch++;
                }
            }
        }
        chain.push_back(std::move(node));
    }
}

Value clipToJson(const Clip& c) {
    Value o = Value::makeObj();
    o.set("id", Value::makeNum((double)c.id));
    o.set("sourceId", Value::makeNum((double)c.sourceId));
    o.set("sourceType", Value::makeNum((double)(uint8_t)c.sourceType));
    o.set("start", Value::makeNum((double)c.start));
    o.set("in", Value::makeNum((double)c.in));
    o.set("duration", Value::makeNum((double)c.duration));
    o.set("blend", Value::makeNum((double)(uint32_t)c.blend));
    // Posterize Time (cuantización temporal): 0 = apagado.
    if (c.posterizeFps > 0.f) o.set("posterizeFps", Value::makeNum(c.posterizeFps));
    // El 3D de la capa. La PROFUNDIDAD, la ORIENTACIÓN y el ANCLA se guardan
    // SIEMPRE ✓, aunque la capa esté en 2D: si el usuario la pasa a 2D y
    // después a 3D, tiene que encontrar sus valores (si no se perdían ✗).
    if (c.layer3d.is3D) {
        o.set("is3D", Value::makeNum(1));
        if (!c.layer3d.acceptLights) o.set("acceptLights", Value::makeNum(0));
    }
    o.set("posZ", propToJson(c.layer3d.posZ));
    o.set("rotX", propToJson(c.layer3d.rotX));
    o.set("rotY", propToJson(c.layer3d.rotY));
    o.set("rotZ", propToJson(c.layer3d.rotZ));
    if (!c.layer3d.anchorZ.keys().empty()) o.set("anchorZ", propToJson(c.layer3d.anchorZ));
    // El seguimiento: el recuadro del rasgo a seguir (0..1 del fotograma ✓).
    // Se guarda SIEMPRE: como el 3D, si el usuario lo mueve y deshace, tiene
    // que encontrar sus valores ✓.
    o.set("trackCx", Value::makeNum(c.tracker.cx));
    o.set("trackCy", Value::makeNum(c.tracker.cy));
    o.set("trackW", Value::makeNum(c.tracker.w));
    o.set("trackH", Value::makeNum(c.tracker.h));
    o.set("timeMap", timeMapToJson(c.timeMap));
    o.set("opacity", propToJson(c.opacity));
    o.set("muted", Value::makeNum(c.muted ? 1 : 0));
    o.set("hidden", Value::makeNum(c.hidden ? 1 : 0));
    if (c.maskClipId != 0) o.set("maskClipId", Value::makeNum((double)c.maskClipId));
    if (c.matteMode != 0) o.set("matteMode", Value::makeNum((double)c.matteMode));
    // Las máscaras vectoriales de la capa.
    if (!c.masks.empty()) {
        Value ms = Value::makeArr();
        for (const Mask& m : c.masks) {
            Value mv = Value::makeObj();
            mv.set("mode", Value::makeNum((double)m.mode));
            mv.set("feather", Value::makeNum(m.feather));
            mv.set("expansion", Value::makeNum(m.expansion));
            mv.set("opacity", Value::makeNum(m.opacity));
            mv.set("inverted", Value::makeNum(m.inverted ? 1 : 0));
            // Los offsets animables: solo si tienen claves (proyectos viejos
            // quedan idénticos byte a byte ✓).
            if (!m.px.keys().empty()) mv.set("px", propToJson(m.px));
            if (!m.py.keys().empty()) mv.set("py", propToJson(m.py));
            // La ROTOSCOPIA ✓: el interruptor y las muestras medidas (px de
            // la composición ✓, el tiempo en µs ✓ como las claves ✓). Solo
            // si hay algo ✓ (los proyectos viejos quedan idénticos ✓).
            if (m.followsTrack) mv.set("followsTrack", Value::makeNum(1));
            if (!m.track.empty()) {
                Value tr = Value::makeArr();
                for (const TrackSample& s : m.track) {
                    Value p = Value::makeArr();
                    p.push(Value::makeNum((double)s.t));
                    p.push(Value::makeNum((double)s.x));
                    p.push(Value::makeNum((double)s.y));
                    tr.push(std::move(p));
                }
                mv.set("track", std::move(tr));
            }
            // El PLANO PROPIO de la máscara (3D ✓): su Z y sus giros ✓. Solo
            // si tienen claves (los proyectos viejos quedan idénticos ✓).
            if (!m.posZ.keys().empty()) mv.set("maskPosZ", propToJson(m.posZ));
            if (!m.rotX.keys().empty()) mv.set("maskRotX", propToJson(m.rotX));
            if (!m.rotY.keys().empty()) mv.set("maskRotY", propToJson(m.rotY));
            Value verts = Value::makeArr();
            for (const PathVertex& v : m.path.vertices) {
                Value p = Value::makeArr();
                p.push(Value::makeNum(v.x)); p.push(Value::makeNum(v.y));
                p.push(Value::makeNum(v.inX)); p.push(Value::makeNum(v.inY));
                p.push(Value::makeNum(v.outX)); p.push(Value::makeNum(v.outY));
                p.push(Value::makeNum(v.closed ? 1 : 0));
                verts.push(std::move(p));
            }
            mv.set("path", std::move(verts));
            ms.push(std::move(mv));
        }
        o.set("masks", std::move(ms));
    }
    o.set("volume", propToJson(c.volume));
    // Fase W: EQ/pitch/reverb/noise gate — ver comentario en clip.h.
    o.set("eqLowDb", propToJson(c.eqLowDb));
    o.set("eqMidDb", propToJson(c.eqMidDb));
    o.set("eqHighDb", propToJson(c.eqHighDb));
    o.set("pitchSemitones", propToJson(c.pitchSemitones));
    o.set("reverbEnabled", Value::makeNum(c.reverbEnabled ? 1 : 0));
    o.set("reverbRoomSize", propToJson(c.reverbRoomSize));
    o.set("reverbWetDry", propToJson(c.reverbWetDry));
    o.set("noiseGateEnabled", Value::makeNum(c.noiseGateEnabled ? 1 : 0));
    o.set("noiseGateAmount", propToJson(c.noiseGateAmount));
    // Fades de audio por clip (port de MogaFilmora), en ms desde cada borde.
    o.set("audioFadeInMs", propToJson(c.audioFadeInMs));
    o.set("audioFadeOutMs", propToJson(c.audioFadeOutMs));
    if (c.duckRole != 0) o.set("duckRole", Value::makeNum(c.duckRole));
    if (c.sidechainSourceId != 0) o.set("sidechainSourceId", Value::makeNum(double(c.sidechainSourceId)));
    if (!c.duckAttackMs.keys().empty() && (c.duckAttackMs.keys().size() > 1 || std::fabs(c.duckAttackMs.evaluate(0) - 12.f) > 1e-4f))
        o.set("duckAttackMs", propToJson(c.duckAttackMs));
    if (!c.duckReleaseMs.keys().empty() && (c.duckReleaseMs.keys().size() > 1 || std::fabs(c.duckReleaseMs.evaluate(0) - 400.f) > 1e-4f))
        o.set("duckReleaseMs", propToJson(c.duckReleaseMs));
    o.set("px", propToJson(c.px));
    o.set("py", propToJson(c.py));
    o.set("sx", propToJson(c.sx));
    o.set("sy", propToJson(c.sy));
    o.set("rot", propToJson(c.rot));
    // ESCRITORIO: anclaje, padre y desenfoque; solo si se usan.
    if (!c.ax.keys().empty()) o.set("ax", propToJson(c.ax));
    if (!c.ay.keys().empty()) o.set("ay", propToJson(c.ay));
    if (c.parentId) {
        o.set("parentId", Value::makeNum((double)c.parentId));
        Value pi = Value::makeArr();
        for (float f : c.parentInv) pi.push(Value::makeNum((double)f));
        o.set("parentInv", std::move(pi));
    }
    if (c.motionBlur) o.set("motionBlur", Value::makeNum(1));
    o.set("fx", fxChainToJson(c.fxChain));
    // ESCRITORIO: comportamientos; solo se escriben si hay (los proyectos sin ellos no cambian).
    if (!c.behaviors.empty()) {
        Value arr = Value::makeArr();
        for (const auto& b : c.behaviors) {
            Value bo = Value::makeObj();
            bo.set("type", Value::makeStr(b.type));
            bo.set("target", Value::makeStr(b.target));
            bo.set("amount", Value::makeNum(b.amount));
            bo.set("speed", Value::makeNum(b.speed));
            bo.set("seed", Value::makeNum((double)b.seed));
            bo.set("from", Value::makeNum((double)b.from));
            bo.set("to", Value::makeNum((double)b.to));
            bo.set("enabled", Value::makeNum(b.enabled ? 1 : 0));
            if (!b.expr.empty()) bo.set("expr", Value::makeStr(b.expr));
            arr.push(std::move(bo));
        }
        o.set("behaviors", std::move(arr));
    }
    o.set("transitionOutType", Value::makeNum((double)c.transitionOutType));
    o.set("transitionOutDurationUs", Value::makeNum((double)c.transitionOutDurationUs));
    if (c.transitionAlign) o.set("transitionAlign", Value::makeNum((double)c.transitionAlign));

    // Fase B1: el dato de cámara de una CAPA DE CÁMARA, con las MISMAS
    // claves que la cámara de la línea de tiempo (arriba ✓). enabled es
    // siempre 1 (la capa está activa mientras cubre el instante y no está
    // oculta); se guarda por redondeo con el formato de la cámara.
    if (c.cam) {
        const Camera3DData& k = *c.cam;
        Value co = Value::makeObj();
        co.set("enabled", Value::makeNum(1));
        co.set("posX", propToJson(k.posX));
        co.set("posY", propToJson(k.posY));
        co.set("posZ", propToJson(k.posZ));
        co.set("rotX", propToJson(k.rotX));
        co.set("rotY", propToJson(k.rotY));
        co.set("rotZ", propToJson(k.rotZ));
        co.set("poiX", propToJson(k.poiX));
        co.set("poiY", propToJson(k.poiY));
        co.set("poiZ", propToJson(k.poiZ));
        co.set("fov", propToJson(k.fov));
        if (k.dofEnabled) co.set("dof", Value::makeNum(1));
        if (k.irisSides) co.set("irisSides", Value::makeNum(k.irisSides));
        co.set("dofFocus", propToJson(k.dofFocus));
        co.set("dofAperture", propToJson(k.dofAperture));
        co.set("dofBlur", propToJson(k.dofBlur));
        co.set("irisRotation", propToJson(k.irisRotation));
        o.set("cam", std::move(co));
    }
    if (c.light) {
        const Light3DData& l = *c.light;
        Value lo = Value::makeObj();
        lo.set("enabled", Value::makeNum(l.enabled ? 1 : 0));
        lo.set("posX", propToJson(l.posX)); lo.set("posY", propToJson(l.posY)); lo.set("posZ", propToJson(l.posZ));
        lo.set("poiX", propToJson(l.poiX)); lo.set("poiY", propToJson(l.poiY)); lo.set("poiZ", propToJson(l.poiZ));
        lo.set("intensity", propToJson(l.intensity)); lo.set("ambient", propToJson(l.ambient));
        lo.set("specular", propToJson(l.specular)); lo.set("shininess", propToJson(l.shininess));
        lo.set("lightType", propToJson(l.lightType)); lo.set("coneAngle", propToJson(l.coneAngle));
        lo.set("coneFeather", propToJson(l.coneFeather)); lo.set("fillIntensity", propToJson(l.fillIntensity));
        lo.set("colorR", propToJson(l.colorR)); lo.set("colorG", propToJson(l.colorG)); lo.set("colorB", propToJson(l.colorB));
        lo.set("castsShadows", propToJson(l.castsShadows)); lo.set("shadowDarkness", propToJson(l.shadowDarkness));
        o.set("lightLayer", std::move(lo));
    }

    Value text = Value::makeObj();
    text.set("text", Value::makeStr(c.text.text));
    text.set("isCaption", Value::makeNum(c.text.isCaption ? 1 : 0));
    text.set("bitmapPath", Value::makeStr(c.text.bitmapPath));
    text.set("confidence", Value::makeNum(c.text.confidence));
    text.set("captionStyle", Value::makeNum(c.text.captionStyle));
    text.set("captionReviewed", Value::makeNum(c.text.captionReviewed ? 1 : 0));
    if (c.text.captionAnchorY) text.set("captionAnchorY", Value::makeNum(*c.text.captionAnchorY));
    text.set("fontFamily", Value::makeStr(c.text.fontFamily));
    text.set("fontSize", propToJson(c.text.fontSize));
    Value color = Value::makeArr();
    for (float ch : c.text.color) color.push(Value::makeNum((double)ch));
    text.set("color", std::move(color));
    o.set("text", std::move(text));

    if (!c.customProps.empty()) {
        Value cp = Value::makeObj();
        for (const auto& [k, p] : c.customProps) {
            Value entry = Value::makeObj();
            entry.set("d", Value::makeNum(double(p.defaultValue())));
            entry.set("k", propToJson(p));
            cp.set(k, std::move(entry));
        }
        o.set("customProps", std::move(cp));
    }

    return o;
}

std::unique_ptr<Clip> clipFromJson(const Value& o) {
    auto c = std::make_unique<Clip>();
    if (auto* v = o.find("id")) c->id = numToUs(v);
    if (auto* v = o.find("sourceId")) c->sourceId = numToUs(v);
    // FIX (auditoría 2026-09-06): enums del proyecto sin validar al cargar.
    // blend fuera de [0,COUNT) indexaba Compositor::pipes[] fuera de rango
    // (crash al renderizar el primer frame del clip); sourceType fuera de
    // rango pedía un decoder para un sourceId arbitrario. Clamp al valor
    // neutro, mismo criterio que el setter Engine::setClipBlendMode.
    if (auto* v = o.find("sourceType")) {
        uint8_t m = (uint8_t)std::clamp(v->asNum(), 0.0, 2.0);
        c->sourceType = (SourceType)m;
    }
    if (auto* v = o.find("start")) c->start = numToUs(v);
    if (auto* v = o.find("in")) c->in = numToUs(v);
    if (auto* v = o.find("duration")) c->duration = numToUs(v);
    if (auto* v = o.find("blend")) {
        uint32_t m = (uint32_t)std::clamp(v->asNum(), 0.0, (double)(uint32_t(BlendMode::COUNT) - 1));
        c->blend = (BlendMode)m;
    }
    if (auto* v = o.find("posterizeFps")) c->posterizeFps = float(std::clamp(v->asNum(), 0.0, 240.0));
    // El 3D de la capa ✓.
    if (auto* v = o.find("is3D")) c->layer3d.is3D = v->asNum() != 0;
    if (auto* v = o.find("acceptLights")) c->layer3d.acceptLights = v->asNum() != 0;
    jsonToProp(o.find("posZ"), c->layer3d.posZ);
    jsonToProp(o.find("rotX"), c->layer3d.rotX);
    jsonToProp(o.find("rotY"), c->layer3d.rotY);
    jsonToProp(o.find("rotZ"), c->layer3d.rotZ);
    jsonToProp(o.find("anchorZ"), c->layer3d.anchorZ);
    // El seguimiento: el recuadro del rasgo (con cotas: un recuadro de
    // tamaño cero o invertido no puede seguir nada ✓).
    if (auto* v = o.find("trackCx")) c->tracker.cx = std::clamp(v->asNum(), 0.0, 1.0);
    if (auto* v = o.find("trackCy")) c->tracker.cy = std::clamp(v->asNum(), 0.0, 1.0);
    if (auto* v = o.find("trackW")) c->tracker.w = std::clamp(v->asNum(), 0.01, 1.0);
    if (auto* v = o.find("trackH")) c->tracker.h = std::clamp(v->asNum(), 0.01, 1.0);
    jsonToTimeMap(o.find("timeMap"), c->timeMap);
    jsonToProp(o.find("opacity"), c->opacity);
    if (auto* v = o.find("muted")) c->muted = v->asNum() != 0;
    if (auto* v = o.find("hidden")) c->hidden = v->asNum() != 0;
    if (auto* v = o.find("maskClipId")) c->maskClipId = numToUs(v);
    if (auto* v = o.find("matteMode")) c->matteMode = (uint8_t)std::clamp(v->asNum(), 0.0, 4.0);
    // Las máscaras vectoriales de la capa.
    if (auto* ms = o.find("masks"); ms && ms->type == json::Value::Type::Arr) {
        for (const auto& mv : ms->arr) {
            Mask m;
            if (auto* v = mv.find("mode")) m.mode = (Mask::Mode)std::clamp(v->asNum(), 0.0, 3.0);
            if (auto* v = mv.find("feather")) m.feather = float(v->asNum());
            if (auto* v = mv.find("expansion")) m.expansion = float(v->asNum());
            if (auto* v = mv.find("opacity")) m.opacity = float(std::clamp(v->asNum(), 0.0, 1.0));
            if (auto* v = mv.find("inverted")) m.inverted = v->asNum() != 0;
            jsonToProp(mv.find("px"), m.px);
            jsonToProp(mv.find("py"), m.py);
            // La ROTOSCOPIA ✓: el interruptor y las muestras medidas ✓.
            if (auto* v = mv.find("followsTrack")) m.followsTrack = v->asNum() != 0;
            if (auto* tr = mv.find("track"); tr && tr->type == Value::Type::Arr) {
                for (const auto& p : tr->arr) {
                    if (p.type != Value::Type::Arr || p.arr.size() < 3) continue;
                    m.track.push_back({numToUs(&p.arr[0]), float(p.arr[1].asNum()), float(p.arr[2].asNum())});
                }
            }
            // El plano propio de la máscara (3D ✓).
            jsonToProp(mv.find("maskPosZ"), m.posZ);
            jsonToProp(mv.find("maskRotX"), m.rotX);
            jsonToProp(mv.find("maskRotY"), m.rotY);
            if (auto* verts = mv.find("path"); verts && verts->type == json::Value::Type::Arr) {
                for (const auto& p : verts->arr) {
                    if (p.type != json::Value::Type::Arr || p.arr.size() < 6) continue;
                    PathVertex vtx;
                    vtx.x = float(p.arr[0].asNum());
                    vtx.y = float(p.arr[1].asNum());
                    vtx.inX = float(p.arr[2].asNum());
                    vtx.inY = float(p.arr[3].asNum());
                    vtx.outX = float(p.arr[4].asNum());
                    vtx.outY = float(p.arr[5].asNum());
                    vtx.closed = p.arr.size() > 6 && p.arr[6].asNum() != 0;
                    m.path.vertices.push_back(vtx);
                }
            }
            if (!m.path.vertices.empty()) c->masks.push_back(std::move(m));
        }
    }
    jsonToProp(o.find("volume"), c->volume);
    jsonToProp(o.find("eqLowDb"), c->eqLowDb);
    jsonToProp(o.find("eqMidDb"), c->eqMidDb);
    jsonToProp(o.find("eqHighDb"), c->eqHighDb);
    jsonToProp(o.find("pitchSemitones"), c->pitchSemitones);
    if (auto* v = o.find("reverbEnabled")) c->reverbEnabled = v->asNum() != 0;
    jsonToProp(o.find("reverbRoomSize"), c->reverbRoomSize);
    jsonToProp(o.find("reverbWetDry"), c->reverbWetDry);
    if (auto* v = o.find("noiseGateEnabled")) c->noiseGateEnabled = v->asNum() != 0;
    jsonToProp(o.find("noiseGateAmount"), c->noiseGateAmount);
    // Claves ausentes (proyectos pre-0.6) = sin fades: Property queda en su
    // default 0.f, que es exactamente el estado sin fade.
    jsonToProp(o.find("audioFadeInMs"), c->audioFadeInMs);
    jsonToProp(o.find("audioFadeOutMs"), c->audioFadeOutMs);
    if (auto* v = o.find("duckRole")) c->duckRole = std::clamp(v->asInt<int>(), 0, 2);
    if (auto* v = o.find("sidechainSourceId")) c->sidechainSourceId = v->asInt<ClipId>();
    jsonToProp(o.find("duckAttackMs"), c->duckAttackMs);
    jsonToProp(o.find("duckReleaseMs"), c->duckReleaseMs);
    jsonToProp(o.find("px"), c->px);
    jsonToProp(o.find("py"), c->py);
    jsonToProp(o.find("sx"), c->sx);
    jsonToProp(o.find("sy"), c->sy);
    jsonToProp(o.find("rot"), c->rot);
    jsonToProp(o.find("ax"), c->ax);
    jsonToProp(o.find("ay"), c->ay);
    if (auto* v = o.find("parentId")) c->parentId = v->asInt<ClipId>();
    if (auto* v = o.find("parentInv"); v && v->type == Value::Type::Arr && v->arr.size() == 6)
        for (int i = 0; i < 6; ++i) c->parentInv[i] = (float)v->arr[size_t(i)].asNum();
    if (auto* v = o.find("motionBlur")) c->motionBlur = v->asNum() != 0;
    if (auto* arr = o.find("behaviors"); arr && arr->type == Value::Type::Arr) {
        for (const Value& bo : arr->arr) {
            Behavior b;
            if (auto* v = bo.find("type")) b.type = v->asStr();
            if (auto* v = bo.find("target")) b.target = v->asStr();
            if (auto* v = bo.find("amount")) b.amount = std::isfinite(v->asNum()) ? (float)std::clamp(v->asNum(), -20.0, 20.0) : 1.f;
            if (auto* v = bo.find("speed")) b.speed = std::isfinite(v->asNum()) ? (float)std::clamp(v->asNum(), 0.0, 60.0) : 1.f;
            if (auto* v = bo.find("seed")) b.seed = (uint32_t)std::clamp(v->asNum(), 0.0, 4294967295.0);
            if (auto* v = bo.find("from")) b.from = numToUs(v);
            if (auto* v = bo.find("to")) b.to = numToUs(v);
            if (auto* v = bo.find("enabled")) b.enabled = v->asNum() != 0;
            if (auto* v = bo.find("expr")) b.expr = v->asStr();
            if (!b.type.empty() && !b.target.empty()) c->behaviors.push_back(std::move(b));
        }
    }
    jsonToFxChain(o.find("fx"), c->fxChain);
    // Fase B1: el dato de la capa de cámara (las mismas claves que "camera"
    // de la línea de tiempo ✓). Un proyecto de la versión 1 no lo lleva; el
    // de la 2 tampoco lo lleva en las capas normales.
    if (auto* cv = o.find("cam")) {
        c->cam = std::make_unique<Camera3DData>();
        Camera3DData& k = *c->cam;
        k.enabled = cv->find("enabled") ? (cv->find("enabled")->asNum() != 0) : true;
        jsonToProp(cv->find("posX"), k.posX);
        jsonToProp(cv->find("posY"), k.posY);
        jsonToProp(cv->find("posZ"), k.posZ);
        jsonToProp(cv->find("rotX"), k.rotX);
        jsonToProp(cv->find("rotY"), k.rotY);
        jsonToProp(cv->find("rotZ"), k.rotZ);
        jsonToProp(cv->find("poiX"), k.poiX);
        jsonToProp(cv->find("poiY"), k.poiY);
        jsonToProp(cv->find("poiZ"), k.poiZ);
        jsonToProp(cv->find("fov"), k.fov);
        k.dofEnabled = cv->find("dof") && cv->find("dof")->asNum() != 0;
        if (auto* v = cv->find("irisSides")) k.irisSides = std::clamp(v->asInt<int>(), 0, 10);
        jsonToProp(cv->find("dofFocus"), k.dofFocus);
        jsonToProp(cv->find("dofAperture"), k.dofAperture);
        jsonToProp(cv->find("dofBlur"), k.dofBlur);
        jsonToProp(cv->find("irisRotation"), k.irisRotation);
    }
    if (auto* lv = o.find("lightLayer")) {
        c->light = std::make_unique<Light3DData>();
        Light3DData& l = *c->light;
        l.enabled = lv->find("enabled") ? (lv->find("enabled")->asNum() != 0) : true;
        jsonToProp(lv->find("posX"), l.posX); jsonToProp(lv->find("posY"), l.posY); jsonToProp(lv->find("posZ"), l.posZ);
        jsonToProp(lv->find("poiX"), l.poiX); jsonToProp(lv->find("poiY"), l.poiY); jsonToProp(lv->find("poiZ"), l.poiZ);
        jsonToProp(lv->find("intensity"), l.intensity); jsonToProp(lv->find("ambient"), l.ambient);
        jsonToProp(lv->find("specular"), l.specular); jsonToProp(lv->find("shininess"), l.shininess);
        jsonToProp(lv->find("lightType"), l.lightType); jsonToProp(lv->find("coneAngle"), l.coneAngle);
        jsonToProp(lv->find("coneFeather"), l.coneFeather); jsonToProp(lv->find("fillIntensity"), l.fillIntensity);
        jsonToProp(lv->find("colorR"), l.colorR); jsonToProp(lv->find("colorG"), l.colorG); jsonToProp(lv->find("colorB"), l.colorB);
        jsonToProp(lv->find("castsShadows"), l.castsShadows); jsonToProp(lv->find("shadowDarkness"), l.shadowDarkness);
    }
    // FIX (auditoría): type absurdo (1e18 → int UB) cae al else final de
    // copy.frag, pero el cast directo desde double enorme ya es UB. Clamp
    // holgado (0..1000) que cubre el catálogo actual y futuro.
    if (auto* v = o.find("transitionOutType")) {
        double t = std::clamp(v->asNum(), 0.0, 1000.0);
        c->transitionOutType = (int)t;
    }
    if (auto* v = o.find("transitionOutDurationUs")) c->transitionOutDurationUs = numToUs(v);
    if (auto* v = o.find("transitionAlign")) c->transitionAlign = v->asNum() != 0 ? 1 : 0;

    if (auto* tv = o.find("text")) {
        if (auto* s = tv->find("text")) c->text.text = s->asStr();
        if (auto* s = tv->find("captionReviewed")) c->text.captionReviewed = s->asNum() == 1;
        if (auto* s = tv->find("captionAnchorY"); s && std::isfinite(s->asNum()))
            c->text.captionAnchorY = (float)std::clamp(s->asNum(), -.7, .85);
        if (auto* s = tv->find("isCaption")) c->text.isCaption = s->asNum() == 1;
        if (auto* s = tv->find("bitmapPath")) c->text.bitmapPath = s->asStr();
        if (auto* s = tv->find("confidence")) c->text.confidence = (float)std::clamp(s->asNum(), 0.0, 1.0);
        if (auto* s = tv->find("captionStyle")) c->text.captionStyle = (int)std::clamp(s->asNum(), 0.0, 255.0);
        if (auto* s = tv->find("fontFamily")) c->text.fontFamily = s->asStr();
        jsonToProp(tv->find("fontSize"), c->text.fontSize);
        if (auto* col = tv->find("color"); col && col->type == Value::Type::Arr) {
            for (size_t i = 0; i < col->arr.size() && i < 4; ++i)
                c->text.color[i] = (float)col->arr[i].asNum();
        }
    }
    if (auto* cpv = o.find("customProps"); cpv && cpv->type == Value::Type::Obj) {
        for (const auto& [k, pv] : cpv->obj) {
            if (pv.type == Value::Type::Obj) {
                const float def = pv.find("d") ? float(pv.find("d")->asNum()) : 0.0f;
                Property<float> p{def};
                jsonToProp(pv.find("k"), p);
                c->customProps[k] = std::move(p);
            } else if (pv.type == Value::Type::Arr) {
                Property<float> p;
                jsonToProp(&pv, p);
                c->customProps[k] = std::move(p);
            }
        }
    }
    return c;
}

// Migración de proyectos de una versión anterior del formato.
// Se ejecuta sobre el JSON ya parseado, antes de construir la línea de
// tiempo.
//
// migrateProject(root, fromSchema) va migrando de una versión a la siguiente:
//   while (fromSchema < kProjectSchema) { ++fromSchema; switch (fromSchema) { ... } }
//
// 1 → 2 (fase B1): SIN pasos. La cámara del formato 1 vive en "camera" (la
// línea de tiempo) y el formato 2 la sigue leyendo igual — los proyectos
// viejos abren idénticos ✓. Lo nuevo ("cam" en las pistas de tipo Camera)
// solo lo escriben los formatos 2.
void migrateProject(json::Value& root, int fromSchema) {
    (void)root;
    (void)fromSchema;
    // (1 → 2 es una no-op: la forma de la cámara no cambió.)
}

} // namespace


std::string toJson(const Timeline& tl, const SourceMap& sources) {
    Value root = Value::makeObj();

    // Versión del formato. Un proyecto escrito por una versión más nueva se
    // rechaza al abrir (no se puede interpretar lo que no se conoce) y uno
    // más viejo se migra. Sin este campo, el formato solo podía evolucionar
    // "a base de que la clave exista", sin forma de detectar un archivo del
    // futuro ni de migrar de forma ordenada.
    root.set("schema", Value::makeNum((double)kProjectSchema));

    // Embebemos el mapa sourceId→path en el proyecto para que fromJson
    // pueda registrar las fuentes en el motor sin depender del sidecar
    // sources.txt ni de la carrera con el hilo UI.
    if (!sources.empty()) {
        Value srcObj = Value::makeObj();
        for (auto& [id, path] : sources)
            srcObj.set(std::to_string(id), Value::makeStr(path));
        root.set("sources", std::move(srcObj));
    }

    Value videoArr = Value::makeArr();
    for (auto& track : tl.videoTracks()) {
        Value t = Value::makeObj();
        t.set("type", Value::makeNum((double)(uint8_t)track->type()));
        t.set("muted", Value::makeNum(track->muted ? 1 : 0));
        if (track->locked) t.set("locked", Value::makeNum(1));
        if (track->ducked) t.set("ducked", Value::makeNum(1));
        // El transform de la CAPA (la pista): se compone con el de cada clip.
        if (track->hasLayerKeys()) {
            t.set("tpx", propToJson(track->tpx));
            t.set("tpy", propToJson(track->tpy));
            t.set("tsx", propToJson(track->tsx));
            t.set("tsy", propToJson(track->tsy));
            t.set("trot", propToJson(track->trot));
            t.set("tax", propToJson(track->tax));
            t.set("tay", propToJson(track->tay));
            // La opacidad de la capa no se guardaba: una capa con la opacidad
            // animada la perdía al guardar y volver a abrir.
            t.set("topacity", propToJson(track->topacity));
        }
        // La entrada y la salida de la capa.
        if (track->hasLayerTransitions()) {
            t.set("lin", Value::makeNum(double(uint8_t(track->layerIn))));
            t.set("linUs", Value::makeNum(double(track->layerInUs)));
            t.set("lout", Value::makeNum(double(uint8_t(track->layerOut))));
            t.set("loutUs", Value::makeNum(double(track->layerOutUs)));
        }
        Value clips = Value::makeArr();
        for (auto& c : track->clips_) clips.push(clipToJson(*c));
        t.set("clips", std::move(clips));
        videoArr.push(std::move(t));
    }
    root.set("videoTracks", std::move(videoArr));

    // La CÁMARA y la LUZ 3D de la composición (fase 3 · el 3D) ✓.
    if (tl.camera.enabled) {
        Value cam = Value::makeObj();
        cam.set("enabled", Value::makeNum(1));
        cam.set("posX", propToJson(tl.camera.posX));
        cam.set("posY", propToJson(tl.camera.posY));
        cam.set("posZ", propToJson(tl.camera.posZ));
        cam.set("rotX", propToJson(tl.camera.rotX));
        cam.set("rotY", propToJson(tl.camera.rotY));
        cam.set("rotZ", propToJson(tl.camera.rotZ));
        cam.set("poiX", propToJson(tl.camera.poiX));
        cam.set("poiY", propToJson(tl.camera.poiY));
        cam.set("poiZ", propToJson(tl.camera.poiZ));
        cam.set("fov", propToJson(tl.camera.fov));
        if (tl.camera.dofEnabled) cam.set("dof", Value::makeNum(1));
        if (tl.camera.irisSides) cam.set("irisSides", Value::makeNum(tl.camera.irisSides));
        cam.set("dofFocus", propToJson(tl.camera.dofFocus));
        cam.set("dofAperture", propToJson(tl.camera.dofAperture));
        cam.set("dofBlur", propToJson(tl.camera.dofBlur));
        cam.set("irisRotation", propToJson(tl.camera.irisRotation));
        root.set("camera", std::move(cam));
    }
    if (tl.light.enabled) {
        Value lt = Value::makeObj();
        lt.set("enabled", Value::makeNum(1));
        lt.set("posX", propToJson(tl.light.posX));
        lt.set("posY", propToJson(tl.light.posY));
        lt.set("posZ", propToJson(tl.light.posZ));
        lt.set("intensity", propToJson(tl.light.intensity));
        lt.set("ambient", propToJson(tl.light.ambient));
        lt.set("specular", propToJson(tl.light.specular));
        lt.set("shininess", propToJson(tl.light.shininess));
        lt.set("lightType", propToJson(tl.light.lightType));
        lt.set("coneAngle", propToJson(tl.light.coneAngle));
        lt.set("coneFeather", propToJson(tl.light.coneFeather));
        lt.set("fillIntensity", propToJson(tl.light.fillIntensity));
        lt.set("colorR", propToJson(tl.light.colorR));
        lt.set("colorG", propToJson(tl.light.colorG));
        lt.set("colorB", propToJson(tl.light.colorB));
        lt.set("poiX", propToJson(tl.light.poiX));
        lt.set("poiY", propToJson(tl.light.poiY));
        lt.set("poiZ", propToJson(tl.light.poiZ));
        lt.set("castsShadows", propToJson(tl.light.castsShadows));
        lt.set("shadowDarkness", propToJson(tl.light.shadowDarkness));
        root.set("light", std::move(lt));
    }

    // Ahora sí lleva clips reales (AudioMixer, ver core/audio/audio_mixer.h) —
    // antes estaba vacío deliberadamente porque no existía nada que los usara.
    Value audioArr = Value::makeArr();
    for (auto& track : tl.audioTracks()) {
        Value t = Value::makeObj();
        t.set("muted", Value::makeNum(track->muted ? 1 : 0));
        if (track->locked) t.set("locked", Value::makeNum(1));
        if (track->ducked) t.set("ducked", Value::makeNum(1));
        // El transform de la CAPA (la pista): se compone con el de cada clip.
        if (track->hasLayerKeys()) {
            t.set("tpx", propToJson(track->tpx));
            t.set("tpy", propToJson(track->tpy));
            t.set("tsx", propToJson(track->tsx));
            t.set("tsy", propToJson(track->tsy));
            t.set("trot", propToJson(track->trot));
            t.set("tax", propToJson(track->tax));
            t.set("tay", propToJson(track->tay));
            // La opacidad de la capa no se guardaba: una capa con la opacidad
            // animada la perdía al guardar y volver a abrir.
            t.set("topacity", propToJson(track->topacity));
        }
        // La entrada y la salida de la capa.
        if (track->hasLayerTransitions()) {
            t.set("lin", Value::makeNum(double(uint8_t(track->layerIn))));
            t.set("linUs", Value::makeNum(double(track->layerInUs)));
            t.set("lout", Value::makeNum(double(uint8_t(track->layerOut))));
            t.set("loutUs", Value::makeNum(double(track->layerOutUs)));
        }
        Value clips = Value::makeArr();
        for (auto& c : track->clips_) clips.push(clipToJson(*c));
        t.set("clips", std::move(clips));
        audioArr.push(std::move(t));
    }
    root.set("audioTracks", std::move(audioArr));

    return json::dump(root, /*pretty=*/true);
}

std::unique_ptr<Timeline> fromJson(const json::Value& rootIn, SourceMap* sourcesOut) {
    auto tl = std::make_unique<Timeline>();

    // ── versión del formato ───────────────────────────────────────────
    // Copia mutable: la migración puede modificar el documento.
    json::Value root = rootIn;
    // Un archivo de una versión más nueva se rechaza con un mensaje claro:
    // es mejor no abrirlo que abrirlo a medias y perder el trabajo.
    const double schema = root.find("schema") ? root.find("schema")->asNum(1.0) : 1.0;
    if (schema > double(kProjectSchema))
        throw std::runtime_error("el proyecto es de una versión más nueva del formato (" +
                                 std::to_string(int(std::clamp(schema, 0.0, 1e9))) + " > " + std::to_string(kProjectSchema) +
                                 "): ábrelo con una versión más actual de Deathcore Studio");
    // Uno más viejo se migra. Hoy solo hay una versión, así que la migración
    // es una no-op; el mecanismo queda para que la siguiente versión tenga
    // dónde apoyarse (patrón de crates/project en EffectCraft).
    if (schema < double(kProjectSchema)) migrateProject(root, int(std::clamp(schema, 0.0, 1e9)));

    // Restaurar el mapa sourceId→path embebido (proyectos guardados con la
    // versión nueva). Los proyectos viejos sin "sources" siguen funcionando:
    // openProjectFromPath() ya registró las fuentes vía sources.txt antes de
    // llamar loadProject().
    if (sourcesOut) {
        if (auto* srcObj = root.find("sources")) {
            for (auto& [key, val] : srcObj->obj) {
                char* end = nullptr;
                errno = 0;
                unsigned long parsed = std::strtoul(key.c_str(), &end, 10);
                // Bajo (auditoría): strtoul no chequeaba errno==ERANGE — una
                // key de sourceId corrupta/gigante (proyecto editado a mano)
                // se truncaba silenciosamente al castear a uint32_t en vez
                // de descartarse.
                if (end && *end == '\0' && errno != ERANGE && parsed <= UINT32_MAX &&
                    val.type == json::Value::Type::Str)
                    (*sourcesOut)[(uint32_t)parsed] = val.asStr();
            }
        }
    }

    // La cámara y la luz 3D de la composición ✓.
    if (auto* cv = root.find("camera")) {
        tl->camera.enabled = cv->find("enabled") ? (cv->find("enabled")->asNum() != 0) : true;
        jsonToProp(cv->find("posX"), tl->camera.posX);
        jsonToProp(cv->find("posY"), tl->camera.posY);
        jsonToProp(cv->find("posZ"), tl->camera.posZ);
        jsonToProp(cv->find("rotX"), tl->camera.rotX);
        jsonToProp(cv->find("rotY"), tl->camera.rotY);
        jsonToProp(cv->find("rotZ"), tl->camera.rotZ);
        jsonToProp(cv->find("poiX"), tl->camera.poiX);
        jsonToProp(cv->find("poiY"), tl->camera.poiY);
        jsonToProp(cv->find("poiZ"), tl->camera.poiZ);
        jsonToProp(cv->find("fov"), tl->camera.fov);
        tl->camera.dofEnabled = cv->find("dof") && cv->find("dof")->asNum() != 0;
        if (auto* v = cv->find("irisSides")) tl->camera.irisSides = std::clamp(v->asInt<int>(), 0, 10);
        jsonToProp(cv->find("dofFocus"), tl->camera.dofFocus);
        jsonToProp(cv->find("dofAperture"), tl->camera.dofAperture);
        jsonToProp(cv->find("dofBlur"), tl->camera.dofBlur);
        jsonToProp(cv->find("irisRotation"), tl->camera.irisRotation);
    }
    if (auto* lv = root.find("light")) {
        tl->light.enabled = lv->find("enabled") ? (lv->find("enabled")->asNum() != 0) : true;
        jsonToProp(lv->find("posX"), tl->light.posX);
        jsonToProp(lv->find("posY"), tl->light.posY);
        jsonToProp(lv->find("posZ"), tl->light.posZ);
        jsonToProp(lv->find("intensity"), tl->light.intensity);
        jsonToProp(lv->find("ambient"), tl->light.ambient);
        jsonToProp(lv->find("specular"), tl->light.specular);
        jsonToProp(lv->find("shininess"), tl->light.shininess);
        jsonToProp(lv->find("lightType"), tl->light.lightType);
        jsonToProp(lv->find("coneAngle"), tl->light.coneAngle);
        jsonToProp(lv->find("coneFeather"), tl->light.coneFeather);
        jsonToProp(lv->find("fillIntensity"), tl->light.fillIntensity);
        jsonToProp(lv->find("colorR"), tl->light.colorR);
        jsonToProp(lv->find("colorG"), tl->light.colorG);
        jsonToProp(lv->find("colorB"), tl->light.colorB);
        jsonToProp(lv->find("poiX"), tl->light.poiX);
        jsonToProp(lv->find("poiY"), tl->light.poiY);
        jsonToProp(lv->find("poiZ"), tl->light.poiZ);
        jsonToProp(lv->find("castsShadows"), tl->light.castsShadows);
        jsonToProp(lv->find("shadowDarkness"), tl->light.shadowDarkness);
    }

    if (auto* vt = root.find("videoTracks")) {
        TrackId loadTrackIdx = 0;
        for (auto& trackVal : vt->arr) {
            TrackType type = TrackType::Main;
            // FIX (auditoría): TrackType fuera de rango caía en caminos de
            // mezcla/renderer con comportamiento indefinido. El último
            // enumerador válido es Camera (fase B1); fuera de rango → Main.
            if (auto* tv = trackVal.find("type")) {
                uint8_t m = (uint8_t)std::clamp(tv->asNum(), 0.0, (double)(uint8_t)TrackType::Camera);
                type = (TrackType)m;
            }
            // FIX (PiP congelado 2026-09-07): los proyectos guardados antes del fix
            // de addClipToTimeline tienen las pistas de superposición (índice > 0)
            // serializadas como TrackType::Main — al cargarlas, el "MogaPlay hold"
            // del FrameRenderer mantenía el último frame del PIP compuesto para
            // siempre después de su ventana. Normalización en carga: solo la pista
            // 0 es Main; el resto de pistas Main heredadas se convierten a
            // Secondary (el canal de superposición/PIP). Effects/Text/ColorAdjust
            // y demás tipos se respetan tal cual.
            if (loadTrackIdx > 0 && type == TrackType::Main) type = TrackType::Secondary;
            TrackId tid = tl->addVideoTrack(type);
            ++loadTrackIdx;
            if (auto* mv = trackVal.find("muted")) {
                if (auto* t = tl->findTrackMut(false, tid)) t->muted = mv->asNum() != 0;
            }
            if (auto* lv = trackVal.find("locked"))
                if (auto* t = tl->findTrackMut(false, tid)) t->locked = lv->asNum() != 0;
            if (auto* dv = trackVal.find("ducked"))
                if (auto* t = tl->findTrackMut(false, tid)) t->ducked = dv->asNum() != 0;
            if (auto* t = tl->findTrackMut(false, tid)) {
                jsonToProp(trackVal.find("tpx"), t->tpx);
                jsonToProp(trackVal.find("tpy"), t->tpy);
                jsonToProp(trackVal.find("tsx"), t->tsx);
                jsonToProp(trackVal.find("tsy"), t->tsy);
                jsonToProp(trackVal.find("trot"), t->trot);
                jsonToProp(trackVal.find("tax"), t->tax);
                jsonToProp(trackVal.find("tay"), t->tay);
                jsonToProp(trackVal.find("topacity"), t->topacity);
                auto transition = [](const Value* v) {
                    const int k = v ? v->asInt<int>() : 0;
                    return (k > 0 && k < kLayerTransitionCount) ? LayerTransition(k) : LayerTransition::None;
                };
                t->layerIn = transition(trackVal.find("lin"));
                t->layerOut = transition(trackVal.find("lout"));
                if (auto* v = trackVal.find("linUs")) t->layerInUs = std::clamp<TimeUs>(v->asInt<TimeUs>(), 0, 60'000'000);
                if (auto* v = trackVal.find("loutUs")) t->layerOutUs = std::clamp<TimeUs>(v->asInt<TimeUs>(), 0, 60'000'000);
            }
            if (auto* clips = trackVal.find("clips")) {
                for (auto& clipVal : clips->arr)
                    tl->addClip(tid, clipFromJson(clipVal), false, /*overwrite=*/false);
            }
            // FIX (doble frame / negro post-transición en proyectos ya
            // guardados): transitionInLeadUs (ver Clip::frameAt) NO se
            // serializa — solo transitionOutType/DurationUs del clip DUEÑO
            // se persisten (ver clipToJson/clipFromJson arriba). Un proyecto
            // guardado ANTES de este fix (o cualquier transición cargada
            // desde disco) deja transitionInLeadUs en 0 en el clip entrante,
            // aunque su vecino sí tenga una transición activa hacia él —
            // frame_renderer.cpp evalúa entonces partner->frameAt(t) con t
            // TODAVÍA DENTRO de la ventana (t < partner->start), dando
            // local negativo → decoder sin frame → pantalla negra. Se
            // reconstruye el invariante recorriendo los clips ya cargados
            // de este track, igual que Engine::setTransition lo mantiene
            // para ediciones nuevas.
            if (auto* t = tl->findTrackMut(false, tid)) {
                for (size_t i = 0; i + 1 < t->clips_.size(); ++i) {
                    Clip* owner = t->clips_[i].get();
                    Clip* next = t->clips_[i + 1].get();
                    if (owner->transitionOutType != 0 && owner->transitionOutDurationUs > 0 &&
                        next->start == owner->end()) {
                        next->transitionInLeadUs = owner->transitionAlign ? 0 : owner->transitionOutDurationUs;
                    }
                }
            }
        }
    }
    if (auto* at = root.find("audioTracks")) {
        for (auto& trackVal : at->arr) {
            TrackId tid = tl->addAudioTrack();
            if (auto* mv = trackVal.find("muted")) {
                if (auto* t = tl->findTrackMut(true, tid)) t->muted = mv->asNum() != 0;
            }
            if (auto* dv = trackVal.find("ducked"))
                if (auto* t = tl->findTrackMut(true, tid)) t->ducked = dv->asNum() != 0;
            if (auto* t = tl->findTrackMut(true, tid)) {
                jsonToProp(trackVal.find("tpx"), t->tpx);
                jsonToProp(trackVal.find("tpy"), t->tpy);
                jsonToProp(trackVal.find("tsx"), t->tsx);
                jsonToProp(trackVal.find("tsy"), t->tsy);
                jsonToProp(trackVal.find("trot"), t->trot);
                jsonToProp(trackVal.find("tax"), t->tax);
                jsonToProp(trackVal.find("tay"), t->tay);
                jsonToProp(trackVal.find("topacity"), t->topacity);
                auto transition = [](const Value* v) {
                    const int k = v ? v->asInt<int>() : 0;
                    return (k > 0 && k < kLayerTransitionCount) ? LayerTransition(k) : LayerTransition::None;
                };
                t->layerIn = transition(trackVal.find("lin"));
                t->layerOut = transition(trackVal.find("lout"));
                if (auto* v = trackVal.find("linUs")) t->layerInUs = std::clamp<TimeUs>(v->asInt<TimeUs>(), 0, 60'000'000);
                if (auto* v = trackVal.find("loutUs")) t->layerOutUs = std::clamp<TimeUs>(v->asInt<TimeUs>(), 0, 60'000'000);
            }
            if (auto* lv = trackVal.find("locked"))
                if (auto* t = tl->findTrackMut(true, tid)) t->locked = lv->asNum() != 0;
            if (auto* clips = trackVal.find("clips")) {
                for (auto& clipVal : clips->arr)
                    tl->addClip(tid, clipFromJson(clipVal), /*isAudioTrack=*/true, /*overwrite=*/false);
            }
        }
    }
    return tl;
}

std::unique_ptr<Timeline> fromJson(const std::string& jsonText, SourceMap* sourcesOut) {
    return fromJson(json::parse(jsonText), sourcesOut);
}

} // namespace dcore
