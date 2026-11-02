#pragma once
#include <vulkan/vulkan.h>
#include "vk_dynamic.h"
#include <mutex>
#include <vector>
#include <cstdint>
#include <string>

namespace dcore {

// Device Vulkan 1.3: dynamic rendering + sync2 + timeline + ycbcr sampler.
// Sin VMA: vkAllocateMemory directo (imágenes dedicadas, contadas → simple y predecible).
class VulkanContext {
public:
    // pipelineCachePath: ruta (opcional) del archivo de pipeline cache
    // persistente — se carga en init() y se escribe en shutdown().
    // Sin él, cada lanzamiento recompila todo el catálogo de shaders
    // (SPIR-V→ISA), ~100-300ms de arranque extra en el primer render.
    bool init(bool validation, const char* pipelineCachePath = nullptr);
    void shutdown();

    // La GPU que prefiere la persona (por su nombre, que es estable entre
    // arranques; el orden de enumeración no lo es). Llamar antes de init().
    // Vacío o un nombre que ya no está: se usa la mejor de la máquina.
    void setPreferredGpu(std::string name) { preferredGpu_ = std::move(name); }
    // Las GPUs utilizables que encontró init() (Vulkan 1.3 con gráficos y
    // cómputo), para ofrecerlas en Preferencias.
    const std::vector<std::string>& availableGpus() const { return availableGpus_; }

    VkDevice device() const { return device_; }
    VkPhysicalDevice gpu() const { return gpu_; }
    VkInstance instance() const { return instance_; }
    VkQueue gfxQueue() const { return gfxQueue_; }
    uint32_t gfxFamily() const { return gfxFamily_; }
    // EL CERROJO DEL ENVÍO: el device y la cola son únicos en el proceso y
    // Vulkan declara estas llamadas externo-sincronizadas (el pool de
    // comandos, vkQueueSubmit y las esperas de vacío con dos hilos a la vez,
    // no). Dos hilos de dibujo comparten este contexto — el visor y la cola
    // de exportación ✓ — así que cada ENVÍO se toma el cerrojo, y solo el
    // tiempo del envío: nunca un fotograma entero (para eso está el relevo
    // del dibujo, GpuGate, que vive con el motor).
    [[nodiscard]] std::unique_lock<std::mutex> submitLock() const { return std::unique_lock(submitMtx_); }
    // Cache compartido por TODOS los pipelines del proceso (compositor + fx).
    // Sin esto cada vkCreateGraphicsPipelines recompila SPIR-V→ISA desde cero;
    // con cache, el driver reusa el resultado para el mismo shader+estado.
    VkPipelineCache pipelineCache() const { return pipelineCache_; }
    // El formato del lienzo de trabajo: RGBA8 (por defecto) o RGBA16F si el
    // espacio de trabajo es flotante (HDR con margen real). Lo fija el
    // renderizador antes de crear los efectos, y los pipelines se compilan
    // para ese formato (el formato va en la clave del caché de programas).
    VkFormat workspaceFormat = VK_FORMAT_R8G8B8A8_UNORM;

    VkCommandBuffer beginOneShot();
    void endOneShot(VkCommandBuffer cmd);
    void freeCmd(VkCommandBuffer cmd); // solo tras confirmar GPU-idle (timeline/fence)
    // Reutilización de un command buffer persistente (hot path de preview):
    // el llamador DEBE haber esperado su fence antes de llamar (reset seguro).
    void resetOneShot(VkCommandBuffer cmd);

    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props) const;

    // Fase T: true solo si el device tiene VK_EXT_blend_operation_advanced
    // Y el bit de feature advancedBlendCoherentOperations (ver init()) —
    // ese bit específico (no solo la extensión) es el que garantiza orden
    // determinístico entre draws superpuestos SIN barrier manual entre cada
    // capa, que es justo cómo Compositor::composite() ya dibuja (N capas,
    // mismo render pass, mismo target, sin barriers). Sin ese bit, usar los
    // blend ops avanzados ahí sería un comportamiento indefinido según el
    // spec — por eso se exige el bit, no solo la presencia de la extensión.
    bool advancedBlendSupported() const { return advancedBlendSupported_; }

    // Fase Z (auto-configuración por GPU, pedido del usuario): pickDevice()
    // ya consultaba VkPhysicalDeviceProperties para elegir el device, pero
    // las tiraba después de decidir — nunca quedaban expuestas. Se guardan
    // acá para que Engine/Kotlin puedan leer la identidad real del GPU
    // (nombre, vendor, si es discreta) y ajustar límites (decoders
    // simultáneos, tracks de overlay, etc.) al hardware real en vez de una
    // constante fija para todos los dispositivos.
    const VkPhysicalDeviceProperties& gpuProperties() const { return gpuProps_; }

    // Estabilidad (auditoria): antes ningun vkQueueSubmit/vkQueuePresentKHR
    // fuera de vkCreateInstance/vkCreateDevice revisaba su VkResult - un
    // VK_ERROR_DEVICE_LOST (driver crashea/hang recuperado por el kernel,
    // frecuente en GPUs Adreno/Mali bajo memory pressure) se ignoraba en
    // silencio y el codigo seguia llamando a la misma VkDevice ya invalida
    // en cada submit subsecuente - comportamiento indefinido por spec, con
    // alto riesgo de tombstone sin diagnostico util. checkResult() centraliza
    // la deteccion en los submits criticos (endOneShot aca, PreviewSurface::
    // present, Engine::tickPlayback/previewScrub): loguea SIEMPRE que el
    // VkResult no sea VK_SUCCESS y, si es DEVICE_LOST, levanta deviceLost_
    // para que el llamador deje de emitir mas trabajo GPU contra un device
    // muerto. Engine expone esto a Java (nativeIsDeviceLost) para que la UI
    // reaccione limpiamente en vez de que el proceso crashee sin contexto.
    bool checkResult(VkResult r, const char* where);
    bool deviceLost() const { return deviceLost_; }

#if !defined(__ANDROID__)
    // ESCRITORIO. Extensiones de instancia extra que pide la ventana (GLFW/Qt:
    // VK_KHR_surface + VK_EXT_metal_surface o VK_KHR_win32_surface). Llamar
    // ANTES de init(). Sin ventana (render fuera de pantalla) no hace falta.
    void addInstanceExtension(const char* name) { extraInstanceExts_.emplace_back(name); }
    // Mensajes de aviso/error emitidos por las capas de validación desde el
    // arranque del proceso (solo cuentan si init() se llamó con validation=true).
    static uint32_t validationMessageCount();
    // true si las capas de validación quedaron realmente activas tras init().
    bool validationActive() const { return debugMessenger_ != VK_NULL_HANDLE; }
    // true si el dispositivo admite muestreo YCbCr (fotogramas de video sin
    // convertir). En Android se exige; en escritorio es opcional.
    bool ycbcrSupported() const { return ycbcrSupported_; }
#endif

private:
    bool pickDevice();

    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice gpu_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue gfxQueue_ = VK_NULL_HANDLE;
    uint32_t gfxFamily_ = UINT32_MAX;
    mutable std::mutex submitMtx_;          // el cerrojo del envío (ver submitLock)

    VkCommandPool cmdPool_ = VK_NULL_HANDLE;
    VkPipelineCache pipelineCache_ = VK_NULL_HANDLE;
    std::string pipelineCachePath_; // persistencia del cache a disco ("" = off)
    VkPhysicalDeviceMemoryProperties memProps_{};
    VkPhysicalDeviceProperties gpuProps_{}; // ver gpuProperties() arriba
    std::string preferredGpu_;
    std::vector<std::string> availableGpus_;
    bool validation_ = false;
    bool advancedBlendSupported_ = false;
    bool deviceLost_ = false;
#if !defined(__ANDROID__)
    std::vector<std::string> extraInstanceExts_;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    bool ycbcrSupported_ = false;
#endif
};

} // namespace dcore
