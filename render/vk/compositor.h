#pragma once
#include "gpu_image.h"
#include "descriptor_pool.h"
#include "../../core/timeline/clip.h" // BlendMode, Mat3
#include <unordered_map>
#include <vector>

namespace dcore {

struct LayerInput {
    VkImageView view;
    VkSampler sampler;
    float opacity;
    BlendMode mode;
    Mat3 transform; // identidad = fullscreen; PiP = escala+offset
    uint32_t srcW = 0, srcH = 0; // dims reales del source → contain en shader
    int32_t rotationDeg = 0; // rotación de display del contenedor (0/90/180/270)

    // Transición de dos capas (ver Clip::transitionOutType, shaders/copy.frag).
    // filterType=0 → passthrough normal (color = texel * opacity), sin costo
    // extra: el resto de estos campos se ignora en el shader en ese caso.
    // filterType>=102 activa la rama correspondiente en copy.frag; intensity
    // es el progreso 0..1 de la transición; isIncoming distingue el clip que
    // se va (0) del que entra (1) — mismo filterType/intensity para ambos.
    int filterType = 0;
    float intensity = 0.f;
    int isIncoming = 0;
    float time = 0.f;

    // El 3D: si la capa es 3D, `transform` NO es la matriz 2D en NDC sino la
    // HOMOGRAFÍA 3×3 que lleva el plano de la capa (píxeles locales) al NDC
    // de la pantalla (con la división por la profundidad dentro ✓).
    bool is3D = false;
};

// Mezcla final de N capas con blend modes. Push: mat3 std430 (48B) + opacity (52B).
//
// Programas por-sampler: la imagen del decoder (AHB, formato externo) exige un
// sampler ycbcr INMUTABLE en el descriptor set layout (VUID-04009). Un sampler
// ligado dinámicamente es inválido → sampleo UB → negro. Cada sampler único
// (ycbcr del decoder, regular para RGBA8) obtiene su propio DSL + pipeline layout.
class Compositor {
public:
    bool init(VulkanContext& ctx, VkFormat outFormat,
              const uint32_t* vsSpv, size_t vsSize,
              const uint32_t* fsSpv, size_t fsSize);
    void destroy();

    void composite(VkCommandBuffer cmd, const std::vector<LayerInput>& layers,
                   GpuImage& target, DescriptorPool& pool, bool clearTarget = true);

    // Materializa la fuente (view+sampler, posiblemente ycbcr) → RGBA8 en out.
    // La imagen de entrada YA debe estar en SHADER_READ_ONLY (barrera del caller).
    // El sampler de entrada se usa INMUTABLE: requerido para AHB externos (VUID-04009).
    void convert(VkCommandBuffer cmd, VkImageView inView, VkSampler inSampler,
                 uint32_t inW, uint32_t inH,
                 GpuImage& out, DescriptorPool& pool, int32_t rotationDeg = 0);

    VkSampler regularSampler() const { return regularSampler_; }
    // Fondo: al limpiar `target` se usa este color (el resto, transparente).
    void setBackground(VkImage target, float r, float g, float b, float a) { bgTarget_ = target; bgClear_.color = {{r * a, g * a, b * a, a}}; }

    // Libera el Program (dsl+layout+4 pipelines) asociado a un sampler ycbcr
    // que ya no se va a usar (fuente evictada/reseteada). No-op si sampler es
    // el regularSampler_ compartido (RGBA8) o si no hay programa para él.
    // El caller garantiza que la GPU ya no tiene comandos en vuelo que lo usen
    // (fence/timeline wait) — destruir en uso es UB.
    void releaseProgram(VkSampler sampler);

private:
    VkImage bgTarget_ = VK_NULL_HANDLE;
    VkClearValue bgClear_{};
    // std430 mat3: stride de columna 16 → 12 floats (48B). std430 alinea vec2 a
    // 8B: tras mat3+opacity (52) hay pad implícito de 4B en el shader. El struct
    // C++ DEBE replicarlo o el shader lee srcSize en offset 56 (basura).
    // 96B total, dentro del mínimo garantizado por Vulkan (128B) para
    // push constants — no hace falta chequear vs. maxPushConstantsSize.
    struct Push {
        float m[12]; // column-major con padding por columna (48B)
        float opacity; // 52B
        float _pad0;   // 56B: alineación std430 de vec2
        float srcSize[2]; // 64B (ya con w/h swap-eado si rotación es 90/270)
        float dstSize[2]; // 72B
        float rotationDeg; // 76B: 0/90/180/270, rota el muestreo UV en el shader
        // El 3D: 1 = la capa es 3D y su `transform` es una homografía (con
        // la profundidad) en vez de un afín de NDC ✓. El vertex shader lo lee
        // para dividir por la profundidad y proyectar el plano de la capa.
        float is3D;        // 80B
        // Campos de transición (ver LayerInput). copy.frag los lee con
        // layout(offset=...) explícito — no depende de que el vertex shader
        // los declare, así que agregarlos acá no rompe compositor.vert.
        float filterType;  // 84B (entero codificado como float, ver copy.frag)
        float intensity;   // 88B
        float isIncoming;  // 92B (0/1, idem)
        float time;        // 96B
    };

    struct Program {
        VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipes[uint32_t(BlendMode::COUNT)] = {};

        // El pipeline que corresponde a un modo. Los modos que la mezcla
        // nativa de Vulkan no cubre (y los no separables) se resuelven por
        // shader en otro sitio (FrameRenderer::compositeVideoLayers): aquí
        // caen al pipeline Normal en vez de omitir la capa.
        VkPipeline pipeFor(uint32_t mode) const {
            if (mode < uint32_t(BlendMode::COUNT) && pipes[mode]) return pipes[mode];
            return pipes[uint32_t(BlendMode::Normal)];
        }
    };

    // programa con sampler inmutable = clave
    Program& programFor(VkSampler sampler);
    void destroyProgram(Program& p);

    // Programa "inválido" devuelto por programFor() cuando la creación falla
    // a mitad: convert/composite lo detectan (pipes[0]==null) y omiten la
    // capa en vez de bindear un pipeline null (crash previo).
    Program nullProgram_{};

    VulkanContext* ctx_ = nullptr;
    VkFormat outFormat_ = VK_FORMAT_UNDEFINED;
    VkSampler regularSampler_ = VK_NULL_HANDLE;
    std::vector<uint32_t> vs_, fs_; // SPIR-V retenidos para programas diferidos
    std::unordered_map<VkSampler, Program> programs_;
};

} // namespace dcore
