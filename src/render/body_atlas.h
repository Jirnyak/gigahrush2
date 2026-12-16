#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <string>

namespace giga::gpu {

struct VulkanDevice;

// Потолок слоёв атласа: выше — вырожденные "кто первый" слоты в u8-упаковках
// потребителей и атлас, который не влезает в бюджет VRAM на 4-гиговых картах
inline constexpr std::uint32_t kMaxAtlasLayers = 255u;

class BodyAtlas {
public:
    // Грузит массив из `path`; false — только на настоящей ошибке Vulkan
    // (пропавший файл — заглушка и строка в лог, не отказ).
    bool init(VulkanDevice& dev, const std::string& path);
    void destroy();

    VkDescriptorSetLayout set_layout() const { return setLayout_; }
    VkDescriptorSet descriptor_set() const { return set_; }
    std::uint32_t width() const { return width_; }
    std::uint32_t height() const { return height_; }
    std::uint32_t layers() const { return layers_; }
    bool loaded() const { return loaded_; }

private:
    bool create_image(std::uint32_t w, std::uint32_t h, std::uint32_t layers);
    bool upload(const std::uint8_t* pixels, std::uint32_t w, std::uint32_t h,
                std::uint32_t layers, std::size_t layerStride);
    bool create_view_sampler_set();

    VulkanDevice* dev_ = nullptr;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    VkDeviceSize talliedBytes_ = 0;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t layers_ = 0;
    bool loaded_ = false;
};

} // namespace giga::gpu
