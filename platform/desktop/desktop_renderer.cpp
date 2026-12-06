#include <unordered_set>
#include "desktop_renderer.h"
#include <cstdlib>
#include "gpu_transfer.h"
#include <android/log.h>
#include <algorithm>
#include <cmath>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DeathCore", __VA_ARGS__)

namespace dcore::desktop {

static constexpr uint32_t kFramesInFlight = 3;

bool DesktopRenderer::init(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h) {
    sources_ = std::make_shared<SourceSet>();
    pipeline_ = std::make_shared<DecodePipeline>(DecodePipeline::defaultBudget(), DecodePipeline::defaultThreads());
    pipeline_->setElastic(DecodePipeline::defaultCeiling());
    return initCommon(ctx, assetsDir, w, h, true);
}

// La EXPORTACIÓN: comparte con el visor las imágenes ya subidas y los
// generadores de fuentes (títulos, formas), pero abre SU TUBERÍA DE
// DECODIFICACIÓN PROPIA. En prepare() el motor le da las rutas originales de
// las fuentes de video: el visor sigue leyendo su proxy mientras la
// exportación lee el original a la vez ✓ (con la misma tubería el cambio de
// archivo ocurrió en los límites de la exportación ✗ y el visor se quedaba
// congelado, con el último que pedía ganando en la precisión ✗).
bool DesktopRenderer::initExport(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h,
                                 DesktopRenderer& from, const std::map<SourceId, std::string>& videosOriginales) {
    if (!from.ready_) return false;
    // El espacio de trabajo se hereda (el formato del lienzo vive en el
    // contexto; la misma regla que initShared).
    renderer_.setFloatWorkspace(from.renderer_.floatWorkspace());
    // Las máscaras vectoriales también se heredan del visor (como en
    // initShared): se rasterizan a la resolución de ESTE dibujante ✓.
    renderer_.inheritClipMasks(from.renderer_);
    sources_ = from.sources_;
    generators_ = from.generators_;
    nextSource_ = from.nextSource_;
    pipeline_ = std::make_shared<DecodePipeline>(DecodePipeline::defaultBudget(), DecodePipeline::defaultThreads());
    pipeline_->setElastic(DecodePipeline::defaultCeiling());
    if (!initCommon(ctx, assetsDir, w, h, false)) return false;
    for (const auto& [id, path] : videosOriginales) {
        std::string error;
        if (!adoptVideo(id, path, &error)) {
            error.insert(0, "la fuente " + std::to_string(id) + " (" + path + ") no abrió: ");
            LOGE("DesktopRenderer::initExport: %s", error.c_str());
            return false;
        }
    }
    return true;
}


bool DesktopRenderer::initShared(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h,
                                 DesktopRenderer& from) {
    if (!from.ready_) return false;
    // El espacio de trabajo se hereda: los dos dibujantes (el visor y el de
    // exportación) comparten el contexto de Vulkan, y el formato del lienzo
    // vive ahí: si difieren, los programas compilados para un formato se
    // usan con el otro (y la GPU se cuelga).
    renderer_.setFloatWorkspace(from.renderer_.floatWorkspace());
    // Las máscaras vectoriales de las capas: el dibujante de exportación es
    // otro ✓, y sin heredarlas el video salía sin ellas ✗.
    renderer_.inheritClipMasks(from.renderer_);
    sources_ = from.sources_;
    generators_ = from.generators_;
    pipeline_ = from.pipeline_;
    nextSource_ = from.nextSource_;
    // El gestor de recursos global sigue siendo el del dibujante principal:
    // éste vive menos y no debe dejar un puntero colgando al morir.
    return initCommon(ctx, assetsDir, w, h, false);
}

bool DesktopRenderer::initCommon(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h, bool setGlobalAssets) {
    ctx_ = &ctx;
    assets_.root = assetsDir;
    if (setGlobalAssets) setAssetManager(&assets_);
    static bool catalogRegistered = false; // el registro es global al proceso
    if (!catalogRegistered) { registerCatalog(ctx); catalogRegistered = true; }
    // El núcleo crea los efectos por esta fábrica (no sabe qué es Vulkan).
    installEffectFactory(ctx);

    auto vs = loadSpv(&assets_, "shaders/compositor.vert.spv");
    auto fs = loadSpv(&assets_, "shaders/copy.frag.spv");
    // El shader de la MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects ✓):
    // sin él, las capas 3D con fusión se dibujan en el espacio de la
    // pantalla ✓ (que es como se venían dibujando ✓).
    auto camFs = loadSpv(&assets_, "shaders/copy_camera.frag.spv");
    if (vs.empty() || fs.empty()) { LOGE("no se encontraron los shaders en %s/shaders", assetsDir.c_str()); return false; }
    // Los shaders del CAMINO (las máscaras vectoriales en la GPU). Si no
    // están, el renderizador de caminos no se crea y las máscaras se
    // rasterizan en CPU (el plan B ✓).
    auto pathVs = loadSpv(&assets_, "shaders/path.vert.spv");
    auto pathFs = loadSpv(&assets_, "shaders/path.frag.spv");
    auto meshVs = loadSpv(&assets_, "shaders/mesh3d.vert.spv");
    auto meshFs = loadSpv(&assets_, "shaders/mesh3d.frag.spv");
    auto meshShadowVs = loadSpv(&assets_, "shaders/mesh3d_shadow.vert.spv");
    auto meshShadowFs = loadSpv(&assets_, "shaders/mesh3d_shadow.frag.spv");
    if (!sync_.init(ctx)) { LOGE("TimelineSync falló"); return false; }
    if (!pool_.init(ctx, kFramesInFlight, 256)) { LOGE("DescriptorPool falló"); return false; }
    // El espacio de trabajo flotante (HDR con margen real) se puede activar
    // con DCORE_FLOAT_WORKSPACE=1 (todavía experimental).
    if (std::getenv("DCORE_FLOAT_WORKSPACE") != nullptr)
        renderer_.setFloatWorkspace(true);
    if (!renderer_.init(ctx, w, h, vs.data(), vs.size() * 4, fs.data(), fs.size() * 4,
                        pathVs.data(), pathVs.size() * 4, pathFs.data(), pathFs.size() * 4,
                        camFs.empty() ? nullptr : camFs.data(), camFs.size() * 4,
                        meshVs.empty() ? nullptr : meshVs.data(), meshVs.size() * 4,
                        meshFs.empty() ? nullptr : meshFs.data(), meshFs.size() * 4,
                        meshShadowVs.empty() ? nullptr : meshShadowVs.data(), meshShadowVs.size() * 4,
                        meshShadowFs.empty() ? nullptr : meshShadowFs.data(), meshShadowFs.size() * 4)) {
        LOGE("FrameRenderer falló (%ux%u)", w, h);
        return false;
    }
    provider_ = [this](const FrameRequest& req) -> SourceFrame {
        if (auto nf = nestedFrames_.find(req.clipId); nf != nestedFrames_.end()) {
            SourceFrame f = nf->second;
            if (!f.sampler) f.sampler = renderer_.compositor().regularSampler();
            return f;
        }
        // Fuente de FORMA: la app da la geometría y el estilo, y la imagen la
        // dibuja el propio renderizador en la GPU ✓ (con el rasterizador de
        // caminos ✓, el mismo que las máscaras ✓). No hay imagen que subir ✓.
        std::shared_ptr<const ShapeGenerator> shapeGen;
        std::shared_ptr<const ClipShapeGenerator> clipShapeGen;
        {
            std::lock_guard lk(generators_->mtx);
            if (auto g = generators_->shapes.find(req.src); g != generators_->shapes.end()) {
                shapeGen = g->second.fn;
                clipShapeGen = g->second.clipFn;
            }
        }
        if (clipShapeGen || shapeGen) {
            const uint32_t W = renderer_.width(), H = renderer_.height();
            const TimeUs local = std::max<TimeUs>(0, req.sourcePts - req.minPts);
            auto shapes = std::make_shared<std::vector<ShapeDraw>>();
            const bool ok = clipShapeGen ? (*clipShapeGen)(req.clipId, local, W, H, *shapes)
                                         : (*shapeGen)(local, W, H, *shapes);
            if (!ok) return {};
            SourceFrame f;
            f.shapes = shapes;
            f.sampler = renderer_.compositor().regularSampler();
            f.srcW = W; f.srcH = H;
            return f;
        }
        // Fuente 3D unificada: evaluación de escena directa para Mesh3DRenderer GPU.
        std::shared_ptr<const Scene3DGenerator> scene3dGen;
        {
            std::lock_guard lk(generators_->mtx);
            if (auto g = generators_->scenes3d.find(req.src); g != generators_->scenes3d.end())
                scene3dGen = g->second.fn;
        }
        if (scene3dGen && renderer_.meshRendererReady()) {
            const uint32_t W = renderer_.width(), H = renderer_.height();
            const TimeUs local = std::max<TimeUs>(0, req.sourcePts - req.minPts);
            auto scene = std::make_shared<Scene3DFrame>();
            if (!(*scene3dGen)(req.clipId, local, W, H, *scene)) return {};
            SourceFrame f;
            f.scene3d = scene;
            f.sampler = renderer_.compositor().regularSampler();
            f.srcW = W; f.srcH = H;
            return f;
        }
        // Fuente generada (títulos letra a letra): se pinta para este
        // instante y se sube como un fotograma; en pausa no se repinta salvo que cambie el estado del proyecto.
        std::shared_ptr<const Generator> gen;
        uint64_t genVer = 0;
        uint64_t genEpoch = 0;
        bool genTimeVarying = true;
        {
            std::lock_guard lk(generators_->mtx);
            if (auto g = generators_->map.find(req.src); g != generators_->map.end()) {
                gen = g->second.fn; genVer = g->second.version; genTimeVarying = g->second.timeVarying;
            }
            genEpoch = generators_->epoch.load(std::memory_order_relaxed);
        }
        if (gen) {
            const uint32_t W = renderer_.width(), H = renderer_.height();
            const TimeUs local = std::max<TimeUs>(0, req.sourcePts - req.minPts);
            ClipTex& v = clipTex(req.clipId, req.src);
            std::lock_guard lk(v.mtx);
            v.lastFrame.store(frame_, std::memory_order_relaxed);
            if (!v.genValid || (genTimeVarying && v.genT != local) || v.genW != W || v.genH != H || v.genVer != genVer || v.genEpoch != genEpoch) {
                thread_local std::vector<uint8_t> buf;
                buf.assign(size_t(W) * H * 4, 0);
                if (!(*gen)(local, W, H, buf)) return {};
                std::lock_guard up(uploadMtx_);
                if (v.texture.image.image && (v.genW != W || v.genH != H)) { vkDeviceWaitIdle(ctx_->device()); v.texture.destroy(); }
                if (!v.texture.image.image && !v.texture.create(*ctx_, W, H)) return {};
                if (!v.texture.upload(buf.data())) return {};
                v.genValid = true; v.genT = local; v.genW = W; v.genH = H; v.genVer = genVer; v.genEpoch = genEpoch;
                v.showingYuv = false;
                v.shown.reset();
            }
            SourceFrame f;
            f.view = v.texture.image.view;
            f.sampler = renderer_.compositor().regularSampler();
            f.image = VK_NULL_HANDLE;
            f.srcW = W; f.srcH = H;
            return f;
        }
        if (const VideoInfo* vi = req.type == SourceType::Video ? pipeline_->info(req.src) : nullptr) {
            // 1) caché (no bloquea)  2) si no está, se decodifica aquí mismo y queda en la caché.
            // Fuera del material (transición centrada sin sobrante): se sostiene
            // el primer o el último fotograma.
            const TimeUs last = vi->durationUs > 0 ? vi->durationUs - (vi->fps > 0 ? TimeUs(1e6 / vi->fps) : 33'333) : INT64_MAX;
            const TimeUs pts = std::clamp<TimeUs>(req.sourcePts, 0, std::max<TimeUs>(0, last));
            FrameRef fr = pipeline_->cached(req.src, pts);
            ClipTex& v = clipTex(req.clipId, req.src);
            if (!fr && scrubbing_) {
                // Arrastrando: lo más cercano ya decodificado; si no, el fotograma
                // clave (uno solo); si el clave queda lejos, la imagen anterior.
                // Al soltar se dibuja el exacto (tookShortcut).
                shortcut_ = true;
                fr = pipeline_->nearestCached(req.src, pts, 1'000'000);
                if (!fr) {
                    bool hasImage;
                    { std::lock_guard lk(v.mtx); hasImage = v.showingYuv ? v.yuv.hasContent() : v.texture.hasContent(); }
                    FrameRef kf = pipeline_->decodeKeyframe(req.src, pts);
                    if (kf && (!hasImage || pts - kf->startUs <= 2'500'000)) fr = kf;
                    else if (!hasImage) fr = pipeline_->decode(req.src, pts);
                }
            }
            if (!fr && !scrubbing_) fr = pipeline_->decode(req.src, pts);
            std::lock_guard lk(v.mtx);
            v.lastFrame.store(frame_, std::memory_order_relaxed);
            if (fr && fr != v.shown) {
                const VideoFrame vf = fr->view();
                const uint32_t vw = fr->width, vh = fr->height;
                std::lock_guard up(uploadMtx_);
                if (vf.layout == VideoFrame::Layout::Nv12) {
                    if (!v.yuv.matches(vw, vh, vf.colorMatrix, vf.fullRange)) {
                        // Primera vez, o el archivo cambió de matriz/rango a mitad: la
                        // conversión va fijada en el sampler, así que se rehace. Antes
                        // hay que soltar los programas del compositor ligados al viejo.
                        vkDeviceWaitIdle(ctx_->device());
                        if (v.yuv.sampler()) renderer_.compositor().releaseProgram(v.yuv.sampler());
                        if (!v.yuv.create(*ctx_, vw, vh, vf.colorMatrix, vf.fullRange)) return {};
                    }
                    if (!v.yuv.upload(vf.plane0, vf.stride0, vf.plane1, vf.stride1)) return {};
                    v.showingYuv = true;
                } else {
                    const bool wide = vf.layout == VideoFrame::Layout::Rgba16;
                    if (!v.texture.image.image && !v.texture.create(*ctx_, vw, vh, wide)) return {};
                    if (!v.texture.upload(vf.plane0)) return {};
                    v.showingYuv = false;
                }
                v.shown = fr;
            }
            SourceFrame f;
            if (v.showingYuv) {
                if (!v.yuv.hasContent()) return {};
                f.view = v.yuv.view();
                f.sampler = v.yuv.sampler(); // sampler YCbCr inmutable: el compositor crea su programa
            } else {
                if (!v.texture.hasContent()) return {}; // aún sin fotograma: la capa se salta
                f.view = v.texture.image.view;
                f.sampler = renderer_.compositor().regularSampler();
            }
            f.image = VK_NULL_HANDLE;
            f.srcW = vi->displayWidth();
            f.srcH = vi->displayHeight();
            f.rotationDeg = vi->rotationDeg;
            f.fps = vi->fps;   // la rejilla de fotogramas (el historial la necesita)
            return f;
        }
        {
            // El mapa de fuentes lo comparten los dos hilos de dibujo: el
            // motor puede estar añadiendo o sustituyendo imágenes mientras
            // este hilo pide la suya. Con su candado.
            std::lock_guard lk(sources_->mtx);
            auto it = sources_->map.find(req.src);
            if (it == sources_->map.end()) return {};
            SourceFrame f;
            f.view = it->second.image.view;
            f.sampler = renderer_.compositor().regularSampler();
            f.image = VK_NULL_HANDLE; // ya está en SHADER_READ_ONLY: sin barrera de importación
            f.srcW = it->second.w;
            f.srcH = it->second.h;
            return f;
        }
    };
    ready_ = true;
    liveRenderers_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

SourceId DesktopRenderer::addImage(const uint8_t* rgba, uint32_t w, uint32_t h) {
    if (!ctx_) return 0;
    GpuImage img = uploadRgba(*ctx_, rgba, w, h);
    if (!img.image) return 0;
    const SourceId id = nextSource_++;
    Source s; s.image = std::move(img); s.w = w; s.h = h;
    {
        // El mapa de fuentes lo comparten los dos hilos de dibujo (el del
        // visor y el de la exportación): la escritura, con su candado.
        std::lock_guard lk(sources_->mtx);
        sources_->map.emplace(id, std::move(s));
    }
    return id;
}

SourceId DesktopRenderer::addVideo(const std::string& path, std::string* error, bool hardware, bool gpuColor) {
    if (!ctx_ || !pipeline_) { if (error) *error = "el dibujo no está iniciado"; return 0; }
    // Las texturas se crean al llegar el primer fotograma, cuando ya se sabe su formato.
    const SourceId id = nextSource_;
    if (!adoptVideo(id, path, error, hardware, gpuColor)) return 0;
    ++nextSource_;
    return id;
}

bool DesktopRenderer::adoptVideo(SourceId id, const std::string& path, std::string* error, bool hardware, bool gpuColor) {
    if (!ctx_ || !pipeline_) { if (error) *error = "el dibujo no está iniciado"; return false; }
    // Con el espacio de trabajo con margen, la fuente va por el camino de CPU
    // en 16 bits por canal: el YUV de la GPU es de 8 bits y una fuente de
    // 10 bits se recortaría.
    const bool wide = renderer_.floatWorkspace();
    pipeline_->setWideOutput(wide);
    return pipeline_->addSource(id, path, hardware, wide ? false : (gpuColor && YuvTexture::supported(*ctx_)), error);
}

bool DesktopRenderer::rebindVideoSource(SourceId id, const std::string& path, std::string* error) {
    if (!pipeline_) { if (error) *error = "el dibujo no está iniciado"; return false; }
    // Con el espacio de trabajo con margen, la fuente va por el camino de CPU
    // en 16 bits por canal (como en addVideo).
    const bool wide = renderer_.floatWorkspace();
    pipeline_->setWideOutput(wide);
    return pipeline_->rebindSource(id, path, error);
}

bool DesktopRenderer::replaceImage(SourceId id, const uint8_t* rgba, uint32_t w, uint32_t h) {
    // El mapa lo comparten los dos hilos de dibujo: nadie sigue leyendo la
    // imagen mientras se sustituye (el deviceWaitIdle de dentro se asegura).
    std::lock_guard lk(sources_->mtx);
    auto it = sources_->map.find(id);
    if (it == sources_->map.end()) return false;
    GpuImage img = uploadRgba(*ctx_, rgba, w, h);
    if (!img.image) return false;
    vkDeviceWaitIdle(ctx_->device());   // ningún fotograma en vuelo sigue leyendo la vieja
    it->second.image = std::move(img);
    it->second.w = w; it->second.h = h;
    return true;
}

bool DesktopRenderer::imageSize(SourceId id, uint32_t* w, uint32_t* h) const {
    std::lock_guard lk(sources_->mtx);
    auto it = sources_->map.find(id);
    if (it == sources_->map.end()) return false;
    if (w) *w = it->second.w;
    if (h) *h = it->second.h;
    return true;
}

void DesktopRenderer::setGenerator(SourceId id, Generator g, bool timeVarying) {
    std::lock_guard lk(generators_->mtx);
    if (!g) { generators_->map.erase(id); return; }
    generators_->map[id] = {std::make_shared<const Generator>(std::move(g)), generators_->nextVersion++, timeVarying};
}
void DesktopRenderer::invalidateGenerators() {
    generators_->epoch.fetch_add(1, std::memory_order_relaxed);
}
bool DesktopRenderer::isGenerator(SourceId id) const {
    std::lock_guard lk(generators_->mtx);
    return generators_->map.count(id) > 0 || generators_->shapes.count(id) > 0 || generators_->scenes3d.count(id) > 0;
}
void DesktopRenderer::setShapeGenerator(SourceId id, ShapeGenerator g) {
    std::lock_guard lk(generators_->mtx);
    if (!g) { generators_->shapes.erase(id); return; }
    generators_->shapes[id] = {std::make_shared<const ShapeGenerator>(std::move(g)), {}};
}
void DesktopRenderer::setClipShapeGenerator(SourceId id, ClipShapeGenerator g) {
    std::lock_guard lk(generators_->mtx);
    if (!g) { generators_->shapes.erase(id); return; }
    generators_->shapes[id] = {{}, std::make_shared<const ClipShapeGenerator>(std::move(g))};
}
bool DesktopRenderer::isShapeGenerator(SourceId id) const {
    std::lock_guard lk(generators_->mtx);
    return generators_->shapes.count(id) > 0;
}
void DesktopRenderer::setScene3DGenerator(SourceId id, Scene3DGenerator g) {
    std::lock_guard lk(generators_->mtx);
    if (!g) { generators_->scenes3d.erase(id); return; }
    generators_->scenes3d[id] = {std::make_shared<const Scene3DGenerator>(std::move(g))};
}
bool DesktopRenderer::isScene3DGenerator(SourceId id) const {
    std::lock_guard lk(generators_->mtx);
    return generators_->scenes3d.count(id) > 0;
}

const VideoInfo* DesktopRenderer::videoInfo(SourceId id) const { return pipeline_ ? pipeline_->info(id) : nullptr; }

void DesktopRenderer::videoStats(uint64_t* decoded, uint64_t* seeks) const {
    const PipelineStats st = pipelineStats();
    if (decoded) *decoded = st.decoded;
    if (seeks) *seeks = st.seeks;
}

PipelineStats DesktopRenderer::pipelineStats() const { return pipeline_ ? pipeline_->stats() : PipelineStats{}; }

DesktopRenderer::ClipTex& DesktopRenderer::clipTex(ClipId clip, SourceId src) {
    const uint64_t key = (uint64_t(clip) << 32) | uint64_t(src);
    std::lock_guard lk(clipTexMtx_);
    auto& p = clipTex_[key];
    if (!p) p = std::make_unique<ClipTex>();
    return *p;
}

// Texturas de clips que ya no se dibujan (borrados, deshechos): se liberan de
// vez en cuando. Se espera a la GPU porque el compositor guarda programas
// ligados a sus samplers.
void DesktopRenderer::pruneClipTextures() {
    std::vector<uint64_t> stale;
    {
        std::lock_guard lk(clipTexMtx_);
        for (auto& [k, t] : clipTex_)
            if (t->lastFrame.load(std::memory_order_relaxed) + 120 < frame_) stale.push_back(k);
    }
    if (stale.empty()) return;
    vkDeviceWaitIdle(ctx_->device());
    reclaim(false);
    std::lock_guard lk(clipTexMtx_);
    for (uint64_t k : stale) {
        auto it = clipTex_.find(k);
        if (it == clipTex_.end()) continue;
        if (it->second->yuv.sampler()) renderer_.compositor().releaseProgram(it->second->yuv.sampler());
        clipTex_.erase(it);
    }
}

// Capas ocultas que otra capa usa como mate (o máscara): no se ven, pero hay
// que decodificarlas y, si son precomposiciones, dibujarlas.
static std::unordered_set<ClipId> usedAsMatte(const Timeline& tl) {
    std::unordered_set<ClipId> ids;
    for (auto& track : tl.videoTracks())
        for (auto& cp : track->clips_)
            if (!cp->hidden && cp->maskClipId) ids.insert(cp->maskClipId);
    return ids;
}
static bool skipHidden(const Clip& c, const std::unordered_set<ClipId>& mattes) { return c.hidden && !mattes.count(c.id); }

// Tramo que un clip ocupa en pantalla, transiciones incluidas: la centrada
// en el corte lo prolonga tras su final y adelanta al siguiente.
static std::pair<TimeUs, TimeUs> visibleSpan(const Track& tk, size_t i) {
    const Clip& c = *tk.clips_[i];
    TimeUs a = c.start - c.transitionInLeadUs, b = c.end();
    if (c.transitionAlign && c.transitionOutType != 0) b += c.transitionAfter();
    if (i > 0) {
        const Clip& p = *tk.clips_[i - 1];
        if (p.transitionAlign && p.transitionOutType != 0 && p.end() == c.start) a -= p.transitionBefore();
    }
    return {a, b};
}

void DesktopRenderer::prefetch(const Timeline& tl, TimeUs t, bool playing) {
    if (!pipeline_) return;
    // Ventana redondeada a 250 ms: la lista solo cambia unas veces por segundo
    // y los hilos no se reinician en cada fotograma.
    constexpr TimeUs kStep = 250'000;
    const TimeUs base = t - t % kStep;
    const TimeUs ahead = playing ? 3'000'000 : 1'000'000, behind = playing ? 0 : 500'000;
    const TimeUs winStart = std::max<TimeUs>(0, base - behind), winEnd = base + kStep + ahead;
    struct Item { TimeUs needAt; DecodeWant w; };
    std::vector<Item> items;
    auto addRange = [&](const Clip& c, TimeUs a, TimeUs b, TimeUs needAt, TimeUs frameUs) {
        if (a >= b) return;
        const TimeUs s0 = c.frameAt(a).sourcePts, s1 = c.frameAt(b - 1).sourcePts;
        items.push_back({needAt, DecodeWant{SourceKey(c.sourceId), std::min(s0, s1), std::max(s0, s1) + frameUs}});
    };
    const auto mattes = usedAsMatte(tl);
    for (auto& track : tl.videoTracks()) {
        for (size_t ci = 0; ci < track->clips_.size(); ++ci) {
            const Clip& c = *track->clips_[ci];
            if (skipHidden(c, mattes) || c.sourceType != SourceType::Video) continue;
            const VideoInfo* vi = pipeline_->info(SourceKey(c.sourceId));
            if (!vi) continue;
            const TimeUs frameUs = vi->fps > 0 ? TimeUs(1e6 / vi->fps) : 33'333;
            const auto span = visibleSpan(*track, ci);
            const TimeUs a = std::max(winStart, span.first), b = std::min(winEnd, span.second);
            if (a >= b) continue;
            if (playing || t < a || t >= b) {
                // Lo que se necesita antes, primero.
                addRange(c, a, b, playing ? a - t : std::abs(a - t), frameUs);
            } else {
                // En pausa dentro del clip: primero hacia delante, luego hacia atrás.
                addRange(c, t, b, 0, frameUs);
                addRange(c, a, t, 1, frameUs);
            }
        }
    }
    // Al final, con la prioridad más baja: los clips ENTEROS, si caben con
    // holgura en la caché (videos cortos: lo típico de IA y de redes). Así, a
    // los pocos segundos de importar, saltar a cualquier punto es inmediato.
    {
        const PipelineStats st = pipeline_->stats();
        std::vector<Item> whole;
        double totalBytes = 0;
        for (auto& track : tl.videoTracks())
            for (size_t ci = 0; ci < track->clips_.size(); ++ci) {
                const Clip& c = *track->clips_[ci];
                if (skipHidden(c, mattes) || c.sourceType != SourceType::Video) continue;
                const VideoInfo* vi = pipeline_->info(SourceKey(c.sourceId));
                if (!vi || vi->fps <= 0) continue;
                const TimeUs frameUs = TimeUs(1e6 / vi->fps);
                const auto [a, b] = visibleSpan(*track, ci);
                const double frames = double(b - a) / double(frameUs);
                totalBytes += frames * double(vi->width) * double(vi->height) * 1.5;
                const TimeUs s0 = c.frameAt(a).sourcePts, s1 = c.frameAt(b - 1).sourcePts;
                whole.push_back({INT64_MAX / 2 + a, DecodeWant{SourceKey(c.sourceId), std::min(s0, s1), std::max(s0, s1) + frameUs}});
            }
        if (totalBytes <= double(st.budget) * 0.6) items.insert(items.end(), whole.begin(), whole.end());
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.needAt < y.needAt; });
    std::vector<DecodeWant> wants;
    wants.reserve(items.size());
    for (auto& i : items) wants.push_back(i.w);
    pipeline_->schedule(std::move(wants));
}


void DesktopRenderer::reclaim(bool block) {
    if (pending_.empty()) return;
    if (block) sync_.cpuWait(pending_.back().second);
    const uint64_t done = sync_.completed();
    auto it = pending_.begin();
    while (it != pending_.end() && it->second <= done) { ctx_->freeCmd(it->first); ++it; }
    pending_.erase(pending_.begin(), it);
}

uint64_t DesktopRenderer::render(const Timeline& tl, TimeUs t) {
    if (!ready_ || ctx_->deviceLost()) return 0;
    // Nunca más fotogramas en vuelo que juegos de descriptores: si la GPU va
    // atrasada, se espera al más antiguo antes de reutilizar su juego.
    reclaim(false);
    while (pending_.size() >= kFramesInFlight - 1) {
        sync_.cpuWait(pending_.front().second);
        reclaim(false);
    }
    if (frame_ % 240 == 239) pruneClipTextures();
    // Precomposiciones visibles en t: se dibujan antes (cada una en su propio dibujante).
    nestedFrames_.clear();
    if (isNested_ && nestedRender_) {
        const auto mattes = usedAsMatte(tl);   // una precomposición oculta usada como mate también se dibuja
        for (auto& track : tl.videoTracks())
            for (size_t ci = 0; ci < track->clips_.size(); ++ci) {
                const Clip& c = *track->clips_[ci];
                if (skipHidden(c, mattes) || !isNested_(c.sourceId)) continue;
                const auto span = visibleSpan(*track, ci);
                if (t < span.first || t >= span.second) continue;
                SourceFrame f;
                if (nestedRender_(c.sourceId, c.frameAt(t).sourcePts, renderer_.width(), renderer_.height(), &f))
                    nestedFrames_[c.id] = f;
            }
    }
    pool_.beginFrame(frame_++ % kFramesInFlight);
    VkCommandBuffer cmd = renderer_.render(tl, t, pool_, provider_);
    vkEndCommandBuffer(cmd);

    const uint64_t value = sync_.next();
    VkTimelineSemaphoreSubmitInfo ts{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    ts.signalSemaphoreValueCount = 1;
    ts.pSignalSemaphoreValues = &value;
    VkSemaphore sem = sync_.sem();
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.pNext = &ts;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &sem;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    {   // El ENVÍO de fotogramas bajo el cerrojo del envío: el visor y la
        // cola de exportación piden la misma cola (externo-sincronizada según
        // el spec). El dibujo entero lo reparten con su relevo (GpuGate del
        // motor), no con esto.
        const auto envio = ctx_->submitLock();
        if (!ctx_->checkResult(vkQueueSubmit(ctx_->gfxQueue(), 1, &si, VK_NULL_HANDLE), "DesktopRenderer::render")) {
            ctx_->freeCmd(cmd);
            return 0;
        }
    }
    pending_.emplace_back(cmd, value);
    return value;
}

bool DesktopRenderer::wait(uint64_t value) {
    if (!ready_ || value == 0) return false;
    const bool ok = sync_.cpuWait(value);
    reclaim(false);
    return ok;
}

bool DesktopRenderer::resize(uint32_t w, uint32_t h) {
    if (!ready_ || (w == renderer_.width() && h == renderer_.height())) return ready_;
    return recreate(w, h);
}

// Rehace el dibujante (con el formato del lienzo que haya ahora mismo).
bool DesktopRenderer::recreate(uint32_t w, uint32_t h) {
    vkDeviceWaitIdle(ctx_->device());
    reclaim(false);
    // Los programas del compositor ligados a samplers YCbCr se rehacen solos.
    for (auto& kv : clipTex_) if (kv.second->yuv.sampler()) renderer_.compositor().releaseProgram(kv.second->yuv.sampler());
    renderer_.destroy();
    auto vs = loadSpv(&assets_, "shaders/compositor.vert.spv");
    auto fs = loadSpv(&assets_, "shaders/copy.frag.spv");
    auto camFs = loadSpv(&assets_, "shaders/copy_camera.frag.spv");
    auto pathVs = loadSpv(&assets_, "shaders/path.vert.spv");
    auto pathFs = loadSpv(&assets_, "shaders/path.frag.spv");
    auto meshVs = loadSpv(&assets_, "shaders/mesh3d.vert.spv");
    auto meshFs = loadSpv(&assets_, "shaders/mesh3d.frag.spv");
    auto meshShadowVs = loadSpv(&assets_, "shaders/mesh3d_shadow.vert.spv");
    auto meshShadowFs = loadSpv(&assets_, "shaders/mesh3d_shadow.frag.spv");
    if (!renderer_.init(*ctx_, w, h, vs.data(), vs.size() * 4, fs.data(), fs.size() * 4,
                        pathVs.empty() ? nullptr : pathVs.data(), pathVs.size() * 4,
                        pathFs.empty() ? nullptr : pathFs.data(), pathFs.size() * 4,
                        camFs.empty() ? nullptr : camFs.data(), camFs.size() * 4,
                        meshVs.empty() ? nullptr : meshVs.data(), meshVs.size() * 4,
                        meshFs.empty() ? nullptr : meshFs.data(), meshFs.size() * 4,
                        meshShadowVs.empty() ? nullptr : meshShadowVs.data(), meshShadowVs.size() * 4,
                        meshShadowFs.empty() ? nullptr : meshShadowFs.data(), meshShadowFs.size() * 4)) {
        LOGE("FrameRenderer falló al cambiar a %ux%u", w, h);
        ready_ = false;
        return false;
    }
    return true;
}

void DesktopRenderer::setFloatWorkspace(bool on) {
    if (renderer_.floatWorkspace() == on) return;
    renderer_.setFloatWorkspace(on);
    if (ready_) recreate(renderer_.width(), renderer_.height());
}

void DesktopRenderer::shutdown() {
    if (!ctx_) return;
    if (ctx_->device() != VK_NULL_HANDLE) vkDeviceWaitIdle(ctx_->device());
    for (auto& p : pending_) ctx_->freeCmd(p.first);
    pending_.clear();
    // Fuentes y tubería: se liberan con el último dibujante que las comparte.
    if (sources_ && sources_.use_count() == 1) {
        std::lock_guard lk(sources_->mtx);
        sources_->map.clear();
    }
    sources_.reset();
    if (pipeline_ && pipeline_.use_count() == 1) pipeline_->stop();   // ningún hilo de precarga sigue leyendo
    if (ready_) for (auto& kv : clipTex_)
        if (kv.second->yuv.sampler()) renderer_.compositor().releaseProgram(kv.second->yuv.sampler());
    clipTex_.clear();
    pipeline_.reset();
    if (ready_) {
        renderer_.destroy();
        pool_.destroy();
        sync_.destroy();
        if (liveRenderers_.fetch_sub(1, std::memory_order_acq_rel) == 1) GpuEffectNode::destroySharedPrograms(*ctx_);
    }
    ready_ = false;
    ctx_ = nullptr;
}

// ── Imágenes de prueba ──────────────────────────────────────────────────────
static void put(std::vector<uint8_t>& px, uint32_t w, uint32_t x, uint32_t y,
                float r, float g, float b, float a = 1.f) {
    auto q = [](float v) { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
    uint8_t* p = &px[(size_t(y) * w + x) * 4];
    p[0] = q(r * a); p[1] = q(g * a); p[2] = q(b * a); p[3] = q(a); // premultiplicado
}

std::vector<uint8_t> makeTestCard(uint32_t w, uint32_t h) {
    std::vector<uint8_t> px(size_t(w) * h * 4);
    static const float bars[7][3] = {{.75f,.75f,.75f},{.75f,.75f,0},{0,.75f,.75f},{0,.75f,0},
                                     {.75f,0,.75f},{.75f,0,0},{0,0,.75f}};
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const float u = (x + .5f) / w, v = (y + .5f) / h;
            float r, g, b;
            if (v < 0.58f) {                         // barras de color
                const int i = std::min(6, int(u * 7));
                r = bars[i][0]; g = bars[i][1]; b = bars[i][2];
            } else if (v < 0.72f) {                  // rampa de grises
                r = g = b = u;
            } else if (v < 0.86f) {                  // rampa de tono
                const float hh = u * 6.f; const float f = hh - std::floor(hh);
                switch (int(hh) % 6) {
                    case 0: r = 1; g = f; b = 0; break;     case 1: r = 1 - f; g = 1; b = 0; break;
                    case 2: r = 0; g = 1; b = f; break;     case 3: r = 0; g = 1 - f; b = 1; break;
                    case 4: r = f; g = 0; b = 1; break;     default: r = 1; g = 0; b = 1 - f; break;
                }
            } else {                                 // damero fino (nitidez)
                const bool on = ((x / 8) + (y / 8)) % 2 == 0;
                r = g = b = on ? 0.9f : 0.1f;
            }
            // círculo central y cruz: delatan estiramientos y giros
            const float dx = (u - .5f) * float(w) / float(h), dy = v - .5f;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (std::fabs(d - 0.36f) < 0.004f) { r = g = b = 1; }
            if ((std::fabs(u - .5f) < 0.0015f || std::fabs(v - .5f) < 0.0025f) && d < 0.36f) { r = g = b = 1; }
            if (d < 0.05f) { r = 0.20f; g = 0.90f; b = 0.63f; } // esmeralda de marca
            put(px, w, x, y, r, g, b);
        }
    }
    return px;
}

std::vector<uint8_t> makeOverlayBadge(uint32_t w, uint32_t h) {
    std::vector<uint8_t> px(size_t(w) * h * 4);
    const float rad = 0.16f * std::min(w, h);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            // rectángulo redondeado con borde suave
            const float cx = std::max(std::max(rad - float(x), float(x) - (float(w) - 1 - rad)), 0.f);
            const float cy = std::max(std::max(rad - float(y), float(y) - (float(h) - 1 - rad)), 0.f);
            const float dist = std::sqrt(cx * cx + cy * cy) - rad;
            const float alpha = std::clamp(0.5f - dist, 0.f, 1.f);
            const float u = (x + .5f) / w, v = (y + .5f) / h;
            float r = 0.545f + 0.1f * v, g = 0.36f, b = 0.96f;          // violeta
            const float edge = std::clamp(-dist / 6.f, 0.f, 1.f);
            if (edge < 1.f) { r = 0.20f; g = 0.90f; b = 0.63f; }          // filete esmeralda
            const bool stripe = std::fmod(u * 6.f + v * 2.f, 1.f) < 0.5f;
            if (edge >= 1.f && stripe) { r *= 0.82f; g *= 0.82f; b *= 0.82f; }
            put(px, w, x, y, r, g, b, alpha * 0.92f);
        }
    }
    return px;
}

} // namespace dcore::desktop
