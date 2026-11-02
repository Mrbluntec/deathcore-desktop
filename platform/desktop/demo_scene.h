// ESCRITORIO: escena de demostración compartida por tools/render_still y
// app/preview. Un fondo (carta de ajuste) con efectos opcionales y una capa
// superpuesta animada con keyframes. Sirve para comprobar composición,
// transformaciones, transparencia y efectos sin depender aún de video.
#pragma once
#include "desktop_renderer.h"
#include "../../core/graphics/path.h"
#include "../../core/graphics/shape.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace dcore::desktop {

struct DemoOptions {
    std::vector<std::string> effects;                    // nombres del catálogo, en orden
    std::vector<std::pair<std::string, float>> params;   // nombre=valor para los efectos que lo tengan
    bool overlay = true;
    std::string videoPath;                               // si no está vacío, el fondo es este video
    bool hardwareDecode = true;
    bool gpuColor = true;                                // false: convertir el color en CPU
    // La velocidad del clip de fondo (1 = normal). Sirve para poner a
    // prueba los efectos de tiempo: con una velocidad que no sea múltiplo
    // de la cadencia, el instante pedido cae ENTRE dos fotogramas de la
    // fuente, y ahí es donde el Timewarp tiene algo que hacer.
    double clipSpeed = 1.0;
    bool scene3D = false;                                // escena 3D con perspectiva, cámara, ordenación Z y luz 3D
    bool sceneDof = false;                               // la escena 3D con profundidad de campo (iris hexagonal)
    bool sceneCross = false;                             // dos planos 3D que SE CRUZAN (el z-buffer los recorta)
    bool sceneShapes = false;                            // un grupo de formas con degradados y recortes
    // La MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects): la capa 3D de
    // delante se mezcla con "Multiplicar", así que su patrón se ve como lo ve
    // la cámara y no con la deformación de la perspectiva ✓.
    bool scene3DBlend = false;
    // Las MÁSCARAS 3D: la capa 3D de delante lleva una máscara con PLANO
    // PROPIO (girada y separada de la capa ✓), que se proyecta con ese plano ✓.
    bool scene3DMask = false;
    // Fase B1: la MISMA escena 3D, pero con la cámara como CAPA DE CÁMARA
    // (pista TrackType::Camera + Clip::cam) y no como propiedad de la línea
    // de tiempo: las claves y los valores son LOS MISMOS, así que el hash
    // de los píxeles tiene que salir idéntico al de scene_3d. Es la prueba
    // de que la resolución de cámara no movió las matemáticas.
    bool sceneCam = false;
};

// El grupo de formas de la escena: la principal con un degradado lineal y
// dos partes encima (una con degradado radial y otra con su trazo recortado
// ✓). Todo con los DATOS DEL NÚCLEO (dcore::ShapeDraw ✓): ni la app ni Qt
// — el motor dibuja ✓.
inline std::vector<dcore::ShapeDraw> demoShapeGroup(float w, float h) {
    using namespace dcore;
    std::vector<ShapeDraw> out;
    const float unit = std::min(w, h);
    const float cx = w * 0.5f, cy = h * 0.5f;

    // La principal: un rectángulo con degradado lineal (rojo -> azul ✓).
    ShapeDraw base;
    base.fill = rectanglePath(cx, cy, unit * 0.5f, unit * 0.3f, unit * 0.02f);
    base.fillColor[0] = 1.f; base.fillColor[1] = 0.2f; base.fillColor[2] = 0.2f; base.fillColor[3] = 1.f;
    base.fillGrad.kind = Gradient::Kind::Linear;
    base.fillGrad.x0 = cx - unit * 0.25f; base.fillGrad.y0 = cy;
    base.fillGrad.x1 = cx + unit * 0.25f; base.fillGrad.y1 = cy;
    base.fillGrad.stops.push_back({0.f, {1.f, 0.1f, 0.1f, 1.f}});
    base.fillGrad.stops.push_back({1.f, {0.1f, 0.3f, 1.f, 1.f}});
    out.push_back(std::move(base));

    // Una parte: un círculo con degradado radial que se apaga (alfa 0.2 ✓).
    ShapeDraw part;
    part.fill = ellipsePath(cx - unit * 0.12f, cy, unit * 0.18f, unit * 0.18f);
    part.fillColor[3] = 1.f;
    part.fillGrad.kind = Gradient::Kind::Radial;
    part.fillGrad.x0 = cx - unit * 0.12f; part.fillGrad.y0 = cy;
    part.fillGrad.x1 = cx - unit * 0.12f + unit * 0.18f; part.fillGrad.y1 = cy;
    part.fillGrad.stops.push_back({0.f, {1.f, 1.f, 0.2f, 1.f}});
    part.fillGrad.stops.push_back({1.f, {0.2f, 1.f, 0.4f, 0.2f}});
    out.push_back(std::move(part));

    // Otra parte: un círculo solo con su trazo, RECORTADO (el "tm" del grupo ✓).
    ShapeDraw arc;
    const Path circle = ellipsePath(cx + unit * 0.17f, cy, unit * 0.12f, unit * 0.12f);
    const std::vector<Path> pieces = trimPath(circle, 0.0, 60.0, 0.0);
    if (!pieces.empty()) arc.strokes.push_back(pieces.front());
    arc.strokeColor[0] = 1.f; arc.strokeColor[1] = 1.f; arc.strokeColor[2] = 1.f; arc.strokeColor[3] = 1.f;
    arc.strokeWidth = unit * 0.018f;
    out.push_back(std::move(arc));

    return out;
}

inline constexpr TimeUs kDemoDuration = 8'000'000; // duración sin video: 8 s, en bucle

// Devuelve "" si todo fue bien, o el motivo del fallo.
// *durationOut: duración de la escena (la del video, o kDemoDuration).
// El rectángulo de la máscara 3D de la escena de prueba (en el espacio del
// lienzo ✓): un cuarto de la pantalla, abajo a la izquierda ✓.
inline std::vector<PathVertex> demoMaskRect(uint32_t w, uint32_t h) {
    const float x0 = float(w) * 0.06f, y0 = float(h) * 0.35f;
    const float x1 = float(w) * 0.24f, y1 = float(h) * 0.97f;
    return {PathVertex{x0, y0, 0.f, 0.f, 0.f, 0.f, true},
            PathVertex{x1, y0, 0.f, 0.f, 0.f, 0.f, true},
            PathVertex{x1, y1, 0.f, 0.f, 0.f, 0.f, true},
            PathVertex{x0, y1, 0.f, 0.f, 0.f, 0.f, true}};
}

inline std::string buildDemoScene(DesktopRenderer& r, VulkanContext& ctx, Timeline& tl,
                                  const DemoOptions& opt, TimeUs* durationOut = nullptr) {
    const uint32_t w = r.width(), h = r.height();
    TimeUs dur = kDemoDuration;
    const TrackId main = tl.addVideoTrack(TrackType::Main);
    auto bg = std::make_unique<Clip>();
    if (!opt.videoPath.empty()) {
        std::string why;
        const SourceId vid = r.addVideo(opt.videoPath, &why, opt.hardwareDecode, opt.gpuColor);
        if (!vid) return why;
        const VideoInfo* vi = r.videoInfo(vid);
        if (!vi || vi->durationUs <= 0) return "el video no declara su duración";
        dur = vi->durationUs;
        bg->sourceType = SourceType::Video; bg->sourceId = vid;
    } else {
        const auto card = makeTestCard(w, h);
        const SourceId cardId = r.addImage(card.data(), w, h);
        if (!cardId) return "no se pudo subir la carta de ajuste a la GPU";
        bg->sourceType = SourceType::Image; bg->sourceId = cardId;
    }
    if (durationOut) *durationOut = dur;
    const TimeUs fade = std::min<TimeUs>(600'000, dur / 4);
    bg->start = 0; bg->duration = dur;
    if (opt.clipSpeed > 0.0 && opt.clipSpeed != 1.0) bg->timeMap.setConstant(opt.clipSpeed);
    for (auto& name : opt.effects) {
        auto fx = EffectRegistry::create(name, ctx);
        if (!fx) return "efecto desconocido: " + name;
        if (!fx->isValid()) return "el efecto no pudo crear su programa en la GPU: " + name;
        for (auto& kv : opt.params) {
            auto it = fx->params().find(kv.first);
            if (it != fx->params().end()) it->second->setKey(0, kv.second);
        }
        bg->fxChain.push_back(std::move(fx));
    }
    if (!tl.addClip(main, std::move(bg))) return "no se pudo insertar el clip de fondo";

    if (opt.sceneShapes) {
        // Una capa de FORMAS: el motor las dibuja con el rasterizador de
        // caminos (el mismo de las máscaras ✓) y aquí salen sus degradados y
        // sus recortes ✓.
        const SourceId src = r.allocateId();
        r.setShapeGenerator(src, [](TimeUs local, uint32_t w, uint32_t h, std::vector<ShapeDraw>& out) {
            out = demoShapeGroup(float(w), float(h));
            return true;
        });
        const TrackId layer = tl.addSecondaryTrack();
        auto shape = std::make_unique<Clip>();
        shape->sourceType = SourceType::Video;
        shape->sourceId = src;
        shape->start = 0;
        shape->duration = dur;
        if (!tl.addClip(layer, std::move(shape))) return "no se pudo insertar la capa de formas";
    }

    if (opt.overlay) {
        const uint32_t bw = 640, bh = 360;
        const auto badge = makeOverlayBadge(bw, bh);
        const SourceId badgeId = r.addImage(badge.data(), bw, bh);
        if (!badgeId) return "no se pudo subir la capa superpuesta a la GPU";
        const TrackId layer = tl.addSecondaryTrack();
        auto ov = std::make_unique<Clip>();
        ov->sourceType = SourceType::Image; ov->sourceId = badgeId;
        ov->start = 0; ov->duration = dur;
        ov->sx.setKey(0, 0.30f); ov->sy.setKey(0, 0.30f);
        // recorre la pantalla de izquierda a derecha y vuelve, girando levemente
        ov->px.setKey(0, -0.60f, Interp::EaseInOut);
        ov->px.setKey(dur / 2, 0.60f, Interp::EaseInOut);
        ov->px.setKey(dur, -0.60f);
        ov->py.setKey(0, 0.55f);
        ov->rot.setKey(0, -0.12f, Interp::EaseInOut);
        ov->rot.setKey(dur / 2, 0.12f, Interp::EaseInOut);
        ov->rot.setKey(dur, -0.12f);
        ov->opacity.setKey(0, 0.0f);
        ov->opacity.setKey(fade, 1.0f);
        ov->opacity.setKey(dur - fade, 1.0f);
        ov->opacity.setKey(dur, 0.0f);
        if (opt.scene3D) {
            ov->layer3d.is3D = true;
            ov->layer3d.acceptLights = true;
            ov->layer3d.posZ.setKey(0, -180.0f);
            if (opt.scene3DBlend) {
                // "Multiplicar": con la capa girada, la mezcla se ve en el
                // espacio de la cámara (After Effects ✓) — el patrón no
                // aparece deformado por la perspectiva ✓.
                ov->blend = BlendMode::Multiply;
                ov->opacity.setKey(0, 1.0f);
            }
            if (opt.scene3DMask) {
                // Una MÁSCARA con PLANO PROPIO ✓: un rectángulo (en el espacio
                // del lienzo ✓) que va girado y separado de la capa ✓. Al
                // recortarse DESPUÉS de la proyección (After Effects ✓), el
                // recorte se ve con la perspectiva del plano de la máscara ✓.
                Mask m;
                for (const PathVertex& v : demoMaskRect(w, h)) m.path.vertices.push_back(v);
                // El plano propio: girado en Y y separado de la capa ✓.
                m.rotY.setKey(0, 38.f);
                m.rotX.setKey(0, 12.f);
                m.posZ.setKey(0, 140.f);
                ov->masks.push_back(std::move(m));
            }
            ov->layer3d.rotX.setKey(0, 18.0f);
            ov->layer3d.rotY.setKey(0, -28.0f, Interp::EaseInOut);
            ov->layer3d.rotY.setKey(dur / 2, 28.0f, Interp::EaseInOut);
            ov->layer3d.rotY.setKey(dur, -28.0f);
            if (opt.sceneCross) {
                // La capa de delante del cruce (ver la de atrás más abajo).
                ov->px.setKey(0, 0.f); ov->py.setKey(0, 0.f);
                ov->px.setKey(dur / 2, 0.f, Interp::EaseInOut);
                ov->px.setKey(dur, 0.f);
                ov->sx.setKey(0, 0.78f); ov->sy.setKey(0, 0.78f);
                ov->rot.setKey(0, 0.f);
                ov->rot.setKey(dur / 2, 0.f, Interp::EaseInOut);
                ov->rot.setKey(dur, 0.f);
                ov->layer3d.posZ.setKey(0, -150.0f);
                ov->layer3d.rotX.setKey(0, 14.0f);
                ov->layer3d.rotY.setKey(0, 40.0f);
            }
        }
        Clip* ovAdded = tl.addClip(layer, std::move(ov));
        if (!ovAdded) return "no se pudo insertar la capa superpuesta";
        if (opt.scene3DMask) {
            // La máscara con plano PROPIO, publicada al renderizador ✓ (la
            // app publica las suyas ✓; aquí, en la escena de prueba ✓).
            GpuMask gm;
            for (const PathVertex& v : demoMaskRect(w, h)) gm.path.vertices.push_back(v);
            gm.compW = int(w);
            gm.compH = int(h);
            gm.posZ = 140.f;
            gm.rotXDeg = 12.f;
            gm.rotYDeg = 38.f;
            gm.hasOwnPlane = true;
            r.setClipMaskPaths(ovAdded->id, {gm});
        }
        if (opt.scene3D) {
            const TrackId backLayer = tl.addSecondaryTrack();
            auto ovBack = std::make_unique<Clip>();
            ovBack->sourceType = SourceType::Image; ovBack->sourceId = badgeId;
            ovBack->start = 0; ovBack->duration = dur;
            ovBack->sx.setKey(0, 0.42f); ovBack->sy.setKey(0, 0.42f);
            ovBack->px.setKey(0, 0.10f); ovBack->py.setKey(0, 0.48f);
            ovBack->opacity.setKey(0, 0.85f);
            ovBack->layer3d.is3D = true;
            ovBack->layer3d.acceptLights = true;
            ovBack->layer3d.posZ.setKey(0, 260.0f); // más lejos que ov (-180) aunque su pista está encima: la ordenación Z la dibuja detrás
            ovBack->layer3d.rotY.setKey(0, 22.0f);
            if (opt.sceneCross) {
                // DOS PLANOS QUE SE CRUZAN: los dos centrados y girados en
                // sentidos contrarios, uno delante y otro detrás. En la zona
                // de intersección gana el que está más cerca en CADA
                // píxel — eso solo lo resuelve el z-buffer (con el orden de
                // pintor, el de la pila taparía al otro entero).
                ovBack->px.setKey(0, 0.f); ovBack->py.setKey(0, 0.f);
                ovBack->sx.setKey(0, 0.78f); ovBack->sy.setKey(0, 0.78f);
                ovBack->opacity.setKey(0, 1.0f);
                ovBack->layer3d.posZ.setKey(0, 150.0f);
                ovBack->layer3d.rotX.setKey(0, -14.0f);
                ovBack->layer3d.rotY.setKey(0, -40.0f);
            }
            if (!tl.addClip(backLayer, std::move(ovBack))) return "no se pudo insertar la segunda capa 3D";
            tl.light.enabled = true;
            tl.light.posX.setKey(0, -420.0f);
            tl.light.posY.setKey(0, 320.0f);
            tl.light.posZ.setKey(0, -900.0f);
            tl.light.intensity.setKey(0, 1.15f);
            tl.light.ambient.setKey(0, 0.35f);
            tl.light.specular.setKey(0, 0.30f);
            // La LUZ sigue siendo de la composición ✓. La CÁMARA, en cambio,
            // vive en dos formatos (fase B1): como propiedad de la línea de
            // tiempo (los proyectos anteriores ✓) y como CAPA DE CÁMARA. Con
            // sceneCam la cámara va como capa y con LOS MISMOS valores, así
            // que el fotograma tiene que salir idéntico (golden ✓).
            Clip* camLayer = nullptr;
            if (opt.sceneCam) {
                tl.addCameraTrack();
                auto layer = std::make_unique<Clip>();
                layer->sourceId = 0;                 // sin fuente: no se dibuja
                layer->sourceType = SourceType::Video;
                layer->start = 0;
                layer->duration = dur;
                layer->cam = std::make_unique<Camera3DData>();
                camLayer = layer.get();
                if (!tl.addClip(tl.videoTracks().size() - 1, std::move(layer)))
                    return "no se pudo insertar la capa de cámara";
                Camera3DData& cam = *camLayer->cam;
                cam.enabled = true;
                cam.posX.setKey(0, -160.0f);
                cam.posX.setKey(dur, 160.0f);
                cam.posY.setKey(0, 80.0f);
                cam.posZ.setKey(0, -1100.0f);
                cam.fov.setKey(0, 52.0f);
            } else {
                tl.camera.enabled = true;
                tl.camera.posX.setKey(0, -160.0f);
                tl.camera.posX.setKey(dur, 160.0f);
                tl.camera.posY.setKey(0, 80.0f);
                tl.camera.posZ.setKey(0, -1100.0f);
                tl.camera.fov.setKey(0, 52.0f);
            }
            if (opt.sceneDof) {
                // Foco en la capa de delante (≈ 920 px de la cámara): la de
                // detrás (≈ 1360 px) y el fondo se desenfocan, con bokeh
                // hexagonal. La capa de delante está inclinada: su borde
                // lejano se desenfoca un poco (desenfoque progresivo).
                Camera3DData& cam = camLayer ? *camLayer->cam : tl.camera;
                cam.dofEnabled = true;
                cam.irisSides = 6;
                cam.dofFocus.setKey(0, 920.0f);
                cam.dofAperture.setKey(0, 60.0f);
                cam.dofBlur.setKey(0, 100.0f);
                cam.irisRotation.setKey(0, 15.0f);
            }
        }
    }
    return "";
}

} // namespace dcore::desktop
