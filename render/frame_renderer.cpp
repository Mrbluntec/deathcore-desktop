#include "frame_renderer.h"
#include "effects/mask_refine.h"
#include "effects/dof_bokeh.h"
// La homografía (la transformación proyectiva de un plano): la usan las
// máscaras 3D, para proyectar su camino con su plano propio ✓.
#include "../core/tracking/planar_tracker.h"
#include <android/log.h>
#include <atomic>
#include <algorithm>
#include <bit>
#include <future>

namespace dcore {

// El camino de una máscara 3D, proyectado con su PLANO PROPIO.
//
// La máscara se 作者 en el espacio del LIENZO ✓ (como todas ✓), así que para
// darle un plano propio hay que:
//   1. deshacer la proyección de la CAPA (la cámara) → el espacio local ✓;
//   2. aplicar la transformación local de la máscara (su Z y sus giros ✓) →
//      su plano ✓;
//   3. volver a proyectar (la capa y la cámara ✓) → el lienzo ✓.
//
// Los vértices se proyectan uno a uno ✓: un polígono con lados rectos se
// proyecta en otro polígono con lados rectos ✓ (exacto ✓), y las curvas se
// aproximan por sus vértices ✓.
static Path projectMaskPath3D(const Path& path, const GpuMask& mp, const Homography& layerHomography,
                              const Mat4& layerModel, const Camera3DData& cam, TimeUs t, float halfW,
                              float halfH) {
    Path out = path;

    // La inversa de la homografía de la capa: el lienzo → el espacio local ✓.
    Homography inv;
    if (!layerHomography.invert(inv)) return out;

    // El modelo de la máscara: el de la capa con su transformación local ✓.
    Mask fake;
    fake.posZ.setKey(t, mp.posZ);
    fake.rotX.setKey(t, mp.rotXDeg);
    fake.rotY.setKey(t, mp.rotYDeg);
    const Mat4 maskModel = mat4Mul(layerModel, maskModelMatrix3D(fake, t));

    // Y su homografía (la misma proyección que usa la capa ✓). La del
    // compositor va en COLUMNAS (GLSL ✓) y la de Homography en FILAS ✓: se
    // transpone ✓.
    Mat3 maskHomography;
    projectModelMatrix3D(maskModel, halfW, halfH, cam, t, maskHomography.m);
    Homography maskH;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) maskH.h[r * 3 + c] = maskHomography.m[c * 3 + r];

    const float invW = 1.f / float(std::max(1, mp.compW));
    const float invH = 1.f / float(std::max(1, mp.compH));
    for (PathVertex& v : out.vertices) {
        // El lienzo → NDC → el espacio local (deshaciendo la proyección ✓).
        const float nx = float(v.x) * invW * 2.f - 1.f;
        const float ny = float(v.y) * invH * 2.f - 1.f;
        double fx, fy;
        if (!inv.apply(nx, ny, fx, fy)) continue;
        // El espacio local → el lienzo, con la proyección de la máscara ✓.
        double tx, ty;
        if (!maskH.apply(fx, fy, tx, ty)) continue;
        // El NDC del compositor crece HACIA ABAJO (como el lienzo ✓), así que
        // no hay que dar la vuelta a la Y ✓.
        const float px = (tx + 1.f) * 0.5f * float(mp.compW);
        const float py = (ty + 1.f) * 0.5f * float(mp.compH);
        const float ddx = px - v.x;
        const float ddy = py - v.y;
        v.x = px;
        v.y = py;
        v.inX += ddx; v.inY += ddy;
        v.outX += ddx; v.outY += ddy;
    }
    return out;
}

namespace {
// Un aviso que se repetiría en cada fotograma se da una sola vez.
void warnOnce(const char* msg) {
    static std::atomic<bool> said{false};
    if (!said.exchange(true)) __android_log_print(ANDROID_LOG_WARN, "DeathCore", "%s", msg);
}
} // namespace

// El camino del LIENZO (origen arriba a la izquierda, Y hacia abajo) al
// espacio del renderizador (origen en el CENTRO, Y hacia arriba) ✓: es el
// mismo cambio que hacen las máscaras ✓.
static Path toRenderSpace(const Path& p, uint32_t w, uint32_t h) {
    Path out = p;
    for (PathVertex& v : out.vertices) {
        v.x = float(v.x - w * 0.5);
        v.y = float(h * 0.5 - v.y);
        v.inY = float(-v.inY);
        v.outY = float(-v.outY);
    }
    return out;
}

// La clave de la malla de una forma: el clip, el bit que separa las formas
// de las máscaras (0x8000 ✓) y el índice de la parte del grupo ✓.
static inline uint64_t shapeKey(ClipId clip, size_t index) {
    return (uint64_t(clip) << 16) | 0x8000ull | uint64_t(index & 0x7fff);
}

// La firma de una forma: si cambia, hay que volver a subir su malla ✓ (la
// geometría, los colores, el grosor del trazo y los degradados ✓ — el
// degradado no va BAKED en la malla, pero la firma decide si la malla que
// hay subida sirve para este draw ✓).
static uint64_t shapeSignature(const ShapeDraw& d) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    auto mixPath = [&](const Path& p) {
        mix(p.vertices.size());
        for (const PathVertex& v : p.vertices) {
            mix(std::bit_cast<uint32_t>(v.x)); mix(std::bit_cast<uint32_t>(v.y));
            mix(std::bit_cast<uint32_t>(v.inX)); mix(std::bit_cast<uint32_t>(v.inY));
            mix(std::bit_cast<uint32_t>(v.outX)); mix(std::bit_cast<uint32_t>(v.outY));
            mix(v.closed ? 1 : 0);
        }
    };
    auto mixGrad = [&](const Gradient& g) {
        mix(int(g.kind));
        mix(std::bit_cast<uint32_t>(g.x0)); mix(std::bit_cast<uint32_t>(g.y0));
        mix(std::bit_cast<uint32_t>(g.x1)); mix(std::bit_cast<uint32_t>(g.y1));
        mix(g.stops.size());
        for (const GradientStop& st : g.stops)
            for (int k = 0; k < 4; ++k)
                mix(std::bit_cast<uint32_t>(k == 0 ? st.pos : st.color[k - 1]));
    };
    mixPath(d.fill);
    mix(d.strokes.size());
    for (const Path& p : d.strokes) mixPath(p);
    for (int i = 0; i < 4; ++i) {
        mix(std::bit_cast<uint32_t>(d.fillColor[i]));
        mix(std::bit_cast<uint32_t>(d.strokeColor[i]));
    }
    mix(std::bit_cast<uint32_t>(d.strokeWidth));
    mix(int(d.strokeStyle.cap));
    mix(int(d.strokeStyle.join));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.miterLimit));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.dashLength));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.dashGap));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.dashOffset));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.taperStartLength));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.taperEndLength));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.taperStartWidth));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.taperEndWidth));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.waveAmount));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.waveLength));
    mix(std::bit_cast<uint32_t>(d.strokeStyle.wavePhase));
    mixGrad(d.fillGrad);
    mixGrad(d.strokeGrad);
    mix(int(d.mergeOp));
    return h;
}

// Vecino directo pegado (o con micro-gap < 100ms) DESPUÉS de c en el mismo track, o nullptr.
static Clip* nextTouchingClip(Track& track, Clip* c) {
    for (size_t i = 0; i < track.clips_.size(); ++i) {
        if (track.clips_[i].get() != c) continue;
        if (i + 1 >= track.clips_.size()) return nullptr;
        Clip* n = track.clips_[i + 1].get();
        return (n && n->start <= c->end() + 100'000 && n->start >= c->start) ? n : nullptr;
    }
    return nullptr;
}

// Clip anterior pegado (para la segunda mitad de una transición centrada).
static Clip* prevTouchingClip(Track& track, Clip* c) {
    for (size_t i = 1; i < track.clips_.size(); ++i)
        if (track.clips_[i].get() == c) {
            Clip* p = track.clips_[i - 1].get();
            return (p && p->end() == c->start) ? p : nullptr;
        }
    return nullptr;
}

// La imagen que trae el decoder (AHB) se importa con initialLayout
// UNDEFINED: sin la barrera a SHADER_READ_ONLY el sampleo es UB (negro).
static void barrierImported(VkCommandBuffer cmd, VkImage image) {
    VkImageMemoryBarrier2 b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{};
    dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
}

bool FrameRenderer::init(VulkanContext& ctx, uint32_t w, uint32_t h,
                         const uint32_t* compVs, size_t compVsSize,
                         const uint32_t* compFs, size_t compFsSize,
                         const uint32_t* pathVs, size_t pathVsSize,
                         const uint32_t* pathFs, size_t pathFsSize,
                         const uint32_t* camFs, size_t camFsSize,
                         const uint32_t* meshVs, size_t meshVsSize,
                         const uint32_t* meshFs, size_t meshFsSize,
                         const uint32_t* meshShadowVs, size_t meshShadowVsSize,
                         const uint32_t* meshShadowFs, size_t meshShadowFsSize) {
    ctx_ = &ctx; w_ = w; h_ = h;
    // El contexto sabe el formato del lienzo: los pipelines de los efectos
    // se compilan para él (el compositor y los efectos usan el mismo).
    ctx.workspaceFormat = workspaceFormat();
    // 5 workers persistentes = tope de capas concurrentes soportado por los
    // 5 sets de scratch (pingA_.._pingA5_, ver FASE 2 en render()).
    decodePool_.start(5);
    // ESCRITORIO (corrección; también aplica a Android): TRANSFER_DST hace falta
    // porque EffectNode::fallbackCopy() escribe en estas imágenes con
    // vkCmdCopyImage (efecto sin programa, LUT sin cargar, descriptores agotados).
    // Sin ese uso la copia es inválida según la especificación: las capas de
    // validación lo marcan y el resultado queda a merced del controlador.
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                              VK_IMAGE_USAGE_SAMPLED_BIT |
                              VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkFormat ws = workspaceFormat();
    // El renderizador de caminos (para las máscaras vectoriales en la GPU).
    // Si no hay shaders, no se crea: las máscaras se rasterizan en CPU ✓.
    if (pathVs && pathFs && pathVsSize > 0 && pathFsSize > 0)
        pathRenderer_.init(ctx, w, h, ws, pathVs, pathVsSize, pathFs, pathFsSize);
    if (meshVs && meshFs && meshShadowVs && meshShadowFs &&
        meshVsSize > 0 && meshFsSize > 0 && meshShadowVsSize > 0 && meshShadowFsSize > 0) {
        meshRenderer_.init(ctx, ws, meshVs, meshVsSize, meshFs, meshFsSize,
                           meshShadowVs, meshShadowVsSize, meshShadowFs, meshShadowFsSize);
    }
    pingA_ = GpuImage::create(ctx, w, h, ws, usage);
    pingB_ = GpuImage::create(ctx, w, h, ws, usage);
    fxFinal_ = GpuImage::create(ctx, w, h, ws, usage);
    pingA2_ = GpuImage::create(ctx, w, h, ws, usage);
    pingB2_ = GpuImage::create(ctx, w, h, ws, usage);
    fxFinal2_ = GpuImage::create(ctx, w, h, ws, usage);
    pingA3_ = GpuImage::create(ctx, w, h, ws, usage);
    pingB3_ = GpuImage::create(ctx, w, h, ws, usage);
    fxFinal3_ = GpuImage::create(ctx, w, h, ws, usage);
    pingA4_ = GpuImage::create(ctx, w, h, ws, usage);
    pingB4_ = GpuImage::create(ctx, w, h, ws, usage);
    fxFinal4_ = GpuImage::create(ctx, w, h, ws, usage);
    pingA5_ = GpuImage::create(ctx, w, h, ws, usage);
    pingB5_ = GpuImage::create(ctx, w, h, ws, usage);
    fxFinal5_ = GpuImage::create(ctx, w, h, ws, usage);
    finalTarget_ = GpuImage::create(ctx, w, h, ws, usage);
    maskScratch_ = GpuImage::create(ctx, w, h, ws, usage);
    layerNorm_ = GpuImage::create(ctx, w, h, ws, usage);
    maskBlendOut_ = GpuImage::create(ctx, w, h, ws, usage);
    usage_ = usage;
    layerOuts_.clear(); layerOuts_.reserve(8);
    if (!ctx.advancedBlendSupported()) {   // opcional: sin él, esos modos caen a Normal como antes
        blendFx_ = EffectRegistry::create("blend_composite", ctx);
        blendLayer_ = GpuImage::create(ctx, w, h, ws, usage);
        blendOut_ = GpuImage::create(ctx, w, h, ws, usage);
    }
    maskFx_ = EffectRegistry::create("mask_composite", ctx);
    // El refinado de la máscara en la GPU (el difuminado, el engorde, la
    // inversión y la opacidad ✓): lo usa el dibujante, no la persona.
    maskRefineFx_ = EffectRegistry::create("mask_refine", ctx);
    maskBlurTmp_ = GpuImage::create(ctx, w, h, ws, usage);
    maskRefined_ = GpuImage::create(ctx, w, h, ws, usage);
    maskAccum2_ = GpuImage::create(ctx, w, h, ws, usage);
    // La imagen de las FORMAS (las dibuja el rasterizador de caminos ✓).
    shapeScratch_ = GpuImage::create(ctx, w, h, ws, usage);
    matteFx_ = EffectRegistry::create("matte_composite", ctx);
    dofFx_ = EffectRegistry::create("dof_bokeh", ctx);   // opcional: sin él, sin desenfoque
    // El pasado de display (HDR → pantalla). Solo se usa si el proyecto es
    // PQ/HLG; para sRGB no se toca nada.
    displayFx_ = EffectRegistry::create("display_transform", ctx);   // opcional: sin él, se usa el modo de Android
    displayWideFx_ = EffectRegistry::create("display_transform_wide", ctx);
    // FIX B4: crear scratch dedicados para el canal de ajuste (Effects/ColorAdjust)
    adjA_ = GpuImage::create(ctx, w, h, ws, usage);
    adjB_ = GpuImage::create(ctx, w, h, ws, usage);
    layers_.reserve(16);
    return pingA_.image && pingB_.image && fxFinal_.image && finalTarget_.image &&
           pingA2_.image && pingB2_.image && fxFinal2_.image &&
           pingA3_.image && pingB3_.image && fxFinal3_.image &&
           pingA4_.image && pingB4_.image && fxFinal4_.image &&
           pingA5_.image && pingB5_.image && fxFinal5_.image &&
           maskScratch_.image && layerNorm_.image && maskBlendOut_.image && shapeScratch_.image &&
           adjA_.image && adjB_.image && maskFx_ &&
           // El compositor recibe el tamaño del lienzo: con él crea su
           // Z-BUFFER (la imagen de profundidad donde se recortan los planos
           // 3D que se cruzan).
           compositor_.init(ctx, ws,
                            compVs, compVsSize, compFs, compFsSize, w, h,
                            camFs, camFsSize);
}

VkCommandBuffer FrameRenderer::render(const Timeline& tl, TimeUs t,
                                      DescriptorPool& pool,
                                      SourceProvider& provider,
                                      VkCommandBuffer reuseCmd) {
    VkCommandBuffer cmd = reuseCmd;
    if (cmd != VK_NULL_HANDLE) {
        // El caller ya lo reseteó y dejó en estado "recording" (ver
        // VulkanContext::resetOneShot / Engine::freeCmdPool_).
    } else {
        cmd = ctx_->beginOneShot();
    }

    layers_.clear();
    textLayers_.clear();
    directScenes3D_.clear();
    // El z-buffer del compositor tiene que estar en su layout ANTES de la
    // primera validación que lo lleve como attachment (las composiciones
    // intermedias de las máscaras y los mates). El vaciado a "lejos" se
    // hace más abajo, solo si el fotograma tiene capas 3D ✓.
    compositor_.clearDepth(cmd, false);
    pathRenderer_.beginFrame();   // libera las mallas retiradas hace kRetireFrames fotogramas
    meshRenderer_.beginFrame();   // libera búferes 3D diferidos >= kRetireFrames fotogramas
    ++renderCount_;
    std::erase_if(histories_, [this](const auto& h) { return renderCount_ - h.second.lastUse > kHistoryIdleFrames; });
    size_t mbCount = 0;
    // Las salidas por capa (máscara, mate, profundidad de campo): la lista de
    // capas se compone al final, así que dos capas del mismo instante no
    // pueden compartir imagen (antes, con dos capas con máscara, la segunda
    // pisaba a la primera en maskBlendOut_ y salían las dos iguales).
    size_t layerOutCount = 0;
    auto nextLayerOut = [&]() -> GpuImage* {
        if (layerOutCount == 0) { ++layerOutCount; return &maskBlendOut_; }
        while (layerOuts_.size() < layerOutCount)
            layerOuts_.push_back(GpuImage::create(*ctx_, w_, h_, workspaceFormat(), usage_));
        GpuImage* g = &layerOuts_[layerOutCount - 1];
        if (!g->image) return &maskBlendOut_;   // sin memoria: como antes
        ++layerOutCount;
        return g;
    };

    // La imagen de cada capa de FORMAS (una por capa: dos formas en el mismo
    // fotograma no pueden compartir la misma imagen ✓).
    size_t shapeOutCount = 0;
    auto nextShapeOut = [&]() -> GpuImage* {
        if (shapeOutCount == 0) { ++shapeOutCount; return &shapeScratch_; }
        while (shapeOuts_.size() < shapeOutCount)
            shapeOuts_.push_back(GpuImage::create(*ctx_, w_, h_, workspaceFormat(), usage_));
        GpuImage* g = &shapeOuts_[shapeOutCount - 1];
        if (!g->image) return &shapeScratch_;   // sin memoria: como antes
        ++shapeOutCount;
        return g;
    };


    // ── FASE 1: Recolección y preparación de capas activas (timeline scan) ──
    // Miembro reutilizado: clear() conserva la capacidad (sin reservar memoria
    // por fotograma tras los primeros).
    std::vector<RenderItem>& items = items_;
    items.clear();
    int scratchCount = 0;

    for (auto& track : tl.videoTracks()) {            // painter: fondo → frente
        if (track->type() == TrackType::Effects) continue;     // se aplican después, sobre el composite
        if (track->type() == TrackType::ColorAdjust) continue; // idem: canal de ajuste de color
        // Fase B1: las capas de cámara NO se dibujan (no tienen fuente; el
        // clip activo ES la cámara y la usa activeCamera3D en la proyección ✓).
        if (track->type() == TrackType::Camera) continue;
        bool isText = (track->type() == TrackType::Text);

        Clip* clip = track->clipAt(t);
        TimeUs evalClipT = t;
        // FIX (PiP congelado 2026-09-07): el hold "MogaPlay" solo es correcto en la
        // pista de fondo (videoTracks().front(), el fondo del timeline). Antes
        // bastaba type()==Main, y las pistas de superposición (PIP) se creaban como
        // Main por un bug en Engine::addClipToTimeline: el overlay quedaba sujeto a
        // su último clip en end()-1000us DESPUÉS de terminar su ventana, componiendo
        // el último frame congelado sobre el video base para siempre. En pistas
        // superiores el comportamiento correcto es desaparecer al terminar el clip.
        if (!clip && !track->clips_.empty() && track->type() == TrackType::Main &&
            track.get() == tl.videoTracks().front().get()) {
            // MogaPlay pattern: si el playhead cae fuera del rango de clips en el track principal,
            // sujetar al clip más cercano para nunca mostrar pantalla negra en extremos del timeline.
            if (t < track->clips_.front()->start) {
                clip = track->clips_.front().get();
                evalClipT = clip->start;
            } else if (t >= track->clips_.back()->end()) {
                clip = track->clips_.back().get();
                evalClipT = clip->end() > 1000 ? clip->end() - 1000 : 0;
            }
        }
        // Transición centrada: tras el corte, el dueño sigue siendo el clip anterior.
        if (clip && evalClipT == t) {
            if (Clip* p = prevTouchingClip(*track, clip); p && !p->hidden && p->transitionAlign &&
                p->transitionOutType != 0 && p->transitionOutDurationUs > 0 && t < p->end() + p->transitionAfter())
                clip = p;
        }
        if (!clip || clip->hidden || clip->isLightLayer()) continue; // eye-toggle o capa de luz 3D
        if (!solo_.empty() && std::find(solo_.begin(), solo_.end(), clip->id) == solo_.end()) continue;   // solo
        // La matriz de la CAPA (la pista): el padre de sus clips.
        const Mat3 trackMat = track->buildTransform(t);

        // ¿Ventana de transición activa?
        Clip* partner = nullptr;
        float progress = 0.f;
        TimeUs windowStart = 0;
        if (clip->transitionOutType != 0 && clip->transitionOutDurationUs > 0) {
            TimeUs dur = clip->transitionOutDurationUs;
            windowStart = clip->end() - clip->transitionBefore();
            if (evalClipT >= windowStart) {
                partner = nextTouchingClip(*track, clip);
                if (partner) progress = std::clamp(float(evalClipT - windowStart) / float(dur), 0.f, 1.f);
            }
        }

        // El transform de la CAPA (la pista) es el padre de sus clips: se
        // compone con el de cada uno. Por defecto es la identidad, así que
        // el resultado es el mismo de siempre.
        const Mat3* trackM = track->hasLayerTransform() ? &trackMat : nullptr;
        const float trackOp = track->layerOpacityAt(t);   // claves × transición de entrada/salida

        // El 3D: los modelos volumétricos (model3d:) se proyectan en el motor 3D
        // unificado con cámara, Z-buffer compartido y sombras reales; aquí entran
        // ya en espacio de pantalla para que sus efectos GPU (Deep Glow, etc.)
        // operen sin aplastar el volumen como una tarjeta 2D.
        const bool isVol3D = clip->isVolumetric3D();
        const bool is3D = !isVol3D && isChain3D(tl, *clip);
        const float depth = (is3D || isVol3D)
            ? worldLayerDepth(tl, *clip, evalClipT, float(w_) * 0.5f, float(h_) * 0.5f)
            : 0.f;

        if (!partner) {
            items.push_back({clip, evalClipT, 1.f, 0, 0.f, 0, scratchCount++, isText, is3D, depth,
                             clip->frameAt(evalClipT, trackM, trackOp), {}});
            continue;
        }

        int type = clip->transitionOutType;
        if (type == 1) {
            // Fade real (cross-dissolve)
            items.push_back({clip, evalClipT, 1.f, 0, 0.f, 0, scratchCount++, isText, is3D, depth,
                             clip->frameAt(evalClipT, trackM, trackOp), {}});
            items.push_back({partner, evalClipT, progress, 0, 0.f, 0, scratchCount++, isText, is3D, depth,
                             partner->frameAt(evalClipT, trackM, trackOp), {}});
        } else {
            items.push_back({clip, evalClipT, 1.f, type, progress, 0, scratchCount++, isText, is3D, depth,
                             clip->frameAt(evalClipT, trackM, trackOp), {}});
            items.push_back({partner, evalClipT, 1.f, type, progress, 1, scratchCount++, isText, is3D, depth,
                             partner->frameAt(evalClipT, trackM, trackOp), {}});
        }
    }

    // ── El ORDEN de las capas ────────────────────────────────────────────
    // Como en After Effects, cada bloque contiguo de capas 3D comparte el
    // mismo espacio 3D y se ordena por su profundidad en el espacio de la
    // cámara (las más lejos, detrás ✓), mientras que las capas 2D actúan como
    // separadores en su posición de la pila (un fondo 2D abajo se queda
    // detrás de las capas 3D de arriba, y un rótulo 2D arriba se queda
    // delante ✓).
    //
    // El orden es ESTABLE: dos capas 3D a la misma profundidad (o los dos
    // clips de una transición) conservan su orden de pista ✓.
    auto in3DGroup = [](const RenderItem& it) {
        return it.is3D || (it.clip && it.clip->isVolumetric3D());
    };
    for (size_t i = 0; i < items.size(); ) {
        if (!in3DGroup(items[i])) { ++i; continue; }
        size_t j = i + 1;
        while (j < items.size() && in3DGroup(items[j])) ++j;
        if (j - i > 1) {
            // Inserción: estable y sin memoria auxiliar (std::stable_sort pide
            // un búfer temporal en cada fotograma). Con las pocas capas de un
            // bloque 3D, O(n²) es más rápido que cualquier alternativa.
            for (size_t a = i + 1; a < j; ++a) {
                for (size_t b = a; b > i && items[b - 1].depth < items[b].depth; --b)   // la más lejos, primero (detrás)
                    std::swap(items[b - 1], items[b]);
            }
        }
        i = j;
    }

    // ── FASE 2: Multi-Pipeline de Decodificación Concurrente (hasta 5 clips en paralelo) ──
    if (items.size() == 1) {
        // Un solo clip activo: ruta directa sin overhead de hilos
        items[0].src = provider(items[0].req);
    } else if (items.size() > 1) {
        // Múltiples clips activos (PiP, multicam, transiciones): decodificación paralela en CPU/HW
        // Pool persistente (decodePool_, iniciado una vez en init()) y
        // parallelFor bloqueante: sin hilos nuevos (antes std::async creaba
        // uno por capa y fotograma) y sin packaged_task/future por capa (tres
        // reservas de memoria cada uno). El hilo que dibuja también decodifica.
        decodePool_.parallelFor(items.size(), [&](size_t i) { items[i].src = provider(items[i].req); });
    }

    // ── FASE 3: Grabación Vulkan Secuencial y Aplicación de Efectos por Capa ──
    for (auto& item : items) {
        // Una FORMA: su imagen la dibuja aquí, en la GPU, con el rasterizador
        // de caminos ✓ (el mismo que las máscaras ✓). La app solo pasa la
        // geometría y el estilo ✓ (no hay imagen que subir ✗).
        if (item.src.shapes && !item.src.shapes->empty() && pathRenderer_.ready()) {
            GpuImage* shapeImg = nextShapeOut();
            shapeImg->layout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (drawShapes(cmd, *item.src.shapes, *shapeImg, item.clip->id)) {
                item.src.view = shapeImg->view;
                item.src.sampler = compositor_.regularSampler();
                item.src.srcW = w_; item.src.srcH = h_;
                item.src.rotationDeg = 0;
            }
        }
        // Una ESCENA 3D (glTF/OBJ/primitiva): si no tiene FX activos, máscaras, mates,
        // blur ni opacidad/fusión distinta de Normal, entra por pase directo en
        // `finalTarget_` compartiendo el Z-buffer D32 con las capas planas 3D (Bloque B3).
        // Si tiene efectos/máscaras/fusión/opacidad, se rasteriza antes a una imagen de
        // capa (Bloque B2) y continúa el grafo normal.
        if (item.src.scene3d && !item.src.scene3d->objects.empty() && meshRenderer_.isValid()) {
            bool anyActiveFx = false;
            if (item.req.fx) {
                for (size_t i = 0; i < item.req.fx->size(); ++i) {
                    if ((*item.req.fx)[i]->activeAt(item.evalT)) { anyActiveFx = true; break; }
                }
            }
            const bool hasPathMask = clipMaskPaths_.count(item.clip->id) > 0 && !clipMaskPaths_.at(item.clip->id).empty();
            const bool hasImgMask = clipMasks_.count(item.clip->id) > 0 && !hasPathMask;
            const bool hasMatte = (item.clip->maskClipId != 0 && item.clip->matteMode != 0 && matteFx_ && matteFx_->isValid()) ||
                                  (hasPathMask && pathRenderer_.ready() && maskFx_ && maskFx_->isValid()) ||
                                  (hasImgMask && maskFx_ && maskFx_->isValid());
            const bool hasMb = item.clip->motionBlur && mbShutter_ > 0 && mbSamples_ > 1;
            const bool isVol3D = item.clip->isVolumetric3D();
            const bool canDirect3D = isVol3D && !item.isText && compositor_.hasDepth() &&
                                     item.req.blend == BlendMode::Normal &&
                                     (item.req.opacity * item.opacityMul) >= 0.999f &&
                                     !anyActiveFx && !hasMatte && !hasMb && item.filterType == 0;
            if (canDirect3D) {
                const int idx = int(directScenes3D_.size());
                directScenes3D_.push_back(DirectSceneEntry{item.src.scene3d, false, 0.f, 0.f});
                LayerInput li{VK_NULL_HANDLE, compositor_.regularSampler(), 1.f, BlendMode::Normal,
                              Mat3::identity(), w_, h_, 0, 0, 0.f, 0, float(t) / 1'000'000.f,
                              0.f, 0.f};
                li.is3D = true;
                li.depthTest = true;
                li.scene3dIdx = idx;
                layers_.push_back(li);
                continue;
            }
            GpuImage* meshImg = nextShapeOut();
            meshImg->layout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (meshRenderer_.drawScene(cmd, *item.src.scene3d, *meshImg,
                                        Mesh3DRenderOptions{.clearColor = true, .clearDepth = true, .isolateTarget = true})) {
                meshImg->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                item.src.view = meshImg->view;
                item.src.sampler = compositor_.regularSampler();
                item.src.srcW = w_; item.src.srcH = h_;
                item.src.rotationDeg = 0;
            }
        }
        if (!item.src.view) continue; // stall de codec: saltar capa
        item.req.transform = item.clip->isVolumetric3D()
            ? Mat3::identity()
            : worldTransform(tl, *item.clip, item.evalT, aspect());   // «Seguir a» y giro en píxeles reales

        // La imagen AHB del decoder se importa con initialLayout=UNDEFINED.
        // Barrera UNDEFINED → SHADER_READ_ONLY: sin ella el sampleo es UB → negro.
        if (item.src.image != VK_NULL_HANDLE) barrierImported(cmd, item.src.image);

        VkImageView layerView = item.src.view;
        VkSampler layerSampler = item.src.sampler;
        uint32_t layerSrcW = item.src.srcW, layerSrcH = item.src.srcH;
        int32_t layerRotationDeg = item.src.rotationDeg;

        if (item.req.fx && !item.req.fx->empty()) {
            bool anyActive = false;
            for (size_t i = 0; i < item.req.fx->size(); ++i) {
                if ((*item.req.fx)[i]->activeAt(item.evalT)) { anyActive = true; break; }
            }
            if (anyActive) {
                // Selecciona uno de los 5 sets de scratch dedicados para evitar colisiones
                GpuImage* scratchSet[3];
                switch (item.scratchIdx % 5) {
                    case 0: scratchSet[0] = &pingA_;  scratchSet[1] = &pingB_;  scratchSet[2] = &fxFinal_; break;
                    case 1: scratchSet[0] = &pingA2_; scratchSet[1] = &pingB2_; scratchSet[2] = &fxFinal2_; break;
                    case 2: scratchSet[0] = &pingA3_; scratchSet[1] = &pingB3_; scratchSet[2] = &fxFinal3_; break;
                    case 3: scratchSet[0] = &pingA4_; scratchSet[1] = &pingB4_; scratchSet[2] = &fxFinal4_; break;
                    case 4: default: scratchSet[0] = &pingA5_; scratchSet[1] = &pingB5_; scratchSet[2] = &fxFinal5_; break;
                }
                GpuImage& baseImg = *scratchSet[0];
                GpuImage& scratchA = *scratchSet[0];
                GpuImage& scratchB = *scratchSet[1];
                GpuImage& finalImg = *scratchSet[2];

                baseImg.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                compositor_.convert(cmd, item.src.view, item.src.sampler,
                                    item.src.srcW, item.src.srcH, baseImg, pool, item.src.rotationDeg);

                // ── El historial de fotogramas (efectos de tiempo) ───────────
                // El Timewarp mezcla el fotograma actual con el VECINO (el
                // siguiente de la fuente): sin él no puede hacer nada. Aquí
                // se le pide al decodificador (una vez por fotograma) y se
                // guarda en el anillo de la capa, que es el historial.
                FrameContext fctx;
                fctx.timelineUs = item.evalT;
                fctx.clipStartUs = item.clip->start;
                fctx.sourceUs = item.req.sourcePts;
                fctx.sourceFps = item.src.fps;
                fctx.fraction = float(frameFractionAt(item.req.sourcePts, item.src.fps));
                fctx.width = w_;
                fctx.height = h_;

                bool wantsNeighbour = false;
                for (size_t i = 0; i < item.req.fx->size(); ++i) {
                    GpuEffectNode* n = dynamic_cast<GpuEffectNode*>((*item.req.fx)[i].get());
                    if (n && n->needsNeighbourFrame() && n->activeAt(item.evalT)) { wantsNeighbour = true; break; }
                }
                if (wantsNeighbour) {
                    const double fps = item.src.fps;
                    const TimeUs dur = frameDurationUs(fps);
                    GpuFrameHistory& hist = historyFor(item.clip->id);
                    const int64_t k = frameIndexAt(item.req.sourcePts, fps);
                    // El fotograma actual entra en el historial: es el
                    // "pasado" del siguiente.
                    hist.store(cmd, baseImg, k);
                    int slot = hist.find(k + 1);
                    if (slot < 0 && dur > 0) {
                        // El vecino no está en el anillo: se le pide al
                        // decodificador.
                        //
                        // OJO con el instante: se pide UN fotograma exacto
                        // por delante del actual (srcPts + dur), no el
                        // "siguiente" de la rejilla (k+1)*dur. La rejilla del
                        // núcleo es de 33 333 µs y la del vídeo de 33 333,33:
                        // (k+1)*dur cae 0,33 µs ANTES del fotograma real, y
                        // el decodificador (que entrega el fotograma cuyo PTS
                        // es ≤ el pedido) devolvía el MISMO fotograma. Con
                        // srcPts + dur se cae de lleno en el siguiente, sea
                        // cual sea el desfase de la rejilla.
                        FrameRequest nreq = item.req;
                        nreq.sourcePts = item.req.sourcePts + dur;
                        nreq.fx = nullptr;
                        nreq.opacity = 1.f;
                        const SourceFrame nsrc = provider(nreq);
                        if (nsrc.view) {
                            if (nsrc.image != VK_NULL_HANDLE) barrierImported(cmd, nsrc.image);
                            const int s2 = hist.reserve();
                            if (s2 >= 0) {
                                GpuImage& dst = hist.at(s2);
                                dst.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                                // Se convierte al mismo espacio que la base
                                // (mismo tamaño, mismo encuadre) para que los
                                // dos se puedan mezclar píxel a píxel.
                                compositor_.convert(cmd, nsrc.view, nsrc.sampler,
                                                    nsrc.srcW, nsrc.srcH, dst, pool, nsrc.rotationDeg);
                                dst.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                                hist.commit(s2, k + 1);
                                slot = s2;
                            }
                        }
                    }
                    if (slot >= 0) {
                        fctx.auxView = hist.at(slot).view;
                        fctx.auxSampler = compositor_.regularSampler();
                    }
                }

                GpuImage* scratchArr[2] = {&scratchB, &scratchA};
                GpuImage* cur = &scratchA;
                int s = 0;
                for (size_t i = 0; i < item.req.fx->size(); ++i) {
                    bool isLast = (i + 1 == item.req.fx->size());
                    // La cadena guarda la base (el núcleo no sabe de GPU);
                    // aquí hace falta la parte GPU.
                    GpuEffectNode* node = dynamic_cast<GpuEffectNode*>((*item.req.fx)[i].get());
                    if (!node) continue;   // efecto desconocido: no dibuja
                    bool active = node->activeAt(item.evalT);
                    if (!active && !isLast) continue;
                    GpuImage* dst = isLast ? &finalImg : scratchArr[s];
                    if (active) {
                        node->applyWithContext(cmd, *cur, *dst, pool, item.evalT, fctx);
                    } else {
                        // FIX (auditoría 2026-09-06): `cur` quedó en
                        // COLOR_ATTACHMENT_OPTIMAL (salida del EffectNode
                        // anterior activo) y convert() declara la entrada
                        // como SHADER_READ_ONLY sin transicionarla →
                        // muestreo en layout inválido (UB Vulkan, píxeles
                        // basura). El canal de ajuste sí transiciona su
                        // entrada; esta rama no. GpuImage::transition
                        // early-returna si ya está en el layout pedido.
                        cur->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        dst->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                        compositor_.convert(cmd, cur->view, compositor_.regularSampler(),
                                            w_, h_, *dst, pool, 0);
                    }
                    cur = dst;
                    s ^= 1;
                }
                finalImg.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                layerView = finalImg.view;
                layerSampler = compositor_.regularSampler();
                layerSrcW = w_; layerSrcH = h_;
                layerRotationDeg = 0;
            }
        }

        // ¿La capa quedó ya proyectada por una máscara 3D? (entonces su
        // transformación es la identidad ✓)
        bool maskProjected = false;
        // Máscaras vectoriales de la capa (After Effects ✓) DIBUJADAS EN LA
        // GPU, todas: cada camino se rasteriza aquí (MSAA ✓ y stencil ✓) a la
        // resolución de este lienzo, se refina (difuminado, engorde, inversión,
        // opacidad) y se combina con las anteriores según su modo en un
        // acumulador de dos imágenes que se alternan.
        auto pathIt = clipMaskPaths_.find(item.clip->id);
        if (pathIt != clipMaskPaths_.end() && !pathIt->second.empty() && pathRenderer_.ready() &&
            maskFx_ && maskFx_->isValid()) {
            const std::vector<GpuMask>& masks = pathIt->second;
            auto* refine = dynamic_cast<MaskRefineEffect*>(maskRefineFx_.get());
            const bool canRefine = refine && refine->isValid() && maskRefined_.image && maskAccum2_.image;
            GpuImage* accum[2] = {&maskRefined_, &maskAccum2_};
            GpuImage* maskTex = nullptr;
            // ¿Alguna de las máscaras tiene plano propio? (entonces el recorte
            // va después de la proyección ✓)
            bool masksHaveOwnPlane = false;
            for (const GpuMask& mp : masks)
                if (mp.hasOwnPlane) masksHaveOwnPlane = true;
            // Las máscaras 3D (con PLANO PROPIO ✓): su camino se proyecta con
            // ese plano antes de rasterizarse ✓.
            Mat4 layerModel = Mat4::identity();
            Camera3DData cam3d{};
            bool havePlane = false;
            if (item.is3D) {
                const float k = aspect() > 0.f ? aspect() : 1.f;
                const float halfH = 540.f;
                const float halfW = halfH / k;
                layerModel = worldModelMatrix3D(tl, *item.clip, item.evalT, halfW, halfH);
                cam3d = (const Camera3DData&)activeCamera3D(tl, item.evalT, halfW, halfH);
                havePlane = true;
            }
            for (size_t k = 0; k < masks.size(); ++k) {
                const GpuMask& mp = masks[k];
                // La ROTOSCOPIA ✓: la máscara que PERSIGUE al rasgo se mueve
                // con el desplazamiento MEDIDO (las muestras del seguimiento
                // ✓), que se suma al suyo ✓. Sin muestras, no hay cambio ✓
                // (ni un píxel del golden ✓).
                float offX = mp.offX, offY = mp.offY;
                if (k < item.clip->masks.size() && item.clip->masks[k].followsTrack) {
                    float tx = 0.f, ty = 0.f;
                    maskTrackOffsetAt(item.clip->masks[k], item.evalT, tx, ty);
                    offX += tx;
                    offY += ty;
                }
                // El camino de esta máscara: el de la capa, o el proyectado
                // con su plano propio (máscaras 3D ✓).
                Path path = mp.path;
                if (havePlane && mp.hasOwnPlane) {
                    const float k = aspect() > 0.f ? aspect() : 1.f;
                    // La homografía de la capa, en filas (la de Homography ✓).
                    Homography layerH;
                    for (int r = 0; r < 3; ++r)
                        for (int c = 0; c < 3; ++c) layerH.h[r * 3 + c] = item.req.transform.m[c * 3 + r];
                    path = projectMaskPath3D(path, mp, layerH, layerModel, cam3d, item.evalT,
                                             540.f / k, 540.f);
                }
                // Una malla por (clip, máscara), con su firma: solo se vuelve
                // a subir cuando cambia el camino.
                const uint64_t key = (uint64_t(item.clip->id) << 16) | uint64_t(k & 0xffff);
                uint64_t sig = 1469598103934665603ull;
                auto feed = [&](uint64_t v) { sig ^= v; sig *= 1099511628211ull; };
                feed(uint64_t(mp.compW)); feed(uint64_t(mp.compH));
                feed(std::bit_cast<uint32_t>(offX)); feed(std::bit_cast<uint32_t>(offY));
                feed(uint64_t(path.vertices.size()));
                for (const PathVertex& v : path.vertices) {
                    feed(std::bit_cast<uint32_t>(v.x)); feed(std::bit_cast<uint32_t>(v.y));
                    feed(std::bit_cast<uint32_t>(v.inX)); feed(std::bit_cast<uint32_t>(v.inY));
                    feed(std::bit_cast<uint32_t>(v.outX)); feed(std::bit_cast<uint32_t>(v.outY));
                }
                if (!pathRenderer_.hasMesh(key, sig)) {
                    // El camino viene en el espacio de la COMPOSICIÓN (origen
                    // en la ESQUINA superior izquierda, Y hacia abajo) y el
                    // shader trabaja con el origen en el CENTRO y la Y hacia
                    // arriba: se cambia de espacio al construir la malla.
                    // El desplazamiento del seguimiento va PRIMERO (en el
                    // espacio de la composición ✓: la conversión se lo
                    // traslada consigo ✓).
                    Path scaled = path;
                    for (PathVertex& v : scaled.vertices) {
                        v.x += offX;
                        v.y += offY;
                    }
                    const double sx = double(w_) / double(std::max(1, mp.compW));
                    const double sy = double(h_) / double(std::max(1, mp.compH));
                    const double cx = double(w_) * 0.5;
                    const double cy = double(h_) * 0.5;
                    for (PathVertex& v : scaled.vertices) {
                        v.x = float(v.x * sx - cx);
                        v.y = float(cy - v.y * sy);
                        v.inX = float(v.inX * sx); v.inY = float(-v.inY * sy);
                        v.outX = float(v.outX * sx); v.outY = float(-v.outY * sy);
                    }
                    // Solo el relleno: la máscara es la COBERTURA del camino ✓.
                    pathRenderer_.setMesh(key, sig, buildPathMesh(scaled, 0.f));
                }
                maskScratch_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                const float white[4] = {1.f, 1.f, 1.f, 1.f};
                const bool drew = pathRenderer_.draw(cmd, key, maskScratch_, white, nullptr, 0.f);
                if (!drew) {
                    // Un camino sin área (menos de tres puntos): cobertura
                    // vacía, que igual cuenta en la combinación (restar o
                    // intersecar con nada sí cambia el resultado).
                    maskScratch_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    compositor_.composite(cmd, std::span<const LayerInput>(), maskScratch_, pool, true);
                    maskScratch_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
                // El difuminado y el engorde vienen en píxeles de la
                // COMPOSICIÓN: se llevan a los de este lienzo ✓.
                const float kScale = std::min(float(w_) / float(std::max(1, mp.compW)),
                                              float(h_) / float(std::max(1, mp.compH)));
                const auto lv = MaskRefineEffect::levelsFor(mp.feather * kScale, mp.expansion * kScale);
                const float radius = lv.radius;
                // Una sola máscara que no hay que refinar ni combinar: la
                // cobertura tal cual (lo más barato). Restar como única
                // máscara SÍ cambia el resultado (deja ver lo de fuera).
                const bool plain = masks.size() == 1 && radius <= 0.01f && !mp.inverted &&
                                   mp.opacity >= 0.999f && mp.mode != 1;
                if (plain || !canRefine) {
                    if (!plain)
                        warnOnce("máscara sin refinado en la GPU (falta el efecto mask_refine): se usa solo la cobertura de la primera");
                    maskTex = &maskScratch_;
                    break;   // sin refinado no hay acumulador: vale la primera
                }
                // Pase 0: el desenfoque horizontal (solo si hay radio: con
                // radio < 0,5 px el pase 1 lee la cobertura directamente).
                GpuImage* coverage = &maskScratch_;
                if (radius >= 0.5f) {
                    MaskRefineEffect::Params p0{};
                    p0.dirX = 1.f / float(w_);
                    p0.dirY = 0.f;
                    p0.radius = radius;
                    p0.stage = 0;
                    refine->setParams(p0);
                    maskBlurTmp_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    refine->apply(cmd, maskScratch_, maskBlurTmp_, pool, item.evalT, VK_NULL_HANDLE);
                    maskBlurTmp_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    coverage = &maskBlurTmp_;
                }
                // Pase 1: el vertical + el nivel del engorde + la inversión +
                // la opacidad + la combinación con las anteriores.
                MaskRefineEffect::Params p1{};
                p1.dirX = 0.f;
                p1.dirY = 1.f / float(h_);
                p1.radius = radius;
                p1.center = lv.center;
                p1.halfW = lv.halfW;
                p1.opacity = mp.opacity;
                p1.stage = 1;
                p1.invert = mp.inverted ? 1 : 0;
                p1.mode = mp.mode;
                p1.first = k == 0 ? 1 : 0;
                refine->setParams(p1);
                GpuImage* out = accum[k % 2];
                GpuImage* prev = k == 0 ? nullptr : accum[(k - 1) % 2];
                out->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                refine->apply(cmd, *coverage, *out, pool, item.evalT, prev ? prev->view : VK_NULL_HANDLE);
                out->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                maskTex = out;
            }
            if (maskTex) {
                // Las máscaras 3D (con plano propio ✓) se recortan DESPUÉS de
                // la proyección: su camino ya está en el lienzo ✓ (proyectado
                // con su plano ✓), así que la capa tiene que estar en el
                // lienzo también ✓.
                //
                // Sin eso, la máscara se recortaría en el espacio de la fuente
                // ✗ y la capa 3D perdería la perspectiva ✗.
                if (havePlane && masksHaveOwnPlane) {
                    // La capa, proyectada ✓ (con su transformación ✓).
                    GpuImage* projected = nextLayerOut();
                    projected->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    LayerInput liProj{layerView, layerSampler, 1.f, BlendMode::Normal,
                                     item.req.transform,
                                     layerSrcW, layerSrcH, layerRotationDeg,
                                     0, 0.f, 0, float(t) / 1'000'000.f};
                    compositor_.composite(cmd, std::span(&liProj, 1), *projected, pool, true);
                    projected->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    layerView = projected->view;
                    layerSampler = compositor_.regularSampler();
                    layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
                    item.req.transform = Mat3::identity();   // ya proyectada ✓
                    maskProjected = true;
                }
                // Y el recorte del alfa de la capa, igual que con la imagen ✓.
                layerNorm_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                compositor_.convert(cmd, layerView, layerSampler, layerSrcW, layerSrcH,
                                    layerNorm_, pool, layerRotationDeg);
                maskFx_->setMaskView(maskTex->view, compositor_.regularSampler());
                GpuImage* mout = nextLayerOut();
                mout->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                maskFx_->apply(cmd, layerNorm_, *mout, pool, item.evalT);
                mout->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                layerView = mout->view;
                layerSampler = compositor_.regularSampler();
                layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
            }
        }
        // Máscara vectorial de la capa (After Effects ✓): el app rasteriza el
        // camino a un medio y aquí se recorta el alfa de la capa con él.
        if (auto it = clipMasks_.find(item.clip->id); it != clipMasks_.end() && maskFx_ && maskFx_->isValid()) {
            FrameRequest mreq{};
            mreq.src = it->second;
            mreq.type = SourceType::Image;
            mreq.fx = nullptr;
            mreq.opacity = 1.f;
            mreq.blend = BlendMode::Normal;
            const SourceFrame msrc = provider(mreq);
            if (msrc.view) {
                if (msrc.image != VK_NULL_HANDLE) barrierImported(cmd, msrc.image);
                // La máscara va al tamaño del lienzo ✓ (el camino está en ese
                // espacio ✓) y la capa se normaliza antes de aplicarla ✓.
                maskScratch_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                compositor_.convert(cmd, msrc.view, msrc.sampler, msrc.srcW, msrc.srcH, maskScratch_, pool,
                                    msrc.rotationDeg);
                maskScratch_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                layerNorm_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                compositor_.convert(cmd, layerView, layerSampler, layerSrcW, layerSrcH, layerNorm_, pool, layerRotationDeg);
                maskFx_->setMaskView(maskScratch_.view, compositor_.regularSampler());
                GpuImage* mout = nextLayerOut();
                mout->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                maskFx_->apply(cmd, layerNorm_, *mout, pool, item.evalT);
                mout->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                layerView = mout->view;
                layerSampler = compositor_.regularSampler();
                layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
            }
        }

        // Modulación por máscara si aplica
        bool matteApplied = false;   // ESCRITORIO: la capa ya va compuesta en el lienzo
        if (item.clip->maskClipId != 0) {
            Clip* maskClip = nullptr;
            for (auto& track : tl.videoTracks()) {
                if (Clip* found = track->find(item.clip->maskClipId)) { maskClip = found; break; }
            }
            if (maskClip && item.clip->matteMode != 0 && matteFx_ && matteFx_->isValid()) {
                // ESCRITORIO · mate de seguimiento (After Effects): mate y capa se
                // componen CADA UNO en el lienzo con su transformación y opacidad,
                // se multiplican, y el resultado entra al lienzo sin transformar.
                FrameRequest mreq = maskClip->frameAt(item.evalT);
                mreq.transform = worldTransform(tl, *maskClip, item.evalT, aspect());
                SourceFrame msrc = provider(mreq);
                // Si el MATE es una FORMA, su imagen la dibuja aquí ✓ (el
                // proveedor solo pasa la geometría ✓).
                if (!msrc.view && msrc.shapes && !msrc.shapes->empty() && pathRenderer_.ready()) {
                    GpuImage* img = nextShapeOut();
                    img->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    if (drawShapes(cmd, *msrc.shapes, *img, maskClip->id)) {
                        msrc.view = img->view;
                        msrc.sampler = compositor_.regularSampler();
                        msrc.srcW = w_; msrc.srcH = h_; msrc.rotationDeg = 0;
                    }
                }
                if (!msrc.view && msrc.scene3d && !msrc.scene3d->objects.empty() && meshRenderer_.isValid()) {
                    GpuImage* img = nextShapeOut();
                    img->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    if (meshRenderer_.drawScene(cmd, *msrc.scene3d, *img,
                                                Mesh3DRenderOptions{.clearColor = true, .clearDepth = true, .isolateTarget = true})) {
                        img->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        msrc.view = img->view;
                        msrc.sampler = compositor_.regularSampler();
                        msrc.srcW = w_; msrc.srcH = h_; msrc.rotationDeg = 0;
                    }
                }
                if (msrc.view) {
                    if (msrc.image != VK_NULL_HANDLE) barrierImported(cmd, msrc.image);
                    const float tSec = float(t) / 1'000'000.f;
                    LayerInput ml{msrc.view, msrc.sampler ? msrc.sampler : compositor_.regularSampler(), mreq.opacity,
                                  BlendMode::Normal, mreq.transform, msrc.srcW, msrc.srcH, msrc.rotationDeg, 0, 0.f, 0, tSec};
                    maskScratch_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    compositor_.composite(cmd, std::span(&ml, 1), maskScratch_, pool, true);
                    maskScratch_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    LayerInput ll{layerView, layerSampler, item.req.opacity * item.opacityMul, BlendMode::Normal,
                                  item.req.transform, layerSrcW, layerSrcH, layerRotationDeg, 0, 0.f, 0, tSec};
                    layerNorm_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    compositor_.composite(cmd, std::span(&ll, 1), layerNorm_, pool, true);
                    layerNorm_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    if (auto it = matteFx_->params().find("mode"); it != matteFx_->params().end())
                        it->second->setKeys({{0, float(item.clip->matteMode), Interp::Linear}});
                    matteFx_->setMaskView(maskScratch_.view, compositor_.regularSampler());
                    GpuImage* mout = nextLayerOut();
                    mout->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    matteFx_->apply(cmd, layerNorm_, *mout, pool, item.evalT);
                    mout->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    layerView = mout->view;
                    layerSampler = compositor_.regularSampler();
                    layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
                    matteApplied = true;
                }
            } else if (maskClip) {
                FrameRequest maskReq = maskClip->frameAt(item.evalT);
                SourceFrame maskSrc = provider(maskReq);
                // Si la MÁSCARA es una FORMA, su imagen la dibuja aquí ✓.
                if (!maskSrc.view && maskSrc.shapes && !maskSrc.shapes->empty() && pathRenderer_.ready()) {
                    GpuImage* img = nextShapeOut();
                    img->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    if (drawShapes(cmd, *maskSrc.shapes, *img, maskClip->id)) {
                        maskSrc.view = img->view;
                        maskSrc.sampler = compositor_.regularSampler();
                        maskSrc.srcW = w_; maskSrc.srcH = h_; maskSrc.rotationDeg = 0;
                    }
                }
                if (maskSrc.view) {
                    if (maskSrc.image != VK_NULL_HANDLE) {
                        VkImageMemoryBarrier2 b{};
                        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
                        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                        b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
                        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                        b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
                        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        b.image = maskSrc.image;
                        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                        VkDependencyInfo dep{};
                        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
                        dep.imageMemoryBarrierCount = 1;
                        dep.pImageMemoryBarriers = &b;
                        vkCmdPipelineBarrier2(cmd, &dep);
                    }
                    maskScratch_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    compositor_.convert(cmd, maskSrc.view, maskSrc.sampler,
                                        maskSrc.srcW, maskSrc.srcH, maskScratch_, pool,
                                        maskSrc.rotationDeg);
                    maskScratch_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    layerNorm_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    compositor_.convert(cmd, layerView, layerSampler,
                                        layerSrcW, layerSrcH, layerNorm_, pool, layerRotationDeg);
                    maskFx_->setMaskView(maskScratch_.view, compositor_.regularSampler());
                    GpuImage* mout = nextLayerOut();
                    mout->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    maskFx_->apply(cmd, layerNorm_, *mout, pool, item.evalT);
                    mout->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    layerView = mout->view;
                    layerSampler = compositor_.regularSampler();
                    layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
                }
            }
        }

        // Profundidad de campo (porte de EffectCraft): la capa 3D se lleva al
        // lienzo (u, v = fit) y se desenfoca según su distancia al plano de
        // foco de la cámara, texel a texel (una capa inclinada se desenfoca de
        // forma progresiva). Sigue entrando con su transformación de siempre.
        // La capa entra con margen (encogida 1/pad) para que el desenfoque
        // se salga de sus bordes; su transformación se agranda otro tanto.
        float dofPad = 1.f;
        if (item.is3D && !matteApplied && dofFx_) {
            LayerDofPass dof;
            auto* bokeh = static_cast<DofBokehEffect*>(dofFx_.get());
            if (bokeh->isValid() && layerDofPass(tl, *item.clip, item.evalT, aspect(), &dof) &&
                DofBokehEffect::maxRadiusPx(dof, w_, h_) >= 0.5f) {
                dofPad = DofBokehEffect::padScaleFor(dof);
                const float inv = 1.f / dofPad;
                LayerInput li{layerView, layerSampler, 1.f, BlendMode::Normal,
                              Mat3{{inv, 0, 0, 0, inv, 0, 0, 0, 1}},
                              layerSrcW, layerSrcH, layerRotationDeg, 0, 0.f, 0, float(t) / 1'000'000.f};
                layerNorm_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                compositor_.composite(cmd, std::span(&li, 1), layerNorm_, pool, true);
                layerNorm_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                GpuImage* out = nextLayerOut();
                bokeh->setParams(DofBokehEffect::paramsFor(dof, w_, h_, dofPad));
                out->layout = VK_IMAGE_LAYOUT_UNDEFINED;
                bokeh->apply(cmd, layerNorm_, *out, pool, item.evalT);
                out->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                layerView = out->view;
                layerSampler = compositor_.regularSampler();
                layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
                item.req.transform = mat3Mul(item.req.transform, Mat3{{dofPad, 0, 0, 0, dofPad, 0, 0, 0, 1}});
            }
        }

        // Sombreado 3D (Lambert + Blinn-Phong) cuando la escena tiene luz 3D activa.
        // La cámara activa es la capa de cámara que cubre el instante (o la
        // de la línea de tiempo, como siempre ✓).
        float lightShade = 0.f, lightSpec = 0.f;
        if (item.is3D && item.clip->layer3d.acceptLights && tl.light.enabled) {
            const float k = aspect() > 0.f ? aspect() : 1.f;
            const float halfH = 540.f;
            const float halfW = halfH / k;
            const Mat4 model = worldModelMatrix3D(tl, *item.clip, item.evalT, halfW, halfH);
            layer3DLighting(model, (const Camera3DData&)activeCamera3D(tl, item.evalT, halfW, halfH),
                            tl.light, item.evalT, halfH, lightShade, lightSpec);
        }

        // ESCRITORIO · desenfoque de movimiento: la capa se compone varias veces
        // en el obturador (centrado en t) y se promedia; luego entra al lienzo
        // como una sola capa ya transformada. Sin movimiento, nada cambia.
        bool mbApplied = false;
        if (item.clip->motionBlur && !matteApplied && item.filterType == 0 && mbShutter_ > 0 && mbSamples_ > 1) {
            const int n = mbSamples_;
            std::vector<LayerInput>& samples = mbLayers_;   // miembro: sin reservar por capa
            samples.clear();
            float spread = 0.f;
            const Mat3 base = item.req.transform;
            const float op = item.req.opacity * item.opacityMul;
            for (int k = 0; k < n; ++k) {
                const TimeUs ts = item.evalT + TimeUs(double(mbShutter_) * (double(k) / double(n - 1) - 0.5));
                Mat3 m = worldTransform(tl, *item.clip, ts, aspect());
                if (dofPad != 1.f) m = mat3Mul(m, Mat3{{dofPad, 0, 0, 0, dofPad, 0, 0, 0, 1}});
                for (int j = 0; j < 9; ++j) spread = std::max(spread, std::fabs(m.m[j] - base.m[j]));
                samples.push_back({layerView, layerSampler, op / float(n), BlendMode::Add, m,
                                   layerSrcW, layerSrcH, layerRotationDeg, 0, 0.f, 0, float(t) / 1'000'000.f,
                                   lightShade, lightSpec});
            }
            if (spread > 1e-4f) {
                while (mbOuts_.size() <= mbCount)
                    mbOuts_.push_back(GpuImage::create(*ctx_, w_, h_, workspaceFormat(), usage_));
                GpuImage& out = mbOuts_[mbCount];
                if (out.image) {
                    ++mbCount;
                    out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
                    compositor_.composite(cmd, samples, out, pool, true);
                    out.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    layerView = out.view;
                    layerSampler = compositor_.regularSampler();
                    layerSrcW = w_; layerSrcH = h_; layerRotationDeg = 0;
                    mbApplied = true;
                }
            }
        }
        std::vector<LayerInput>& targetLayers = item.isText ? textLayers_ : layers_;
        LayerInput li{layerView, layerSampler,
                      matteApplied || mbApplied ? 1.f : item.req.opacity * item.opacityMul, item.req.blend,
                      // La máscara 3D deja la capa YA proyectada ✓ (el recorte
                      // va después de la proyección ✓): su transformación es
                      // la identidad ✓. La opacidad NO se toca aquí ✓ (la capa
                      // proyectada se dibujó con opacidad 1 ✓ y la opacidad
                      // de la capa se aplica en este paso ✓).
                      matteApplied || mbApplied || maskProjected ? Mat3::identity() : item.req.transform,
                      layerSrcW, layerSrcH, layerRotationDeg,
                      item.filterType, item.intensity, item.isIncoming, float(t) / 1'000'000.f,
                      mbApplied ? 0.f : lightShade, mbApplied ? 0.f : lightSpec};
        li.is3D = item.is3D;
        // La capa 3D participa del z-buffer SOLO si su transformación sigue
        // siendo la homografía de la proyección: con un mate o un desenfoque
        // de movimiento la capa ya viene compuesta en el lienzo (y su
        // transform es la identidad, sin información de profundidad), y con
        // la profundidad de campo el encogimiento con margen altera la fila
        // de la homografía. En esos casos se dibuja como antes (orden de
        // pintor).
        li.depthTest = item.is3D && !item.isText && !matteApplied && !mbApplied && dofPad == 1.f;
        // 1/D: la distancia focal de la cámara en píxeles del mundo (la misma
        // D de projectModelMatrix3D: halfH/tan(fov/2), halfH=540). El FOV es
        // el de la cámara activa (la capa de cámara B1 ✓; la de la línea de
        // tiempo en los proyectos anteriores ✓).
        const float fovY = std::clamp(((const Camera3DData&)activeCamera3D(tl, item.evalT, float(w_) * 0.5f, float(h_) * 0.5f)).fov.evaluate(item.evalT), 5.f, 160.f);
        const float invD = std::tan(fovY * 0.5f * 3.14159265358979f / 180.f) / 540.f;
        if (li.depthTest) li.depthInvD = invD;

        // La MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects ✓): una capa 3D
        // con un modo de fusión distinto de Normal se mezcla como la ve la
        // cámara, no con la deformación de la perspectiva ✓.
        //
        // Solo cuando la transformación de la capa sigue siendo la homografía
        // de la proyección ✓ (con un mate o un desenfoque de movimiento la
        // capa ya viene compuesta en el lienzo y no hay información de
        // profundidad ✓).
        if (item.is3D && !item.isText && item.req.blend != BlendMode::Normal &&
            !matteApplied && !mbApplied && dofPad == 1.f) {
            // Los medios-tamaños con los que se construyó la homografía ✓
            // (projectModelMatrix3D: halfH = 540, halfW = 540/aspect ✓).
            const float asp = aspect();
            cameraSpaceDepthCoeffs(item.req.transform.m, invD, 540.f / (asp > 0.f ? asp : 1.f), 540.f,
                                   &li.invZA);
            li.cameraSpace = true;
        }
        targetLayers.push_back(li);
    }

    // El Z-BUFFER del 3D: el mapa de profundidad de cada bloque de capas 3D.
    setupDepth3D(cmd);

    bool anyVideoClips = false;
    for (auto& track : tl.videoTracks()) {
        if (!track->clips_.empty()) { anyVideoClips = true; break; }
    }

    compositor_.setBackground(finalTarget_.image, bg_[0], bg_[1], bg_[2], bg_[3]);
    if (!layers_.empty()) {
        // 1. Componer capas de video (fondo, secundarias, PIP)
        compositeVideoLayers(cmd, pool);
        hasValidFrame_ = true;
    } else {
        // Si no hay capas para este instante:
        // Si nunca hubo clips en la timeline, limpiar a negro (proyecto vacío).
        // Si ya teníamos un frame válido renderizado y hay clips en la timeline,
        // PRESERVAR finalTarget_ sin limpiarlo a negro (cero parpadeo negro si
        // el decodificador demora un ciclo o hay una transición momentánea).
        if (!hasValidFrame_ || !anyVideoClips) {
            compositor_.composite(cmd, layers_, finalTarget_, pool, true);
        }
    }

    // 2. Canales de efecto (adjustment layers y filtros de color): se aplican
    // exclusivamente sobre el video compuesto.
    for (auto& track : tl.videoTracks()) {
        if (track->type() != TrackType::Effects && track->type() != TrackType::ColorAdjust) continue;
        if (track->muted) continue;
        for (auto& clip : track->clips_) {
            if (!clip || clip->hidden || !clip->covers(t) || clip->fxChain.empty()) continue;

            // PERF (mismo atajo de "cadena muerta" que ya existe arriba para
            // processClip(), líneas 88-99 — este bloque de canal de ajuste no
            // lo tenía): si NINGÚN nodo de fxChain está activeAt(t) (ventana
            // de keyframes pintada a mano fuera de rango), todo el ping-pong
            // + el blit de vuelta con convert() es trabajo desperdiciado —
            // el canal de ajuste opera sobre el composite COMPLETO (más caro
            // por pasada que un clip individual recortado), así que este
            // costo se paga cada frame en cualquier proyecto con un canal de
            // ajuste cuyos efectos no están activos todo el timeline.
            bool anyActive = false;
            for (auto& fx : clip->fxChain) {
                auto* gpu = dynamic_cast<GpuEffectNode*>(fx.get());
                if (!gpu) continue;   // efecto desconocido: no dibuja (se conserva, no rompe)
                if (fx->activeAt(t)) { anyActive = true; break; }
            }
            if (!anyActive) continue;

            // FIX B4: usar adjA_/adjB_ exclusivos del canal de ajuste, no
            // pingA_/pingB_ compartidos con el ping-pong de FX de capa —
            // así se elimina el aliasing entre los dos dominios de scratch.
            GpuImage* cur = &finalTarget_;
            GpuImage* scratch[2] = {&adjA_, &adjB_};
            int s = 0;
            for (auto& fx : clip->fxChain) {
                auto* gpu = dynamic_cast<GpuEffectNode*>(fx.get());
                if (!gpu) continue;   // efecto desconocido: no dibuja (se conserva, no rompe)
                GpuImage* dst = scratch[s];
                gpu->apply(cmd, *cur, *dst, pool, t);
                cur = dst;
                s ^= 1;
            }

            // el resultado quedó en adjA_/adjB_ (nunca en finalTarget_: apply()
            // no puede leer y escribir la misma imagen); "blit" de vuelta
            // reusando convert() como copia con blend Normal/opacity 1.
            cur->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            const float adjOp = std::clamp(clip->opacity.evaluate(t), 0.f, 1.f);
            if (adjOp >= 0.999f) {
                compositor_.convert(cmd, cur->view, compositor_.regularSampler(),
                                    cur->width, cur->height, finalTarget_, pool);
            } else if (adjOp > 0.001f) {
                LayerInput ali{cur->view, compositor_.regularSampler(), adjOp,
                               BlendMode::Normal, Mat3::identity(),
                               cur->width, cur->height, 0, 0, 0.f, 0, float(t) / 1'000'000.f};
                compositor_.composite(cmd, std::span(&ali, 1), finalTarget_, pool, false);
            }
        }
    }

    // 3. Componer subtítulos y textos SOBRE el video ya procesado:
    // Los textos/subtítulos NO se ven afectados por ningún filtro ni efecto de video.
    if (!textLayers_.empty()) {
        compositor_.composite(cmd, textLayers_, finalTarget_, pool, false);
    }

    // 4. Pasado de display (HDR → pantalla).
    // El lienzo de trabajo guarda los valores ENCABEZADOS de la fuente. Para
    // sRGB eso ya es lo que se muestra; para PQ (ST 2084) u HLG (BT.2100) no:
    // se veía lavado. Aquí se deshace la curva, se mapean los tonos y se
    // vuelve a codificar a sRGB. Para sRGB no se hace nada (el proyecto sale
    // idéntico a como salía antes).
    // Con el espacio flotante el pasado de display se aplica SIEMPRE: es el
    // que baja el valor lineal a la pantalla (con su mapeo de tonos) y el
    // que deja el resultado en 8 bits para la lectura. Sin él, los valores
    // por encima de 1 se recortarían al guardarse.
    displayActive_ = (displayTrc_ > 0 || floatWorkspace_) && displayFx_ && displayFx_->isValid();
    if (displayActive_) {
        if (!displayTarget_.image)
            displayTarget_ = GpuImage::create(*ctx_, w_, h_, VK_FORMAT_R8G8B8A8_UNORM, usage_);
        if (displayTarget_.image) {
            displayFx_->params().at("transfer")->setKeys({{0, float(displayTrc_), Interp::Linear}});
            finalTarget_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            displayFx_->apply(cmd, finalTarget_, displayTarget_, pool, 0);
        } else {
            displayActive_ = false;
        }
    }
    if (displayWide_ && displayWideFx_ && displayWideFx_->isValid()) {
        if (!displayWideTarget_.image)
            displayWideTarget_ = GpuImage::create(*ctx_, w_, h_, VK_FORMAT_R16G16B16A16_UNORM, usage_);
        if (displayWideTarget_.image) {
            displayWideFx_->params().at("transfer")->setKeys({{0, float(displayTrc_), Interp::Linear}});
            finalTarget_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            displayWideFx_->apply(cmd, finalTarget_, displayWideTarget_, pool, 0);
        }
    }

    return cmd;
}

// El Z-BUFFER del 3D: reparte el rango de profundidad entre los bloques de
// capas 3D y le da a cada capa su mapeo (z = alpha + beta·1/Z_cam).
//
// Las capas 3D van en BLOQUES separados por las capas 2D: dentro de un
// bloque se ordenan por su profundidad (ya lo hacen, más arriba) y se
// recortan píxel a píxel (el cruce de dos planos); entre bloques no se
// estorban, porque los separa una capa 2D en la pila (el bloque de más
// arriba va siempre por delante del de abajo).
//
// Por eso cada bloque recibe un TRAMO propio del rango del z-buffer: el
// bloque de más arriba (el último de la pila) recibe el tramo más cercano,
// con lo que su prueba de profundidad pasa siempre y sus capas no pueden
// quedar ocultas por el bloque anterior.
void FrameRenderer::setupDepth3D(VkCommandBuffer cmd) {
    size_t blocks = 0;
    for (size_t i = 0; i < layers_.size(); ++i)
        if (layers_[i].is3D && (i == 0 || !layers_[i - 1].is3D)) ++blocks;
    // El Z-BUFFER del 3D empieza "lejos": lo que se dibuje después escribe
    // su profundidad encima. Sin capas 3D no hay nada que limpiar (solo se
    // deja la imagen en su layout ✓).
    compositor_.clearDepth(cmd, blocks > 0);
    if (!blocks) return;

    const float delta = 1.f / float(blocks);
    size_t block = 0;
    size_t i = 0;
    while (i < layers_.size()) {
        if (!layers_[i].is3D) { ++i; continue; }
        size_t j = i;
        while (j < layers_.size() && layers_[j].is3D) ++j;
        // El rango del bloque: el 1/Z_cam de sus capas utilizables.
        float uMin = 1e30f, uMax = -1e30f;
        bool any = false;
        for (size_t k = i; k < j; ++k) {
            if (!layers_[k].depthTest) continue;
            if (layers_[k].scene3dIdx >= 0) {
                const auto& sc = directScenes3D_[size_t(layers_[k].scene3dIdx)].scene;
                if (sc && sc->targetIndex >= 0 && size_t(sc->targetIndex) < sc->objects.size()) {
                    float mMin = 0.f, mMax = 0.f;
                    if (sceneItemInvZRange(sc->objects[size_t(sc->targetIndex)], sc->camera, mMin, mMax)) {
                        uMin = std::min(uMin, mMin);
                        uMax = std::max(uMax, mMax);
                        any = true;
                    }
                }
                continue;
            }
            const LayerDepth3D r = layerDepth3DRange(layers_[k].transform, layers_[k].depthInvD);
            if (!r.usable) continue;
            uMin = std::min(uMin, r.uMin);
            uMax = std::max(uMax, r.uMax);
            any = true;
        }
        if (any) {
            const float base = float(blocks - 1 - block) * delta;
            const Depth3DMap map = depth3DMap(uMin, uMax, base, delta * 0.9f);
            for (size_t k = i; k < j; ++k) {
                if (!layers_[k].depthTest) continue;
                layers_[k].depthAlpha = map.alpha;
                layers_[k].depthBeta = map.beta;
                if (layers_[k].scene3dIdx >= 0) {
                    auto& ds = directScenes3D_[size_t(layers_[k].scene3dIdx)];
                    ds.hasDepthMap = true;
                    ds.depthAlpha = map.alpha;
                    ds.depthBeta = map.beta;
                }
            }
        } else {
            // Ninguna capa del bloque sirve (plano detrás de la cámara, o
            // compuesta antes): se dibujan como antes, sin z-buffer.
            for (size_t k = i; k < j; ++k) layers_[k].depthTest = false;
        }
        ++block;
        i = j;
    }
}

// Capas de video sobre finalTarget_. Los modos avanzados sin soporte nativo
// se resuelven por shader: lo de debajo se compone primero, la capa se
// compone sola en el lienzo, blend_composite mezcla ambas y lo de encima
// sigue componiéndose normalmente. Sin modos avanzados: igual que siempre.
void FrameRenderer::compositeVideoLayers(VkCommandBuffer cmd, DescriptorPool& pool) {
    // Los modos que la mezcla nativa de Vulkan no cubre (y los no
    // separables) van por el shader blend_composite.frag: la capa se compone
    // sola en el lienzo y el shader la mezcla con lo de debajo.
    auto byShader = [&](BlendMode m) {
        return blendModeNeedsShader(uint32_t(m)) &&
               blendFx_ && blendFx_->isValid() && blendLayer_.image && blendOut_.image;
    };
    bool any = false;
    for (auto& L : layers_) if (byShader(L.mode) || L.scene3dIdx >= 0) { any = true; break; }
    if (!any) { compositor_.composite(cmd, layers_, finalTarget_, pool, true); return; }
    std::vector<LayerInput>& run = runScratch_;   // miembro: sin reservar por fotograma
    run.clear();
    bool clear = true;
    auto flush = [&] {
        if (run.empty() && !clear) return;
        compositor_.composite(cmd, run, finalTarget_, pool, clear);
        clear = false; run.clear();
    };
    for (const LayerInput& L : layers_) {
        if (L.scene3dIdx >= 0) {
            flush();
            if (clear) {
                compositor_.composite(cmd, std::span<const LayerInput>{}, finalTarget_, pool, true);
                clear = false;
            }
            const auto& ds = directScenes3D_[size_t(L.scene3dIdx)];
            if (ds.scene && !ds.scene->objects.empty() && meshRenderer_.isValid()) {
                Mesh3DRenderOptions opts;
                opts.clearColor = false;
                opts.clearDepth = false;
                opts.isolateTarget = true;
                opts.sharedDepth = &compositor_.depth();
                opts.depthMapEnabled = ds.hasDepthMap;
                opts.depthAlpha = ds.depthAlpha;
                opts.depthBeta = ds.depthBeta;
                meshRenderer_.drawScene(cmd, *ds.scene, finalTarget_, opts);
            }
            continue;
        }
        if (!byShader(L.mode)) { run.push_back(L); continue; }
        flush();
        LayerInput n = L; n.mode = BlendMode::Normal;
        blendLayer_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        compositor_.composite(cmd, std::span(&n, 1), blendLayer_, pool, true);
        blendLayer_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        finalTarget_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (auto it = blendFx_->params().find("mode"); it != blendFx_->params().end())
            it->second->setKeys({{0, float(uint32_t(L.mode)), Interp::Linear}});
        blendFx_->setMaskView(finalTarget_.view, compositor_.regularSampler());
        blendOut_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        blendFx_->apply(cmd, blendLayer_, blendOut_, pool, 0);
        blendOut_.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        compositor_.convert(cmd, blendOut_.view, compositor_.regularSampler(), w_, h_, finalTarget_, pool);
    }
    if (!run.empty()) compositor_.composite(cmd, run, finalTarget_, pool, false);

}

// El historial de fotogramas de una capa (fase 6 · efectos de tiempo).
// Se crea la primera vez que la capa lo necesita: una capa sin efectos de
// tiempo no gasta ni una imagen.
GpuFrameHistory& FrameRenderer::historyFor(ClipId clip) {
    LayerHistory& e = histories_[clip];
    e.lastUse = renderCount_;
    if (!e.ring.ready()) e.ring.init(*ctx_, w_, h_, workspaceFormat(), usage_, 3);
    return e.ring;
}

// Las FORMAS de una capa, dibujadas en la GPU ✓: el relleno y el trazo de
// cada parte del grupo, con el rasterizador de caminos (MSAA ✓ y stencil ✓).
// La primera parte se dibuja de cero; las siguientes se mezclan encima (el
// grupo de formas ✓).
bool FrameRenderer::drawShapes(VkCommandBuffer cmd, const std::vector<ShapeDraw>& shapes,
                               GpuImage& target, ClipId clip) {
    bool drew = false;
    for (size_t i = 0; i < shapes.size(); ++i) {
        const ShapeDraw& d = shapes[i];
        const uint64_t key = shapeKey(clip, i);
        const uint64_t sig = shapeSignature(d);
        if (!pathRenderer_.hasMesh(key, sig)) {
            // La geometría viene en el espacio del LIENZO (origen arriba a la
            // izquierda, Y hacia abajo) y el shader trabaja con el origen en
            // el CENTRO y la Y hacia arriba ✓.
            const Path fill = toRenderSpace(d.fill, w_, h_);
            std::vector<Path> strokes;
            strokes.reserve(d.strokes.size());
            for (const Path& p : d.strokes) strokes.push_back(toRenderSpace(p, w_, h_));
            // La teselación va fina (0,2 px ✓): la forma se parece a la que
            // dibuja Qt en la CPU ✓ (el borde es lo único que se distingue ✓).
            pathRenderer_.setMesh(key, sig, buildShapeMesh(
                d.fill.vertices.empty() ? nullptr : &fill, strokes, d.strokeWidth, 0.2f, d.strokeStyle));
        }
        // Los colores van PREMULTIPLICADOS (como todo el compositor ✓).
        const float fill[4] = {d.fillColor[0] * d.fillColor[3], d.fillColor[1] * d.fillColor[3],
                               d.fillColor[2] * d.fillColor[3], d.fillColor[3]};
        const float stroke[4] = {d.strokeColor[0] * d.strokeColor[3], d.strokeColor[1] * d.strokeColor[3],
                                 d.strokeColor[2] * d.strokeColor[3], d.strokeColor[3]};
        const bool hasFill = !d.fill.vertices.empty() && d.fillColor[3] > 0.f;
        const bool hasStroke = !d.strokes.empty() && d.strokeColor[3] > 0.f && d.strokeWidth > 0.f;
        if (!hasFill && !hasStroke) continue;
        // Los degradados: sus puntos van al espacio del renderizador, como
        // los caminos ✓ (el mismo giro de la Y: la distancia y la proyección
        // no cambian ✓). Solo si el draw los lleva (kind != None ✓).
        auto toRenderGrad = [this](const Gradient& g) {
            Gradient out = g;
            out.x0 = float(g.x0 - w_ * 0.5); out.y0 = float(h_ * 0.5 - g.y0);
            out.x1 = float(g.x1 - w_ * 0.5); out.y1 = float(h_ * 0.5 - g.y1);
            return out;
        };
        Gradient fg, sg;
        const bool wantFillGrad = hasFill && d.fillGrad.kind != Gradient::Kind::None;
        const bool wantStrokeGrad = hasStroke && d.strokeGrad.kind != Gradient::Kind::None;
        if (wantFillGrad) fg = toRenderGrad(d.fillGrad);
        if (wantStrokeGrad) sg = toRenderGrad(d.strokeGrad);
        // La última parte no necesita que se conserve el lienzo ✓.
        const bool keep = (i + 1 < shapes.size());
        if (pathRenderer_.draw(cmd, key, target,
                               hasFill ? fill : nullptr, hasStroke ? stroke : nullptr,
                               d.strokeWidth,
                               wantFillGrad ? &fg : nullptr, wantStrokeGrad ? &sg : nullptr,
                               d.mergeOp, i > 0, keep))
            drew = true;
    }
    return drew;
}

void FrameRenderer::destroy() {
    decodePool_.stop();
    compositor_.destroy();
    hasValidFrame_ = false;
    displayFx_.reset();
    displayWideFx_.reset();
    displayTarget_.destroy();
    displayWideTarget_.destroy();
    pingA_.destroy(); pingB_.destroy(); fxFinal_.destroy(); finalTarget_.destroy();
    pingA2_.destroy(); pingB2_.destroy(); fxFinal2_.destroy();
    pingA3_.destroy(); pingB3_.destroy(); fxFinal3_.destroy();
    pingA4_.destroy(); pingB4_.destroy(); fxFinal4_.destroy();
    pingA5_.destroy(); pingB5_.destroy(); fxFinal5_.destroy();
    // BUG FIX: faltaban estos 3 GpuImage (scratch de Fase C, máscaras) y
    // maskFx_ (MaskCompositeEffect, creado SIEMPRE en init() sin importar si
    // el proyecto usa máscaras). Al no liberarse aquí, sobrevivían como
    // miembros de FrameRenderer y se destruían automáticamente en
    // ~Engine() (vía renderer_) DESPUÉS de que Engine::shutdown() ya había
    // llamado ctx_.shutdown() — vkDestroyImage/vkFreeMemory contra un
    // VkDevice ya destruido → SIGSEGV. Al ser incondicional (maskFx_ existe
    // en TODO renderer), esto explica el crash 100% reproducible en cada
    // cierre, sin importar el contenido del proyecto.
    maskScratch_.destroy(); layerNorm_.destroy(); maskBlendOut_.destroy();
    // El mismo fallo con lo que se añadió para las máscaras en la GPU: el
    // refinado, sus imágenes y el rasterizador de caminos (sus pipelines,
    // los attachments con MSAA y las mallas) se liberaban en el destructor,
    // con el dispositivo ya destruido.
    maskBlurTmp_.destroy(); maskRefined_.destroy(); maskAccum2_.destroy();
    maskRefineFx_.reset();
    pathRenderer_.destroy();
    meshRenderer_.shutdown();
    histories_.clear();   // antes de que muera el dispositivo
    directScenes3D_.clear();
    clipMaskPaths_.clear();
    maskFx_.reset();
    matteFx_.reset();
    blendFx_.reset();
    blendLayer_.destroy(); blendOut_.destroy();
    for (auto& m : layerOuts_) m.destroy();
    layerOuts_.clear();
    shapeScratch_.destroy();
    for (auto& m : shapeOuts_) m.destroy();
    shapeOuts_.clear();
    dofFx_.reset();
    for (auto& m : mbOuts_) m.destroy();
    mbOuts_.clear();
    // FIX B4: liberar los scratch del canal de ajuste
    adjA_.destroy(); adjB_.destroy();
}


} // namespace dcore
