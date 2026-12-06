#pragma once
#include "vk/compositor.h"
#include "vk/descriptor_pool.h"
#include "vk/timeline_sync.h"
#include "vk/gpu_image.h"
#include "vk/effect_node.h"
#include "effects/effect_registry.h"
#include "frame_history.h"
#include "vk/path_renderer.h"
#include "vk/mesh3d_renderer.h"
#include "../core/timeline/timeline.h"
#include "../core/timeline/transform_world.h"
#include "../core/graphics/shape.h"
#include "../core/graphics/scene3d.h"
#include "../core/util/thread_pool.h"
#include <functional>
#include <memory>
#include <map>
#include <unordered_map>
#include <string>
#include <vector>

struct AHardwareBuffer; // ESCRITORIO: solo el nombre; en escritorio siempre es nullptr

namespace dcore {

// Abstracción de fuente: quién provee el frame decodificado (engine lo implementa
// con CodecManager + AhwbImage). Desacopla render de media.
struct SourceFrame {
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;   // ycbcr inmutable si viene del decoder
    VkImage image = VK_NULL_HANDLE;       // para barreras de layout (AHB importado)
    AHardwareBuffer* ahb = nullptr;       // para tracking de lifetime (engine)
    uint32_t srcW = 0, srcH = 0;          // dims reales del frame → aspect fit
    int32_t rotationDeg = 0;              // metadata de rotación del contenedor (0/90/180/270)
    // La cadencia de la FUENTE (0 si no se sabe: imágenes, formas, texto).
    // La necesita el historial de fotogramas para saber dónde caen los
    // fotogramas y qué vecino hay que pedir (el Timewarp).
    double fps = 0;
    // Las FORMAS de la capa (si la fuente es una forma): su geometría y su
    // estilo, ya calculados para este instante ✓. La imagen las dibuja el
    // propio renderizador en la GPU (con el rasterizador de caminos ✓, el
    // mismo que las máscaras ✓): la app no pinta píxeles, solo caminos ✓.
    std::shared_ptr<const std::vector<ShapeDraw>> shapes;
    // Escena 3D unificada (mallas glTF/OBJ/primitivas, luces AE y cámara 3D):
    // cuando está presente y Mesh3DRenderer está activo, la capa se rasteriza
    // directamente en GPU compartiendo profundidad D32 con las capas planas 3D.
    std::shared_ptr<const Scene3DFrame> scene3d;
};
using SourceProvider = std::function<SourceFrame(const FrameRequest&)>;

// Una máscara vectorial de capa para la GPU: el camino (en el espacio de la
// composición) y su estilo.
struct GpuMask {
    Path path;
    int compW = 0, compH = 0;
    float feather = 0.f;      // difuminado del borde (px de la composición)
    float expansion = 0.f;    // engorde (positivo) o adelgazamiento
    float opacity = 1.f;      // 0..1
    bool inverted = false;    // invertir la máscara
    int mode = 0;             // 0 sumar · 1 restar · 2 intersecar · 3 diferencia
    // El desplazamiento de la máscara para ESTE fotograma (píxeles de la
    // composición ✓): es lo que el seguimiento escribe y el publicador
    // evalúa por cabezal ✓; sin él, 0 (máscara estática ✓).
    float offX = 0.f, offY = 0.f;

    // El PLANO PROPIO de la máscara (fase 4 · máscaras 3D ✓): su
    // desplazamiento en Z y sus giros, RELATIVOS a la capa ✓. Con los tres a
    // cero, la máscara está en el plano de la capa ✓ (lo de siempre ✓).
    //
    // Los evaluates ya vienen por cabezal ✓ (los publica el worker ✓).
    float posZ = 0.f, rotXDeg = 0.f, rotYDeg = 0.f;
    // ¿La máscara tiene plano propio? (Si no, se recorta como siempre ✓.)
    bool hasOwnPlane = false;
};

class FrameRenderer {
public:
    bool init(VulkanContext& ctx, uint32_t w, uint32_t h,
              const uint32_t* compVs, size_t compVsSize,
              const uint32_t* compFs, size_t compFsSize,
              // Los shaders del CAMINO (path.vert / path.frag). Si no se pasan,
              // el renderizador de caminos no se crea y las máscaras
              // vectoriales se siguen rasterizando en CPU (el plan B).
              const uint32_t* pathVs = nullptr, size_t pathVsSize = 0,
              const uint32_t* pathFs = nullptr, size_t pathFsSize = 0,
              // El shader de la MEZCLA EN EL ESPACIO DE LA CÁMARA
              // (copy_camera.frag ✓): sin él, las capas 3D con fusión se
              // dibujan en el espacio de la pantalla ✓.
              const uint32_t* camFs = nullptr, size_t camFsSize = 0,
              // Shaders del renderizador de mallas 3D (mesh3d.*.spv).
              const uint32_t* meshVs = nullptr, size_t meshVsSize = 0,
              const uint32_t* meshFs = nullptr, size_t meshFsSize = 0,
              const uint32_t* meshShadowVs = nullptr, size_t meshShadowVsSize = 0,
              const uint32_t* meshShadowFs = nullptr, size_t meshShadowFsSize = 0);
    void destroy();

    // Nombre de la GPU con la que se está dibujando (lo elige el motor: la
    // mejor de la máquina). Lo muestra el panel de preferencias.
    std::string gpuName() const { return ctx_ ? std::string(ctx_->gpuProperties().deviceName) : std::string(); }

    // Render completo de un instante: tracks → FX chains → composite.
    // NO submitea: devuelve cmd grabado; el caller decide sync (preview/export).
    // reuseCmd: command buffer ya reseteado y en estado "recording" (vía
    // VulkanContext::resetOneShot) que el caller quiere reciclar en vez de
    // pedir uno nuevo -- ver Engine::freeCmdPool_. VK_NULL_HANDLE (default)
    // preserva el comportamiento anterior: asigna uno nuevo internamente.
    VkCommandBuffer render(const Timeline& tl, TimeUs t, DescriptorPool& pool,
                           SourceProvider& provider,
                           VkCommandBuffer reuseCmd = VK_NULL_HANDLE);

    // El lienzo que hay que mostrar: el de trabajo, o el pasado por el
    //|display transform| si el proyecto es HDR (PQ/HLG).
    GpuImage& target() { return displayWide_ && displayWideTarget_.image ? displayWideTarget_
                           : (displayActive_ ? displayTarget_ : finalTarget_); }
    // El lienzo de TRABAJO (antes del pasado de display): es el que lleva
    // los valores en float. La exportación lo lee para no perder precisión.
    GpuImage& workspaceTarget() { return finalTarget_; }
    // Curva de transferencia del proyecto (0 = sRGB/BT.709, 1 = PQ, 2 = HLG).
    // Con PQ o HLG, el lienzo se convierte al espacio de la pantalla antes de
    // mostrarlo o exportarlo (si no, se ve lavado).
    void setDisplayTransfer(int transfer) { displayTrc_ = transfer; }
    // Destino de display de 16 bits para exportar a 10 bits (RGBA16 UNORM).
    // El lienzo flotante no se puede leer a la CPU en MoltenVK.
    void setWideDisplay(bool on) { displayWide_ = on; }
    // La máscara vectorial de una capa: el medio con el dibujo del camino
    // (la app lo rasteriza ✓). El compositor recorta el alfa de la capa con
    // él, como en After Effects ✓.
    void setClipMask(ClipId clip, SourceId src) { clipMasks_[clip] = src; }
    // Quita la máscara de una capa (la de imagen y la de camino).
    void removeClipMask(ClipId clip) {
        clipMasks_.erase(clip);
        clipMaskPaths_.erase(clip);
    }
    // ¿Hay rasterizador de caminos? (si no, las máscaras se rasterizan en
    // CPU ✓).
    bool pathRendererReady() const { return pathRenderer_.ready(); }
    bool meshRendererReady() const { return meshRenderer_.isValid(); }
    // Las máscaras vectoriales de una capa, EN ORDEN, como caminos: las dibuja
    // el propio renderizador en la GPU (con MSAA ✓) a la resolución de SU
    // lienzo — la del visor o la de la exportación ✓ — y las combina según
    // el modo de cada una (sumar, restar, intersecar, diferencia), como en
    // After Effects. El camino viene en el espacio de la COMPOSICIÓN
    // (compW×compH, origen arriba a la izquierda) y aquí se escala.
    void setClipMaskPaths(ClipId clip, std::vector<GpuMask> masks) {
        if (masks.empty()) clipMaskPaths_.erase(clip);
        else clipMaskPaths_[clip] = std::move(masks);
    }
    // Copia las máscaras de otro renderizador: el de la exportación es otro
    // (mismo tamaño de lienzo, otro conjunto de imágenes ✓) y sin esto el
    // video salia SIN las máscaras ✗ (el visor y el archivo no coinciden ✗).
    void inheritClipMasks(const FrameRenderer& other) {
        clipMasks_ = other.clipMasks_;
        // Las máscaras que se dibujan en la GPU también se heredan: el
        // renderizador de la exportación las dibuja a SU resolución ✓ (y no
        // a la del visor, que es lo que pasaba antes ✗).
        clipMaskPaths_ = other.clipMaskPaths_;   // las mallas son de cada renderizador (su resolución)
    }
    // Espacio de trabajo flotante (HDR con margen real): el lienzo de trabajo
    // pasa a ser RGBA16F, así los valores por encima de 1.0 (las altas luces
    // de un video HDR, un resplandor, una exposición) no se recortan. Al
    // final, el pasado de display los baja a la pantalla con su mapeo de
    // tonos. Por defecto está apagado (RGBA8, como siempre).
    void setFloatWorkspace(bool on) { floatWorkspace_ = on; }
    bool floatWorkspace() const { return floatWorkspace_; }
    // El formato del lienzo de trabajo.
    VkFormat workspaceFormat() const {
        return floatWorkspace_ ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    }
    uint32_t width() const { return w_; }
    uint32_t height() const { return h_; }
    Compositor& compositor() { return compositor_; }
    // Dibuja las formas de una capa en la GPU (con el rasterizador de caminos
    // ✓ y el mismo de las máscaras ✓): el relleno y el trazo de cada parte del
    // grupo. `clip` es para las claves de las mallas (una por capa y parte ✓).
    bool drawShapes(VkCommandBuffer cmd, const std::vector<ShapeDraw>& shapes,
                    GpuImage& target, ClipId clip);
    // Efecto del pasado de display (nulo si no hace falta).
    std::unique_ptr<GpuEffectNode> displayFx_;
    GpuImage displayTarget_;
    GpuImage displayWideTarget_;
    std::unique_ptr<GpuEffectNode> displayWideFx_;
    bool displayWide_ = false;
    int displayTrc_ = 0;
    bool floatWorkspace_ = false;
    std::map<ClipId, SourceId> clipMasks_;   // máscaras vectoriales por capa (imagen)
    std::map<ClipId, std::vector<GpuMask>> clipMaskPaths_;   // máscaras vectoriales por capa (en orden)
    PathRenderer pathRenderer_;                // el rasterizador de caminos
    Mesh3DRenderer meshRenderer_;              // renderizador GPU de mallas 3D (Bloque B1-B3)
    bool displayActive_ = false;
    // Desenfoque de movimiento de las capas que lo activan: obturador (µs,
    // 180° = media duración de fotograma) y muestras (vista previa 6, exportar 16).
    void setMotionBlur(TimeUs shutterUs, int samples) { mbShutter_ = shutterUs; mbSamples_ = samples; }
    // Solo (After Effects): si la lista no está vacía, solo se dibujan esas capas.
    void setSolo(std::vector<uint32_t> ids) { solo_ = std::move(ids); }
    // Color de fondo de la composición (premultiplicado al limpiar). a = 0: transparente.
    void setBackground(float r, float g, float b, float a) { bg_[0] = r; bg_[1] = g; bg_[2] = b; bg_[3] = a; }
    float aspect() const { return w_ ? float(h_) / float(w_) : 1.f; }      // alto/ancho: el giro va en píxeles reales

private:
    VulkanContext* ctx_ = nullptr;
    Compositor compositor_;
    // Pool persistente para decodificar hasta 5 capas concurrentes sin crear
    // hilos del OS por frame (ver core/util/thread_pool.h).
    ThreadPool decodePool_;
    GpuImage pingA_, pingB_, fxFinal_, finalTarget_;
    // Sets de scratch dedicados para hasta 5 clips de video simultáneos
    // (fondo + PiPs concurrentes + transiciones). Permite aplicar cadenas de FX
    // independientes a 5 clips en el mismo frame sin aliasing de texturas.
    GpuImage pingA2_, pingB2_, fxFinal2_;
    GpuImage pingA3_, pingB3_, fxFinal3_;
    GpuImage pingA4_, pingB4_, fxFinal4_;
    GpuImage pingA5_, pingB5_, fxFinal5_;
    // Fase C: scratch dedicado para materializar el frame de la capa-máscara
    // (Clip::maskClipId) y el resultado de modularla contra la capa actual.
    // Separado de pingA2_/pingB2_/fxFinal2_ para no aliasear con el segundo
    // set de transición si algún día coinciden en el mismo frame.
    // maskScratch_: frame materializado (RGBA8) del CLIP-MÁSCARA. layerNorm_:
    // copia RGBA8 normalizada de la capa que se está modulando (necesaria
    // porque MaskCompositeEffect samplea con su propio sampler regular — no
    // puede leer directo la imagen ycbcr del decoder si el clip no tiene
    // fxChain). maskBlendOut_: resultado final, el que reemplaza a layerView.
    GpuImage maskScratch_, layerNorm_, maskBlendOut_;
    // El refinado de la máscara en la GPU (shaders/mask_refine.frag ✓): la
    // cobertura del camino pasa por un desenfoque de caja en X y otro en Y
    // (el difuminado y el engorde), y de ahí sale la máscara con su
    // opacidad y su inversión ✓.
    //   maskBlurTmp_: el desenfoque horizontal (el intermedio).
    //   maskRefined_: la máscara final (la que se aplica a la capa).
    //   maskAccum_[2]: el acumulador de las máscaras de la capa (se alternan:
    //   la máscara k lee el resultado de las anteriores y escribe en el otro).
    GpuImage maskBlurTmp_, maskRefined_, maskAccum2_;
    // La imagen de una FORMA (la dibuja el rasterizador de caminos ✓). La
    // primera forma del fotograma usa esta; las siguientes, las de
    // shapeOuts_ (una por capa, para que no se pisen ✓).
    GpuImage shapeScratch_;
    std::vector<GpuImage> shapeOuts_;
    // El efecto de refinado (lo instancia el dibujante ✓).
    std::unique_ptr<GpuEffectNode> maskRefineFx_;
    std::unique_ptr<GpuEffectNode> matteFx_;   // ESCRITORIO: mate de seguimiento (matte_composite)
    // Las salidas por capa de máscaras, mates y profundidad de campo en un
    // mismo instante: la 1.ª usa maskBlendOut_, las demás estas (se crean al
    // necesitarlas). Ver nextLayerOut en render().
    std::vector<GpuImage> layerOuts_;
    std::unique_ptr<GpuEffectNode> dofFx_;     // ESCRITORIO: profundidad de campo (dof_bokeh)
    // ESCRITORIO: modos de fusión avanzados por shader (blend_composite).
    std::unique_ptr<GpuEffectNode> blendFx_;
    GpuImage blendLayer_, blendOut_;
    VkImageUsageFlags usage_ = 0;
    TimeUs mbShutter_ = 20'000;
    int mbSamples_ = 8;
    std::vector<uint32_t> solo_;
    float bg_[4] = {0.f, 0.f, 0.f, 0.f};
    std::vector<GpuImage> mbOuts_;                 // una por capa desenfocada en el mismo instante
    void compositeVideoLayers(VkCommandBuffer cmd, DescriptorPool& pool);
    // El Z-BUFFER del 3D: reparte el rango de profundidad entre los bloques
    // de capas 3D y le da a cada capa su mapeo (z = alpha + beta·1/Z_cam).
    void setupDepth3D(VkCommandBuffer cmd);
    std::unique_ptr<GpuEffectNode> maskFx_; // MaskCompositeEffect, un solo dueño para todo el renderer
    // FIX B4: scratch EXCLUSIVO para el canal de ajuste (Effects/ColorAdjust).
    // Antes se reutilizaban pingA_/pingB_ del ping-pong de FX de capa — si
    // había un clip PiP con efectos Y un canal de ajuste activos en el mismo
    // frame, el ping-pong de la capa PiP escribía en pingA_/pingB_ mientras
    // el canal de ajuste (que corre DESPUÉS del composite, en el mismo cmd)
    // leía esas mismas imágenes ya modificadas. El resultado: la salida del
    // canal de ajuste mezclaba contenido del PiP con la imagen de ajuste
    // (corrupción visual sutil, especialmente visible con blur + color_grade).
    // adjA_/adjB_ son únicos para el canal de ajuste: no hay aliasing posible.
    GpuImage adjA_, adjB_;
    uint32_t w_ = 0, h_ = 0;

    struct RenderItem {
        Clip* clip = nullptr;
        TimeUs evalT = 0;
        float opacityMul = 1.0f;
        int filterType = 0;
        float intensity = 0.0f;
        int isIncoming = 0;
        int scratchIdx = 0;
        bool isText = false;
        // El 3D: si la capa es 3D, su profundidad en el espacio de la
        // cámara (para ordenarla ✓).
        bool is3D = false;
        float depth = 0.f;
        FrameRequest req;
        SourceFrame src;
    };
    std::vector<RenderItem> items_;               // capas activas del fotograma (reutilizado)
    struct DirectSceneEntry {
        std::shared_ptr<const Scene3DFrame> scene;
        bool hasDepthMap = false;
        float depthAlpha = 0.f;
        float depthBeta = 0.f;
    };
    std::vector<DirectSceneEntry> directScenes3D_; // escenas 3D directas con Z unificado
    std::vector<LayerInput> mbLayers_;            // muestras del desenfoque de movimiento (reutilizado)
    std::vector<LayerInput> runScratch_;          // tramo de capas entre modos por shader (reutilizado)
    std::vector<LayerInput> layers_; // capas de video
    std::vector<LayerInput> textLayers_; // capas de texto / subtítulos
    bool hasValidFrame_ = false;
    // El historial de fotogramas por capa (fase 6 · efectos de tiempo): el
    // anillo donde viven los fotogramas ya dibujados, para que un efecto
    // pueda pedir el vecino (el Timewarp los mezcla). Solo se crea para las
    // capas que de verdad lo necesitan (memoria: 3 imágenes del lienzo).
    // Se sueltan al llevar kHistoryIdleFrames dibujos sin usarse (clip borrado,
    // efecto quitado, otra composición): sin esto la VRAM solo crecía.
    static constexpr uint64_t kHistoryIdleFrames = 120;
    struct LayerHistory { GpuFrameHistory ring; uint64_t lastUse = 0; };
    std::unordered_map<ClipId, LayerHistory> histories_;
    uint64_t renderCount_ = 0;
    // El historial de una capa, creado si no existe.
    GpuFrameHistory& historyFor(ClipId clip);
};

} // namespace dcore
