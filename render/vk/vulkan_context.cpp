#include "vulkan_context.h"
#include <android/log.h>
#include <cstring>
#include <algorithm>
#include <cstdio>
#if !defined(__ANDROID__)
#include <atomic>
#endif

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "DeathCore", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "DeathCore", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DeathCore", __VA_ARGS__)

namespace dcore {

#if !defined(__ANDROID__)
// ── ESCRITORIO: utilidades de arranque ──────────────────────────────────────
static std::atomic<uint32_t> gValidationMessages{0};
uint32_t VulkanContext::validationMessageCount() { return gValidationMessages.load(); }

static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
        const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    gValidationMessages.fetch_add(1);
    const bool err = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    __android_log_print(err ? ANDROID_LOG_ERROR : ANDROID_LOG_WARN, "Vulkan", "%s",
                        data && data->pMessage ? data->pMessage : "(sin mensaje)");
    return VK_FALSE;
}

static bool hasName(const std::vector<VkExtensionProperties>& v, const char* name) {
    for (auto& e : v) if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}
#endif

bool VulkanContext::init(bool validation, const char* pipelineCachePath) {
    validation_ = validation;
    if (pipelineCachePath) pipelineCachePath_ = pipelineCachePath;

    uint32_t apiVer = VK_API_VERSION_1_1;
    vkEnumerateInstanceVersion(&apiVer);
    if (apiVer < VK_API_VERSION_1_3) { LOGE("Vulkan 1.3 requerido, instancia 1.%u", VK_API_VERSION_MINOR(apiVer)); return false; }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "DeathCore";
    app.apiVersion = VK_API_VERSION_1_3;

#if defined(__ANDROID__)
    const char* instExts[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_ANDROID_SURFACE_EXTENSION_NAME,
    };
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = instExts;
    if (vkCreateInstance(&ici, nullptr, &instance_) != VK_SUCCESS) return false;
#else
    // ESCRITORIO: las extensiones de superficie las aporta quien crea la
    // ventana (addInstanceExtension). En macOS Vulkan corre sobre Metal vía
    // MoltenVK, un controlador "de portabilidad": el cargador lo oculta salvo
    // que se pida VK_KHR_portability_enumeration + su flag.
    std::vector<VkExtensionProperties> availInst;
    {
        uint32_t n = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
        availInst.resize(n);
        vkEnumerateInstanceExtensionProperties(nullptr, &n, availInst.data());
    }
    std::vector<const char*> instExts;
    for (auto& e : extraInstanceExts_) {
        if (!hasName(availInst, e.c_str())) { LOGE("extensión de instancia no disponible: %s", e.c_str()); return false; }
        instExts.push_back(e.c_str());
    }
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    if (hasName(availInst, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        instExts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        ici.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    std::vector<const char*> layers;
    bool debugUtils = false;
    if (validation_) {
        uint32_t ln = 0;
        vkEnumerateInstanceLayerProperties(&ln, nullptr);
        std::vector<VkLayerProperties> lp(ln);
        vkEnumerateInstanceLayerProperties(&ln, lp.data());
        bool found = false;
        for (auto& l : lp) if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) found = true;
        if (found) layers.push_back("VK_LAYER_KHRONOS_validation");
        else LOGE("validación pedida pero VK_LAYER_KHRONOS_validation no está instalada");
        if (found && hasName(availInst, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            instExts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            debugUtils = true;
        }
    }
    ici.enabledExtensionCount = uint32_t(instExts.size());
    ici.ppEnabledExtensionNames = instExts.data();
    ici.enabledLayerCount = uint32_t(layers.size());
    ici.ppEnabledLayerNames = layers.data();
    VkResult ir = vkCreateInstance(&ici, nullptr, &instance_);
    if (ir == VK_ERROR_LAYER_NOT_PRESENT && !layers.empty()) {
        // La capa está registrada pero su biblioteca no carga. Con Homebrew en
        // macOS pasa si /opt/homebrew/lib no está en la ruta de bibliotecas:
        // lanzar con DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib. Se sigue
        // sin validación en vez de impedir el arranque.
        LOGE("la capa de validación está instalada pero no carga; se continúa SIN validación "
             "(en macOS con Homebrew: DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib)");
        layers.clear();
        if (debugUtils) { instExts.pop_back(); debugUtils = false; }
        ici.enabledExtensionCount = uint32_t(instExts.size());
        ici.ppEnabledExtensionNames = instExts.data();
        ici.enabledLayerCount = 0;
        ici.ppEnabledLayerNames = nullptr;
        ir = vkCreateInstance(&ici, nullptr, &instance_);
    }
    if (ir != VK_SUCCESS) {
        LOGE("vkCreateInstance falló (%d)", (int)ir);
        return false;
    }
    if (debugUtils) {
        auto create = (PFN_vkCreateDebugUtilsMessengerEXT)
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT mci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        mci.pfnUserCallback = debugCallback;
        if (create) create(instance_, &mci, nullptr, &debugMessenger_);
    }
#endif

    if (!pickDevice()) return false;
    vkGetPhysicalDeviceMemoryProperties(gpu_, &memProps_);

    // Fase T: VK_EXT_blend_operation_advanced (Overlay/Hard-Soft Light/
    // Color Dodge-Burn/Difference/Exclusion) — opcional, se detecta ANTES de
    // crear el device para decidir si se agrega a la lista de extensiones.
    // Se exige además el bit advancedBlendCoherentOperations (no solo la
    // extensión presente): sin ese bit, Vulkan no garantiza orden
    // determinístico entre draws superpuestos consecutivos sin barrier
    // manual — y Compositor::composite() dibuja todas las capas de un frame
    // en el mismo render pass, sobre el mismo target, sin barriers entre
    // una capa y la siguiente (por diseño, para no pagar el costo de un
    // barrier por capa). Ver VulkanContext::advancedBlendSupported().
    bool advBlendExtPresent = false;
    {
        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &extCount, exts.data());
        for (auto& e : exts) {
            if (std::strcmp(e.extensionName, VK_EXT_BLEND_OPERATION_ADVANCED_EXTENSION_NAME) == 0) {
                advBlendExtPresent = true;
                break;
            }
        }
    }
    VkPhysicalDeviceBlendOperationAdvancedFeaturesEXT advBlendFeat{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BLEND_OPERATION_ADVANCED_FEATURES_EXT};
    if (advBlendExtPresent) {
        VkPhysicalDeviceFeatures2 probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        probe.pNext = &advBlendFeat;
        vkGetPhysicalDeviceFeatures2(gpu_, &probe);
        advancedBlendSupported_ = (advBlendFeat.advancedBlendCoherentOperations == VK_TRUE);
    }
    LOGI("VK_EXT_blend_operation_advanced: %s (coherente: %s)",
         advBlendExtPresent ? "presente" : "ausente",
         advancedBlendSupported_ ? "sí" : "no");

    // cadena de features: 1.1 ycbcr → 1.2 timeline → 1.3 dynamicRendering/sync2
    // (+ blend_operation_advanced al final si el device lo soporta)
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f12.timelineSemaphore = VK_TRUE; // vive en 1.2, no en 1.3
    f12.pNext = &f13;

    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
#if defined(__ANDROID__)
    f11.samplerYcbcrConversion = VK_TRUE;
#else
    // ESCRITORIO: comprobar lo imprescindible antes de pedirlo (un fallo aquí
    // da un mensaje claro en vez de un vkCreateDevice que falla sin explicación).
    {
        VkPhysicalDeviceVulkan13Features s13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceVulkan12Features s12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceVulkan11Features s11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        s12.pNext = &s13; s11.pNext = &s12;
        VkPhysicalDeviceFeatures2 probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        probe.pNext = &s11;
        vkGetPhysicalDeviceFeatures2(gpu_, &probe);
        if (!s13.dynamicRendering || !s13.synchronization2 || !s12.timelineSemaphore) {
            LOGE("la GPU no ofrece dynamicRendering/synchronization2/timelineSemaphore (%d/%d/%d)",
                 (int)s13.dynamicRendering, (int)s13.synchronization2, (int)s12.timelineSemaphore);
            return false;
        }
        ycbcrSupported_ = (s11.samplerYcbcrConversion == VK_TRUE);
    }
    f11.samplerYcbcrConversion = ycbcrSupported_ ? VK_TRUE : VK_FALSE;
#endif
    f11.pNext = &f12;

    advBlendFeat.pNext = nullptr;
    advBlendFeat.advancedBlendCoherentOperations = VK_TRUE; // ya confirmado soportado arriba
    if (advancedBlendSupported_) advBlendFeat.pNext = &f11; // se chainea solo si se va a usar

    VkPhysicalDeviceFeatures2 feats{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    feats.pNext = advancedBlendSupported_ ? static_cast<void*>(&advBlendFeat) : static_cast<void*>(&f11);

    float prio = 1.f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = gfxFamily_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

#if defined(__ANDROID__)
    std::vector<const char*> devExts = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        "VK_ANDROID_external_memory_android_hardware_buffer", // AHB import
    };
#else
    std::vector<VkExtensionProperties> availDev;
    {
        uint32_t n = 0;
        vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &n, nullptr);
        availDev.resize(n);
        vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &n, availDev.data());
    }
    std::vector<const char*> devExts;
    // La cadena de presentación solo tiene sentido (y solo es válida) si la
    // instancia se creó con extensiones de superficie, es decir, con ventana.
    bool withSurface = false;
    for (auto& e : extraInstanceExts_) if (e == VK_KHR_SURFACE_EXTENSION_NAME) withSurface = true;
    if (withSurface && hasName(availDev, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) devExts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    // Obligatoria por especificación si el controlador la anuncia (MoltenVK).
    if (hasName(availDev, "VK_KHR_portability_subset")) devExts.push_back("VK_KHR_portability_subset");
#endif
    if (advancedBlendSupported_) devExts.push_back(VK_EXT_BLEND_OPERATION_ADVANCED_EXTENSION_NAME);
#if defined(_WIN32)
    if (hasName(availDev, "VK_KHR_external_memory_win32")) devExts.push_back("VK_KHR_external_memory_win32");
    if (hasName(availDev, "VK_KHR_external_semaphore_win32")) devExts.push_back("VK_KHR_external_semaphore_win32");
#endif

    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &feats;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = uint32_t(devExts.size());
    dci.ppEnabledExtensionNames = devExts.data();
    if (vkCreateDevice(gpu_, &dci, nullptr, &device_) != VK_SUCCESS) {
        LOGE("vkCreateDevice falló (¿1.3 + AHB ext soportados?)");
        return false;
    }

    vkGetDeviceQueue(device_, gfxFamily_, 0, &gfxQueue_);
    loadVulkanFunctions(device_); // stub NDK solo exporta ≤1.1
#if defined(__ANDROID__)
    if (!pfnCmdBeginRendering || !pfnCmdPipelineBarrier2 || !pfnWaitSemaphores) {
        LOGE("driver sin Vulkan 1.3 funcional");
        return false;
    }
#endif

    VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = gfxFamily_;
    vkCreateCommandPool(device_, &cpi, nullptr, &cmdPool_);

    // Pipeline cache persistente a disco: si existe un cache de un launch
    // anterior se reusa (SPIR-V→ISA ya compilado por el driver). El archivo
    // es opcional y tolerante a corrupción: ante cualquier error se arranca
    // con cache vacío (los drivers validan el contenido igualmente).
    std::vector<uint8_t> cacheData;
    if (!pipelineCachePath_.empty()) {
        FILE* f = fopen(pipelineCachePath_.c_str(), "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz > 0 && sz < 64 * 1024 * 1024) {
                cacheData.resize(size_t(sz));
                if (fread(cacheData.data(), 1, size_t(sz), f) != size_t(sz)) cacheData.clear();
            }
            fclose(f);
        }
        if (!cacheData.empty()) LOGI("Pipeline cache cargado: %zu bytes", cacheData.size());
    }
    VkPipelineCacheCreateInfo pcci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    pcci.initialDataSize = cacheData.size();
    pcci.pInitialData = cacheData.empty() ? nullptr : cacheData.data();
    vkCreatePipelineCache(device_, &pcci, nullptr, &pipelineCache_);

#if defined(__ANDROID__)
    LOGI("Vulkan 1.3 listo, gfxFamily=%u", gfxFamily_);
#else
    LOGI("Vulkan listo: %s (API %u.%u.%u), YCbCr %s, validación %s", gpuProps_.deviceName,
         VK_API_VERSION_MAJOR(gpuProps_.apiVersion), VK_API_VERSION_MINOR(gpuProps_.apiVersion),
         VK_API_VERSION_PATCH(gpuProps_.apiVersion), ycbcrSupported_ ? "sí" : "no",
         debugMessenger_ ? "activa" : "inactiva");
#endif
    return true;
}

bool VulkanContext::pickDevice() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    if (!n) return false;
    std::vector<VkPhysicalDevice> gpus(n);
    vkEnumeratePhysicalDevices(instance_, &n, gpus.data());

    // Se elige la MEJOR GPU de la máquina, no la primera: en un equipo con
    // gráfica integrada y otra dedicada, hay que usar la dedicada ✓ (si no,
    // el compositor y la exportación irían por la lenta sin avisar).
    // Puntos: gráfica dedicada > integrada, luego más memoria de vídeo, luego
    // la versión de API más alta ✓.
    struct Candidate {
        VkPhysicalDevice device = VK_NULL_HANDLE;
        VkPhysicalDeviceProperties props{};
        uint32_t family = 0;
        uint32_t score = 0;
        uint64_t memory = 0;
    };
    std::vector<Candidate> found;
    for (auto g : gpus) {
        // exige graphics+compute en una familia y 1.3 en el device
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(g, &p);
        if (p.apiVersion < VK_API_VERSION_1_3) continue;

        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(g, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qp(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(g, &qn, qp.data());
        for (uint32_t i = 0; i < qn; ++i) {
            constexpr VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if ((qp[i].queueFlags & need) != need) continue;
            Candidate c;
            c.device = g;
            c.props = p;
            c.family = i;
            // El tipo de dispositivo: la dedicada gana ✓.
            const bool discrete = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            c.score = (discrete ? 1000u : 0u) + (p.apiVersion & 0xFFFFu);
            // La memoria de vídeo: un criterio más (MB).
            VkPhysicalDeviceMemoryProperties mp{};
            vkGetPhysicalDeviceMemoryProperties(g, &mp);
            for (uint32_t m = 0; m < mp.memoryHeapCount; ++m)
                if (mp.memoryHeaps[m].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                    c.memory = std::max(c.memory, uint64_t(mp.memoryHeaps[m].size));
            found.push_back(c);
            break;
        }
    }
    if (found.empty()) return false;
    availableGpus_.clear();
    for (const Candidate& c : found) availableGpus_.emplace_back(c.props.deviceName);
    auto best = std::max_element(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score < b.score;
        return a.memory < b.memory;
    });
    // La que eligió la persona en Preferencias (útil en equipos con dos
    // tarjetas): si sigue en la máquina, manda sobre la puntuación.
    if (!preferredGpu_.empty()) {
        auto chosen = std::find_if(found.begin(), found.end(), [&](const Candidate& c) {
            return preferredGpu_ == c.props.deviceName;
        });
        if (chosen != found.end()) best = chosen;
        else LOGW("la GPU elegida (%s) no está en esta máquina: se usa la mejor", preferredGpu_.c_str());
    }
    gpu_ = best->device;
    gfxFamily_ = best->family;
    gpuProps_ = best->props;
    if (found.size() > 1)
        LOGI("hay %zu GPUs en la máquina; se usa la mejor: %s", found.size(), gpuProps_.deviceName);
    return true;
}

uint32_t VulkanContext::findMemoryType(uint32_t typeBits,
                                       VkMemoryPropertyFlags props) const {
    for (uint32_t i = 0; i < memProps_.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) &&
            (memProps_.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    return UINT32_MAX;
}

VkCommandBuffer VulkanContext::beginOneShot() {
    const auto envio = submitLock();
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = cmdPool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device_, &ai, &cmd);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    return cmd;
}

bool VulkanContext::checkResult(VkResult r, const char* where) {
    if (r == VK_SUCCESS) return true;
    if (r == VK_ERROR_DEVICE_LOST) {
        LOGE("VkResult VK_ERROR_DEVICE_LOST en %s -- device Vulkan perdido, deteniendo submits", where);
        deviceLost_ = true;
        return false;
    }
    // Otros codigos no-exito (VK_TIMEOUT, VK_SUBOPTIMAL_KHR, VK_ERROR_OUT_OF_DATE_KHR,
    // etc.) se manejan en el sitio de la llamada (reintentos/recreacion); aca
    // solo se deja constancia para diagnostico.
    LOGE("VkResult %d (no VK_SUCCESS) en %s", (int)r, where);
    return false;
}

void VulkanContext::endOneShot(VkCommandBuffer cmd) {
    // Todo el envío (y su espera, que da tiempo a que el búfer se libere)
    // bajo el cerrojo del envío: otro hilo de dibujo puede estar en vkQueueSubmit.
    const auto envio = submitLock();
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    checkResult(vkQueueSubmit(gfxQueue_, 1, &si, VK_NULL_HANDLE), "VulkanContext::endOneShot/vkQueueSubmit");
    vkQueueWaitIdle(gfxQueue_); // one-shot de setup solamente; hot path usa submit()
    vkFreeCommandBuffers(device_, cmdPool_, 1, &cmd);
}

void VulkanContext::freeCmd(VkCommandBuffer cmd) {
    const auto envio = submitLock();
    vkFreeCommandBuffers(device_, cmdPool_, 1, &cmd);
}

void VulkanContext::resetOneShot(VkCommandBuffer cmd) {
    const auto envio = submitLock();
    // Válido solo si la GPU terminó el uso anterior del cmd (fence esperado).
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
}

void VulkanContext::shutdown() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        // Persistir el cache ANTES de destruirlo: el driver recompila todo
        // el catálogo en cada launch sin esto.
        if (pipelineCache_ != VK_NULL_HANDLE && !pipelineCachePath_.empty()) {
            size_t sz = 0;
            if (vkGetPipelineCacheData(device_, pipelineCache_, &sz, nullptr) == VK_SUCCESS &&
                sz > 0 && sz < 64 * 1024 * 1024) {
                std::vector<uint8_t> data(sz);
                if (vkGetPipelineCacheData(device_, pipelineCache_, &sz, data.data()) == VK_SUCCESS) {
                    FILE* f = fopen(pipelineCachePath_.c_str(), "wb");
                    if (f) {
                        fwrite(data.data(), 1, sz, f);
                        fclose(f);
                        LOGI("Pipeline cache guardado: %zu bytes", sz);
                    }
                }
            }
        }
        vkDestroyPipelineCache(device_, pipelineCache_, nullptr);
        pipelineCache_ = VK_NULL_HANDLE;
        vkDestroyCommandPool(device_, cmdPool_, nullptr);
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE) {
#if !defined(__ANDROID__)
        if (debugMessenger_ != VK_NULL_HANDLE) {
            auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)
                vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT");
            if (destroy) destroy(instance_, debugMessenger_, nullptr);
            debugMessenger_ = VK_NULL_HANDLE;
        }
#endif
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
}

} // namespace dcore
