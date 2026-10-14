// ESCRITORIO: subir píxeles a una imagen de la GPU y leerlos de vuelta.
// En Android los fotogramas llegan del decodificador ya en memoria de GPU;
// aquí hace falta para imágenes fijas, pruebas y (más adelante) fotogramas
// decodificados en CPU.
#pragma once
#include "../../render/vk/gpu_image.h"
#include <cstdint>
#include <vector>

namespace dcore::desktop {

// Crea una textura RGBA8 lista para muestrear (queda en SHADER_READ_ONLY).
// rgba: w*h*4 bytes, fila superior primero. Devuelve imagen vacía si falla.
GpuImage uploadRgba(VulkanContext& ctx, const uint8_t* rgba, uint32_t w, uint32_t h);

// Copia una imagen RGBA8 de la GPU a memoria (w*h*4 bytes). Espera a que la
// GPU termine: úsese para capturas y pruebas, no en el bucle de reproducción.
// La imagen debe haberse creado con VK_IMAGE_USAGE_TRANSFER_SRC_BIT.
bool readbackRgba(VulkanContext& ctx, GpuImage& img, std::vector<uint8_t>& out);

// Lectura repetida de la imagen final (exportar): búfer de destino propio,
// creado una vez y siempre mapeado; sin reservar memoria en cada fotograma.
class FrameReadback {
public:
    FrameReadback() = default;
    ~FrameReadback() { destroy(); }
    FrameReadback(const FrameReadback&) = delete;
    FrameReadback& operator=(const FrameReadback&) = delete;
    bool create(VulkanContext& ctx, uint32_t w, uint32_t h);
    void destroy();
    // Copia `img` (RGBA8 w×h) a `dst` (w*h*4 bytes). Espera a la GPU.
    bool read(GpuImage& img, uint8_t* dst);
private:
    VulkanContext* ctx_ = nullptr;
    VkBuffer buf_ = VK_NULL_HANDLE;
    VkDeviceMemory mem_ = VK_NULL_HANDLE;
    void* mapped_ = nullptr;
    uint32_t w_ = 0, h_ = 0;
};

// Textura RGBA8 que se reescribe a menudo (fotogramas de video). Conserva un
// búfer intermedio mapeado para no reservar memoria en cada fotograma.
class StreamTexture {
public:
    StreamTexture() = default;
    ~StreamTexture() { destroy(); }
    StreamTexture(const StreamTexture&) = delete;
    StreamTexture& operator=(const StreamTexture&) = delete;

    bool create(VulkanContext& ctx, uint32_t w, uint32_t h);
    void destroy();
    // rgba: w*h*4 bytes sin relleno. Envía y ESPERA a la GPU, así que ningún
    // fotograma en vuelo ve la imagen a medio escribir.
    bool upload(const uint8_t* rgba);
    bool hasContent() const { return hasContent_; }

    GpuImage image;

private:
    VulkanContext* ctx_ = nullptr;
    VkBuffer staging_ = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem_ = VK_NULL_HANDLE;
    void* mapped_ = nullptr;
    bool hasContent_ = false;
};

// Textura de video en su formato nativo (luz + color a media resolución,
// "NV12"). La conversión a RGB la hace la GPU al muestrear, con la matriz y el
// rango indicados: se evita convertir cada fotograma en CPU, que a 4K es lo
// que más tiempo costaba. Mismo mecanismo que usa Android con los búferes del
// decodificador (sampler YCbCr inmutable, ver Compositor).
class YuvTexture {
public:
    YuvTexture() = default;
    ~YuvTexture() { destroy(); }
    YuvTexture(const YuvTexture&) = delete;
    YuvTexture& operator=(const YuvTexture&) = delete;

    // ¿Puede esta GPU muestrear NV12 con conversión YCbCr y filtro lineal?
    static bool supported(VulkanContext& ctx);

    // w y h pares. colorMatrix: 601, 709 o 2020.
    bool create(VulkanContext& ctx, uint32_t w, uint32_t h, int colorMatrix, bool fullRange);
    void destroy();
    // y: w×h con paso yStride. uv: (w/2)×(h/2) pares UV con paso uvStride.
    // Envía y ESPERA a la GPU, igual que StreamTexture::upload.
    bool upload(const uint8_t* y, int yStride, const uint8_t* uv, int uvStride);
    bool hasContent() const { return hasContent_; }
    bool matches(uint32_t w, uint32_t h, int colorMatrix, bool fullRange) const {
        return image_ && w == w_ && h == h_ && colorMatrix == matrix_ && fullRange == fullRange_;
    }

    VkImageView view() const { return view_; }
    VkSampler sampler() const { return sampler_; }

private:
    VulkanContext* ctx_ = nullptr;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory mem_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkSamplerYcbcrConversion conversion_ = VK_NULL_HANDLE;
    VkBuffer staging_ = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem_ = VK_NULL_HANDLE;
    void* mapped_ = nullptr;
    uint32_t w_ = 0, h_ = 0;
    int matrix_ = 0;
    bool fullRange_ = false;
    bool hasContent_ = false;
};

} // namespace dcore::desktop
