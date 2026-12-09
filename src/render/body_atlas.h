#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <string>

namespace giga::gpu {

struct VulkanDevice;

enum class BodyAtlasSlot : std::uint8_t {
    Literal = 0,
    Skin = 1,
    Hair = 2,
    Top = 3,
    Bottom = 4,
    Shoes = 5,
    Accent = 6,
    Eyes = 7,
    Headwear = 8,
    Count = 9,
};

struct BodyMaterialIds {
    std::uint8_t skin = 0;
    std::uint8_t hair = 0;
    std::uint8_t fabric = 0;
    std::uint8_t flesh = 0;
    std::uint8_t rubber = 0;
    std::uint8_t boot = 0;
    std::uint8_t armorLight = 0;
    std::uint8_t armorHeavy = 0;
    std::uint8_t metal = 0;
    std::uint8_t glass = 0;
    std::uint8_t concrete = 0;
};

const BodyMaterialIds& body_material_ids();
std::uint8_t body_atlas_slot_material(BodyAtlasSlot slot, std::uint8_t faction,
                                      bool armored);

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
