#pragma once
// ESCRITORIO · El renderizador de caminos en la GPU.
//
// Un camino (Bézier) se rasteriza en la GPU: el núcleo lo descompone en
// triángulos (core/graphics/path.h ✓) y aquí se dibuja con:
//
//   · STENCIL: el trazo de un camino se solapa a propósito (las uniones y los
//     remates se cruzan) y con el stencil el solape NO suma alfa: la unión
//     del trazo se calcula con la operación MAX y el color se pinta una
//     sola vez, así que el trazo queda uniforme;
//   · MSAA 4x: los bordes no se ven escalados (el resolve promedia las
//     muestras, y el alfa sale proporcional a la cobertura).
//
// Es el paso que faltaba para que las formas y las máscaras vectoriales se
// dibujen en la GPU en vez de rasterizarse en CPU.
//
// PATRÓN EQUIVALENTE EN EFFECTCRAFT:
//   crates/geom (la malla del camino: los mismos triángulos) y crates/render
//   (el rasterizador).
#include "gpu_image.h"
#include "vulkan_context.h"
#include "../../core/graphics/path.h"
#include <cstdint>
#include <vector>

namespace dcore {

class PathRenderer {
public:
    PathRenderer() = default;
    ~PathRenderer() { destroy(); }
    PathRenderer(const PathRenderer&) = delete;
    PathRenderer& operator=(const PathRenderer&) = delete;

    // El lienzo (w×h) donde se dibuja, y el formato del destino (RGBA8).
    // vsSpv/fsSpv: los shaders del camino (path.vert / path.frag).
    bool init(VulkanContext& ctx, uint32_t w, uint32_t h, VkFormat colorFormat,
              const uint32_t* vsSpv, size_t vsSize, const uint32_t* fsSpv, size_t fsSize);
    void destroy();

    bool ready() const { return pipeFillStencil_ != VK_NULL_HANDLE; }

    // Sube la malla del camino (los triángulos del relleno y los del trazo,
    // en el mismo búfer: el relleno primero).
    bool uploadMesh(const PathMesh& mesh);

    // Dibuja el camino en `target` (RGBA8, del tamaño del lienzo).
    //
    // Los colores van PREMULTIPLICADOS (como todo el compositor): [r,g,b,a].
    //   · fill:   el color del relleno (a = 0 → sin relleno)
    //   · stroke: el color del trazo (a = 0 → sin trazo)
    // `strokeWidth` es el ancho del trazo en píxeles (≤ 0 → sin trazo).
    //
    // El destino se SOBREESCRIBE (no se mezcla con lo que hubiera): el
    // camino se dibuja sobre un lienzo limpio.
    bool draw(VkCommandBuffer cmd, GpuImage& target,
              const float fill[4], const float stroke[4], float strokeWidth);

    // La malla que hay subida (para saber si hay que volver a subirla).
    const PathMesh& mesh() const { return mesh_; }

private:
    bool createPipelines(const uint32_t* vsSpv, size_t vsSize,
                         const uint32_t* fsSpv, size_t fsSize);
    bool createImages();
    void destroyBuffers();

    VulkanContext* ctx_ = nullptr;
    uint32_t w_ = 0, h_ = 0;
    VkFormat colorFormat_ = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat stencilFormat_ = VK_FORMAT_S8_UINT;   // el que la GPU admita
    bool combinedStencil_ = false;                 // profundidad y stencil juntos

    // Los cuatro pases: dos para el stencil (el relleno y el trazo) y dos
    // para el color (con el stencil ya calculado).
    VkPipeline pipeFillStencil_ = VK_NULL_HANDLE;   // relleno → bit 2 (INVERT)
    VkPipeline pipeStrokeStencil_ = VK_NULL_HANDLE;  // trazo  → bit 1 (MAX)
    VkPipeline pipeFillColor_ = VK_NULL_HANDLE;      // relleno, con el test del stencil
    VkPipeline pipeStrokeColor_ = VK_NULL_HANDLE;     // trazo, con el test del stencil
    VkPipelineLayout layout_ = VK_NULL_HANDLE;

    // El color con MSAA (4 muestras) y el resolve al destino; y el stencil
    // (con profundidad y stencil en la misma imagen).
    VkImage msaaColor_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaColorMem_ = VK_NULL_HANDLE;
    VkImageView msaaColorView_ = VK_NULL_HANDLE;
    VkImage msaaDepth_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaDepthMem_ = VK_NULL_HANDLE;
    VkImageView msaaDepthView_ = VK_NULL_HANDLE;

    // El búfer de vértices: el relleno primero y luego el trazo.
    VkBuffer vbuf_ = VK_NULL_HANDLE;
    VkDeviceMemory vbufMem_ = VK_NULL_HANDLE;
    VkDeviceSize vbufSize_ = 0;
    uint32_t fillCount_ = 0, strokeCount_ = 0;
    bool msaaReady_ = false;   // los attachments ya están en su layout
    PathMesh mesh_;
};

} // namespace dcore
