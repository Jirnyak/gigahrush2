#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>

namespace giga::gpu {

// Звать при каждом vkAllocateMemory мимо make_buffer (образы): иначе сумма отчёта молча занижена
void mem_tally(const char* label, VkDeviceSize bytes);
void mem_untally(const char* label, VkDeviceSize bytes);

struct MemTallyEntry {
    char label[48];
    VkDeviceSize bytes;
};
// Снимок для отчёта: заполняет до `cap` записей, отсортированных по убыванию
// размера, возвращает сколько записал; общая сумма — в *totalOut.
std::size_t mem_tally_snapshot(MemTallyEntry* out, std::size_t cap,
                               VkDeviceSize* totalOut);

}
