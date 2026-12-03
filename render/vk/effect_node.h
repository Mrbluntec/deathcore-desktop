#pragma once
// ESCRITORIO · Efecto (parte de GPU).
//
// La clase GpuEffectNode une la parte de DATOS (core/timeline/effect_node.h,
// sin Vulkan) con el pipeline, los descriptor sets y el apply(). Los
// efectos concretos del catálogo (render/effects/catalog.cpp) derivan de
// aquí.
//
// Separar las dos mitades es lo que permite que el núcleo (línea de tiempo,
// proyecto, deshacer) no dependa de Vulkan: compila sin el SDK y se puede
// probar en cualquier máquina, con o sin GPU.
#include "../../core/timeline/effect_node.h"
#include "gpu_image.h"
#include "descriptor_pool.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace dcore {

// Lo que el dibujante le cuenta al efecto sobre el fotograma que se está
// dibujando. NO son parámetros animables: son datos del instante.
//
//   · el instante de la línea de tiempo y el pedido a la fuente;
//   · la cadencia de la fuente (la rejilla de fotogramas);
//   · la posición DENTRO del fotograma (0..1): la sabe el dibujante, y es
//     lo que el Timewarp necesita para mezclar el fotograma actual con el
//     vecino;
//   · el tamaño del lienzo (el efecto lo necesita para pasar de píxeles a
//     coordenadas de textura).
struct FrameContext {
    TimeUs timelineUs = 0;
    TimeUs clipStartUs = 0;
    TimeUs sourceUs = 0;
    double sourceFps = 0;
    float fraction = 0.f;
    uint32_t width = 0, height = 0;
    // La segunda textura del efecto (la que no es su entrada): el Timewarp
    // la usa para el fotograma VECINO, que el dibujante le pide al
    // decodificador.
    //
    // Va AQUÍ y no en el efecto a propósito: el mismo efecto puede estar en
    // dos capas a la vez (y el visor y la exportación dibujan a la vez), así
    // que su estado NO puede vivir en el nodo del efecto: sería una carrera.
    VkImageView auxView = VK_NULL_HANDLE;
    VkSampler auxSampler = VK_NULL_HANDLE;
};

// Efecto GPU = pipeline fragment + push constants keyframeados.
// Params Property<float> registrados por nombre → clone/serialización genérica.
//
// Los objetos GPU (pipeline/layout/dsl/sampler) se comparten por typeName_ en
// un cache estático: 10 clips con "color_grade" comparten 1 pipeline, no 10.
// Solo los Property<float> (estado de animación) son por-instancia.
class GpuEffectNode : public EffectNode {
public:
    ~GpuEffectNode() override;

    // vsAsset/fsAsset: rutas dentro de assets/ (ej. "shaders/fullscreen.vert.spv").
    // Se leen del APK SOLO si el pipeline de typeName aún no existe en el cache
    // compartido — evita releer SPIR-V del disco en cada clone() (cada COW-copy
    // de la timeline, disparada por CUALQUIER edición, incluido cada tick de un
    // slider de parámetro).
    // extraCombinedSamplers: la mayoría de los efectos usan solo binding=0
    // (inputTex). Efectos que necesitan una textura auxiliar propia (ej.
    // CurvesEffect y su LUT horneada) piden N bindings extra (1..N), mismo
    // sampler compartido — ver CurvesEffect::apply() para cómo se llenan.
    // colorFormat: el formato del attachment donde escribe el efecto. Si se
    // deja sin definir, se usa el del espacio de trabajo (RGBA8 o RGBA16F).
    // El pasado de display, por ejemplo, escribe en un destino de 8 bits
    // aunque el lienzo de trabajo sea flotante.
    bool init(VulkanContext& ctx,
              const char* vsAsset, const char* fsAsset,
              size_t pushSize, const char* typeName,
              uint32_t extraCombinedSamplers = 0,
              const char* sharedProgramKey = nullptr,
              VkFormat colorFormat = VK_FORMAT_UNDEFINED);

    // ping-pong: lee in, escribe out. Virtual: blur lo sobreescribe (2 pasadas).
    virtual void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                       DescriptorPool& pool, TimeUs t);

    // clone via EffectRegistry por typeName_ + copia de params por nombre
    std::unique_ptr<EffectNode> clone() const override;

    // Hook para efectos que necesitan una segunda textura (el mate, el
    // fondo de la fusión por shader). Es de GPU porque lleva un VkImageView.
    virtual void setMaskView(VkImageView /*view*/, VkSampler /*sampler*/) {}

    // Aplica el efecto con el contexto del fotograma (el instante, la
    // cadencia de la fuente, la posición dentro del fotograma, la segunda
    // textura). El contexto NO es del efecto: es del fotograma que se está
    // dibujando, y el mismo efecto puede estar en varias capas a la vez (y
    // el visor y la exportación dibujan a la vez) — por eso viaja como
    // argumento y no como estado del nodo.
    //
    // El defecto delega en apply(): los efectos que no lo necesitan no
    // tienen que tocar nada.
    virtual void applyWithContext(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                                  DescriptorPool& pool, TimeUs t, const FrameContext& /*ctx*/) {
        apply(cmd, in, out, pool, t);
    }

    // ¿Este efecto necesita el fotograma VECINO del que se está dibujando?
    // Si lo necesita, el dibujante se lo pide al decodificador y se lo pasa
    // con setAuxView. Solo el Timewarp (y los efectos de tiempo que vengan)
    // lo piden: el resto no paga el decodificación extra.
    virtual bool needsNeighbourFrame() const { return false; }

    // Destruye TODOS los pipelines/dsl/sampler compartidos. Llamar UNA vez en
    // el shutdown del engine, después de que no queden nodos vivos
    // (fxChains destruidas) y antes de destruir el VkDevice.
    static void destroySharedPrograms(VulkanContext& ctx);

    // Passthrough de emergencia cuando el DescriptorPool se agota (64 sets/
    // frame): copia in→out sin procesar (blit). Degradación elegante — nunca
    // vkUpdateDescriptorSets con dstSet=NULL (UB). Todas las subclases con
    // apply() propio deben usarla tras un alloc fallido.
    void fallbackCopy(VkCommandBuffer cmd, GpuImage& in, GpuImage& out);

    // Pipeline realmente compilada y usable. init() puede fallar SILENCIOSO
    // (SPIR-V ausente/corrupto, driver sin recursos): el constructor de cada
    // efecto no lanza, así que un nodo con prog_==nullptr termina en la
    // fxChain. apply() sin esta guarda era un SIGSEGV garantizado en el
    // primer frame que renderizara el efecto (null deref en prog_->dsl).
    // Los callers deben descartar nodos inválidos (Engine::addEffectToClip)
    // y los apply() deben degradar a fallbackCopy si llega uno.
    bool isValid() const override { return prog_ != nullptr && prog_->pipeline != VK_NULL_HANDLE; }

protected:
    // Handles GPU de un tipo de efecto; vive en programCache(), no-owning
    // desde la perspectiva de cada EffectNode instancia.
    struct GpuProgram {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        size_t pushSize = 0;
    };

    VulkanContext* ctx_ = nullptr;
    GpuProgram* prog_ = nullptr; // puntero estable al entry del cache (ver nota abajo)

    static constexpr size_t kMaxPush = 128; // mínimo garantizado por spec

private:
    // node-based (unordered_map): insertar nuevas entradas NO invalida
    // punteros/referencias a entries existentes → prog_ sigue siendo válido
    // aunque se registren más tipos de efecto después.
    //
    // PROTEGIDO: los efectos con pipeline a medida (las partículas, cuyo
    // DSL lleva un storage buffer que init() no sabe crear) meten su
    // programa en ESTE caché — misma clave "tipo#formato", misma limpieza
    // central en destroySharedPrograms().
protected:
    static std::unordered_map<std::string, GpuProgram>& programCache();
};

} // namespace dcore
