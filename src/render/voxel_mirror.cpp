#include "render/voxel_mirror.h"

#include <algorithm>
#include <bit>   // ёмкость пула — степень двойки (fit_pool_)
#include <chrono> // цена classify по всему объёму — прибор входа на этаж
#include <cstdio>
#include <cstring>
#include <thread> // classify всего объёма — вразброс по нитям (см. upload_all)
#include <vector>

#include "render/vk_device.h"
#include "world/destruct.h" // kSubMaterialName
#include "world/macro_grid.h"
#include "world/material_props.h" // kMatFlow/kMatDiffusion — класс 3 «среды»
#include "world/stain.h"    // StainRGB — the paged stain mirror
#include "world/subfield.h"
#include "world/world.h"

namespace giga::gpu {

namespace {

// The GPU-side layout is a byte-exact memcpy of the CPU structures; these are
// the assumptions that make that true.
static_assert(sizeof(SubMask) == VoxelMirror::kMaskBytesPerCell,
              "SubMask must stay 8x uint64 = 64 B; the mirror copies it raw");
static_assert(sizeof(CellType) == sizeof(std::uint16_t),
              "CellType must stay uint16; the types buffer copies it raw");
static_assert(SubField<CellType>::kNoPage == VoxelMirror::kNoPage,
              "the mirror's kNoPage sentinel must match SubField's");

// One barrier shape for every upload path: transfers done, shaders may read.
// Nothing reads the mirror yet (stage 2 does), but emitting the correct
// barrier now means stage 2 is a pure shader drop-in.
void barrier_transfer_to_shader(VkCommandBuffer cmd) {
    VkMemoryBarrier mb{};
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 0, nullptr);
}

// Bits 0..1: 0 empty / 1 full / 2 partial / 3 partial С МАТЕРИЕЙ СРЕД — the
// raymarcher's macro skip byte. Класс 3 (CANON S16, мост рендера): в клетке есть
// материя без бита маски, чья строка движется — material_is_medium(), одна
// выписка закона в [world/material_props.h]. Только такие клетки платят фетч
// страницы на пустых битах маски в DDA; обычный мир (0/1/2) стоит ровно как
// раньше. GPU-двойник закона — settle в [shaders/medium_sim.comp]; разъедутся —
// verify() покраснеет.
// Bit 2 (kClassLightPass, ход F matwej.md §9.4): в клетке есть хотя бы один
// ТВЁРДЫЙ (с битом маски) субвоксель со светопроводящим материалом
// (material_passes_light: стекло, неон, воздух). Когда бит 2 снят, теневой луч
// встаёт на первом sub_solid без чтения uPageIdx + uPagePool.
std::uint8_t classify(const SubMask& m, CellType type, const CellType* page) {
    if (m.full()) {
        bool lightPass = false;
        if (page) {
            for (int i = 0; i < kSubVoxels; ++i) {
                if (material_passes_light(page[i])) {
                    lightPass = true;
                    break;
                }
            }
        } else {
            lightPass = material_passes_light(type);
        }
        return static_cast<std::uint8_t>(
            1u | (lightPass ? VoxelMirror::kClassLightPass : 0u));
    }
    if (m.empty()) {
        if (page) {
            for (int i = 0; i < kSubVoxels; ++i) {
                const CellType mt = page[i];
                if (mt != 0 && material_is_medium(mt)) return 3;
            }
            return 0;
        }
        // Закон чтения безстраничной клетки (sub_material_at,
        // [world/destruct.cpp]): ТОЛЬКО пустая маска означает «вся клетка
        // своего типа» (вода после collapse).
        return material_is_medium(type) ? 3 : 0;
    }
    std::uint8_t base = 2;
    bool lightPass = false;
    if (page) {
        for (int i = 0; i < kSubVoxels; ++i) {
            const CellType mt = page[i];
            const bool solid = m.test(i);
            if (mt != 0 && !solid && material_is_medium(mt)) base = 3;
            if (solid && material_passes_light(mt)) lightPass = true;
            if (base == 3 && lightPass) break;
        }
    } else {
        // Частичная маска + тип-среда (rubble-завал генератора) — НЕ материя в
        // дырах: класс остаётся 2. Все твёрдые субвоксели без страницы имеют
        // единый тип `type`.
        lightPass = material_passes_light(type);
    }
    return static_cast<std::uint8_t>(
        base | (lightPass ? VoxelMirror::kClassLightPass : 0u));
}

// CPU stain atoms are 3 B; the GPU page holds one u32 per atom.
void repack_stain_page(const StainRGB* src, std::uint8_t* dst) {
    for (int i = 0; i < kSubVoxels; ++i) {
        dst[i * 4 + 0] = src[i].r;
        dst[i * 4 + 1] = src[i].g;
        dst[i * 4 + 2] = src[i].b;
        dst[i * 4 + 3] = 0;
    }
}

void build_occ_from_classes(const std::vector<std::uint8_t>& classes,
                            std::vector<std::uint32_t>& out) {
    out.assign(VoxelMirror::kOccTotalBytes / sizeof(std::uint32_t), 0u);
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        if ((classes[ci] & VoxelMirror::kClassBaseMask) == 0u) continue;
        const std::size_t cx = ci % static_cast<std::size_t>(kMacroDim);
        const std::size_t cy =
            (ci / static_cast<std::size_t>(kMacroDim)) %
            static_cast<std::size_t>(kMacroDim);
        const std::size_t cz =
            ci / (static_cast<std::size_t>(kMacroDim) *
                  static_cast<std::size_t>(kMacroDim));
        const std::size_t bx = cx / VoxelMirror::kBrickDim;
        const std::size_t by = cy / VoxelMirror::kBrickDim;
        const std::size_t bz = cz / VoxelMirror::kBrickDim;
        const std::size_t brickIdx =
            bx + by * VoxelMirror::kBrickGridDim +
            bz * VoxelMirror::kBrickGridDim * VoxelMirror::kBrickGridDim;
        const std::size_t localIdx =
            (cx & 7u) | ((cy & 7u) << 3u) | ((cz & 7u) << 6u);
        out[brickIdx * VoxelMirror::kBrickWords + (localIdx >> 5u)] |=
            std::uint32_t{1} << (localIdx & 31u);
        out[VoxelMirror::kOccSummaryWordOffset + (brickIdx >> 5u)] |=
            std::uint32_t{1} << (brickIdx & 31u);
    }
}

} // namespace

bool VoxelMirror::init(VulkanDevice& dev) {
    dev_ = &dev;

    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (!masks_.create_device_local_empty(dev, kMasksBytes, usage,
                                          "voxel-mirror masks"))
        return false;
    if (!types_.create_device_local_empty(dev, kTypesBytes, usage,
                                          "voxel-mirror types"))
        return false;
    if (!pageIdx_.create_device_local_empty(dev, kPageIdxBytes, usage,
                                            "voxel-mirror page-index"))
        return false;
    // Пул страниц — НЕ здесь: ёмкость по спросу (fit_pool_ ниже, после
    // одноразового командного буфера; до первой заливки — одна страница).
    if (!classes_.create_device_local_empty(dev, kClassBytes, usage,
                                            "voxel-mirror class"))
        return false;
    if (!occ_.create_device_local_empty(dev, kOccTotalBytes, usage,
                                        "voxel-mirror occ"))
        return false;
    if (!stainIdx_.create_device_local_empty(dev, kStainIdxBytes, usage,
                                             "voxel-mirror stain-index"))
        return false;
    if (!stainPool_.create_device_local_empty(dev, kStainPoolBytes, usage,
                                              "voxel-mirror stain-pool"))
        return false;
    for (int i = 0; i < kMaxFramesInFlight; ++i)
        if (!staging_[i].create_host_visible(dev, kStagingBytes,
                                             VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             "voxel-mirror staging"))
            return false;
    if (!bulkStaging_.create_host_visible(dev, kBulkStagingBytes,
                                          VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                          "voxel-mirror bulk-staging"))
        return false;

    // The masks SSBO sits exactly at the spec-guaranteed minimum
    // maxStorageBufferRange (2^27). Desktop drivers report far more; if one
    // ever does not, stage 2 must bind the masks as two half-range buffers.
    if (dev.props.limits.maxStorageBufferRange < kMasksBytes)
        std::fprintf(stderr,
                     "[mirror] maxStorageBufferRange %u < masks %zu — the "
                     "raymarch pass must split the masks binding on this device\n",
                     dev.props.limits.maxStorageBufferRange, kMasksBytes);

    // Сторож привязки пула (пул был ровно 2^32 при лимите 2^32-1 — kPageCap,
    // voxel_mirror.h) стал частью ЗАКОНА: maxStorageBufferRange — один из
    // трёх потолков ёмкости (pool_ceiling_pages_), выйти за него пул не может.

    VkCommandPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT |
               VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = dev.families.graphics;
    VK_TRY(vkCreateCommandPool(dev.device, &pi, nullptr, &oneShotPool_));

    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = oneShotPool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_TRY(vkAllocateCommandBuffers(dev.device, &ai, &oneShotCmd_));

    VkFenceCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VK_TRY(vkCreateFence(dev.device, &fi, nullptr, &oneShotFence_));
    if (!fit_pool_(0, /*keep=*/false)) return false;

    // Теневой сет для растровых пассов ([ddalight.md]): masks(0) + class(1) +
    // occ(2), фрагментный стейдж — giga_shadow телам/пропсам маршует ту же
    // занятость с пропуском 8³-бриков, что мир и физика.
    {
        VkDescriptorSetLayoutBinding b[3]{};
        for (uint32_t i = 0; i < 3; ++i) {
            b[i].binding = i;
            b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b[i].descriptorCount = 1;
            b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo li{};
        li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        li.bindingCount = 3;
        li.pBindings = b;
        VK_TRY(vkCreateDescriptorSetLayout(dev.device, &li, nullptr,
                                           &shadowSetLayout_));

        VkDescriptorPoolSize ps{};
        ps.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        ps.descriptorCount = 3;
        VkDescriptorPoolCreateInfo pci{};
        pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pci.maxSets = 1;
        pci.poolSizeCount = 1;
        pci.pPoolSizes = &ps;
        VK_TRY(vkCreateDescriptorPool(dev.device, &pci, nullptr, &shadowPool_));

        VkDescriptorSetAllocateInfo sai{};
        sai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        sai.descriptorPool = shadowPool_;
        sai.descriptorSetCount = 1;
        sai.pSetLayouts = &shadowSetLayout_;
        VK_TRY(vkAllocateDescriptorSets(dev.device, &sai, &shadowSet_));

        VkDescriptorBufferInfo bi[3]{};
        bi[0].buffer = masks_.buffer;
        bi[0].range = VK_WHOLE_SIZE;
        bi[1].buffer = classes_.buffer;
        bi[1].range = VK_WHOLE_SIZE;
        bi[2].buffer = occ_.buffer;
        bi[2].range = VK_WHOLE_SIZE;
        VkWriteDescriptorSet w[3]{};
        for (uint32_t i = 0; i < 3; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = shadowSet_;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &bi[i];
        }
        vkUpdateDescriptorSets(dev.device, 3, w, 0, nullptr);
    }

    dirtyBits_.assign((kMacroCells + 63u) / 64u, 0u);
    dirty_.reserve(4096);
    idxDirtyBits_.assign((kMacroCells + 63u) / 64u, 0u);
    idxDirty_.reserve(8192);
    lastFillCells_.reserve(8192);
    lastOccPatches_.reserve(4096);
    markGen_.assign(kMacroCells, 0u);
    uploadGen_.assign(kMacroCells, 0u);
    ready_ = true;
    return true;
}

void VoxelMirror::destroy() {
    if (!dev_) return;
    if (shadowPool_) vkDestroyDescriptorPool(dev_->device, shadowPool_, nullptr);
    if (shadowSetLayout_)
        vkDestroyDescriptorSetLayout(dev_->device, shadowSetLayout_, nullptr);
    shadowPool_ = VK_NULL_HANDLE;
    shadowSetLayout_ = VK_NULL_HANDLE;
    shadowSet_ = VK_NULL_HANDLE;
    if (oneShotFence_) vkDestroyFence(dev_->device, oneShotFence_, nullptr);
    if (oneShotPool_) vkDestroyCommandPool(dev_->device, oneShotPool_, nullptr);
    oneShotFence_ = VK_NULL_HANDLE;
    oneShotPool_ = VK_NULL_HANDLE;
    oneShotCmd_ = VK_NULL_HANDLE;
    for (int i = 0; i < kMaxFramesInFlight; ++i) staging_[i].destroy(*dev_);
    bulkStaging_.destroy(*dev_);
    stainPool_.destroy(*dev_);
    stainIdx_.destroy(*dev_);
    occ_.destroy(*dev_);
    classes_.destroy(*dev_);
    pagePool_.destroy(*dev_);
    pageIdx_.destroy(*dev_);
    types_.destroy(*dev_);
    masks_.destroy(*dev_);
    ready_ = false;
    dev_ = nullptr;
}

bool VoxelMirror::one_shot_begin() {
    VK_TRY(vkResetCommandBuffer(oneShotCmd_, 0));
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(vkBeginCommandBuffer(oneShotCmd_, &bi));
    return true;
}

bool VoxelMirror::one_shot_submit() {
    VK_TRY(vkEndCommandBuffer(oneShotCmd_));
    VK_TRY(vkResetFences(dev_->device, 1, &oneShotFence_));
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &oneShotCmd_;
    VK_TRY(vkQueueSubmit(dev_->graphicsQueue, 1, &si, oneShotFence_));
    VK_TRY(vkWaitForFences(dev_->device, 1, &oneShotFence_, VK_TRUE,
                           UINT64_MAX));
    return true;
}

// ПОТОЛОК ЁМКОСТИ — минимум трёх независимых пределов, каждый округлён вниз
// до степени двойки (ёмкость всегда степень двойки, см. fit_pool_):
//   * kPageCap — инвариант S16.9: страниц не больше, чем клеток (2^21);
//   * maxStorageBufferRange устройства — пул биндится одним диапазоном;
//   * порог переезда видеопамяти ([vk_device.h] spill_threshold): пулу
//     достаётся то, что под порогом не занято НИЧЕМ, кроме него самого.
std::uint32_t VoxelMirror::pool_ceiling_pages_() const {
    std::size_t ceil = kPageCap;
    const std::size_t bindPages =
        static_cast<std::size_t>(dev_->props.limits.maxStorageBufferRange) /
        kPageBytes;
    if (bindPages < ceil) ceil = bindPages;
    const DeviceLocalBudget b = device_local_budget(*dev_);
    if (b.limit > 0) {
        const VkDeviceSize spill = spill_threshold(b.limit);
        const VkDeviceSize others =
            b.used > pagePool_.size ? b.used - pagePool_.size : 0;
        const std::size_t vramPages =
            spill > others
                ? static_cast<std::size_t>((spill - others) / kPageBytes)
                : 0;
        if (vramPages < ceil) ceil = vramPages;
    }
    return ceil > 0 ? static_cast<std::uint32_t>(std::bit_floor(ceil)) : 1u;
}

// ЁМКОСТЬ ПО СПРОСУ (владелец 2026-11-29). Спрос — число слотов CPU-пула
// (`page_count()`: пул GPU повторяет его слот в слот). Ёмкость — наименьшая
// степень двойки СТРОГО выше спроса, но не выше потолка. Вывод: запас от
// одной страницы до удвоения спроса; посреди игры пул растёт удвоением,
// значит ростов за этаж не больше log2(потолок/спрос), а всё перекопированное
// ростами меньше итогового размера — амортизированно O(1) на страницу.
// Ёмкость НЕ СЖИМАЕТСЯ: спрос — максимум сессии по посещённым этажам.
// Замер 2026-11-29 (M2 Pro): аллокация гигабайта — 171,5 мс, и при сжатии на
// входе её платил бы КАЖДЫЙ подъём на падик в кадре свопа лифта; без сжатия —
// один раз за сессию, за закрытыми створками. Стартовые хрущи и блейм держат
// 64 и 32 МиБ, пока игрок на падик не поднялся.
// Вход на этаж (оптовая заливка, keep == false) растит без копии — заливка
// следом перекрывает всё; посреди игры (flush, keep == true) — с GPU-копией:
// материя в полёте живёт на GPU впереди CPU-канона на кадр (шапка
// voxel_mirror.h).
// Спрос выше потолка — громко: клетки за ёмкостью рисуются своим однородным
// типом (как и прежде при переполнении).
bool VoxelMirror::fit_pool_(std::size_t want, bool keep) {
    const std::uint32_t ceil = pool_ceiling_pages_();
    std::size_t target = std::bit_ceil(want + 1);
    if (target > ceil) target = ceil;
    const std::uint32_t cap = static_cast<std::uint32_t>(target);
    if (want > cap && (poolOverflowLogs_++ % 1024u) == 0u)
        std::fprintf(stderr,
                     "[mirror] page pool OVERFLOW: спрос %zu страниц > потолка "
                     "%u (инвариант %u, привязка %u Б, порог переезда "
                     "видеопамяти) — клетки за ёмкостью рисуются однородным "
                     "типом\n",
                     want, ceil, kPageCap,
                     dev_->props.limits.maxStorageBufferRange);
    if (cap <= poolCap_) return true;

    const auto t0 = std::chrono::steady_clock::now();
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VulkanBuffer fresh;
    if (!fresh.create_device_local_empty(
            *dev_, static_cast<VkDeviceSize>(cap) * kPageBytes, usage,
            "voxel-mirror page-pool")) {
        std::fprintf(stderr,
                     "[mirror] пул страниц: аллокация %u страниц ОТКАЗАНА — "
                     "остаётся %u\n",
                     cap, poolCap_);
        fresh.destroy(*dev_);
        return poolCap_ > 0;
    }
    // Старый буфер может читать любой кадр в полёте (раймарч, автомат), а
    // замена перепривязывает их сеты: ждём устройство целиком. Событие
    // редкое по построению (удвоение), цена — один кадр.
    vkDeviceWaitIdle(dev_->device);
    const std::uint32_t oldCap = poolCap_;
    if (keep && pagePool_.buffer != VK_NULL_HANDLE && poolPages_ > 0) {
        bool copied = one_shot_begin();
        if (copied) {
            VkBufferCopy region{
                0, 0, static_cast<VkDeviceSize>(poolPages_) * kPageBytes};
            vkCmdCopyBuffer(oneShotCmd_, pagePool_.buffer, fresh.buffer, 1,
                            &region);
            barrier_transfer_to_shader(oneShotCmd_);
            copied = one_shot_submit();
        }
        if (!copied) { // старый пул остаётся в силе, новый — в утиль
            fresh.destroy(*dev_);
            return false;
        }
    }
    if (pagePool_.buffer != VK_NULL_HANDLE) {
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev_->device, pagePool_.buffer, &req);
        mem_untally("voxel-mirror page-pool", req.size);
        pagePool_.destroy(*dev_);
    }
    pagePool_ = fresh;
    poolCap_ = cap;
    ++poolGen_;
    std::fprintf(stderr,
                 "[mirror] пул страниц по спросу: %u -> %u страниц (%.0f МиБ), "
                 "спрос %zu, потолок %u%s, %.1f мс\n",
                 oldCap, cap,
                 static_cast<double>(pool_bytes()) / (1024.0 * 1024.0), want,
                 ceil, keep ? ", рост с копией" : "",
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count());
    return true;
}

bool VoxelMirror::upload_via_staging(VulkanBuffer& dst, const void* src,
                                     std::size_t bytes, std::size_t dstOff) {
    if (bytes == 0) return true;
    // КУСКАМИ ЧЕРЕЗ ПОСТОЯННЫЙ БУФЕР (§80). Прежде здесь создавался стейджинг
    // ПОЛНОГО размера на каждый вызов и тут же уничтожался: на пуле страниц
    // обжитого этажа это ~954 МБ аллокации host-visible, memcpy гигабайта,
    // копия гигабайта и освобождение гигабайта — замер владельца дал
    // `[lift] swap: upload 3593 ms`, крупнейший стопор входа на этаж, при том
    // что самого трафика там 150 МиБ плюс пул.
    //
    // Дисциплина синхронизации не меняется: one_shot_submit ЖДЁТ фенс, значит
    // к моменту memcpy следующего куска GPU уже прочитал предыдущий, и один
    // буфер переиспользуется без гонки.
    const std::uint8_t* p = static_cast<const std::uint8_t*>(src);
    std::size_t off = 0;
    while (off < bytes) {
        const std::size_t take =
            bytes - off < kBulkStagingBytes ? bytes - off : kBulkStagingBytes;
        std::memcpy(bulkStaging_.mapped, p + off, take);
        if (!one_shot_begin()) return false;
        // Закрываем WAR/WAW против кадра F-1 (kMaxFramesInFlight=2): копия из
        // Upload_* зовётся до begin_frame_cmd(), пока предыдущий кадр ещё может
        // читать буферы зеркала в фрагментном/компьютном пассах.
        {
            VkMemoryBarrier preBar{};
            preBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            preBar.srcAccessMask = VK_ACCESS_SHADER_READ_BIT |
                                   VK_ACCESS_SHADER_WRITE_BIT |
                                   VK_ACCESS_TRANSFER_WRITE_BIT;
            preBar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(oneShotCmd_,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                     VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
                                 &preBar, 0, nullptr, 0, nullptr);
        }
        // srcOffset 0 — буфер один и тот же; dstOff — машинный вход льёт пул
        // кусками по кадрам и продолжает с места прошлого шага.
        VkBufferCopy region{0, dstOff + off, take};
        vkCmdCopyBuffer(oneShotCmd_, bulkStaging_.buffer, dst.buffer, 1,
                        &region);
        barrier_transfer_to_shader(oneShotCmd_);
        if (!one_shot_submit()) return false;
        off += take;
    }
    return true;
}

bool VoxelMirror::upload_wholesale_(const World& world, bool darkIdx) {
    if (!ready_) return false;

    // Everything becomes fresh; the queue and its dedup/gen state reset with it.
    dirty_.clear();
    std::fill(dirtyBits_.begin(), dirtyBits_.end(), 0u);
    idxDirty_.clear();
    std::fill(idxDirtyBits_.begin(), idxDirtyBits_.end(), 0u);
    std::fill(markGen_.begin(), markGen_.end(), 0u);
    std::fill(uploadGen_.begin(), uploadGen_.end(), 0u);
    lastFillCells_.clear();
    lastOccPatches_.clear();
    // Чей это мир — помнит само зеркало: оптовая заливка есть единственная
    // дверь, через которую оно меняет хозяина ([voxel_mirror.h] holds).
    held_ = &world;

    const MacroGrid& g = world.grid();
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);

    bool ok = upload_via_staging(masks_, g.masks().data(), kMasksBytes);
    ok = ok && upload_via_staging(types_, g.types().data(), kTypesBytes);

    // ПРИБОР ВХОДА: полный обход объёма, и он ЧИТАЕТ СТРАНИЦЫ — тот же вход,
    // что у medium_revive (classify смотрит в страницу клетки).
    const auto tClassify = std::chrono::steady_clock::now();
    classScratch_.resize(kMacroCells);
    {
        // Клетка от клетки не зависит, а цена — ЛАТЕНТНОСТЬ: обход
        // разыменовывает страницу клетки вразброс по пулу (на обжитом этаже
        // 904 МиБ), однопоточно это 484 мс кадра SwapUpload — крупнейший
        // именованный кусок прибытия лифта (покадровый замер машины,
        // лифт-лимб 2, 2026-11-07). Диапазоны пишут в непересекающиеся
        // куски classScratch_; число нитей — тот же вывод max(2, hw/2),
        // что у RebakeScheduler.
        int hw = static_cast<int>(std::thread::hardware_concurrency());
        if (hw < 1) hw = 1;
        const int threads = hw / 2 < 2 ? 2 : hw / 2;
        auto classify_range = [&](std::size_t b, std::size_t e) {
            for (std::size_t i = b; i < e; ++i)
                classScratch_[i] = classify(g.masks()[i], g.types()[i],
                                            sub ? sub->page(i) : nullptr);
        };
        std::vector<std::thread> pool;
        pool.reserve(static_cast<std::size_t>(threads - 1));
        const std::size_t chunk =
            kMacroCells / static_cast<std::size_t>(threads);
        for (int t = 1; t < threads; ++t)
            pool.emplace_back(classify_range,
                              chunk * static_cast<std::size_t>(t),
                              t + 1 == threads
                                  ? static_cast<std::size_t>(kMacroCells)
                                  : chunk * static_cast<std::size_t>(t + 1));
        classify_range(0, chunk);
        for (auto& th : pool) th.join();
    }
    std::fprintf(stderr, "[entry] mirror classify %.1f ms\n",
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - tClassify)
                     .count());
    ok = ok && upload_via_staging(classes_, classScratch_.data(), kClassBytes);
    build_occ_from_classes(classScratch_, occScratch_);
    ok = ok && upload_via_staging(occ_, occScratch_.data(), kOccTotalBytes);

    // Fluid-буфер умер (чистка 2026-08-24): воду возят страницы.

    // Page indices: verbatim CPU page table, with out-of-capacity slots
    // clamped to kNoPage so the GPU never dereferences past its pool.
    const std::uint32_t pageCount =
        sub ? static_cast<std::uint32_t>(sub->page_count()) : 0u;
    // Вход на этаж дорастит ёмкость под свой спрос (fit_pool_; переполнение
    // кричит там).
    fit_pool_(pageCount, /*keep=*/false);
    poolPages_ = pageCount < poolCap_ ? pageCount : poolCap_;
    pageOverflow_ = pageCount > poolCap_;
    idxScratch_.assign(kMacroCells, kNoPage);
    if (sub && !darkIdx) {
        // darkIdx (машинный вход): индекс остаётся сплошь kNoPage, пока пул
        // не долит upload_entry_step — частичная клетка до того рендерится
        // своим однородным типом, за закрытыми створками.
        const std::uint32_t* tab = sub->page_table();
        for (std::size_t i = 0; i < kMacroCells; ++i)
            idxScratch_[i] = tab[i] < poolPages_ ? tab[i] : kNoPage;
    }
    ok = ok && upload_via_staging(pageIdx_, idxScratch_.data(), kPageIdxBytes);
    // Пул страниц — ЗА вызывающим: upload_all одним куском тут же,
    // машинный вход — кадрами (upload_entry_step).

    // Stain: the index must never stay raw VRAM — sub_stain() dereferences it
    // for every hit pixel, and a garbage slot is a wild read into the pool.
    // Reset every cell to kNoPage, then queue the cells that do carry stain
    // pages; the flush path lands index + page together, so a valid slot never
    // points at an unwritten page.
    idxScratch_.assign(kMacroCells, kNoPage);
    ok = ok && upload_via_staging(stainIdx_, idxScratch_.data(), kStainIdxBytes);
    if (const SubField<StainRGB>* stainF =
            world.subfields().find<StainRGB>(kStainFieldName)) {
        const std::uint32_t* tab = stainF->page_table();
        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci)
            if (tab[ci] != kNoPage) mark_dirty(&ci, 1);
    }
    return ok;
}

bool VoxelMirror::upload_all(const World& world) {
    if (!ready_) return false;
    // ПРИБОР §80: оптовая заливка зеркала была КРУПНЕЙШИМ куском входа на этаж
    // (3593 мс, замер владельца), и до 2026-09-24 её никто не мерил — цену
    // видели только целиком, кадром лифта. Печатаем вслух, как и всё
    // остальное на входе.
    const auto tUpload = std::chrono::steady_clock::now();
    // Опт свежее любого машинного хвоста: недолитый пул предыдущего входа
    // перекрывается этим же вызовом целиком.
    entryPending_ = false;
    entryPoolOff_ = 0;
    bool ok = upload_wholesale_(world, /*darkIdx=*/false);
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    if (sub && poolPages_ > 0)
        ok = ok && upload_via_staging(
                       pagePool_, sub->pages_data(),
                       static_cast<std::size_t>(poolPages_) * kPageBytes);
    std::fprintf(stderr,
                 "[entry] mirror upload_all %.1f ms (%u страниц пула, %.0f МиБ)\n",
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - tUpload)
                     .count(),
                 poolPages_,
                 static_cast<double>(static_cast<std::size_t>(poolPages_) *
                                     kPageBytes) /
                     (1024.0 * 1024.0));
    return ok;
}

bool VoxelMirror::upload_entry_begin(const World& world) {
    if (!ready_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    bool ok = upload_wholesale_(world, /*darkIdx=*/true);
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    entryPending_ = ok && sub && poolPages_ > 0;
    entryPoolOff_ = 0;
    entryFrames_ = 0;
    entryStepMs_ = 0.0;
    std::fprintf(stderr,
                 "[entry] mirror begin %.1f ms (индекс тёмный, пул %u страниц "
                 "/ %.0f МиБ — кадрами следом)\n",
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count(),
                 poolPages_,
                 static_cast<double>(static_cast<std::size_t>(poolPages_) *
                                     kPageBytes) /
                     (1024.0 * 1024.0));
    return ok;
}

bool VoxelMirror::upload_entry_step(const World& world) {
    if (!entryPending_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    if (!sub) { // этаж сменили под хвостом — опт нового входа всё перекроет
        entryPending_ = false;
        return false;
    }
    // Указатель и размер пула перечитываются КАЖДЫЙ шаг: ensure_page мог
    // переаллоцировать вектор между кадрами. Содержимое уже уехавших слотов
    // шаг не перечитывает — мутации после begin обязаны dirty (контракт
    // шапки), их доставит первый flush после хвоста.
    const std::size_t total =
        std::min(static_cast<std::size_t>(poolPages_) * kPageBytes,
                 sub->page_count() * kPageBytes);
    if (entryPoolOff_ < total) {
        const std::size_t take = std::min(kBulkStagingBytes,
                                          total - entryPoolOff_);
        const std::uint8_t* p =
            reinterpret_cast<const std::uint8_t*>(sub->pages_data());
        if (!upload_via_staging(pagePool_, p + entryPoolOff_, take,
                                /*dstOff=*/entryPoolOff_)) {
            entryPending_ = false;
            return false;
        }
        entryPoolOff_ += take;
        ++entryFrames_;
    }
    if (entryPoolOff_ >= total) {
        // Пул долит — настоящий индекс поверх тёмного. Слоты, родившиеся
        // ПОЗЖЕ begin (за пределами залитого куска), остаются тёмными до
        // своего flush по dirty.
        idxScratch_.assign(kMacroCells, kNoPage);
        const std::uint32_t* tab = sub->page_table();
        for (std::size_t i = 0; i < kMacroCells; ++i)
            idxScratch_[i] = tab[i] < poolPages_ ? tab[i] : kNoPage;
        const bool ok =
            upload_via_staging(pageIdx_, idxScratch_.data(), kPageIdxBytes);
        entryPending_ = false;
        entryStepMs_ += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        std::fprintf(stderr,
                     "[entry] mirror pool: %.0f МиБ за %u кадров, шаги "
                     "суммарно %.1f ms, индекс лёг\n",
                     static_cast<double>(total) / (1024.0 * 1024.0),
                     entryFrames_, entryStepMs_);
        return ok;
    }
    entryStepMs_ += std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0)
                        .count();
    return true;
}

void VoxelMirror::mark_dirty(const std::uint32_t* cells, std::size_t n) {
    if (!ready_) return;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        std::uint64_t& w = dirtyBits_[ci >> 6];
        const std::uint64_t bit = std::uint64_t{1} << (ci & 63u);
        // Полная запись перекрывает лёгкий путь Хода I (если клетка была там).
        idxDirtyBits_[ci >> 6] &= ~bit;
        // Поколение записи — ВСЕГДА (и для уже-стоящих в очереди: свежая
        // запись той же клетки должна отодвинуть её «доставлено»).
        markGen_[ci] = flushGen_;
        if (w & bit) continue;
        w |= bit;
        dirty_.push_back(ci);
    }
}

void VoxelMirror::mark_page_idx_dirty(const std::uint32_t* cells,
                                      std::size_t n) {
    if (!ready_) return;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        const std::uint64_t bit = std::uint64_t{1} << (ci & 63u);
        markGen_[ci] = flushGen_;
        if ((dirtyBits_[ci >> 6] & bit) != 0u) continue;
        std::uint64_t& iw = idxDirtyBits_[ci >> 6];
        if ((iw & bit) != 0u) continue;
        iw |= bit;
        idxDirty_.push_back(ci);
    }
}

void VoxelMirror::flush(VkCommandBuffer cmd, std::uint32_t frameIndex,
                        const World& world) {
    lastFlushCells_ = 0;
    lastFlushBytes_ = 0;
    lastFillCells_.clear();
    lastOccPatches_.clear();
    // Клок кадров тикает КАЖДЫЙ флеш, включая пустые — поколения доставки
    // сравнимы со счётчиком паков автомата (оба 1/кадр, флеш до пака).
    const std::uint32_t thisFlush = flushGen_++;
    if (!ready_) return;
    if (dirty_.empty() && idxDirty_.empty()) return;

    // Отфильтровываем из лёгкой очереди клетки, уже забранные полным mark_dirty,
    // ДО того как ниже сбросим dirtyBits_ принятой пачки.
    if (!idxDirty_.empty()) {
        std::size_t wIdx = 0;
        for (std::size_t r = 0; r < idxDirty_.size(); ++r) {
            const std::uint32_t ci = idxDirty_[r];
            const std::uint64_t bit = std::uint64_t{1} << (ci & 63u);
            if ((idxDirtyBits_[ci >> 6] & bit) != 0u &&
                (dirtyBits_[ci >> 6] & bit) == 0u)
                idxDirty_[wIdx++] = ci;
        }
        idxDirty_.resize(wIdx);
    }
    if (dirty_.empty() && idxDirty_.empty()) return;

    // Sorted, adjacent dirty cells collapse into single copy regions — carves
    // are spatially local, so runs are the common case, and the consumed
    // prefix below is then well-defined.
    std::sort(dirty_.begin(), dirty_.end());
    std::sort(idxDirty_.begin(), idxDirty_.end());

    const MacroGrid& g = world.grid();
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    const std::uint32_t* pageTab = sub ? sub->page_table() : nullptr;
    const CellType* poolData = sub ? sub->pages_data() : nullptr;
    // Рост посреди игры — здесь, В НАЧАЛЕ записи кадра: до flush в кадровый
    // cmd пул не читает никто (раймарч и автомат пишутся после), так что
    // замена буфера не задевает уже записанных команд.
    if (sub && sub->page_count() > poolCap_)
        fit_pool_(sub->page_count(), /*keep=*/true);
    const std::uint32_t poolCount =
        sub ? (sub->page_count() < poolCap_
                   ? static_cast<std::uint32_t>(sub->page_count())
                   : poolCap_)
            : 0u;
    pageOverflow_ = sub && sub->page_count() > poolCap_;
    poolPages_ = poolCount;
    const SubField<StainRGB>* stainF =
        world.subfields().find<StainRGB>(kStainFieldName);
    const std::uint32_t* stainTab = stainF ? stainF->page_table() : nullptr;
    const std::uint32_t stainPages =
        stainF ? static_cast<std::uint32_t>(
                     stainF->page_count() < kStainPageCap ? stainF->page_count()
                                                          : kStainPageCap)
               : 0u;

    // How many sorted cells fit this frame's staging window.
    //
    // +3: ПОТОЛОК ВЫРАВНИВАНИЯ. Писатель ниже после класс-байтов ровняет off
    // до 4 (`(off + 3) & ~3` — uint32-волны обязаны быть выровнены), т.е. до
    // 3 неучтённых байт НА КАЖДЫЙ РАН. Ранов не больше, чем клеток, так что
    // +3 на клетку — честная верхняя граница (~4% окна). Без неё лавина
    // РАССЫПАННЫХ грязных клеток (десятки тысяч ранов — восстановленный этаж
    // с проснувшимися средами) выгоняла off за staging-буфер: memmove бил
    // SIGBUS либо молча портил кучу, и падали СЛУЧАЙНЫЕ жертвы — судья
    // детача посреди cell_partition, деструктор зеркала на выходе. Три
    // крашрепорта 2026-08-27, один корень.
    std::size_t take = 0;
    std::size_t need = 0;
    while (take < dirty_.size() && take < kMaxOccPatchPerFlush) {
        const std::uint32_t ci = dirty_[take];
        std::size_t c = kMaskBytesPerCell + sizeof(CellType) +
                        sizeof(std::uint32_t) * 2 + 1 /* class byte */ +
                        3 /* потолок выравнивания рана — вывод выше */;
        if (pageTab && pageTab[ci] < poolCount) c += kPageBytes;
        if (stainTab && stainTab[ci] < stainPages) c += kStainPageBytes;
        if (need + c > kStagingBytes) break;
        need += c;
        ++take;
    }
    need = (need + 3u) & ~std::size_t(3u);
    std::size_t takeIdx = 0;
    while (takeIdx < idxDirty_.size() && takeIdx < kMaxFillPerFlush) {
        constexpr std::size_t c = sizeof(std::uint32_t);
        if (need + c > kStagingBytes) break;
        need += c;
        ++takeIdx;
    }
    if (take == 0 && takeIdx == 0) return;

    VulkanBuffer& st = staging_[frameIndex % kMaxFramesInFlight];
    std::uint8_t* base = static_cast<std::uint8_t*>(st.mapped);
    std::size_t off = 0;
    maskCopies_.clear();
    typeCopies_.clear();
    idxCopies_.clear();
    poolCopies_.clear();
    classCopies_.clear();
    stainIdxCopies_.clear();
    stainPoolCopies_.clear();

    std::size_t i = 0;
    while (i < take) {
        std::size_t j = i + 1;
        while (j < take && dirty_[j] == dirty_[j - 1] + 1u) ++j;
        const std::uint32_t c0 = dirty_[i];
        const std::uint32_t len = static_cast<std::uint32_t>(j - i);

        std::size_t bytes = static_cast<std::size_t>(len) * kMaskBytesPerCell;
        std::memcpy(base + off, g.masks().data() + c0, bytes);
        maskCopies_.push_back(
            {off, static_cast<VkDeviceSize>(c0) * kMaskBytesPerCell, bytes});
        off += bytes;

        bytes = static_cast<std::size_t>(len) * sizeof(CellType);
        std::memcpy(base + off, g.types().data() + c0, bytes);
        typeCopies_.push_back(
            {off, static_cast<VkDeviceSize>(c0) * sizeof(CellType), bytes});
        off += bytes;

        for (std::uint32_t k = 0; k < len; ++k) {
            const std::uint8_t cls = classify(
                g.masks()[c0 + k], g.types()[c0 + k],
                sub ? sub->page(c0 + k) : nullptr);
            base[off + k] = cls;
            const bool nonEmpty = (cls & kClassBaseMask) != 0u;
            lastOccPatches_.push_back(
                (c0 + k) | (nonEmpty ? 0x80000000u : 0u));
        }
        classCopies_.push_back({off, static_cast<VkDeviceSize>(c0),
                                static_cast<VkDeviceSize>(len)});
        off += len;
        off = (off + 3u) & ~std::size_t(3u);

        bytes = static_cast<std::size_t>(len) * sizeof(std::uint32_t);
        std::uint32_t* dst = reinterpret_cast<std::uint32_t*>(base + off);
        for (std::uint32_t k = 0; k < len; ++k) {
            const std::uint32_t slot = pageTab ? pageTab[c0 + k] : kNoPage;
            dst[k] = slot < poolCount ? slot : kNoPage;
        }
        idxCopies_.push_back(
            {off, static_cast<VkDeviceSize>(c0) * sizeof(std::uint32_t), bytes});
        off += bytes;

        // Stain page indices ride the same run.
        std::uint32_t* sdst = reinterpret_cast<std::uint32_t*>(base + off);
        for (std::uint32_t k = 0; k < len; ++k) {
            const std::uint32_t slot = stainTab ? stainTab[c0 + k] : kNoPage;
            sdst[k] = slot < stainPages ? slot : kNoPage;
        }
        stainIdxCopies_.push_back(
            {off, static_cast<VkDeviceSize>(c0) * sizeof(std::uint32_t), bytes});
        off += bytes;

        if (poolData)
            for (std::uint32_t k = 0; k < len; ++k) {
                const std::uint32_t slot = pageTab[c0 + k];
                if (slot >= poolCount) continue;
                std::memcpy(base + off,
                            poolData + static_cast<std::size_t>(slot) * kSubVoxels,
                            kPageBytes);
                poolCopies_.push_back(
                    {off, static_cast<VkDeviceSize>(slot) * kPageBytes,
                     kPageBytes});
                off += kPageBytes;
            }
        if (stainF)
            for (std::uint32_t k = 0; k < len; ++k) {
                const std::uint32_t slot = stainTab[c0 + k];
                if (slot >= stainPages) continue;
                repack_stain_page(stainF->pages_data() +
                                      static_cast<std::size_t>(slot) * kSubVoxels,
                                  base + off);
                stainPoolCopies_.push_back(
                    {off, static_cast<VkDeviceSize>(slot) * kStainPageBytes,
                     kStainPageBytes});
                off += kStainPageBytes;
            }
        i = j;
    }

    // Ход I: лёгкий батч (только 4 Б pageIdx на клетку; страницы заполнит
    // kModeFill на GPU в том же кадре ДО run_move / raymarch).
    off = (off + 3u) & ~std::size_t(3u);
    std::size_t idxI = 0;
    while (idxI < takeIdx) {
        std::size_t idxJ = idxI + 1;
        while (idxJ < takeIdx && idxDirty_[idxJ] == idxDirty_[idxJ - 1] + 1u)
            ++idxJ;
        const std::uint32_t c0 = idxDirty_[idxI];
        const std::uint32_t len = static_cast<std::uint32_t>(idxJ - idxI);
        const std::size_t bytes =
            static_cast<std::size_t>(len) * sizeof(std::uint32_t);
        std::uint32_t* dst = reinterpret_cast<std::uint32_t*>(base + off);
        for (std::uint32_t k = 0; k < len; ++k) {
            const std::uint32_t slot = pageTab ? pageTab[c0 + k] : kNoPage;
            if (slot < poolCount) {
                dst[k] = slot;
                lastFillCells_.push_back(c0 + k);
            } else {
                dst[k] = kNoPage;
            }
        }
        idxCopies_.push_back(
            {off, static_cast<VkDeviceSize>(c0) * sizeof(std::uint32_t), bytes});
        off += bytes;
        idxI = idxJ;
    }
    // Пояс к потолку выше: если оценщик и писатель когда-нибудь разойдутся
    // снова, обрыв ЗДЕСЬ — с именем и числами — а не порча кучи с крашем в
    // случайной жертве тремя минутами позже.
    if (off > kStagingBytes) {
        std::fprintf(stderr,
                     "[mirror] FATAL: staging overrun %zu > %zu (take %zu, idx %zu)\n",
                     off, static_cast<std::size_t>(kStagingBytes), take, takeIdx);
        std::abort();
    }

    // Кадр N-1 в полёте (kMaxFramesInFlight=2) может ещё читать буферы зеркала
    // в фрагментном/компьютном пассах или писать uOcc — барьер ДО TRANSFER_WRITE
    // закрывает WAR/WAW-гонку без ожидания всего кадра.
    {
        VkMemoryBarrier preBar{};
        preBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        preBar.srcAccessMask = VK_ACCESS_SHADER_READ_BIT |
                               VK_ACCESS_SHADER_WRITE_BIT |
                               VK_ACCESS_TRANSFER_WRITE_BIT;
        preBar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                 VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &preBar, 0,
                             nullptr, 0, nullptr);
    }

    if (!maskCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, masks_.buffer,
                        static_cast<std::uint32_t>(maskCopies_.size()),
                        maskCopies_.data());
    if (!typeCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, types_.buffer,
                        static_cast<std::uint32_t>(typeCopies_.size()),
                        typeCopies_.data());
    if (!idxCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, pageIdx_.buffer,
                        static_cast<std::uint32_t>(idxCopies_.size()),
                        idxCopies_.data());
    if (!classCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, classes_.buffer,
                        static_cast<std::uint32_t>(classCopies_.size()),
                        classCopies_.data());
    if (!poolCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, pagePool_.buffer,
                        static_cast<std::uint32_t>(poolCopies_.size()),
                        poolCopies_.data());
    if (!stainIdxCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, stainIdx_.buffer,
                        static_cast<std::uint32_t>(stainIdxCopies_.size()),
                        stainIdxCopies_.data());
    if (!stainPoolCopies_.empty())
        vkCmdCopyBuffer(cmd, st.buffer, stainPool_.buffer,
                        static_cast<std::uint32_t>(stainPoolCopies_.size()),
                        stainPoolCopies_.data());

    barrier_transfer_to_shader(cmd);

    for (std::size_t k = 0; k < take; ++k) {
        const std::uint32_t ci = dirty_[k];
        dirtyBits_[ci >> 6] &= ~(std::uint64_t{1} << (ci & 63u));
        uploadGen_[ci] = thisFlush; // запись ДОСТАВЛЕНА этим флешем
    }
    if (take == dirty_.size()) {
        dirty_.clear();
    } else {
        dirty_.erase(dirty_.begin(),
                     dirty_.begin() + static_cast<std::ptrdiff_t>(take));
    }

    for (std::size_t k = 0; k < takeIdx; ++k) {
        const std::uint32_t ci = idxDirty_[k];
        idxDirtyBits_[ci >> 6] &= ~(std::uint64_t{1} << (ci & 63u));
        uploadGen_[ci] = thisFlush;
    }
    if (takeIdx == idxDirty_.size()) {
        idxDirty_.clear();
    } else {
        idxDirty_.erase(idxDirty_.begin(),
                        idxDirty_.begin() + static_cast<std::ptrdiff_t>(takeIdx));
    }

    if ((!dirty_.empty() || !idxDirty_.empty()) && (overflowEvents_++ % 64u) == 0u)
        std::fprintf(stderr,
                     "[mirror] staging window full: %zu + %zu cells carried to the "
                     "next frame (uploaded %zu + %zu, %zu KiB)\n",
                     dirty_.size(), idxDirty_.size(), take, takeIdx, off / 1024u);

    lastFlushCells_ = static_cast<std::uint32_t>(take + takeIdx);
    lastFlushBytes_ = static_cast<std::uint32_t>(off);
}

bool VoxelMirror::readback_compare(VulkanBuffer& src, const void* expected,
                                   std::size_t bytes, const char* label,
                                   std::uint32_t* mismatches) {
    *mismatches = 0;
    if (bytes == 0) return true;
    VulkanBuffer st;
    if (!st.create_host_visible(*dev_, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                nullptr))
        return false;
    bool ok = one_shot_begin();
    if (ok) {
        // Order against everything previously submitted (frame flushes), then
        // copy device -> host.
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(oneShotCmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0,
                             nullptr, 0, nullptr);
        VkBufferCopy region{0, 0, bytes};
        vkCmdCopyBuffer(oneShotCmd_, src.buffer, st.buffer, 1, &region);
        VkMemoryBarrier hb{};
        hb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        hb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        hb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(oneShotCmd_, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0,
                             nullptr, 0, nullptr);
        ok = one_shot_submit();
    }
    if (ok && std::memcmp(st.mapped, expected, bytes) != 0) {
        const std::uint8_t* a = static_cast<const std::uint8_t*>(st.mapped);
        const std::uint8_t* b = static_cast<const std::uint8_t*>(expected);
        std::size_t firstBad = bytes;
        std::uint32_t bad = 0;
        for (std::size_t i = 0; i < bytes; ++i)
            if (a[i] != b[i]) {
                if (firstBad == bytes) firstBad = i;
                ++bad;
            }
        *mismatches = bad;
        std::fprintf(stderr,
                     "[mirror] VERIFY FAIL %s: %u mismatching bytes of %zu, "
                     "first at offset %zu\n",
                     label, bad, bytes, firstBad);
    }
    st.destroy(*dev_);
    return ok && *mismatches == 0;
}

bool VoxelMirror::verify(const World& world) {
    if (!ready_) return false;
    const MacroGrid& g = world.grid();
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    const std::uint32_t poolCount =
        sub ? (sub->page_count() < poolCap_
                   ? static_cast<std::uint32_t>(sub->page_count())
                   : poolCap_)
            : 0u;

    idxScratch_.assign(kMacroCells, kNoPage);
    if (sub) {
        const std::uint32_t* tab = sub->page_table();
        for (std::size_t i = 0; i < kMacroCells; ++i)
            idxScratch_[i] = tab[i] < poolCount ? tab[i] : kNoPage;
    }

    std::uint32_t m0 = 0, m1 = 0, m2 = 0, m3 = 0, m4 = 0, m7 = 0;
    bool ok = readback_compare(masks_, g.masks().data(), kMasksBytes, "masks", &m0);
    ok = readback_compare(types_, g.types().data(), kTypesBytes, "types", &m1) && ok;
    ok = readback_compare(pageIdx_, idxScratch_.data(), kPageIdxBytes,
                          "page-index", &m2) && ok;
    classScratch_.resize(kMacroCells);
    for (std::size_t i = 0; i < kMacroCells; ++i)
        classScratch_[i] =
            classify(g.masks()[i], g.types()[i], sub ? sub->page(i) : nullptr);
    ok = readback_compare(classes_, classScratch_.data(), kClassBytes, "class",
                          &m4) && ok;
    build_occ_from_classes(classScratch_, occScratch_);
    ok = readback_compare(occ_, occScratch_.data(), kOccTotalBytes, "occ",
                          &m7) && ok;
    if (sub && poolCount > 0)
        ok = readback_compare(pagePool_, sub->pages_data(),
                              static_cast<std::size_t>(poolCount) * kPageBytes,
                              "page-pool", &m3) && ok;

    // FLUID-буфер умер (чистка 2026-08-24) — сверять нечего.
    // Stain half — the same truth-vs-GPU contract as sub-material above.
    const SubField<StainRGB>* stainF =
        world.subfields().find<StainRGB>(kStainFieldName);
    const std::uint32_t stainPages =
        stainF ? (stainF->page_count() < kStainPageCap
                      ? static_cast<std::uint32_t>(stainF->page_count())
                      : kStainPageCap)
               : 0u;
    idxScratch_.assign(kMacroCells, kNoPage);
    if (stainF) {
        const std::uint32_t* tab = stainF->page_table();
        for (std::size_t i = 0; i < kMacroCells; ++i)
            idxScratch_[i] = tab[i] < stainPages ? tab[i] : kNoPage;
    }
    std::uint32_t m5 = 0, m6 = 0;
    ok = readback_compare(stainIdx_, idxScratch_.data(), kStainIdxBytes,
                          "stain-index", &m5) && ok;
    if (stainF && stainPages > 0) {
        std::vector<std::uint8_t> repacked(
            static_cast<std::size_t>(stainPages) * kStainPageBytes);
        for (std::uint32_t p = 0; p < stainPages; ++p)
            repack_stain_page(stainF->pages_data() +
                                  static_cast<std::size_t>(p) * kSubVoxels,
                              repacked.data() +
                                  static_cast<std::size_t>(p) * kStainPageBytes);
        ok = readback_compare(stainPool_, repacked.data(), repacked.size(),
                              "stain-pool", &m6) && ok;
    }
    std::fprintf(stderr,
                 "[mirror] verify %s: %u+%u dirty queued | masks %u types %u "
                 "pageIdx %u pool %u class %u occ %u stainIdx %u stainPool %u "
                 "mismatching bytes\n",
                 ok ? "OK" : "FAIL", dirty_backlog(), idx_dirty_backlog(), m0,
                 m1, m2, m3, m4, m7, m5, m6);
    return ok;
}

} // namespace giga::gpu
