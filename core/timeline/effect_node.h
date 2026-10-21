#pragma once
// ESCRITORIO · Efecto (parte de DATOS), en el núcleo.
//
// Un efecto es un shader + sus parámetros animables. Aquí vive solo la parte
// que el núcleo necesita: los parámetros (Property<float>), la ventana de
// tiempo en la que está activo, el archivo externo que usa y el tipo.
//
// La parte que habla con la GPU (pipeline, descriptor sets, apply()) vive en
// render/vk/effect_node.h, como GpuEffectNode.
//
// POR QUÉ ESTA SEPARACIÓN (auditoría 2026-10-20):
//   · antes, core/timeline/clip.h incluía render/vk/effect_node.h, que
//     arrastraba vulkan.h: el núcleo compilaba 1.245 cabeceras (el SDK de
//     Vulkan entero) y, peor, el COW de los snapshots creaba pipelines de
//     Vulkan desde dentro de la supposedly-pura capa core;
//   · ahora el núcleo no sabe qué es Vulkan, y la regla "core no depende de
//     la GPU" la hace cumplir el compilador en vez de un comentario.
//
// Patrón equivalente en EffectCraft: crates/project (datos) separado de
// crates/render (el motor que los dibuja).
#include "../time/time.h"
#include "property.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dcore {

// Efecto = datos + parámetros animables. La implementación concreta (el
// shader) es una subclase en render/.
class EffectNode {
public:
    virtual ~EffectNode();

    // Escribe los push constants del efecto en outBlock. Es parte del
    // contrato con el dibujo, pero no necesita tipos de GPU: por eso puede
    // vivir en el núcleo.
    virtual void fillParams(TimeUs t, void* outBlock) = 0;

    // Copia profunda: el efecto se clona por su tipo (el registro de
    // efectos) y los parámetros se copian por nombre.
    virtual std::unique_ptr<EffectNode> clone() const = 0;

    // ¿Este efecto se puede aplicar? En el núcleo siempre es cierto; la
    // versión con GPU lo dice según tenga pipeline compilado.
    virtual bool isValid() const { return true; }

    void addParam(const char* name, Property<float>* p);
    const std::unordered_map<std::string, Property<float>*>& params() const { return params_; }
    const std::string& typeName() const { return typeName_; }
    void setTypeName(std::string name) { typeName_ = std::move(name); }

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
    // Id del pincel (0 = un efecto agregado por addEffectToClip, el caso
    // normal). Lo genera el cliente (Kotlin).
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
    // width*height*4. Devuelve false si el efecto encontrado no es una LUT
    // (mismo criterio que el caller usa el retorno para loguear en vez de
    // asumir dynamic_cast).
    virtual bool setLutImage(const std::vector<uint8_t>& /*rgba*/, uint32_t /*w*/, uint32_t /*h*/) {
        return false;
    }

    // Declara un parámetro que este nodo posee (los que el catálogo no
    // conoce, o los de un clon genérico). El mapa de la base guarda punteros
    // a ellos.
    Property<float>& ownedParam(const std::string& name);

protected:
    std::string typeName_;
    std::unordered_map<std::string, Property<float>*> params_;
    // Los parámetros que este nodo posee (los subclasses con parámetros
    // fijos tienen los suyos como miembros y no usan este mapa).
    std::unordered_map<std::string, std::unique_ptr<Property<float>>> ownedParams_;
};

// Efecto que esta versión de la aplicación no conoce: el proyecto lo
// referencia (guardado por una versión más nueva, o un efecto retirado) pero
// el catálogo no lo tiene.
//
// Antes, cargar un proyecto así FALLABA ENTERO: project_io lanzaba y la
// persona perdía el proyecto completo por un efecto que no reconocía. Ahora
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
};

} // namespace dcore
