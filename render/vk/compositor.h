#pragma once
#include "gpu_image.h"
#include "descriptor_pool.h"
#include "../../core/timeline/clip.h" // BlendMode, Mat3
#include <span>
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
    // Sombreado 3D (0 = apagado, sin luz; > 0 = factor difuso+ambiente y brillo especular)
    float lightShade = 0.f;
    float lightSpec = 0.f;

    // ── El Z-BUFFER del 3D ────────────────────────────────────────────────
    // `is3D`: la capa es 3D (los bloques de capas 3D se separan con las 2D,
    // que hacen de frontera en la pila).
    // `depthTest`: la capa participa del z-buffer: su fragmento se descarta
    // si hay algo MÁS CERCA ya dibujado (el cruce de dos planos 3D).
    // La profundidad del plano se lleva como z = alpha + beta·(1/Z_cam),
    // con Z_cam la distancia al observador a lo largo del eje de la cámara.
    bool is3D = false;
    bool depthTest = false;
    float depthInvD = 0.f;    // 1/D (D = distancia focal de la cámara, px del mundo)
    float depthAlpha = 0.f;
    float depthBeta = 0.f;

    // La MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects): la capa se
    // muestrea como la ve la cámara, no con la deformación de la perspectiva
    // ✓. Con esto la mezcla (sea nativa o por shader) ocurre en el espacio de
    // la cámara ✓, que es lo que hace AE con las capas 3D ✓.
    //
    // Los tres coeficientes son la afín de 1/Z_cam en la pantalla
    // (invZA + invZB·x + invZC·y ✓): con ellos el fragmento sabe la
    // profundidad del punto del plano que ve en cada píxel ✓.
    bool cameraSpace = false;
    float invZA = 0.f, invZB = 0.f, invZC = 0.f;
    // Índice en FrameRenderer::directScenes3D_ cuando la capa es una malla 3D
    // dibujada directamente sobre finalTarget_ compartiendo depth_ (-1 = capa 2D/3D plana).
    int scene3dIdx = -1;
};

// Mezcla final de N capas con blend modes. Push: mat3 std430 (48B) + opacity (52B).
//
// Programas por-sampler: la imagen del decoder (AHB, formato externo) exige un
// sampler ycbcr INMUTABLE en el descriptor set layout (VUID-04009). Un sampler
// ligado dinámicamente es inválido → sampleo UB → negro. Cada sampler único
// (ycbcr del decoder, regular para RGBA8) obtiene su propio DSL + pipeline layout.
class Compositor {
public:
    // `width`/`height`: el tamaño del lienzo. Si son > 0, el compositor crea
    // su Z-BUFFER (la imagen de profundidad del 3D) y todas sus validaciones
    // llevan el attachment de profundidad. Si son 0, el compositor funciona
    // como antes (sin z-buffer) — es lo que hace el motor de Android.
    // `camFsSpv` es el shader de la MEZCLA EN EL ESPACIO DE LA CÁMARA
    // (shaders/copy_camera.frag ✓): sin él, las capas 3D con fusión se
    // dibujan como siempre (en el espacio de la pantalla ✓).
    bool init(VulkanContext& ctx, VkFormat outFormat,
              const uint32_t* vsSpv, size_t vsSize,
              const uint32_t* fsSpv, size_t fsSize,
              uint32_t width = 0, uint32_t height = 0,
              const uint32_t* camFsSpv = nullptr, size_t camFsSize = 0);
    void destroy();

    // Pone el z-buffer a 1.0 (lejos): lo llama el dibujante UNA vez por
    // fotograma, antes de componer las capas. Con `clear` a false solo deja
    // la imagen en su layout (un fotograma sin capas 3D no limpia nada ✓).
    void clearDepth(VkCommandBuffer cmd, bool clear);

    // Un span: acepta un vector o una sola capa (std::span(&capa, 1)) sin
    // construir un std::vector temporal en cada llamada del bucle de dibujo.
    void composite(VkCommandBuffer cmd, std::span<const LayerInput> layers,
                   GpuImage& target, DescriptorPool& pool, bool clearTarget = true);

    // Materializa la fuente (view+sampler, posiblemente ycbcr) → RGBA8 en out.
    // La imagen de entrada YA debe estar en SHADER_READ_ONLY (barrera del caller).
    // El sampler de entrada se usa INMUTABLE: requerido para AHB externos (VUID-04009).
    void convert(VkCommandBuffer cmd, VkImageView inView, VkSampler inSampler,
                 uint32_t inW, uint32_t inH,
                 GpuImage& out, DescriptorPool& pool, int32_t rotationDeg = 0);

    VkSampler regularSampler() const { return regularSampler_; }
    GpuImage& depth() { return depth_; }
    bool hasDepth() const { return depth_.image != VK_NULL_HANDLE; }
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
        float lightShade; // 56B: sombreado difuso+ambiente 3D (0 = sin luz)
        float srcSize[2]; // 64B (ya con w/h swap-eado si rotación es 90/270)
        float dstSize[2]; // 72B
        float rotationDeg; // 76B: 0/90/180/270, rota el muestreo UV en el shader
        float lightSpec;   // 80B: brillo especular Blinn-Phong 3D (0 = sin luz)
        // Campos de transición (ver LayerInput). copy.frag los lee con
        // layout(offset=...) explícito — no depende de que el vertex shader
        // los declare, así que agregarlos acá no rompe compositor.vert.
        float filterType;  // 84B (entero codificado como float, ver copy.frag)
        float intensity;   // 88B
        float isIncoming;  // 92B (0/1, idem)
        float time;        // 96B
        // El Z-BUFFER del 3D (96B..111B). Los offsets tienen que coincidir
        // con los de shaders/compositor.vert y shaders/copy.frag ✓.
        float depthEnable; // 96B (0 = apagado: el camino 2D no se toca)
        float depthInvD;   // 100B (1/D)
        float depthAlpha;  // 104B (z = alpha + beta·(1/Z_cam))
        float depthBeta;   // 108B
        // La mezcla en el espacio de la cámara (After Effects ✓): el flag y los
        // tres coeficientes de la afín de 1/Z_cam en la pantalla ✓.
        // 112B..127B → 128 bytes en total, el MÍNIMO que garantiza Vulkan ✓
        // (en esta máquina hay 4096 ✓).
        float cameraSpace; // 112B (0/1)
        float invZA;       // 116B
        float invZB;       // 120B
        float invZC;       // 124B
    };

    struct Program {
        VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipes[uint32_t(BlendMode::COUNT)] = {};
        // Los de la mezcla en el ESPACIO DE LA CÁMARA ✓ (con la prueba de
        // profundidad ✓: solo las capas 3D los usan ✓).
        VkPipeline camPipes[uint32_t(BlendMode::COUNT)] = {};
        // Los mismos pipelines con la PRUEBA DE PROFUNDIDAD encendida: son los
        // que dibujan las capas 3D en el z-buffer. Sin z-buffer quedan vacíos.
        VkPipeline depthPipes[uint32_t(BlendMode::COUNT)] = {};

        // El pipeline que corresponde a un modo. Los modos que la mezcla
        // nativa de Vulkan no cubre (y los no separables) se resuelven por
        // shader en otro sitio (FrameRenderer::compositeVideoLayers): aquí
        // caen al pipeline Normal en vez de omitir la capa.
        VkPipeline pipeFor(uint32_t mode, bool depth, bool cameraSpace = false) const {
            if (mode >= uint32_t(BlendMode::COUNT)) return pipes[uint32_t(BlendMode::Normal)];
            if (cameraSpace && camPipes[mode]) return camPipes[mode];
            const VkPipeline* p = depth ? depthPipes : pipes;
            if (p[mode]) return p[mode];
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
    std::vector<uint32_t> vs_, fs_, camFs_; // SPIR-V retenidos para programas diferidos
    std::unordered_map<VkSampler, Program> programs_;

    // El Z-BUFFER del 3D: la imagen de profundidad del compositor (el tamaño
    // del lienzo). La crea init() si le dan el tamaño; sin ella no hay
    // z-buffer y todo funciona como antes.
    GpuImage depth_;
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
};

} // namespace dcore
