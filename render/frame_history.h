#pragma once
// ESCRITORIO · El historial de fotogramas, en la GPU.
//
// Una cola circular de imágenes con los últimos fotogramas dibujados de una
// capa. La lógica (qué instantes hay, si son contiguos) es del NÚCLEO
// (core/timeline/frame_history.h): aquí solo viven las imágenes.
//
// POR QUÉ EXISTE (fase 6 · efectos de tiempo):
//   Los efectos de tiempo leen la capa en OTROS instantes. El compositor solo
//   exponía el fotograma actual. Con este anillo, el Timewarp puede pedir el
//   fotograma VECINO del que se está dibujando y mezclar los dos.
//
// PATRÓN EQUIVALENTE EN EFFECTCRAFT:
//   crates/effects/src/time_fx.rs — el `fetch()` pide al host la capa en
//   varios instantes; aquí el "host" es este anillo.
#include "vk/gpu_image.h"
#include "vk/vulkan_context.h"
#include "../core/timeline/frame_history.h"
#include <cstdint>
#include <vector>

namespace dcore {

class GpuFrameHistory {
public:
    GpuFrameHistory() = default;
    ~GpuFrameHistory() { destroy(); }
    GpuFrameHistory(const GpuFrameHistory&) = delete;
    GpuFrameHistory& operator=(const GpuFrameHistory&) = delete;

    // Las imágenes del anillo: mismo tamaño y formato que el lienzo de
    // trabajo (así el efecto los puede mezclar con su entrada sin más
    // conversiones).
    bool init(VulkanContext& ctx, uint32_t w, uint32_t h, VkFormat fmt,
              VkImageUsageFlags usage, int count = 3);
    void destroy();

    int capacity() const { return int(images_.size()); }
    bool ready() const { return !images_.empty(); }

    // El slot donde está el fotograma `index` (índice de la rejilla de la
    // fuente), o -1 si no está.
    int find(int64_t index) const;

    // Guarda una copia de `src` en el anillo, con su índice de fotograma.
    // Devuelve el slot donde quedó (-1 si no se pudo copiar).
    int store(VkCommandBuffer cmd, const GpuImage& src, int64_t index);

    // Reserva un slot para un fotograma que el llamante va a escribir él
    // (por ejemplo, el vecino, que se convierte con el compositor). Devuelve
    // el slot; el llamante escribe en at(slot) y luego llama a commit().
    int reserve();
    // Confirma el contenido del slot reservado.
    void commit(int slot, int64_t index);

    GpuImage& at(int slot) { return images_[size_t(slot)]; }
    const GpuImage& at(int slot) const { return images_[size_t(slot)]; }

    // Vacía el historial (el proyecto cambió, la fuente se recargó, el
    // clip se movió...).
    void reset();

private:
    std::vector<GpuImage> images_;
    std::vector<int64_t> index_;   // el índice de la fuente de cada slot (-1 = libre)
    int next_ = 0;
};

} // namespace dcore
