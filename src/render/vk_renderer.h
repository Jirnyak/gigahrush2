#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "render/crt_style.h"
#include "render/gpu_timer.h"
#include "render/vk_common.h"

struct SDL_Window;

namespace giga::gpu {

// Биты декомпозиции GIGA_SKIP — зеркала в raymarch.frag, prop.frag и cull.comp
inline constexpr std::uint32_t kSkipRmSub     = 1u << 0u;
inline constexpr std::uint32_t kSkipRmMed     = 1u << 1u;
inline constexpr std::uint32_t kSkipRmAo      = 1u << 2u;
inline constexpr std::uint32_t kSkipRmMat     = 1u << 3u;
inline constexpr std::uint32_t kSkipRmLit     = 1u << 4u;
inline constexpr std::uint32_t kSkipMeshMat   = 1u << 6u;
inline constexpr std::uint32_t kSkipMeshLit   = 1u << 7u;
inline constexpr std::uint32_t kSkipMeshMed   = 1u << 9u;
inline constexpr std::uint32_t kSkipCull      = 1u << 10u;
inline constexpr std::uint32_t kSkipCullTest  = 1u << 11u;
inline constexpr std::uint32_t kSkipPost      = 1u << 12u;
inline constexpr std::uint32_t kSkipHalfLight = 1u << 13u;
inline constexpr std::uint32_t kSkipCrt       = 1u << 14u;
inline constexpr std::uint32_t kSkipAllBits   = (1u << 15u) - 1u;
static_assert(kSkipAllBits < (1u << 23u),
              "GIGA_SKIP bitmask must round-trip losslessly through IEEE-754 float");

inline std::uint32_t raster_skip_mask() noexcept {
    static const std::uint32_t kMask = []() noexcept -> std::uint32_t {
        struct SkipToken { const char* name; std::uint32_t bit; };
        constexpr SkipToken kTokens[] = {
            {"rm_sub", kSkipRmSub},       {"rm_med", kSkipRmMed},
            {"rm_ao", kSkipRmAo},         {"rm_mat", kSkipRmMat},
            {"rm_lit", kSkipRmLit},
            {"mesh_mat", kSkipMeshMat},   {"mesh_lit", kSkipMeshLit},
            {"mesh_med", kSkipMeshMed},
            {"cull", kSkipCull},          {"cull_test", kSkipCullTest},
            {"post", kSkipPost},          {"halflight", kSkipHalfLight},
            {"crt", kSkipCrt},
        };
        const char* env = std::getenv("GIGA_SKIP");
        if (!env || !*env) return 0u;
        std::uint32_t mask = 0u;
        const char* p = env;
        while (*p) {
            while (*p == ',' || *p == ';' || *p == ' ' || *p == '\t') ++p;
            if (!*p) break;
            const char* start = p;
            while (*p && *p != ',' && *p != ';' && *p != ' ' && *p != '\t') ++p;
            const std::size_t len = static_cast<std::size_t>(p - start);
            for (const SkipToken& t : kTokens) {
                if (std::strlen(t.name) == len &&
                    std::memcmp(start, t.name, len) == 0) {
                    mask |= t.bit;
                    break;
                }
            }
        }
        if (mask != 0u)
            std::fprintf(stderr,
                         "[skip] raster decompose mask=0x%x (GIGA_SKIP=%s)\n",
                         mask, env);
        return mask;
    }();
    return kMask;
}

struct VulkanDevice;
struct VulkanSwapchain;

struct VulkanRenderer {
    VulkanDevice* dev = nullptr;

    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkFormat depthFormat = VK_FORMAT_D32_SFLOAT;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;

    VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkDeviceMemory hdrMemory = VK_NULL_HANDLE;
    VkSampler hdrSampler = VK_NULL_HANDLE;

    VkRenderPass postRenderPass = VK_NULL_HANDLE;

    bool crtEnabled = true;
    bool stereo3d = false;
    float chromaticAberration = crt::CrtConfigLimits::kChromaticAberrationDef;
    float crtCurvature = crt::CrtConfigLimits::kCurvatureDef;
    float scanlineIntensity = crt::CrtConfigLimits::kScanlineDef;
    float vignettePower = crt::CrtConfigLimits::kVignetteDef;
    float phosphorWash = crt::CrtConfigLimits::kPhosphorWashDef;
    float scanlineAmp = 1.0f;
    float aberrationAmp = 1.0f;
    float vignetteAmp = 1.0f;
    float gammaLift = 1.0f;
    float psi01 = 1.0f;
    bool safeNoFlicker = false;
    bool shotCleanMode = false;

    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd[kMaxFramesInFlight] = {};

    VkSemaphore imageAvailable[kMaxFramesInFlight] = {};
    VkFence inFlight[kMaxFramesInFlight] = {};
    std::vector<VkSemaphore> renderFinished; // one per swapchain image
    std::vector<VkFence> imagesInFlight;

    std::uint32_t currentFrame = 0;
    std::uint32_t currentImageIndex = 0;
    bool framebufferResized = false;
    bool deviceLost = false;

    GpuTimer timer;

    bool init(VulkanDevice& dev, SDL_Window* window, const char* shaderDir);
    void destroy();

    bool begin_frame_cmd(SDL_Window* window);
    void begin_pass(float r, float g, float b);

    bool begin_frame(SDL_Window* window, float r, float g, float b);

    void begin_post_pass();

    bool end_frame(SDL_Window* window);

    VkCommandBuffer current_cmd() const { return cmd[currentFrame]; }

    // Копию пишет следующий end_frame до present: после vkQueuePresentKHR образ свопчейна не наш
    void request_capture(VkBuffer dst, VkExtent2D extent) {
        captureTo_ = dst;
        captureExtent_ = extent;
        captureDone_ = false;
    }
    bool capture_done() const { return captureDone_; }
    void clear_capture() { captureTo_ = VK_NULL_HANDLE; captureDone_ = false; }

    // Owned swapchain access for the cube pass (viewport, extent, format).
    const VulkanSwapchain& swap() const { return *swapchain_; }
    void set_render_scale(float scale) noexcept;
    VkExtent2D scene_extent() const noexcept { return sceneExtent_; }
    float render_scale() const noexcept { return activeRenderScale_; }
    std::uint32_t scene_target_gen() const noexcept { return sceneTargetGen_; }
    bool recreate(SDL_Window* window);

private:
    VulkanSwapchain* swapchain_ = nullptr;
    VkBuffer captureTo_ = VK_NULL_HANDLE;
    VkExtent2D captureExtent_{0, 0}; // extent, под который сайзился буфер
    bool captureDone_ = false;
    VkExtent2D sceneExtent_{0, 0};
    float activeRenderScale_ = 1.0f;
    float desiredRenderScale_ = 1.0f;
    bool sceneScaleDirty_ = false;
    std::uint32_t sceneTargetGen_ = 0u;

    VkImage hdrImages_[kMaxFramesInFlight] = {};
    VkImageView hdrViews_[kMaxFramesInFlight] = {};
    VkImage depthImages_[kMaxFramesInFlight] = {};
    VkImageView depthViews_[kMaxFramesInFlight] = {};
    VkFramebuffer sceneFramebuffers_[kMaxFramesInFlight] = {};
    std::vector<VkFramebuffer> postFramebuffers_;     // по свопчейн-имиджу

    VkDescriptorSetLayout postSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool postPool_ = VK_NULL_HANDLE;
    VkDescriptorSet postSets_[kMaxFramesInFlight] = {};
    VkPipelineLayout postLayout_ = VK_NULL_HANDLE;
    VkPipeline postPipeline_ = VK_NULL_HANDLE;
    VkImageView boundPostHdrViews_[kMaxFramesInFlight] = {};
    VkDeviceSize hdrTalliedBytes_ = 0;
    VkDeviceSize depthTalliedBytes_ = 0;
    bool sceneMemShared_ = false;
    bool imageAcquired_ = false;
    bool inScenePass_ = false;
    bool inPostPass_ = false;

    bool apply_scene_scale();
    bool create_render_pass();
    bool create_post_render_pass();
    bool create_scene_targets();
    void destroy_scene_targets();
    bool create_scene_framebuffers();
    void destroy_scene_framebuffers();
    bool create_framebuffers();
    void destroy_framebuffers();
    bool create_post_descriptors();
    void write_post_descriptor();
    bool create_post_pipeline(const char* shaderDir);
    bool create_commands();
    bool create_frame_sync();
    bool recreate_image_available_semaphores();
    bool create_present_semaphores();
    void destroy_present_semaphores();
    bool acquire_frame(SDL_Window* window);
    void begin_render_pass(float r, float g, float b);
};

} // namespace giga::gpu
