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
// El COLOR, además, puede ser PLANO (como siempre ✓) o DEGRADADO: lineal o
// radial, con hasta cuatro paradas — las que caben en el push constant
// (8 × vec4 = los 128 bytes que Vulkan garantiza en toda máquina ✓). El
// fragment calcula el degradado en el PUNTO del fragmento (path.frag ✓), así
// que sale suave en el relleno y en el trazo ✓.
//
// El relleno de una parte de un grupo también se puede componer con lo
// dibujado ANTES (DrawMerge ✓): BORRAR la cobertura (la resta ✓) o dejar
// solo el solape (la intersección ✓) — son los booleanos de grupo (Fase B3 ✓).
//
// Es el paso que faltaba para que las formas y las máscaras vectoriales se
// dibujen en la GPU en vez de rasterizarse en CPU.
//
// PATRÓN EQUIVALENTE EN EFFECTCRAFT:
//   crates/geom (la malla del camino: los mismos triángulos) y crates/render
//   (el rasterizador).
#include "gpu_image.h"
#include "vulkan_context.h"
#include "../../core/graphics/shape.h"   // el Gradient y el DrawMerge (núcleo ✓)
#include <cstdint>
#include <unordered_map>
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

    // ── Mallas: varias a la vez, cada una con su búfer ───────────────────
    // Antes había UN búfer y subir una malla destruía el anterior: con dos
    // capas enmascaradas en el mismo fotograma, el primer dibujo (ya grabado
    // en el command buffer, sin enviar) apuntaba a un búfer destruido, y la
    // firma por clip hacía que la segunda máscara se dibujara con la malla
    // de la otra. Ahora cada clave (la elige quien llama: clip + índice de
    // máscara, forma…) tiene su búfer; uno sustituido se RETIRA y se libera
    // kRetireFrames fotogramas después, cuando ninguna GPU puede usarlo.
    //
    // El búfer es memoria visible desde la CPU (unificada en Apple Silicon):
    // sin copia ni vkQueueWaitIdle a mitad de fotograma.

    // Llamar al empezar cada fotograma: libera lo retirado hace bastante y
    // retira las mallas que llevan tiempo sin dibujarse.
    void beginFrame();
    // ¿La malla `key` ya está subida con esta firma?
    bool hasMesh(uint64_t key, uint64_t sig) const;
    // Sube (o sustituye) la malla `key`.
    bool setMesh(uint64_t key, uint64_t sig, const PathMesh& mesh);

    // Dibuja la malla `key` en `target` (RGBA8, del tamaño del lienzo).
    //
    // Los colores van PREMULTIPLICADOS (como todo el compositor): [r,g,b,a].
    //   · fill:   el color del relleno (a = 0 → sin relleno); también ES el
    //             alfa global del degradado (el gmode.z del shader ✓)
    //   · stroke: el color del trazo (a = 0 → sin trazo)
    // `strokeWidth` es el ancho del trazo en píxeles (≤ 0 → sin trazo).
    //
    // `fillGrad`/`strokeGrad`: el degradado que SUSTITUYE al color plano
    // (sus puntos van en el espacio del LIENZO — el mismo que los caminos
    // antes de convertirlos: quien llama los convierte, como las mallas ✓).
    // Nulo o de tipo None = color plano ✓.
    //
    // `merge`: cómo compone el RELLENO con lo dibujado antes (DrawMerge ✓);
    // el trazo siempre va encima ✓.
    //
    // El destino se SOBREESCRIBE (no se mezcla con lo que hubiera): el
    // camino se dibuja sobre un lienzo limpio.
    //
    // `blendOver`: en vez de borrar el lienzo, el camino se MEZCLA encima de
    // lo que ya había ✓ (lo necesitan las partes de un grupo de formas ✓,
    // que se dibujan unas encima de otras ✓).
    //
    // `keepContent`: el lienzo con MSAA se CONSERVA para el siguiente dibujo
    // ✓ (sin esto, el contenido se descarta y el siguiente dibujo MIXTO se
    // carga un lienzo indefinido ✗). El que dibuja encima es el que decide
    // si el de abajo se conserva ✓.
    bool draw(VkCommandBuffer cmd, uint64_t key, GpuImage& target,
              const float fill[4], const float stroke[4], float strokeWidth,
              const Gradient* fillGrad = nullptr, const Gradient* strokeGrad = nullptr,
              DrawMerge merge = DrawMerge::Over,
              bool blendOver = false, bool keepContent = false);

    // Atajos de una sola malla (clave 0), para quien dibuja un camino suelto.
    bool uploadMesh(const PathMesh& mesh) { return setMesh(0, ++singleSig_, mesh); }
    bool draw(VkCommandBuffer cmd, GpuImage& target,
              const float fill[4], const float stroke[4], float strokeWidth) {
        return draw(cmd, 0, target, fill, stroke, strokeWidth);
    }

    size_t meshCount() const { return meshes_.size(); }
    size_t retiredCount() const { return retired_.size(); }

    // Fotogramas que espera un búfer retirado antes de liberarse: más que los
    // fotogramas en vuelo del que dibuja (3 en DesktopRenderer).
    static constexpr uint64_t kRetireFrames = 4;
    // Una malla que no se dibuja en este tiempo se retira (la capa se borró).
    static constexpr uint64_t kIdleFrames = 240;

    // El push constant del camino: 8 × vec4 = 128 bytes (lo que Vulkan
    // garantiza ✓). Es el MISMO bloque que declaran path.vert y path.frag.
    struct Push {
        float frame[4];      // xy = escala, zw = desplazamiento NDC (cero hoy ✓)
        float grad[4];       // xy = p0, zw = p1 (el degradado ✓)
        float gmode[4];      // x = tipo (0 plano, 1 lineal, 2 radial),
                             // y = nº paradas, z = alfa global, w = reserva
        // Las paradas: x = posición, yzw = rgb. Con degradado NULO, la
        // primera es el COLOR PLANO (x = su alfa, yzw = su rgb premultiplicado ✓):
        // así el bloque entero son 8 vec4 y caben CUATRO paradas con su alfa ✓.
        float stops[4][4];
        float stopAlpha[4];  // el alfa de cada parada
    };
    static_assert(sizeof(Push) == 128, "el push constant del camino son 8 vec4: 128 bytes exactos");

private:
    bool createPipelines(const uint32_t* vsSpv, size_t vsSize,
                         const uint32_t* fsSpv, size_t fsSize);
    bool createImages();
    void destroyBuffers();
    // El pipeline del color del relleno, según la composición (DrawMerge ✓).
    VkPipeline fillPipe(DrawMerge merge) const;
    // Llena el bloque del degradado (o lo apaga si es nulo o None ✓).
    static void packGradient(Push& push, const Gradient* g, float globalAlpha);

    VulkanContext* ctx_ = nullptr;
    uint32_t w_ = 0, h_ = 0;
    VkFormat colorFormat_ = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat stencilFormat_ = VK_FORMAT_S8_UINT;   // el que la GPU admita
    bool combinedStencil_ = false;                 // profundidad y stencil juntos

    // Los pases: dos para el stencil (el relleno y el trazo) y los de color,
    // uno por cada modo de composición del relleno (y el trazo, que siempre
    // va encima ✓).
    VkPipeline pipeFillStencil_ = VK_NULL_HANDLE;   // relleno → bit 2 (INVERT)
    VkPipeline pipeStrokeStencil_ = VK_NULL_HANDLE;  // trazo  → bit 1 (MAX)
    VkPipeline pipeFillColor_ = VK_NULL_HANDLE;      // relleno Over
    VkPipeline pipeFillErase_ = VK_NULL_HANDLE;      // relleno BORRA (la resta ✓)
    VkPipeline pipeStrokeColor_ = VK_NULL_HANDLE;     // trazo (siempre encima ✓)
    VkPipelineLayout layout_ = VK_NULL_HANDLE;

    // El color con MSAA (4 muestras) y el resolve al destino; y el stencil
    // (con profundidad y stencil en la misma imagen).
    VkImage msaaColor_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaColorMem_ = VK_NULL_HANDLE;
    VkImageView msaaColorView_ = VK_NULL_HANDLE;
    VkImage msaaDepth_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaDepthMem_ = VK_NULL_HANDLE;
    VkImageView msaaDepthView_ = VK_NULL_HANDLE;

    struct MeshBuf {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
    };
    struct MeshSlot {
        MeshBuf vb;                       // el relleno primero y luego el trazo
        uint32_t fillCount = 0, strokeCount = 0;
        uint64_t sig = 0;
        uint64_t lastUsed = 0;
    };
    struct Retired { MeshBuf vb; uint64_t frame; };
    void retire(const MeshBuf& vb);
    void freeBuf(MeshBuf& vb);

    std::unordered_map<uint64_t, MeshSlot> meshes_;
    std::vector<Retired> retired_;
    uint64_t frame_ = 0;
    uint64_t singleSig_ = 0;
    bool msaaReady_ = false;   // los attachments ya están en su layout
    bool msaaUsed_ = false;    // un dibujo anterior escribió en ellos (barrera antes del siguiente)
};

} // namespace dcore