// body_atlas.h — атлас вида тел: наряды и причёски слоями одного массива
// (И5в, [markoaudit/plans/bodies.md] «Разнообразие вида», CANON S28.8).
//
// Файл `data/textures/body_atlas.ktx2` пишет офлайн-конвертер
// tools/gen_mesh_pack.py из PNG авторов (движок исходных форматов не знает,
// S28.5): KTX2 R8G8B8A8_UNORM, слой на строку наряда/причёски looks.csv, RGB —
// атлас в дисплейных значениях, A — маска слотов палитры (слот × 16). Слой
// каталога k (1..) лежит в слое массива k-1; 0 — «нет атласа».
//
// Выборка NEAREST/CLAMP без мипов — пиксель PS1, как у авторов (nearest).
// Сет 3 конвейера мешей (prop.frag): binding 0 — sampler2DArray. Нет файла —
// массив из одного чёрного слоя и одна громкая строка: тела рисуются цветом
// `Renderable`, как до И5в (шейдер атлас без слоя не читает).
#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <string>

namespace giga::gpu {

struct VulkanDevice;

class BodyAtlas {
public:
    // Грузит массив из `path`; false — только на настоящей ошибке Vulkan
    // (пропавший файл — заглушка и строка в лог, не отказ).
    bool init(VulkanDevice& dev, const std::string& path);
    void destroy();

    VkDescriptorSetLayout set_layout() const { return setLayout_; }
    VkDescriptorSet descriptor_set() const { return set_; }
    std::uint32_t layers() const { return layers_; }
    bool loaded() const { return loaded_; }

private:
    bool create_image(std::uint32_t w, std::uint32_t h, std::uint32_t layers);
    bool upload(const unsigned char* pixels, std::uint32_t w, std::uint32_t h,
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
    std::uint32_t layers_ = 0;
    bool loaded_ = false;
};

} // namespace giga::gpu
