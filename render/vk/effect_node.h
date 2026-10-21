#pragma once
#include "gpu_image.h"
#include "descriptor_pool.h"
#include "../../core/timeline/property.h"
#include "../../core/time/time.h"
#include <vector>
#include <string>
#include <memory>
#include <unordered_map>
#include <utility>
#include <limits>

namespace dcore {

// Efecto GPU = pipeline fragment + push constants keyframeados.
// Params Property<float> registrados por nombre → clone/serialización genérica.
//
// Los objetos GPU (pipeline/layout/dsl/sampler) se comparten por typeName_ en
// un cache estático: 10 clips con "color_grade" comparten 1 pipeline, no 10.
// Solo los Property<float> (estado de animación) son por-instancia.
class EffectNode {
public:
    virtual ~EffectNode();

    // vsAsset/fsAsset: rutas dentro de assets/ (ej. "shaders/fullscreen.vert.spv").
    // Se leen del APK SOLO si el pipeline de typeName aún no existe en el cache
    // compartido — evita releer SPIR-V del disco en cada clone() (cada COW-copy
    // de la timeline, disparada por CUALQUIER edición, incluido cada tick de un
    // slider de parámetro).
    // extraCombinedSamplers: la mayoría de los efectos usan solo binding=0
    // (inputTex). Efectos que necesitan una textura auxiliar propia (ej.
    // CurvesEffect y su LUT horneada) piden N bindings extra (1..N), mismo
    // sampler compartido — ver CurvesEffect::apply() para cómo se llenan.
    bool init(VulkanContext& ctx,
              const char* vsAsset, const char* fsAsset,
              size_t pushSize, const char* typeName,
              uint32_t extraCombinedSamplers = 0,
              const char* sharedProgramKey = nullptr);

    virtual void fillParams(TimeUs t, void* outBlock) = 0;

    // ping-pong: lee in, escribe out. Virtual: blur lo sobreescribe (2 pasadas).
    virtual void apply(VkCommandBuffer cmd, GpuImage& in, GpuImage& out,
                       DescriptorPool& pool, TimeUs t);

    // clone via EffectRegistry por typeName_ + copia de params por nombre
    virtual std::unique_ptr<EffectNode> clone() const;

    void addParam(const char* name, Property<float>* p);
    const std::unordered_map<std::string, Property<float>*>& params() const { return params_; }
    const std::string& typeName() const { return typeName_; }

    // Fase B (efectos "pintados a mano" estilo AuraCore): ventana de tiempo
    // ABSOLUTA de timeline en la que el efecto está activo. Default = todo
    // el rango representable (uint64 max) — un efecto agregado por
    // addEffectToClip() de la forma normal NUNCA se restringe, se comporta
    // exactamente igual que antes de que existiera esto. Solo
    // beginEffectRegion/extendEffectRegion (ver Engine) angostan la ventana.
    // Fuera de la ventana, FrameRenderer hace passthrough (copia sin aplicar
    // el shader del efecto) en vez de saltar la capa entera.
    TimeUs regionStartUs = 0;
    TimeUs regionEndUs = std::numeric_limits<TimeUs>::max();
    bool activeAt(TimeUs t) const { return t >= regionStartUs && t <= regionEndUs; }
    // Identifica una pincelada entre begin/extend/finalize (ver Engine). 0 =
    // no es un efecto pintado a mano (el caso normal, addEffectToClip). El
    // id lo genera Kotlin (contador simple), no el engine — evita necesitar
    // una llamada síncrona bloqueante solo para devolver un id nuevo.
    uint32_t regionId = 0;
    // Archivo externo que usa el efecto (p. ej. la LUT .cube de "lut"). Se
    // guarda en el proyecto y lo carga la plataforma (escritorio: preview_worker).
    std::string assetPath;

    // Hook opcional para efectos cuyo estado no es un Property<float> escalar
    // (ej. CurvesEffect: una curva es una lista de N puntos). Default no-op
    // que devuelve false — el caller (Engine::setClipCurve) usa el valor de
    // retorno para saber si el efecto encontrado realmente entendió el
    // pedido, en vez de asumir dynamic_cast o exponer la subclase concreta
    // fuera de catalog.cpp.
    virtual bool setCurvePoints(int /*channel*/, std::vector<std::pair<float, float>> /*points*/) {
        return false;
    }

    // Contraparte de lectura de setCurvePoints, para serialización
    // (project_io.cpp): CurvesEffect no guarda su estado en Property<float>
    // (ver comentario en catalog.cpp), así que sin este hook los puntos de
    // la curva se perdían al guardar el proyecto — el fx quedaba en el JSON
    // con "params": {} y al recargar volvía a la curva identidad por
    // defecto. Default no-op false para todos los demás efectos.
    virtual bool getCurvePoints(int /*channel*/, std::vector<std::pair<float, float>>* /*outPoints*/) const {
        return false;
    }

    // Fase U (LUT real, mismo patrón que setCurvePoints arriba): hook para
    // LutEffect, cuyo estado (la imagen "identity strip" importada por el
    // usuario) tampoco es un Property<float> escalar. rgba: bytes RGBA8888
    // width*height*4. Devuelve false si el efecto encontrado no es un LUT
    // (mismo criterio: el caller usa el retorno para loguear en vez de
    // asumir dynamic_cast).
    virtual bool setLutImage(const std::vector<uint8_t>& /*rgba*/, uint32_t /*w*/, uint32_t /*h*/) {
        return false;
    }

    // Hook para MaskCompositeEffect (Fase C): default no-op para todos los
    // demás efectos. FrameRenderer es el único caller — le inyecta la vista
    // de la capa-máscara (frame ya materializado de OTRO clip) justo antes
    // de llamar apply(). Ver catalog.cpp/MaskCompositeEffect.
    virtual void setMaskView(VkImageView /*view*/, VkSampler /*sampler*/) {}

    // Destruye TODOS los pipelines/dsl/sampler compartidos. Llamar UNA vez en
    // el shutdown del engine, después de que no queden EffectNode vivos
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
    bool isValid() const { return prog_ != nullptr && prog_->pipeline != VK_NULL_HANDLE; }

    // Solo para los efectos desconocidos (ver UnknownEffect): fija el nombre
    // de tipo sin tocar la GPU.
    void setTypeName(std::string name) { typeName_ = std::move(name); }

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
    std::string typeName_;
    std::unordered_map<std::string, Property<float>*> params_;

    static constexpr size_t kMaxPush = 128; // mínimo garantizado por spec

private:
    // node-based (unordered_map): insertar nuevas entradas NO invalida
    // punteros/referencias a entries existentes → prog_ sigue siendo válido
    // aunque se registren más tipos de efecto después.
    static std::unordered_map<std::string, GpuProgram>& programCache();
};

// Efecto que esta versión de la aplicación no conoce: el proyecto lo
// referencia (guardado por una versión más nueva, o un efecto retirado) pero
// el catálogo no lo tiene.
//
// Antes, cargar un proyecto así FALLABA ENTERO: project_io lanzaba y la
// persona perdía el proyecto completo por un efecto que no reconhecía. Ahora
// el efecto se conserva tal cual (tipo, parámetros, región) y no hace nada al
// renderizar: si más adelante se abre con una versión que conoce el efecto,
// vuelve a funcionar. Es el mismo criterio que usa EffectCraft.
//
// Patrón tomado de crates/project/src/lib.rs (upgrade_effects): un efecto
// desconocido se conserva verbatim, sin tocar.
class UnknownEffect : public EffectNode {
public:
    explicit UnknownEffect(const char* typeName);
    void fillParams(TimeUs t, void* outBlock) override { (void)t; (void)outBlock; }
    std::unique_ptr<EffectNode> clone() const override;

    // Declara un parámetro que el catálogo no conoce (viene del JSON).
    Property<float>& unknownParam(const std::string& name);

private:
    // Los parámetros que el catálogo no declara los posee este nodo: el
    // mapa de la base guarda punteros a ellos.
    std::unordered_map<std::string, std::unique_ptr<Property<float>>> owned_;
};

} // namespace dcore
