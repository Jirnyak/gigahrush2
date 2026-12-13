#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

namespace giga::gpu {

struct VulkanDevice;

class VulkanTextureArray {
public:
    bool init(VulkanDevice& dev, std::uint32_t layers, std::uint32_t width,
              std::uint32_t height, std::uint32_t mips, bool unorm = false,
              std::uint32_t mipSkip = 0);

    bool load_layer(std::uint32_t layer, const char* path);

    bool finish();

    void destroy();

    bool ready() const { return ready_; }

    VkImageView view() const { return view_; }
    VkSampler sampler() const { return sampler_; }
    VkDescriptorSetLayout set_layout() const { return setLayout_; }
    VkDescriptorSet descriptor_set() const { return set_; }
    VkFormat format() const { return format_; }
    const char* format_name() const;

    std::uint32_t layers_loaded() const { return loaded_; }
    std::uint32_t width() const { return width_; }
    std::uint32_t height() const { return height_; }
    std::uint32_t mips() const { return mips_; }
    std::uint32_t mip_skip() const { return mipSkip_; }
    double decode_ms() const { return decodeMs_; }
    double upload_ms() const { return uploadMs_; }
    // Bytes of device memory the array actually cost, as reported by
    // VkMemoryRequirements — not the block arithmetic, which ignores tiling.
    VkDeviceSize device_bytes() const { return deviceBytes_; }

private:
    VulkanDevice* dev_ = nullptr;

    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;

    VkCommandPool cmdPool_ = VK_NULL_HANDLE;
    VkCommandBuffer uploadCmd_ = VK_NULL_HANDLE;
    VkFence uploadFence_ = VK_NULL_HANDLE;

    VkBuffer staging_ = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem_ = VK_NULL_HANDLE;
    void* stagingMap_ = nullptr;
    VkDeviceSize stagingBytes_ = 0;
    VkDeviceSize stagingTalliedBytes_ = 0;

    VkFormat format_ = VK_FORMAT_UNDEFINED;
    int target_ = 0;
    bool unorm_ = false;

    std::uint32_t layers_ = 0;
    std::uint32_t srcWidth_ = 0;
    std::uint32_t srcHeight_ = 0;
    std::uint32_t srcMips_ = 0;
    std::uint32_t mipSkip_ = 0;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t mips_ = 0;
    std::uint32_t loaded_ = 0;
    VkDeviceSize deviceBytes_ = 0;
    double decodeMs_ = 0.0;
    double uploadMs_ = 0.0;

    bool ready_ = false;
    bool sealed_ = false;

    bool choose_format();
    bool create_image();
    bool create_view_and_sampler();
    bool create_descriptor();
    bool create_staging();
    // UNDEFINED -> TRANSFER_DST_OPTIMAL (init) and TRANSFER_DST_OPTIMAL ->
    // SHADER_READ_ONLY_OPTIMAL (finish), over every mip of every layer.
    bool transition(VkImageLayout from, VkImageLayout to);
    // Copy `mips_` regions out of the staging buffer into one array layer.
    bool copy_staged_levels(std::uint32_t layer, const VkDeviceSize* offsets);
    bool run_one_shot(VkCommandBuffer* out);
    bool submit_and_wait(VkCommandBuffer cmd);
};

VkDeviceSize chain_bytes(std::uint32_t width, std::uint32_t height,
                         std::uint32_t mips);

} // namespace giga::gpu
