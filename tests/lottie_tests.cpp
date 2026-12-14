// Deathcore Studio · Pruebas de la exportación a Lottie.
//
// Lo que se comprueba:
//   · el documento es JSON válido y tiene la forma de Lottie v5.7;
//   · las capas salen con sus tiempos, su transformación y sus modos de fusión;
//   · los keyframes se exportan con su curva (bezier) y en fotogramas;
//   · lo que NO se puede expresar se avisa, en vez de droppearse en silencio.
#include "core/interchange/lottie.h"
#include "core/interchange/lottie_import.h"
#include "core/interchange/path_trim.h"
#include "core/serialize/json.h"
#include "core/util/pi.h"
#include <iostream>
#include <string>
#include <cmath>
#include <algorithm>

using namespace dcore;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

void checkNear(double got, double want, double tol, const std::string& what) {
    ++g_checks;
    const double d = got > want ? got - want : want - got;
    if (d <= tol) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << " (obtenido " << got << ", esperado " << want << " +- " << tol << ")\n";
}

} // namespace

int main() {
    std::cout << "dcore_lottie_tests: exportación a Lottie\n";

    Timeline tl;
    const TrackId textTrack = tl.addTextTrack();
    const TrackId videoTrack = tl.addSecondaryTrack();
    if (!tl.findTrackMut(false, textTrack) || !tl.findTrackMut(false, videoTrack)) {
        std::cerr << "no se pudieron crear las pistas\n";
        return 1;
    }

    // Un clip de texto con posición y opacidad animadas.
    auto text = std::make_unique<Clip>();
    text->id = 1;
    text->sourceType = SourceType::Text;
    text->start = 0;
    text->duration = 2'000'000;      // 2 s
    text->text.text = "Hola";
    text->text.fontFamily = "Manrope";
    text->text.fontSize.setKey(0, 48.f);
    text->px.setKey(0, -0.5f);
    text->px.setKey(1'000'000, 0.5f, Interp::EaseInOut);
    text->opacity.setKey(0, 0.f);
    text->opacity.setKey(1'000'000, 1.f);
    text->blend = BlendMode::Screen;
    tl.addClip(textTrack, std::move(text), /*audio*/false, /*overwrite*/false);

    // Un clip de vídeo (Lottie no lo admite: debe avisar).
    {
        auto video = std::make_unique<Clip>();
        video->id = 2;
        video->sourceType = SourceType::Video;
        video->start = 0;
        video->duration = 1'000'000;
        video->blend = BlendMode::VividLight;   // no existe en Lottie: debe avisar
        tl.addClip(videoTrack, std::move(video), /*audio*/false, /*overwrite*/false);
    }

    lottie::ExportOptions opt;
    opt.width = 1920;
    opt.height = 1080;
    opt.fps = 30;
    opt.name = "Prueba";

    const lottie::ExportResult r = lottie::exportTimeline(tl, opt);
    check(r.ok(), "la exportación devuelve un documento");
    check(!r.json.empty(), "el documento no está vacío");
    if (!r.ok()) return 1;

    // El documento tiene que ser JSON válido (lo parsea nuestro propio parser:
    // si el exportador escribiera algo raro, aquí se vería).
    json::Value doc;
    try {
        doc = json::parse(r.json);
    } catch (const std::exception& e) {
        std::cerr << "[FALLO] el documento no es JSON válido: " << e.what() << "\n";
        ++g_fail;
        return 1;
    }
    check(doc.type == json::Value::Type::Obj, "el documento es un objeto");
    check(doc.find("v") && doc.find("v")->asStr() == "5.7.4", "la versión de Lottie es 5.7.4");
    check(doc.find("fr") && doc.find("fr")->asNum() == 30.0, "la cadencia es la del proyecto");
    check(doc.find("w") && doc.find("w")->asNum() == 1920.0, "el ancho es el del lienzo");
    check(doc.find("h") && doc.find("h")->asNum() == 1080.0, "el alto es el del lienzo");
    check(doc.find("op") && doc.find("op")->asNum() == 60.0, "la duración de la composición está en fotogramas");
    check(doc.find("nm") && doc.find("nm")->asStr() == "Prueba", "el nombre de la composición");

    const json::Value* layers = doc.find("layers");
    check(layers && layers->type == json::Value::Type::Arr, "hay una lista de capas");
    if (!layers) return 1;
    check(layers->arr.size() == 2, "se exportan las dos capas");
    check(r.layers == 2, "el recuento de capas coincide");

    // La capa de texto.
    const json::Value* tl2 = nullptr;
    for (const auto& l : layers->arr)
        if (l.find("ty") && l.find("ty")->asNum() == 5) tl2 = &l;
    check(tl2 != nullptr, "la capa de texto es de tipo 5 (texto)");
    if (tl2) {
        check(tl2->find("nm") && tl2->find("nm")->asStr() == "Hola", "el nombre de la capa es el texto");
        check(tl2->find("ip") && tl2->find("ip")->asNum() == 0.0, "el inicio está en fotogramas");
        check(tl2->find("op") && tl2->find("op")->asNum() == 60.0, "el final está en fotogramas");
        check(tl2->find("bm") && tl2->find("bm")->asNum() == 2.0, "el modo de fusión (Pantalla = 2 en Lottie)");
        const json::Value* t = tl2->find("t");
        check(t && t->find("d") && t->find("d")->find("k"), "la capa de texto lleva su documento");
        // La transformación: posición en el centro del lienzo + el offset.
        const json::Value* ks = tl2->find("ks");
        check(ks != nullptr, "la capa lleva su transformación");
        if (ks) {
            const json::Value* p = ks->find("p");
            check(p && p->find("k"), "la posición está exportada");
            if (p && p->find("k") && p->find("k")->arr.size() >= 2) {
                // Con animación, la posición es una lista de keyframes.
                check(p->find("a") && p->find("a")->asNum() == 1.0, "la posición animada es una lista de keyframes");
            }
        }
    }

    // La capa de vídeo: no cabe en Lottie, así que sale como sólido Y se avisa.
    const json::Value* vsolid = nullptr;
    for (const auto& l : layers->arr)
        if (l.find("ty") && l.find("ty")->asNum() == 1) vsolid = &l;
    check(vsolid != nullptr, "la capa de vídeo sale como sólido (Lottie no lleva vídeo)");

    // Los avisos: tiene que avisar del vídeo y del modo de fusión que no existe.
    bool warnsVideo = false, warnsBlend = false;
    for (const auto& w : r.warnings) {
        if (w.find("vídeo") != std::string::npos || w.find("video") != std::string::npos) warnsVideo = true;
        if (w.find("fusión") != std::string::npos) warnsBlend = true;
    }
    check(warnsVideo, "avisa de que Lottie no admite vídeo");
    check(warnsBlend, "avisa de los modos de fusión que no existen en Lottie");

    // Sin pistas de texto ni de vídeo, el documento sale vacío pero válido.
    {
        Timeline empty;
        lottie::ExportOptions o2 = opt;
        const lottie::ExportResult r2 = lottie::exportTimeline(empty, o2);
        check(r2.ok(), "una composición vacía también se exporta");
        check(r2.layers == 0, "una composición vacía no tiene capas");
        try {
            const json::Value d2 = json::parse(r2.json);
            check(d2.find("layers") && d2.find("layers")->arr.empty(), "la lista de capas está vacía");
        } catch (...) {
            check(false, "el documento de una composición vacía es JSON válido");
        }
    }

    // ── Importación: lo que se exporta se puede volver a importar ────
    {
        lottie::ExportOptions opt2;
        opt2.width = 1920;
        opt2.height = 1080;
        opt2.fps = 30;
        const lottie::ExportResult exported = lottie::exportTimeline(tl, opt);
        check(exported.ok(), "el documento se exporta");

        lottie::ImportOptions iopt;
        lottie::ImportResult imported = lottie::importLottie(exported.json, iopt);
        check(imported.ok(), "el documento exportado se importa");
        check(imported.width == 1920 && imported.height == 1080, "la composición conserva su tamaño");
        check(std::abs(imported.fps - 30.0) < 0.01, "la composición conserva su cadencia");
        check(imported.layers >= 1, "la importación trae capas");
        if (imported.timeline) {
            check(imported.timeline->duration() > 0, "la composición importada tiene duración");
            // La capa de texto debe volver con su texto.
            bool foundText = false;
            for (const auto& track : imported.timeline->videoTracks())
                for (const auto& c : track->clips_)
                    if (c->sourceType == SourceType::Text && c->text.text == "Hola") foundText = true;
            check(foundText, "la capa de texto vuelve con su contenido");
        }
    }

    // ── La importación conserva la ANIMACIÓN de la transformación ─────
    {
        Timeline at;
        const TrackId tr = at.addVideoTrack(TrackType::Text);
        auto c = std::make_unique<Clip>();
        c->id = 1;
        c->sourceType = SourceType::Text;
        c->start = 0;
        c->duration = 2'000'000;
        c->text.text = "Animada";
        // Posición y opacidad animadas: al importar tienen que seguir animadas.
        c->px.setKey(0, -0.5f);
        c->px.setKey(1'000'000, 0.5f, Interp::EaseInOut);
        c->opacity.setKey(0, 0.f);
        c->opacity.setKey(1'000'000, 1.f);
        c->opacity.setKeys({{0, 0.f, Interp::Bezier, 0.8f, 0.2f}, {1'000'000, 1.f}});
        at.addClip(tr, std::move(c), false, false);

        lottie::ExportOptions eo;
        eo.width = 1920; eo.height = 1080; eo.fps = 30;
        const lottie::ExportResult ex = lottie::exportTimeline(at, eo);
        check(ex.ok(), "la composición animada se exporta");

        lottie::ImportOptions io;
        const lottie::ImportResult im = lottie::importLottie(ex.json, io);
        check(im.ok(), "la composición animada se importa");
        if (im.timeline) {
            const Clip* found = nullptr;
            for (const auto& t : im.timeline->videoTracks())
                for (const auto& cc : t->clips_) found = cc.get();
            check(found != nullptr, "la capa importada existe");
            if (found) {
                check(found->px.keys().size() == 2, "la posición vuelve con sus 2 keyframes (" +
                      std::to_string(found->px.keys().size()) + ")");
                check(found->opacity.keys().size() == 2, "la opacidad vuelve con sus 2 keyframes");
                if (found->px.keys().size() == 2 && found->opacity.keys().size() == 2) {
                    check(found->px.keys()[0].mode == Interp::Linear, "la curva lineal vuelve lineal");
                    const auto& k = found->opacity.keys()[0];
                    check(k.mode == Interp::Bezier && std::abs(k.outInf - 0.8f) < 1e-3f && std::abs(k.inInf - 0.2f) < 1e-3f,
                          "el ease con influencia vuelve con sus influencias");
                }
                // El tiempo de la segunda clave debe caer dentro del clip.
                if (found->px.keys().size() == 2) {
                    const TimeUs t2 = found->px.keys()[1].t;
                    check(t2 > 900'000 && t2 < 1'100'000,
                          "la segunda clave cae a ~1 s (" + std::to_string(t2) + " µs)");
                }
            }
        }
    }

    // ── Importar un archivo que no es Lottie avisa, no revienta ───────
    {
        lottie::ImportOptions iopt;
        const lottie::ImportResult bad = lottie::importLottie("esto no es json", iopt);
        check(!bad.ok(), "un archivo inválido no se importa");
        check(!bad.warnings.empty(), "un archivo inválido se avisa");
    }
    {
        lottie::ImportOptions iopt;
        const lottie::ImportResult empty = lottie::importLottie("{\"v\":\"5.7.4\",\"layers\":[]}", iopt);
        check(empty.ok(), "un documento sin capas se importa (vacío)");
        check(empty.layers == 0, "un documento sin capas no trae capas");
    }

    // ── Importar: sólidas y precomposiciones ───────────────────────────
    {
        // Una sólida (ty 1) se convierte en una imagen (nuestro modelo no
        // tiene "sólida"): la app la genera con makeSolid.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "layers":[
              {"ty":1,"nm":"Sólida roja","ip":0,"op":60,"sw":400,"sh":300,"sc":"#ff0000",
               "ks":{"a":{"k":[0,0]},"p":{"k":[100,100]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}}},
              {"ty":5,"nm":"Texto","ip":0,"op":60,
               "t":{"d":{"k":[{"s":{"s":"Hola","f":"Manrope","sz":60}}]}},
               "ks":{"a":{"k":[0,0]},"p":{"k":[200,200]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}}}
            ]})JSON";
        lottie::ImportOptions io;
        uint32_t solidId = 0;
        io.makeSolid = [&solidId](uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {
            solidId = 42;
            return 42;
        };
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.ok(), "un documento con sólida y texto se importa");
        check(im.layers == 2, "las dos capas se importan (" + std::to_string(im.layers) + ")");
        check(solidId == 42, "la sólida se genera como imagen");
        if (im.timeline) {
            bool hasSolid = false, hasText = false;
            for (const auto& t : im.timeline->videoTracks())
                for (const auto& c : t->clips_) {
                    if (c->sourceType == SourceType::Image && c->sourceId == 42) hasSolid = true;
                    if (c->sourceType == SourceType::Text && c->text.text == "Hola") hasText = true;
                }
            check(hasSolid, "la capa sólida entra como imagen");
            check(hasText, "la capa de texto entra con su texto");
        }
    }
    {
        // Una precomposición (ty 0) se APLANA: sus capas entran en el padre.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "assets":[{"id":"comp0","layers":[
              {"ty":5,"nm":"Dentro","ip":0,"op":60,
               "t":{"d":{"k":[{"s":{"s":"Dentro","f":"Manrope"}}]}},
               "ks":{"a":{"k":[0,0]},"p":{"k":[50,50]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}}}]}],
            "layers":[
              {"ty":0,"nm":"Precomp","refId":"comp0","ip":0,"op":60,
               "ks":{"a":{"k":[0,0]},"p":{"k":[500,500]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}}}
            ]})JSON";
        lottie::ImportOptions io;
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.ok(), "un documento con precomposición se importa");
        check(im.layers == 1, "la precomposición se aplana a sus capas (" + std::to_string(im.layers) + ")");
        if (im.timeline) {
            bool found = false;
            for (const auto& t : im.timeline->videoTracks())
                for (const auto& c : t->clips_)
                    if (c->sourceType == SourceType::Text && c->text.text == "Dentro") {
                        found = true;
                        // La precomp está en (500,500) y la capa hija en
                        // (50,50): su posición en el lienzo es (550,550).
                        // Antes se perdía la transformada del padre.
                        checkNear(c->px.evaluate(c->start), 550.0 * 2.0 / 1920.0 - 1.0, 1e-4,
                                  "la posición de la precomp se suma a la de la capa hija (x)");
                        checkNear(c->py.evaluate(c->start), 550.0 * 2.0 / 1080.0 - 1.0, 1e-4,
                                  "la posición de la precomp se suma a la de la capa hija (y)");
                    }
            check(found, "el contenido de la precomposición entra en el proyecto");
        }
    }
    {
        // Precomp con giro, escala y opacidad: se aplana y la transformada
        // llega a la capa de dentro (posición, giro, escala y opacidad).
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1000,"h":1000,
            "assets":[{"id":"comp0","layers":[
              {"ty":1,"nm":"Dentro","ip":0,"op":60,"sw":100,"sh":100,"sc":"#ff0000",
               "ks":{"a":{"k":[0,0]},"p":{"k":[10,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}}}]}],
            "layers":[
              {"ty":0,"nm":"Precomp","refId":"comp0","ip":0,"op":60,
               "ks":{"a":{"k":[0,0]},"p":{"k":[100,50]},"s":{"k":[200,200]},"r":{"k":90},"o":{"k":50}}}
            ]})JSON";
        lottie::ImportOptions io;
        io.makeSolid = [](uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 1u; };
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.ok(), "una precomp con giro y escala se importa");
        if (im.timeline) {
            const Clip* solid = nullptr;
            for (const auto& t : im.timeline->videoTracks())
                for (const auto& c : t->clips_)
                    if (c->sourceId == 1) solid = c.get();
            check(solid != nullptr, "la sólida de dentro de la precomp entra");
            if (solid) {
                // R(90°)·S(2) aplicado a (10,0) = (0,20); + (100,50).
                checkNear(solid->px.evaluate(solid->start), 100.0 * 2.0 / 1000.0 - 1.0, 1e-4,
                          "el giro y la escala de la precomp colocan la capa (x)");
                checkNear(solid->py.evaluate(solid->start), 70.0 * 2.0 / 1000.0 - 1.0, 1e-4,
                          "el giro y la escala de la precomp colocan la capa (y)");
                checkNear(solid->rot.evaluate(solid->start), float(M_PI / 2.0), 1e-4,
                          "el giro de la precomp se suma al de la capa");
                checkNear(solid->sx.evaluate(solid->start), 2.0, 1e-4,
                          "la escala de la precomp se multiplica (x)");
                checkNear(solid->sy.evaluate(solid->start), 2.0, 1e-4,
                          "la escala de la precomp se multiplica (y)");
                checkNear(solid->opacity.evaluate(solid->start), 0.5, 1e-4,
                          "la opacidad de la precomp se aplica a la capa");
                // El ancla 0 no es una coordenada: no debe convertirse en -1.
                checkNear(solid->ax.evaluate(solid->start), 0.0, 1e-6,
                          "un ancla 0 se queda en 0 (no se desplaza)");
                checkNear(solid->ay.evaluate(solid->start), 0.0, 1e-6,
                          "un ancla 0 se queda en 0 en Y");
            }
        }
    }

    // ── Formas vectoriales ─────────────────────────────────────────────
    {
        // Una capa de formas: un grupo con un rectángulo relleno y una
        // elipse con trazo.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "layers":[
              {"ty":4,"nm":"Formas","ip":0,"op":60,
               "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
               "shapes":[
                 {"ty":"gr","it":[
                   {"ty":"fl","c":{"k":[1,0,0]},"o":{"k":100}},
                   {"ty":"st","c":{"k":[0,0,1]},"o":{"k":100},"w":{"k":4}},
                   {"ty":"rc","p":{"k":[100,100]},"s":{"k":[200,120]},"r":{"k":0}},
                   {"ty":"el","p":{"k":[300,200]},"s":{"k":[80,80]}}
                 ]}]}]})JSON";
        lottie::ImportOptions io;
        int shapeCalls = 0;
        size_t shapeDraws = 0;
        bool sawFill = false, sawStroke = false;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            ++shapeCalls;
            shapeDraws = set.draws.size();
            for (const auto& d : set.draws) {
                if (d.kind == lottie::ShapeDraw::Kind::Fill) sawFill = true;
                if (d.kind == lottie::ShapeDraw::Kind::Stroke) sawStroke = true;
            }
            return 77;
        };
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.ok(), "un documento con formas se importa");
        check(shapeCalls == 1, "las formas se dibujan una vez");
        // El relleno y el trazo se aplican a los dos trazados del grupo: 4
        // operaciones (2 rellenos + 2 trazos).
        check(shapeDraws == 4, "el grupo produce 4 operaciones (2 rellenos + 2 trazos) (" + std::to_string(shapeDraws) + ")");
        check(sawFill, "hay una operación de relleno");
        check(sawStroke, "hay una operación de trazo");
        check(im.layers == 1, "la capa de formas entra en el proyecto");
        if (im.timeline) {
            bool found = false;
            for (const auto& t : im.timeline->videoTracks())
                for (const auto& c : t->clips_)
                    if (c->sourceType == SourceType::Image && c->sourceId == 77) found = true;
            check(found, "la capa de formas entra como imagen dibujada");
        }
    }
    {
        // Sin dibujador, las formas se avisan y se omiten (no se pierden en
        // silencio).
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "layers":[{"ty":4,"nm":"Formas","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"rc","p":{"k":[10,10]},"s":{"k":[20,20]},"r":{"k":0}},{"ty":"fl","c":{"k":[1,1,1]},"o":{"k":100}}]}]})JSON";
        lottie::ImportOptions io;
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.layers == 0, "sin dibujador, la capa de formas no entra");
        check(!im.warnings.empty(), "sin dibujador, se avisa");
    }

    // ── La posición de la capa se hornea en el dibujo ─────────────────
    {
        // Una capa de formas con la posición en (960, 540): los vértices que
        // llegan al dibujante tienen que estar YA desplazados (si no, la
        // forma sale en la esquina y además se desplazaría dos veces).
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "layers":[{"ty":4,"nm":"Formas","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[960,540]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"fl","c":{"k":[1,0,0]},"o":{"k":100}},
                       {"ty":"rc","p":{"k":[0,0]},"s":{"k":[600,600]},"r":{"k":0}}]}]})JSON";
        lottie::ImportOptions io;
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws) for (const auto& v : d.path.vertices) {
                minX = std::min(minX, v.x); maxX = std::max(maxX, v.x);
                minY = std::min(minY, v.y); maxY = std::max(maxY, v.y);
            }
            return 5;
        };
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.layers == 1, "la capa de formas se importa");
        // El rectángulo va de (-300,-300) a (300,300) en su espacio; con la
        // posición de la capa (960,540) debe quedar en (660,240)-(1260,840).
        check(minX > 600 && minX < 700, "la forma se desplaza al eje X de la capa (" + std::to_string(minX) + ")");
        check(minY > 200 && minY < 300, "la forma se desplaza al eje Y de la capa (" + std::to_string(minY) + ")");
        check(maxX > 1200 && maxX < 1300, "el ancho de la forma es el mismo (" + std::to_string(maxX) + ")");
    }

    // ── Repetidor y esquinas redondeadas ───────────────────────────────
    {
        // Un grupo con un rectángulo y un repetidor de 3 copias con giro.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "layers":[{"ty":4,"nm":"Formas","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"rp","c":{"k":3},"o":{"k":0},
                "tr":{"p":{"k":[100,0]},"a":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}}},
               {"ty":"fl","c":{"k":[0,1,0]},"o":{"k":100}},
               {"ty":"rc","p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        size_t vertices = 0;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws) vertices = std::max(vertices, d.path.vertices.size());
            return 9;
        };
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.layers == 1, "la capa con repetidor se importa");
        // El rectángulo tiene 4 vértices; con 3 copias, 12.
        check(vertices == 12, "el repetidor hace 3 copias del trazado (" + std::to_string(vertices) + " vértices)");
    }
    {
        // Las esquinas redondeadas sustituyen cada vértice por dos.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":1920,"h":1080,
            "layers":[{"ty":4,"nm":"Formas","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"rd","r":{"k":20}},
               {"ty":"fl","c":{"k":[0,0,1]},"o":{"k":100}},
               {"ty":"rc","p":{"k":[0,0]},"s":{"k":[200,200]},"r":{"k":0}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        size_t vertices = 0;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws) vertices = std::max(vertices, d.path.vertices.size());
            return 10;
        };
        const lottie::ImportResult im = lottie::importLottie(doc, io);
        check(im.layers == 1, "la capa con esquinas redondeadas se importa");
        check(vertices == 8, "las esquinas redondeadas duplican los vértices (" + std::to_string(vertices) + ")");
    }


    // ── Recorte de trazados ("escribir en") ───────────────────────────
    {
        // Un cuadrado de 100x100 con el trazo por fuera: la longitud del
        // trazado son 400 unidades.
        lottie::ShapePath square;
        square.vertices.push_back({0, 0, 0, 0, 0, 0, true});
        square.vertices.push_back({100, 0, 0, 0, 0, 0, true});
        square.vertices.push_back({100, 100, 0, 0, 0, 0, true});
        square.vertices.push_back({0, 100, 0, 0, 0, 0, true});
        const double len = lottie::pathLength(square);
        checkNear(len, 400.0, 1.0, "la longitud del cuadrado es 400");

        // Recortar del 0% al 25% deja un tramo de 100 unidades.
        auto pieces = lottie::trimPath(square, 0, 25, 0);
        check(pieces.size() == 1, "un recorte sin vuelta da un solo trozo");
        if (pieces.size() == 1) {
            const double l = lottie::pathLength(pieces[0]);
            checkNear(l, 100.0, 2.0, "el tramo recortado mide la cuarta parte");
            // El recorte va por el borde superior (de 0,0 a 100,0).
            checkNear(pieces[0].vertices.front().x, 0.0, 0.5, "el recorte empieza en (0,0)");
            checkNear(pieces[0].vertices.back().x, 100.0, 0.5, "el recorte termina en (100,0)");
        }

        // Del 25% al 75%: medio recorrido, que empieza en (100,0).
        pieces = lottie::trimPath(square, 25, 75, 0);
        check(pieces.size() == 1, "un recorte a media vuelta da un solo trozo");
        if (pieces.size() == 1) {
            checkNear(lottie::pathLength(pieces[0]), 200.0, 2.0, "el tramo intermedio mide la mitad");
            checkNear(pieces[0].vertices.front().x, 100.0, 0.5, "el tramo intermedio empieza en (100,0)");
        }

        // Un rango que da la vuelta (del 75% al 25%) son dos trozos.
        pieces = lottie::trimPath(square, 75, 25, 0);
        check(pieces.size() == 2, "un recorte que da la vuelta da dos trozos");
        if (pieces.size() == 2) {
            checkNear(lottie::pathLength(pieces[0]) + lottie::pathLength(pieces[1]), 200.0, 3.0,
                      "los dos trozos juntos miden la mitad");
        }

        // El desplazamiento gira el rango: con 90 grados, el 0-25% pasa a
        // empezar en la mitad del lado derecho.
        pieces = lottie::trimPath(square, 0, 25, 90);
        check(pieces.size() == 1, "el desplazamiento no parte el trazado");
        if (pieces.size() == 1) {
            checkNear(pieces[0].vertices.front().x, 100.0, 0.5, "con 90 grados el recorte empieza en (100,0)");
            checkNear(pieces[0].vertices.front().y, 0.0, 0.5, "con 90 grados el recorte empieza en (100,0)");
        }

        // Recortar el 100% deja el trazado entero.
        pieces = lottie::trimPath(square, 0, 100, 0);
        check(pieces.size() == 1, "recortar todo deja un trozo");
        if (pieces.size() == 1)
            checkNear(lottie::pathLength(pieces[0]), 400.0, 1.0, "recortar todo deja la longitud entera");

        // Una curva: el recorte va por la longitud real, no por la polilínea
        // de control (una semicircular de radio 50 mide ~157, no 100).
        lottie::ShapePath arc;
        for (int i = 0; i <= 16; ++i) {
            const double a = M_PI * i / 16.0;
            lottie::ShapeVertex v;
            v.x = float(50 + 50 * std::cos(a));
            v.y = float(50 * std::sin(a));
            arc.vertices.push_back(v);
        }
        const double arcLen = lottie::pathLength(arc);
        check(arcLen > 150 && arcLen < 160, "la longitud de la semicircunferencia se mide sobre la curva");
        pieces = lottie::trimPath(arc, 0, 50, 0);
        if (pieces.size() == 1)
            checkNear(lottie::pathLength(pieces[0]), arcLen / 2, 3.0, "la mitad de la semicircunferencia");

        // Rango vacío (Inicio == Fin): no dibuja nada (ni parte el trazado).
        pieces = lottie::trimPath(arc, 40, 40, 0);
        check(pieces.empty(), "un recorte vacío (inicio == fin) no dibuja nada");

        // Curvas Bézier cúbicas con tangentes reales: recortar dentro de un
        // solo segmento (s0 == s1) y entre varios segmentos (s0 < s1) sigue
        // fielmente la curva original sin distorsionar las tangentes.
        lottie::ShapePath wave;
        wave.vertices.push_back({0.f, 0.f, 0.f, 0.f, 80.f, -120.f, false});
        wave.vertices.push_back({200.f, 0.f, -80.f, 120.f, 80.f, -120.f, false});
        wave.vertices.push_back({400.f, 0.f, -80.f, 120.f, 0.f, 0.f, false});
        auto evalWaveSeg = [&](size_t seg, double u, double& x, double& y) {
            const auto& a = wave.vertices[seg];
            const auto& b = wave.vertices[seg + 1];
            const double m = 1.0 - u;
            const double x1 = a.x + a.outX, y1 = a.y + a.outY;
            const double x2 = b.x + b.inX, y2 = b.y + b.inY;
            x = m*m*m*a.x + 3*m*m*u*x1 + 3*m*u*u*x2 + u*u*u*b.x;
            y = m*m*m*a.y + 3*m*m*u*y1 + 3*m*u*u*y2 + u*u*u*b.y;
        };
        auto maxDistToWave = [&](const lottie::ShapePath& sub) {
            double worst = 0.0;
            for (size_t si = 0; si + 1 < sub.vertices.size(); ++si) {
                const auto& a = sub.vertices[si];
                const auto& b = sub.vertices[si + 1];
                const double x1 = a.x + a.outX, y1 = a.y + a.outY;
                const double x2 = b.x + b.inX, y2 = b.y + b.inY;
                for (int k = 0; k <= 16; ++k) {
                    const double u = double(k) / 16.0, m = 1.0 - u;
                    const double px = m*m*m*a.x + 3*m*m*u*x1 + 3*m*u*u*x2 + u*u*u*b.x;
                    const double py = m*m*m*a.y + 3*m*m*u*y1 + 3*m*u*u*y2 + u*u*u*b.y;
                    double best = 1e9;
                    for (size_t wi = 0; wi + 1 < wave.vertices.size(); ++wi) {
                        for (int wk = 0; wk <= 200; ++wk) {
                            double wx, wy;
                            evalWaveSeg(wi, double(wk) / 200.0, wx, wy);
                            best = std::min(best, std::hypot(px - wx, py - wy));
                        }
                    }
                    worst = std::max(worst, best);
                }
            }
            return worst;
        };
        auto singleSeg = lottie::trimPath(wave, 10, 40, 0);
        check(singleSeg.size() == 1, "recorte dentro de un segmento curvo da un trozo");
        if (singleSeg.size() == 1)
            check(maxDistToWave(singleSeg[0]) < 1.5, "el recorte en un segmento curvo sigue fielmente el trazo");
        auto multiSeg = lottie::trimPath(wave, 15, 85, 0);
        check(multiSeg.size() == 1, "recorte entre segmentos curvos da un trozo");
        if (multiSeg.size() == 1)
            check(maxDistToWave(multiSeg[0]) < 1.5, "el recorte entre segmentos curvos sigue fielmente el trazo");
    }

    // El "tm" de Lottie se aplica al trazo, no al relleno.
    {
        const char* json = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":200,"h":200,"layers":[{
              "ty":4,"nm":"Recorte","ip":0,"op":60,
              "ks":{"o":{"k":100},"r":{"k":0},"p":{"k":[0,0,0]},"a":{"k":[0,0,0]},"s":{"k":[100,100,100]}},
              "shapes":[{"ty":"gr","it":[
                 {"ty":"tm","s":{"k":0},"e":{"k":50},"o":{"k":0}},
                 {"ty":"st","c":{"k":[1,1,1,1]},"o":{"k":100},"w":{"k":4}},
                 {"ty":"sh","ks":{"k":{"c":true,"v":[[0,0],[100,0],[100,100],[0,100]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}}
              ]}]
            }]})JSON";
        lottie::ImportOptions io;
        int strokes = 0, fills = 0;
        double strokeLen = 0;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws) {
                if (d.kind == lottie::ShapeDraw::Kind::Stroke) { ++strokes; strokeLen = std::max(strokeLen, double(lottie::pathLength(d.path))); }
                else ++fills;
            }
            return 10;
        };
        const lottie::ImportResult im = lottie::importLottie(std::string(json), io);
        check(im.layers == 1, "la capa con recorte de trazados se importa");
        check(strokes == 1, "el recorte produce un solo trazo");
        check(fills == 0, "sin relleno no hay relleno");
        check(strokeLen > 180 && strokeLen < 220, "el trazo recortado mide la mitad del cuadrado (" + std::to_string(strokeLen) + ")");
    }


    // ── Degradados ────────────────────────────────────────────────────
    {
        // Un rectángulo con relleno de degradado lineal: rojo -> azul.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":400,"h":400,
            "layers":[{"ty":4,"nm":"Degradado","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"gf","t":1,"o":{"k":100},
                "s":{"k":[0,0,0]},"e":{"k":[200,0,0]},
                "g":{"p":2,"k":{"a":0,"k":[0,1,0,0, 1,0,0,1]}}},
               {"ty":"rc","p":{"k":[100,100]},"s":{"k":[200,200]},"r":{"k":0}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        int grads = 0, plainFills = 0;
        lottie::Gradient seen;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws) {
                if (d.kind == lottie::ShapeDraw::Kind::GradientFill) { ++grads; seen = d.gradient; }
                else if (d.kind == lottie::ShapeDraw::Kind::Fill) ++plainFills;
            }
            return 11;
        };
        const lottie::ImportResult im = lottie::importLottie(std::string(doc), io);
        check(im.layers == 1, "la capa con degradado se importa");
        check(grads == 1, "el relleno con degradado se reconoce");
        check(plainFills == 0, "el degradado sustituye al color plano");
        check(seen.stops.size() == 2, "el degradado tiene sus dos paradas (" + std::to_string(seen.stops.size()) + ")");
        if (seen.stops.size() == 2) {
            check(seen.stops[0].color == 0xFF0000, "la primera parada es roja");
            check(seen.stops[1].color == 0x0000FF, "la segunda parada es azul");
            checkNear(seen.stops[0].pos, 0.0, 0.01, "la primera parada está en 0");
            checkNear(seen.stops[1].pos, 1.0, 0.01, "la segunda parada está en 1");
        }
        check(seen.kind == lottie::Gradient::Kind::Linear, "el degradado es lineal");
        checkNear(seen.x0, 0.0, 0.5, "el degradado empieza en x=0");
        checkNear(seen.x1, 200.0, 0.5, "el degradado termina en x=200");
    }


    {
        // El trazo también puede usar un degradado ("gs").
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":400,"h":400,
            "layers":[{"ty":4,"nm":"Trazo degradado","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"gs","t":2,"o":{"k":100},"w":{"k":8},
                "s":{"k":[100,100,0]},"e":{"k":[100,200,0]},
                "g":{"p":2,"k":{"a":0,"k":[0,0,1,0, 1,1,1,0]}}},
               {"ty":"sh","ks":{"k":{"c":true,
                 "v":[[0,0],[200,0],[200,200],[0,200]],
                 "i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        int gradStrokes = 0;
        bool radial = false;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws)
                if (d.kind == lottie::ShapeDraw::Kind::GradientStroke) {
                    ++gradStrokes;
                    radial = d.gradient.kind == lottie::Gradient::Kind::Radial;
                }
            return 12;
        };
        const lottie::ImportResult im = lottie::importLottie(std::string(doc), io);
        check(im.layers == 1, "la capa con trazo degradado se importa");
        check(gradStrokes == 1, "el trazo con degradado se reconoce");
        check(radial, "el degradado radial se reconoce");
    }


    // ── Fusión de caminos ("mm") ──────────────────────────────────────
    {
        // Dos cuadrados con una operación booleana.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":400,"h":400,
            "layers":[{"ty":4,"nm":"Fusion","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"mm","mm":1},
               {"ty":"fl","c":{"k":[0,0,1]},"o":{"k":100}},
               {"ty":"sh","ks":{"k":{"c":true,"v":[[0,0],[100,0],[100,100],[0,100]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}},
               {"ty":"sh","ks":{"k":{"c":true,"v":[[50,50],[150,50],[150,150],[50,150]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        int merges = 0;
        lottie::ShapeDraw::MergeOp op = lottie::ShapeDraw::MergeOp::Add;
        size_t operands = 0;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws)
                if (d.kind == lottie::ShapeDraw::Kind::Merge) {
                    ++merges;
                    op = d.mergeOp;
                    operands = d.operands.size();
                }
            return 13;
        };
        const lottie::ImportResult im = lottie::importLottie(std::string(doc), io);
        check(im.layers == 1, "la capa con fusión de caminos se importa");
        check(merges == 1, "la fusión se reconoce (" + std::to_string(merges) + ")");
        check(operands == 2, "la fusión tiene sus dos operandos");
        check(op == lottie::ShapeDraw::MergeOp::Add, "la operación es la unión");
    }
    {
        // Las cuatro operaciones.
        const char* ops[] = {"1", "2", "3", "4"};
        const lottie::ShapeDraw::MergeOp esperados[] = {
            lottie::ShapeDraw::MergeOp::Add, lottie::ShapeDraw::MergeOp::Subtract,
            lottie::ShapeDraw::MergeOp::Intersect, lottie::ShapeDraw::MergeOp::Exclude};
        for (int i = 0; i < 4; ++i) {
            const std::string doc = std::string(R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":400,"h":400,
            "layers":[{"ty":4,"nm":"Fusion","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"mm","mm":)JSON") + ops[i] + R"JSON(},
               {"ty":"fl","c":{"k":[0,0,1]},"o":{"k":100}},
               {"ty":"sh","ks":{"k":{"c":true,"v":[[0,0],[100,0],[100,100],[0,100]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}},
               {"ty":"sh","ks":{"k":{"c":true,"v":[[50,50],[150,50],[150,150],[50,150]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}}
             ]}]}]})JSON";
            lottie::ImportOptions io;
            lottie::ShapeDraw::MergeOp op = lottie::ShapeDraw::MergeOp::Add;
            bool found = false;
            io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
                for (const auto& d : set.draws)
                    if (d.kind == lottie::ShapeDraw::Kind::Merge) { op = d.mergeOp; found = true; }
                return 14;
            };
            lottie::importLottie(doc, io);
            check(found, "la operación " + std::string(ops[i]) + " se reconoce");
            check(op == esperados[i], "la operación " + std::string(ops[i]) + " es la correcta");
        }
    }


    {
        // La posición de la capa se hornea en el dibujo: también tiene que
        // aplicarse a los operandos de la fusión (si no, la forma sale en
        // la esquina de la composición).
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":400,"h":400,
            "layers":[{"ty":4,"nm":"Fusion","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[100,50]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"mm","mm":1},
               {"ty":"fl","c":{"k":[0,0,1]},"o":{"k":100}},
               {"ty":"sh","ks":{"k":{"c":true,"v":[[0,0],[100,0],[100,100],[0,100]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}},
               {"ty":"sh","ks":{"k":{"c":true,"v":[[50,50],[150,50],[150,150],[50,150]],"i":[[0,0],[0,0],[0,0],[0,0]],"o":[[0,0],[0,0],[0,0],[0,0]]}}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        float minX = 1e9f, minY = 1e9f;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws)
                for (const auto& op : d.operands)
                    for (const auto& v : op.vertices) { minX = std::min(minX, v.x); minY = std::min(minY, v.y); }
            return 15;
        };
        lottie::importLottie(std::string(doc), io);
        checkNear(minX, 100.0, 0.5, "la posición de la capa mueve los operandos de la fusión (x)");
        checkNear(minY, 50.0, 0.5, "la posición de la capa mueve los operandos de la fusión (y)");
    }


    // ── Exportar formas como vectores ────────────────────────────────
    {
        // Un clip de forma: si se resuelve su geometría, la capa sale como
        // vectores (tipo 4) y no como una imagen rasterizada.
        Timeline tl2;
        auto track = tl2.addVideoTrack(TrackType::Freeform);
        auto clip = std::make_unique<Clip>();
        clip->id = 7;
        clip->sourceType = SourceType::Video;   // las formas son clips de video
        clip->start = 0;
        clip->duration = 1'000'000;
        tl2.addClip(track, std::move(clip), false, false);

        lottie::ExportOptions o2;
        o2.width = 1920;
        o2.height = 1080;
        o2.fps = 30;
        bool asked = false;
        o2.shape = [&](const Clip&, std::vector<lottie::ShapeGroup>& groups) -> bool {
            asked = true;
            lottie::ShapePath path;
            path.vertices.push_back({0, 0, 0, 0, 0, 0, true});
            path.vertices.push_back({100, 0, 0, 0, 0, 0, true});
            path.vertices.push_back({100, 100, 0, 0, 0, 0, true});
            lottie::ShapeDraw d;
            d.kind = lottie::ShapeDraw::Kind::Fill;
            d.path = path;
            d.color = 0x34E5A0;
            lottie::ShapeGroup group;
            group.draws.push_back(std::move(d));
            groups.push_back(std::move(group));
            return true;
        };
        const lottie::ExportResult r2 = lottie::exportTimeline(tl2, o2);
        check(asked, "se pregunta por la geometría de la capa de formas");
        const json::Value doc2 = json::parse(r2.json);
        const json::Value* layers2 = doc2.find("layers");
        check(layers2 && layers2->arr.size() == 1, "la capa de formas se exporta");
        if (layers2 && !layers2->arr.empty()) {
            const json::Value& l = layers2->arr[0];
            check(l.find("ty") && l.find("ty")->asNum() == 4, "la capa de formas sale como vectores (tipo 4)");
            const json::Value* shapes = l.find("shapes");
            check(shapes && shapes->type == json::Value::Type::Arr, "la capa de formas lleva su árbol de formas");
            if (shapes && shapes->type == json::Value::Type::Arr && !shapes->arr.empty()) {
                const json::Value* it = shapes->arr[0].find("it");
                check(it && it->type == json::Value::Type::Arr, "el grupo tiene sus elementos");
                if (it && !it->arr.empty()) {
                    check(it->arr[0].find("ty") && it->arr[0].find("ty")->asStr() == "fl",
                          "el primer elemento es el relleno (el estilo va antes del trazado)");
                    bool hasPath = false;
                    for (const auto& e : it->arr)
                        if (e.find("ty") && e.find("ty")->asStr() == "sh") hasPath = true;
                    check(hasPath, "el grupo lleva el trazado");
                }
            }
        }
        // Sin el resolutor, la capa cae en el caso del vídeo: sale como
        // sólido y con el aviso de que no se puede expresar.
        lottie::ExportOptions o3 = o2;
        o3.shape = nullptr;
        const lottie::ExportResult r3 = lottie::exportTimeline(tl2, o3);
        bool warnsShape = false;
        for (const auto& w : r3.warnings)
            if (w.find("vídeo") != std::string::npos || w.find("video") != std::string::npos) warnsShape = true;
        check(warnsShape, "sin geometría, la capa de formas avisa de que no se puede expresar");
    }

    // ── La FUSIÓN de caminos ("mm") en la ida y vuelta ──────────────────
    {
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Freeform);
        auto clip = std::make_unique<Clip>();
        clip->id = 9;
        clip->sourceType = SourceType::Video;   // las formas son clips de video
        clip->start = 0;
        clip->duration = 1'000'000;
        tl.addClip(track, std::move(clip), false, false);

        lottie::ExportOptions opt;
        opt.width = 400;
        opt.height = 400;
        opt.fps = 30.0;
        opt.shape = [&](const Clip&, std::vector<lottie::ShapeGroup>& groups) -> bool {
            lottie::ShapePath p1, p2;
            p1.vertices.push_back({0, 0, 0, 0, 0, 0, true});
            p1.vertices.push_back({100, 0, 0, 0, 0, 0, true});
            p1.vertices.push_back({100, 100, 0, 0, 0, 0, true});
            p2.vertices.push_back({50, 50, 0, 0, 0, 0, true});
            p2.vertices.push_back({150, 50, 0, 0, 0, 0, true});
            p2.vertices.push_back({150, 150, 0, 0, 0, 0, true});
            lottie::ShapeDraw m;
            m.kind = lottie::ShapeDraw::Kind::Merge;
            m.mergeOp = lottie::ShapeDraw::MergeOp::Subtract;
            m.operands = {p1, p2};
            m.hasFill = true;
            m.fillColor = 0x34E5A0;
            m.fillOpacity = 1.f;
            lottie::ShapeGroup group;
            group.draws.push_back(std::move(m));
            groups.push_back(std::move(group));
            return true;
        };
        const lottie::ExportResult r = lottie::exportTimeline(tl, opt);
        check(!r.json.empty(), "la capa con fusión se exporta");
        const json::Value doc = json::parse(r.json);
        const json::Value* layers = doc.find("layers");
        check(layers && layers->arr.size() == 1, "la capa está en el archivo");
        if (layers && !layers->arr.empty()) {
            const json::Value* shapes = layers->arr[0].find("shapes");
            check(shapes && shapes->type == json::Value::Type::Arr, "la capa lleva su árbol de formas");
            if (shapes && shapes->type == json::Value::Type::Arr) {
                const lottie::ShapeSet set = lottie::parseShapes(*shapes);
                int merges = 0;
                lottie::ShapeDraw::MergeOp op = lottie::ShapeDraw::MergeOp::Add;
                size_t operands = 0;
                for (const lottie::ShapeDraw& d : set.draws)
                    if (d.kind == lottie::ShapeDraw::Kind::Merge) {
                        ++merges; op = d.mergeOp; operands = d.operands.size();
                    }
                check(merges == 1, "la fusión sale como mm (y la lee quien importa ✓)");
                check(op == lottie::ShapeDraw::MergeOp::Subtract, "con su operación (la resta ✓)");
                check(operands == 2, "y sus dos operandos ✓");
            }
        }
    }

    // ── El degradado con ALFA (la cola de opacidad ✓) ──────────────────
    {
        // Un archivo con la cola de opacidad detrás de las paradas de color.
        const char* doc = R"JSON({
            "v":"5.7.4","fr":30,"ip":0,"op":60,"w":400,"h":400,
            "layers":[{"ty":4,"nm":"Degradado con alfa","ip":0,"op":60,
             "ks":{"a":{"k":[0,0]},"p":{"k":[0,0]},"s":{"k":[100,100]},"r":{"k":0},"o":{"k":100}},
             "shapes":[{"ty":"gr","it":[
               {"ty":"gf","t":1,"o":{"k":100},
                "s":{"k":[0,0,0]},"e":{"k":[200,0,0]},
                "g":{"p":2,"k":{"a":0,"k":[0,1,0,0, 1,0,0,1, 0,1, 1,0.25]}}},
               {"ty":"rc","p":{"k":[100,100]},"s":{"k":[200,200]},"r":{"k":0}}
             ]}]}]})JSON";
        lottie::ImportOptions io;
        lottie::Gradient vista;
        io.makeShape = [&](const lottie::ShapeSet& set, uint32_t, uint32_t) -> uint32_t {
            for (const auto& d : set.draws)
                if (d.kind == lottie::ShapeDraw::Kind::GradientFill) vista = d.gradient;
            return 21;
        };
        const lottie::ImportResult im = lottie::importLottie(std::string(doc), io);
        check(im.layers == 1, "la capa con degradado y alfa se importa");
        check(vista.stops.size() == 2, "el degradado tiene sus dos paradas");
        if (vista.stops.size() == 2) {
            checkNear(vista.stops[0].alpha, 1.0, 0.02, "la primera parada va opaca");
            checkNear(vista.stops[1].alpha, 0.25, 0.02, "la segunda se apaga (la cola de opacidad ✓)");
        }

        // Y de vuelta: el alfa sobrevive al archivo ✓.
        Timeline tl;
        const TrackId track = tl.addVideoTrack(TrackType::Freeform);
        auto clip = std::make_unique<Clip>();
        clip->id = 11;
        clip->sourceType = SourceType::Video;
        clip->start = 0;
        clip->duration = 1'000'000;
        tl.addClip(track, std::move(clip), false, false);
        lottie::ExportOptions opt;
        opt.width = 400;
        opt.height = 400;
        opt.fps = 30.0;
        opt.shape = [&](const Clip&, std::vector<lottie::ShapeGroup>& groups) -> bool {
            lottie::ShapeDraw d;
            d.kind = lottie::ShapeDraw::Kind::GradientFill;
            lottie::ShapePath trazado;
            trazado.vertices.push_back({0, 0, 0, 0, 0, 0, true});
            trazado.vertices.push_back({200, 0, 0, 0, 0, 0, true});
            trazado.vertices.push_back({200, 200, 0, 0, 0, 0, true});
            d.path = trazado;
            d.gradient.kind = lottie::Gradient::Kind::Linear;
            d.gradient.x0 = 0; d.gradient.y0 = 0;
            d.gradient.x1 = 200; d.gradient.y1 = 0;
            lottie::GradientStop s1; s1.pos = 0.f; s1.color = 0xFF0000; s1.alpha = 1.f;
            lottie::GradientStop s2; s2.pos = 1.f; s2.color = 0x0000FF; s2.alpha = 0.25f;
            d.gradient.stops = {s1, s2};
            lottie::ShapeGroup group;
            group.draws.push_back(std::move(d));
            groups.push_back(std::move(group));
            return true;
        };
        const lottie::ExportResult r = lottie::exportTimeline(tl, opt);
        check(!r.json.empty(), "el degradado con alfa se exporta");
        const json::Value doc2 = json::parse(r.json);
        const json::Value* layers2 = doc2.find("layers");
        if (layers2 && !layers2->arr.empty()) {
            const json::Value* shapes = layers2->arr[0].find("shapes");
            if (shapes && shapes->type == json::Value::Type::Arr) {
                const lottie::ShapeSet set = lottie::parseShapes(*shapes);
                lottie::Gradient vuelta;
                for (const auto& d : set.draws)
                    if (d.kind == lottie::ShapeDraw::Kind::GradientFill) vuelta = d.gradient;
                check(vuelta.stops.size() == 2, "el degradado vuelve con sus dos paradas");
                if (vuelta.stops.size() == 2) {
                    checkNear(vuelta.stops[0].alpha, 1.0, 0.02, "la primera parada vuelve opaca");
                    checkNear(vuelta.stops[1].alpha, 0.25, 0.02, "la segunda vuelve con su alfa ✓");
                }
            }
        }
    }

    // ── Archivos de terceros: nada de lo que traigan puede tumbar la app ──
    {
        const std::string doc = R"JSON({"v":"5.7.0","fr":30,"ip":30,"op":90,"w":1e300,"h":360,"layers":[
          {"ty":1,"ip":0,"op":60,"st":0,"sw":10,"sh":10,"sc":"#ff0000",
           "ks":{"o":{"a":1,"k":[{"t":0,"s":[0]},{"t":60,"s":[100]}]}}},
          {"ty":1,"ip":0,"op":20,"st":0,"sw":10,"sh":10,"sc":"#00ff00","ks":{}},
          {"ty":1e300,"ip":30,"op":60,"ks":{}}]})JSON";
        lottie::ImportOptions opt;
        opt.makeSolid = [](int, int, int, uint32_t, uint32_t) -> uint32_t { return 7; };
        lottie::ImportResult r;
        bool threw = false;
        try { r = lottie::importLottie(doc, opt); } catch (const std::exception&) { threw = true; }
        check(!threw, "una capa que empieza antes que la composición no lanza");
        check(r.width == 16384, "un ancho absurdo queda acotado");
        const Clip* c = nullptr;
        if (r.timeline)
            for (const auto& t : r.timeline->videoTracks())
                for (const auto& k : t->clips_) c = k.get();
        check(c != nullptr && r.layers == 1, "entra la capa visible y se omite la que nunca se ve");
        if (c) {
            check(c->start == 0 && c->duration == 1'000'000, "se recorta en el cero");
            // La clave del fotograma 30 cae en el cero: opacidad a la mitad.
            checkNear(c->opacity.evaluate(0), 0.5, 0.02, "las claves conservan su instante");
        }
    }

    if (g_fail) {
        std::cerr << "dcore_lottie_tests: " << g_fail << " fallos de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "dcore_lottie_tests: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
