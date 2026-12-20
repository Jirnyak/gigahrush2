#include "render/vk_device.h"

#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_common.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace giga::gpu {

namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

#ifdef __APPLE__
void ensure_moltenvk_icd() {
    if (std::getenv("VK_ICD_FILENAMES") || std::getenv("VK_DRIVER_FILES"))
        return;

    auto try_icd = [](const char* path) -> bool {
        if (!path || *path == '\0') return false;
        std::FILE* fp = fopen_utf8(path, "rb");
        if (!fp) return false;
        std::fclose(fp);
        SDL_setenv_unsafe("VK_ICD_FILENAMES", path, 1);
        std::fprintf(stderr, "[vk] MoltenVK ICD: %s\n", path);
        return true;
    };

    // SDL3: SDL_GetBasePath() returns an SDL-owned const char* (do NOT SDL_free).
    if (const char* base = SDL_GetBasePath(); base && *base != '\0') {
        std::string root(base);
        if (root.back() != '/') root.push_back('/');
        const char* rels[] = {
            "MoltenVK_icd.json",
            "vulkan/icd.d/MoltenVK_icd.json",
            "share/vulkan/icd.d/MoltenVK_icd.json",
            "../Resources/vulkan/icd.d/MoltenVK_icd.json",
        };
        for (const char* rel : rels) {
            const std::string cand = root + rel;
            if (try_icd(cand.c_str())) return;
        }
    }

    const char* cands[] = {
        "/opt/homebrew/share/vulkan/icd.d/MoltenVK_icd.json",
        "/opt/homebrew/etc/vulkan/icd.d/MoltenVK_icd.json",
        "/usr/local/share/vulkan/icd.d/MoltenVK_icd.json",
        "/usr/local/etc/vulkan/icd.d/MoltenVK_icd.json",
    };
    for (const char* c : cands) {
        if (try_icd(c)) return;
    }
}
#endif

bool instance_has_layer(const char* name) {
    std::uint32_t n = 0;
    if (vkEnumerateInstanceLayerProperties(&n, nullptr) != VK_SUCCESS || n == 0)
        return false;
    std::vector<VkLayerProperties> layers(n);
    const VkResult r = vkEnumerateInstanceLayerProperties(&n, layers.data());
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return false;
    layers.resize(n);
    for (const auto& l : layers)
        if (std::strcmp(l.layerName, name) == 0) return true;
    return false;
}

bool instance_has_ext(const char* name) {
    std::uint32_t n = 0;
    if (vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr) != VK_SUCCESS
        || n == 0)
        return false;
    std::vector<VkExtensionProperties> exts(n);
    const VkResult r =
        vkEnumerateInstanceExtensionProperties(nullptr, &n, exts.data());
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return false;
    exts.resize(n);
    for (const auto& e : exts)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

void push_unique_ext(std::vector<const char*>& exts, const char* name) {
    for (const char* existing : exts)
        if (std::strcmp(existing, name) == 0) return;
    exts.push_back(name);
}

PFN_vkGetPhysicalDeviceMemoryProperties2 resolve_get_mem_props2(
    VkInstance inst, const VkPhysicalDeviceProperties& p, bool hasKhrExt) {
    if (inst == VK_NULL_HANDLE) return nullptr;
    if (p.apiVersion >= VK_API_VERSION_1_1) {
        auto fn = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
            vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceMemoryProperties2"));
        if (fn) return fn;
    }
    if (hasKhrExt) {
        auto fn = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
            vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceMemoryProperties2KHR"));
        if (fn) return fn;
    }
    return nullptr;
}

bool device_has_ext(VkPhysicalDevice dev, const char* name) {
    std::uint32_t n = 0;
    if (vkEnumerateDeviceExtensionProperties(dev, nullptr, &n, nullptr)
            != VK_SUCCESS
        || n == 0)
        return false;
    std::vector<VkExtensionProperties> exts(n);
    const VkResult r =
        vkEnumerateDeviceExtensionProperties(dev, nullptr, &n, exts.data());
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return false;
    exts.resize(n);
    for (const auto& e : exts)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL debug_cb(
    VkDebugUtilsMessageSeverityFlagBitsEXT sev,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
        std::fprintf(stderr, "[vk] %s\n", data->pMessage);
    return VK_FALSE;
}

QueueFamilies find_queues(VkPhysicalDevice dev, VkSurfaceKHR surface) {
    QueueFamilies q;
    std::uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(dev, &n, nullptr);
    if (n == 0) return q;
    std::vector<VkQueueFamilyProperties> fams(n);
    vkGetPhysicalDeviceQueueFamilyProperties(dev, &n, fams.data());
    for (std::uint32_t i = 0; i < n; ++i) {
        const bool gfx = (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        VkBool32 present = VK_FALSE;
        const VkResult sr =
            vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, surface, &present);
        if (sr != VK_SUCCESS) present = VK_FALSE;
        if (gfx && present) {
            q.graphics = i;
            q.present = i;
            return q;
        }
        if (gfx && q.graphics == UINT32_MAX) q.graphics = i;
        if (present && q.present == UINT32_MAX) q.present = i;
    }
    return q;
}

int score_device(const VkPhysicalDeviceProperties& p) {
    if (p.limits.maxPushConstantsSize < 128u ||
        p.limits.maxPerStageDescriptorStorageBuffers < 12u)
        return -1;
    int s = 0;
    if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) s += 1000;
    else if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) s += 500;
    s += static_cast<int>(p.limits.maxImageDimension2D / 1024);
    return s;
}

}

GpuClass classify_gpu(const VkPhysicalDeviceProperties& p) noexcept {
    if (p.vendorID == 0x106Bu || std::strstr(p.deviceName, "Apple") != nullptr)
        return GpuClass::AppleTbdr;
    if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        return GpuClass::Discrete;
    if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
        return GpuClass::Integrated;
    return GpuClass::Software;
}

const char* gpu_class_name(GpuClass c) noexcept {
    switch (c) {
        case GpuClass::Discrete:   return "discrete";
        case GpuClass::AppleTbdr:  return "apple-tbdr";
        case GpuClass::Integrated: return "integrated";
        case GpuClass::Software:   return "software";
    }
    return "unknown";
}

bool VulkanDevice::init(SDL_Window* window, bool enableValidation) {
    if (instance != VK_NULL_HANDLE) destroy();
#ifdef __APPLE__
    ensure_moltenvk_icd();
#endif
    // Instance extensions SDL needs for the window surface. SDL3 returns an
    // owned array in one call.
    std::uint32_t sdlN = 0;
    const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&sdlN);
    if (!sdlExts) {
        std::fprintf(stderr, "[vk] SDL_Vulkan_GetInstanceExtensions: %s\n",
                     SDL_GetError());
        return false;
    }
    std::vector<const char*> exts(sdlExts, sdlExts + sdlN);
    const bool hasProps2Ext =
        instance_has_ext(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    if (hasProps2Ext)
        push_unique_ext(exts, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
#ifdef __APPLE__
    push_unique_ext(exts, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    push_unique_ext(exts, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
#endif

    validation = enableValidation && instance_has_layer(kValidationLayer);
    if (enableValidation && !validation)
        std::fprintf(stderr,
                     "[vk] validation requested but %s not installed; "
                     "continuing without.\n", kValidationLayer);
    if (validation) exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "gigahrush2";
    app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app.pEngineName = "gigahrush2";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
#ifdef __APPLE__
    ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
    const char* layers[] = {kValidationLayer};
    if (validation) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = layers;
    }
    VkResult ir = vkCreateInstance(&ci, nullptr, &instance);
    if (ir == VK_ERROR_LAYER_NOT_PRESENT && validation) {
        std::fprintf(stderr,
                     "[vk] %s enumerated but not loadable; continuing without "
                     "validation.\n", kValidationLayer);
        validation = false;
        ci.enabledLayerCount = 0;
        ci.ppEnabledLayerNames = nullptr;
        ir = vkCreateInstance(&ci, nullptr, &instance);
    }
    if (ir != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkCreateInstance failed: %s (%d)\n",
                     vk_result_str(ir), static_cast<int>(ir));
        return false;
    }

    if (validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        if (create) {
            VkDebugUtilsMessengerCreateInfoEXT dci{};
            dci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            dci.messageSeverity =
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            dci.messageType =
                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            dci.pfnUserCallback = debug_cb;
            const VkResult dr = create(instance, &dci, nullptr, &debug);
            if (dr != VK_SUCCESS) {
                std::fprintf(stderr,
                             "[vk] vkCreateDebugUtilsMessengerEXT failed: %s\n",
                             vk_result_str(dr));
                debug = VK_NULL_HANDLE;
            }
        }
    }

    // Window surface (SDL owns platform specifics). SDL3 takes an allocator arg
    // and returns bool.
    if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) {
        std::fprintf(stderr, "[vk] SDL_Vulkan_CreateSurface: %s\n",
                     SDL_GetError());
        destroy();
        return false;
    }

    std::uint32_t devN = 0;
    VkResult er = vkEnumeratePhysicalDevices(instance, &devN, nullptr);
    if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || devN == 0) {
        std::fprintf(stderr, "[vk] no Vulkan physical devices (%s)\n",
                     vk_result_str(er));
        destroy();
        return false;
    }
    std::vector<VkPhysicalDevice> devs(devN);
    er = vkEnumeratePhysicalDevices(instance, &devN, devs.data());
    if (er != VK_SUCCESS && er != VK_INCOMPLETE) {
        std::fprintf(stderr, "[vk] vkEnumeratePhysicalDevices failed: %s\n",
                     vk_result_str(er));
        destroy();
        return false;
    }
    devs.resize(devN);

    int best = -1;
    for (auto d : devs) {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(d, &p);
        QueueFamilies q = find_queues(d, surface);
        if (!q.complete()) continue;
        if (!device_has_ext(d, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
        int sc = score_device(p);
        if (sc > best) {
            best = sc;
            physical = d;
            families = q;
            props = p;
        }
    }
    if (physical == VK_NULL_HANDLE) {
        std::fprintf(stderr,
                     "[vk] no suitable GPU (need graphics+present+swapchain)\n");
        destroy();
        return false;
    }
    gpuClass = classify_gpu(props);

    {
        std::uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, nullptr);
        std::vector<VkQueueFamilyProperties> fams(n);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, fams.data());
        if (families.graphics < n)
            graphicsTimestampValidBits = fams[families.graphics].timestampValidBits;
    }

    float prio = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> qcis;
    VkDeviceQueueCreateInfo qg{};
    qg.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qg.queueFamilyIndex = families.graphics;
    qg.queueCount = 1;
    qg.pQueuePriorities = &prio;
    qcis.push_back(qg);
    if (families.present != families.graphics) {
        VkDeviceQueueCreateInfo qp = qg;
        qp.queueFamilyIndex = families.present;
        qcis.push_back(qp);
    }

    pfnGetMemProps2 = resolve_get_mem_props2(instance, props, hasProps2Ext);
    std::vector<const char*> devExts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    if (device_has_ext(physical, "VK_KHR_portability_subset"))
        devExts.push_back("VK_KHR_portability_subset");
    if (pfnGetMemProps2 != nullptr &&
        device_has_ext(physical, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
        devExts.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        memoryBudget = true;
    }

    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physical, &supported);
    VkPhysicalDeviceFeatures feats{};
    // Индексы SSBO приходят из GPU-таблиц (страницы, пятна): без robustness устаревший слот — UB
    if (supported.robustBufferAccess) feats.robustBufferAccess = VK_TRUE;
    if (supported.textureCompressionBC) feats.textureCompressionBC = VK_TRUE;
    if (supported.textureCompressionASTC_LDR) feats.textureCompressionASTC_LDR = VK_TRUE;
    if (supported.samplerAnisotropy) feats.samplerAnisotropy = VK_TRUE;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = static_cast<std::uint32_t>(qcis.size());
    dci.pQueueCreateInfos = qcis.data();
    dci.enabledExtensionCount = static_cast<std::uint32_t>(devExts.size());
    dci.ppEnabledExtensionNames = devExts.data();
    dci.pEnabledFeatures = &feats;
    const VkResult cdr = vkCreateDevice(physical, &dci, nullptr, &device);
    if (cdr != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkCreateDevice failed: %s (%d)\n",
                     vk_result_str(cdr), static_cast<std::int32_t>(cdr));
        destroy();
        return false;
    }

    vkGetDeviceQueue(device, families.graphics, 0, &graphicsQueue);
    vkGetDeviceQueue(device, families.present, 0, &presentQueue);

    std::fprintf(stderr,
                 "[vk] device: %s [%s] | api %u.%u.%u | queues g=%u p=%u | "
                 "validation=%d\n",
                 props.deviceName, gpu_class_name(gpuClass),
                 VK_VERSION_MAJOR(props.apiVersion),
                 VK_VERSION_MINOR(props.apiVersion),
                 VK_VERSION_PATCH(props.apiVersion), families.graphics,
                 families.present, static_cast<int>(validation));
    {
        const VramBudgetInfo vb = query_vram_budget();
        constexpr double kMiB = 1024.0 * 1024.0;
        std::fprintf(stderr,
                     "[vk] vram: budget=%.0f MiB | usage=%.0f MiB | capacity=%.0f MiB (%s)\n",
                     static_cast<double>(vb.budgetBytes) / kMiB,
                     static_cast<double>(vb.usageBytes) / kMiB,
                     static_cast<double>(vb.capacityBytes) / kMiB,
                     vb.hasExtBudget ? "VK_EXT_memory_budget" : "heap-fallback");
    }
    return true;
}

bool VulkanDevice::init_headless(bool enableValidation) {
    if (instance != VK_NULL_HANDLE) destroy();
#ifdef __APPLE__
    ensure_moltenvk_icd();
#endif
    std::vector<const char*> exts;
    const bool hasProps2Ext =
        instance_has_ext(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    if (hasProps2Ext)
        push_unique_ext(exts, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
#ifdef __APPLE__
    push_unique_ext(exts, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    push_unique_ext(exts, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
#endif

    validation = enableValidation && instance_has_layer(kValidationLayer);
    if (enableValidation && !validation)
        std::fprintf(stderr,
                     "[vk] validation requested but %s not installed; "
                     "continuing without.\n", kValidationLayer);
    if (validation) exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "gigahrush2-headless";
    app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app.pEngineName = "gigahrush2";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
#ifdef __APPLE__
    ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
    const char* layers[] = {kValidationLayer};
    if (validation) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = layers;
    }
    VkResult ir = vkCreateInstance(&ci, nullptr, &instance);
    if (ir == VK_ERROR_LAYER_NOT_PRESENT && validation) {
        validation = false;
        ci.enabledLayerCount = 0;
        ci.ppEnabledLayerNames = nullptr;
        ir = vkCreateInstance(&ci, nullptr, &instance);
    }
    if (ir != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkCreateInstance (headless) failed: %s (%d)\n",
                     vk_result_str(ir), static_cast<int>(ir));
        return false;
    }

    std::uint32_t devN = 0;
    VkResult er = vkEnumeratePhysicalDevices(instance, &devN, nullptr);
    if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || devN == 0) {
        std::fprintf(stderr, "[vk] no Vulkan physical devices (%s)\n",
                     vk_result_str(er));
        destroy();
        return false;
    }
    std::vector<VkPhysicalDevice> devs(devN);
    er = vkEnumeratePhysicalDevices(instance, &devN, devs.data());
    if (er != VK_SUCCESS && er != VK_INCOMPLETE) {
        std::fprintf(stderr, "[vk] vkEnumeratePhysicalDevices failed: %s\n",
                     vk_result_str(er));
        destroy();
        return false;
    }
    devs.resize(devN);

    int best = -1;
    for (auto d : devs) {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(d, &p);
        std::uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, nullptr);
        std::vector<VkQueueFamilyProperties> fams(n);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, fams.data());
        std::uint32_t compute = UINT32_MAX;
        for (std::uint32_t i = 0; i < n; ++i) {
            if (fams[i].queueFlags & VK_QUEUE_COMPUTE_BIT) { compute = i; break; }
        }
        if (compute == UINT32_MAX) continue;
        int sc = score_device(p);
        if (sc > best) {
            best = sc;
            physical = d;
            families.graphics = compute;
            families.present = compute;
            props = p;
        }
    }
    if (physical == VK_NULL_HANDLE) {
        std::fprintf(stderr, "[vk] no compute-capable GPU\n");
        destroy();
        return false;
    }
    gpuClass = classify_gpu(props);

    {
        std::uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, nullptr);
        std::vector<VkQueueFamilyProperties> fams(n);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, fams.data());
        if (families.graphics < n)
            graphicsTimestampValidBits = fams[families.graphics].timestampValidBits;
    }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qg{};
    qg.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qg.queueFamilyIndex = families.graphics;
    qg.queueCount = 1;
    qg.pQueuePriorities = &prio;

    pfnGetMemProps2 = resolve_get_mem_props2(instance, props, hasProps2Ext);
    std::vector<const char*> devExts;
    if (device_has_ext(physical, "VK_KHR_portability_subset"))
        devExts.push_back("VK_KHR_portability_subset");
    if (pfnGetMemProps2 != nullptr &&
        device_has_ext(physical, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
        devExts.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        memoryBudget = true;
    }

    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physical, &supported);
    VkPhysicalDeviceFeatures feats{};
    if (supported.robustBufferAccess) feats.robustBufferAccess = VK_TRUE;
    if (supported.textureCompressionBC) feats.textureCompressionBC = VK_TRUE;
    if (supported.textureCompressionASTC_LDR) feats.textureCompressionASTC_LDR = VK_TRUE;
    if (supported.samplerAnisotropy) feats.samplerAnisotropy = VK_TRUE;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qg;
    dci.enabledExtensionCount = static_cast<std::uint32_t>(devExts.size());
    dci.ppEnabledExtensionNames = devExts.data();
    dci.pEnabledFeatures = &feats;
    const VkResult cdr = vkCreateDevice(physical, &dci, nullptr, &device);
    if (cdr != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkCreateDevice (headless) failed: %s (%d)\n",
                     vk_result_str(cdr), static_cast<std::int32_t>(cdr));
        destroy();
        return false;
    }

    vkGetDeviceQueue(device, families.graphics, 0, &graphicsQueue);
    presentQueue = graphicsQueue;

    std::fprintf(stderr,
                 "[vk] headless device: %s | api %u.%u.%u | compute family %u | "
                 "validation=%d\n",
                 props.deviceName, VK_VERSION_MAJOR(props.apiVersion),
                 VK_VERSION_MINOR(props.apiVersion),
                 VK_VERSION_PATCH(props.apiVersion), families.graphics,
                 static_cast<int>(validation));
    {
        const VramBudgetInfo vb = query_vram_budget();
        constexpr double kMiB = 1024.0 * 1024.0;
        std::fprintf(stderr,
                     "[vk] vram: budget=%.0f MiB | usage=%.0f MiB | capacity=%.0f MiB (%s)\n",
                     static_cast<double>(vb.budgetBytes) / kMiB,
                     static_cast<double>(vb.usageBytes) / kMiB,
                     static_cast<double>(vb.capacityBytes) / kMiB,
                     vb.hasExtBudget ? "VK_EXT_memory_budget" : "heap-fallback");
    }
    return true;
}

void VulkanDevice::destroy() {
    if (device) {
        vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (surface) {
        vkDestroySurfaceKHR(instance, surface, nullptr);
        surface = VK_NULL_HANDLE;
    }
    if (debug) {
        auto destroyFn = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroyFn) destroyFn(instance, debug, nullptr);
        debug = VK_NULL_HANDLE;
    }
    if (instance) {
        vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
    physical = VK_NULL_HANDLE;
    graphicsQueue = VK_NULL_HANDLE;
    presentQueue = VK_NULL_HANDLE;
    families = {};
    props = {};
    gpuClass = GpuClass::Discrete;
    graphicsTimestampValidBits = 0;
    pfnGetMemProps2 = nullptr;
    validation = false;
    memoryBudget = false;
}

VramBudgetInfo VulkanDevice::query_vram_budget() const {
    VramBudgetInfo out{};
    if (physical == VK_NULL_HANDLE) return out;
    if (memoryBudget && pfnGetMemProps2 != nullptr) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
        budget.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
        VkPhysicalDeviceMemoryProperties2 mp2{};
        mp2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
        mp2.pNext = &budget;
        pfnGetMemProps2(physical, &mp2);
        const VkPhysicalDeviceMemoryProperties& mp = mp2.memoryProperties;
        for (std::uint32_t h = 0; h < mp.memoryHeapCount; ++h) {
            if ((mp.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0)
                continue;
            out.capacityBytes += mp.memoryHeaps[h].size;
            out.budgetBytes += budget.heapBudget[h];
            out.usageBytes += budget.heapUsage[h];
        }
        if (out.budgetBytes > 0) {
            out.hasExtBudget = true;
            return out;
        }
    }
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(physical, &mp);
    out.capacityBytes = 0;
    for (std::uint32_t h = 0; h < mp.memoryHeapCount; ++h) {
        if ((mp.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0)
            continue;
        out.capacityBytes += mp.memoryHeaps[h].size;
    }
    out.budgetBytes = out.capacityBytes;
    MemTallyEntry none[1];
    VkDeviceSize tallied = 0;
    mem_tally_snapshot(none, 0, &tallied);
    out.usageBytes = tallied;
    out.hasExtBudget = false;
    return out;
}

DeviceLocalBudget device_local_budget(const VulkanDevice& dev) {
    const VramBudgetInfo info = dev.query_vram_budget();
    DeviceLocalBudget out;
    out.limit = info.budgetBytes;
    out.used = info.usageBytes;
    return out;
}

void write_device_report(const VulkanDevice& dev, const char* when) {
    if (dev.physical == VK_NULL_HANDLE) return;
    const VkPhysicalDeviceProperties& p = dev.props;
    const char* kind = "неизвестно";
    switch (p.deviceType) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   kind = "дискретная"; break;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: kind = "встроенная"; break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    kind = "виртуальная"; break;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            kind = "ЦП (software)"; break;
        default: break;
    }
    std::fprintf(stderr, "[report] ===== машина (%s) =====\n", when);
    std::fprintf(stderr,
                 "[report] GPU: %s | тип %s (%s) | api %u.%u.%u | драйвер raw "
                 "0x%08X | vendor 0x%04X\n",
                 p.deviceName, kind, gpu_class_name(dev.gpuClass),
                 VK_VERSION_MAJOR(p.apiVersion),
                 VK_VERSION_MINOR(p.apiVersion), VK_VERSION_PATCH(p.apiVersion),
                 static_cast<std::uint32_t>(p.driverVersion),
                 static_cast<std::uint32_t>(p.vendorID));

    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2 mp2{};
    mp2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
    const bool useBudgetExt = dev.memoryBudget && dev.pfnGetMemProps2 != nullptr;
    if (useBudgetExt) {
        mp2.pNext = &budget;
        dev.pfnGetMemProps2(dev.physical, &mp2);
    } else {
        vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp2.memoryProperties);
    }
    const VkPhysicalDeviceMemoryProperties& mp = mp2.memoryProperties;

    constexpr double kMiB = 1024.0 * 1024.0;
    for (std::uint32_t h = 0; h < mp.memoryHeapCount; ++h) {
        const bool local =
            (mp.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
        if (useBudgetExt)
            std::fprintf(stderr,
                         "[report] куча %u: %.0f МиБ%s | бюджет %.0f МиБ, "
                         "занято всеми %.0f МиБ\n",
                         h, static_cast<double>(mp.memoryHeaps[h].size) / kMiB,
                         local ? " DEVICE_LOCAL" : "",
                         static_cast<double>(budget.heapBudget[h]) / kMiB,
                         static_cast<double>(budget.heapUsage[h]) / kMiB);
        else
            std::fprintf(stderr, "[report] куча %u: %.0f МиБ%s\n", h,
                         static_cast<double>(mp.memoryHeaps[h].size) / kMiB,
                         local ? " DEVICE_LOCAL" : "");
    }
    if (!useBudgetExt)
        std::fprintf(stderr,
                     "[report] VK_EXT_memory_budget нет — взгляда драйвера на "
                     "занятость кучи не будет, только её полный размер\n");

    MemTallyEntry top[16];
    VkDeviceSize total = 0;
    const std::size_t n = mem_tally_snapshot(top, 16, &total);
    std::fprintf(stderr,
                 "[report] наши аллокации: %.1f МиБ (сумма всех "
                 "vkAllocateMemory), крупнейшие:\n",
                 static_cast<double>(total) / kMiB);
    for (std::size_t i = 0; i < n; ++i)
        std::fprintf(stderr, "[report]   %8.1f МиБ  %s\n",
                     static_cast<double>(top[i].bytes) / kMiB, top[i].label);

    const VkDeviceSize limit = device_local_budget(dev).limit;
    if (limit && total > spill_threshold(limit))
        std::fprintf(stderr,
                     "[report] ВНИМАНИЕ: просим %.0f МиБ при пределе %.0f МиБ "
                     "(%.0f%%) — дискретная карта начнёт возить это через "
                     "PCIe, и кадр упадёт в разы без единой ошибки Vulkan\n",
                     static_cast<double>(total) / kMiB,
                     static_cast<double>(limit) / kMiB,
                     100.0 * static_cast<double>(total)
                         / static_cast<double>(limit));
}

} // namespace giga::gpu
