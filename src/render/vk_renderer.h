#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "render/gpu_timer.h"
#include "render/vk_common.h"

struct SDL_Window;

namespace giga::gpu {

struct VulkanDevice;
struct VulkanSwapchain;

struct VulkanRenderer {
    // Non-owning; must outlive the renderer.
    VulkanDevice* dev = nullptr;

    VkRenderPass renderPass = VK_NULL_HANDLE; // сценовый пас (HDR-таргет)
    VkFormat depthFormat = VK_FORMAT_D32_SFLOAT;
    VkImage depthImage = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;

    // Оффскрин HDR-таргет сцены — вход пост-паса.
    VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImage hdrImage = VK_NULL_HANDLE;
    VkDeviceMemory hdrMemory = VK_NULL_HANDLE;
    VkImageView hdrView = VK_NULL_HANDLE;
    VkSampler hdrSampler = VK_NULL_HANDLE;

    // Пост-пас: свопчейн-таргет, полноэкранный треугольник + ImGui поверх.
    VkRenderPass postRenderPass = VK_NULL_HANDLE;

    bool crtEnabled = true;
    bool stereo3d = false;
    float chromaticAberration = 0.003f;
    float crtCurvature = 0.035f;
    float scanlineIntensity = 0.35f;
    float vignettePower = 0.40f;
    float phosphorWash = 0.04f;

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

    // Begins command buffer recording for the frame without starting the render pass.
    bool begin_frame_cmd(SDL_Window* window);
    // Begins the scene render pass with the given clear colour.
    void begin_pass(float r, float g, float b);

    // Begins the frame + scene pass with the given clear colour. Returns false
    // if the frame was skipped (e.g. swapchain out of date / minimized).
    bool begin_frame(SDL_Window* window, float r, float g, float b);

    void begin_post_pass();

    // Closes the post pass, submits, and presents.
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
    bool recreate(SDL_Window* window);

private:
    VulkanSwapchain* swapchain_ = nullptr;
    VkBuffer captureTo_ = VK_NULL_HANDLE;
    VkExtent2D captureExtent_{0, 0}; // extent, под который сайзился буфер
    bool captureDone_ = false;
    VkFramebuffer sceneFramebuffer_ = VK_NULL_HANDLE; // hdrView + depthView
    std::vector<VkFramebuffer> postFramebuffers_;     // по свопчейн-имиджу

    VkDescriptorSetLayout postSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool postPool_ = VK_NULL_HANDLE;
    VkDescriptorSet postSet_ = VK_NULL_HANDLE;
    VkPipelineLayout postLayout_ = VK_NULL_HANDLE;
    VkPipeline postPipeline_ = VK_NULL_HANDLE;
    VkDeviceSize hdrTalliedBytes_ = 0;
    VkDeviceSize depthTalliedBytes_ = 0;

    bool create_render_pass();
    bool create_post_render_pass();
    bool create_hdr_target();
    void destroy_hdr_target();
    bool create_depth();
    void destroy_depth();
    bool create_framebuffers();
    void destroy_framebuffers();
    bool create_post_descriptors();
    void write_post_descriptor();
    bool create_post_pipeline(const char* shaderDir);
    bool create_commands();
    bool create_frame_sync();
    bool create_present_semaphores();
    void destroy_present_semaphores();
    bool acquire_frame(SDL_Window* window);
    void begin_render_pass(float r, float g, float b);
};

} // namespace giga::gpu
