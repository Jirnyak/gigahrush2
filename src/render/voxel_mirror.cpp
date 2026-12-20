#include "render/voxel_mirror.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#include "render/mem_tally.h"
#include "render/vk_device.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga::gpu {

namespace {

static_assert(sizeof(SubMask) == VoxelMirror::kMaskBytesPerCell,
              "SubMask must stay 8x uint64 = 64 B; the mirror copies it raw");
static_assert(sizeof(CellType) == sizeof(std::uint16_t),
              "CellType must stay uint16; the types buffer copies it raw");
static_assert(SubField<CellType>::kNoPage == VoxelMirror::kNoPage,
              "the mirror's kNoPage sentinel must match SubField's");
static_assert(std::endian::native == std::endian::little,
              "SubMask u64 words map to u32 pairs assuming little-endian");

bool check_ssbo_range(const VulkanDevice& dev, VkDeviceSize bytes,
                      const char* label) {
    const VkDeviceSize limit =
        static_cast<VkDeviceSize>(dev.props.limits.maxStorageBufferRange);
    if (bytes > limit) {
        std::fprintf(stderr,
                     "[mirror] ERROR: SSBO '%s' (%" PRIu64
                     " B) > maxStorageBufferRange (%" PRIu64
                     " B) — Vulkan spec UB refused\n",
                     label, static_cast<std::uint64_t>(bytes),
                     static_cast<std::uint64_t>(limit));
        return false;
    }
    return true;
}

void destroy_tallied_buffer(const VulkanDevice& dev, VulkanBuffer& buf,
                            const char* label) {
    if (buf.buffer != VK_NULL_HANDLE && buf.memory != VK_NULL_HANDLE) {
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev.device, buf.buffer, &req);
        mem_untally(label, req.size);
    }
    buf.destroy(dev);
}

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

constexpr std::uint8_t kClassifyLightPass = 1u;
constexpr std::uint8_t kClassifyMedium = 2u;

const std::array<std::uint8_t, kMatCount>& classify_mat_flags() noexcept {
    static const std::array<std::uint8_t, kMatCount> kFlags = []() {
        std::array<std::uint8_t, kMatCount> a{};
        for (CellType i = 0; i < kMatCount; ++i) {
            std::uint8_t fl = 0u;
            if (material_passes_light(i)) fl |= kClassifyLightPass;
            if (i != 0 && material_is_medium(i)) fl |= kClassifyMedium;
            a[i] = fl;
        }
        return a;
    }();
    return kFlags;
}

inline std::uint8_t mat_classify_flag(const std::uint8_t* flags,
                                      CellType t) noexcept {
    return t < kMatCount ? flags[t] : 0u;
}

std::uint8_t classify_fast(const SubMask& m, CellType type,
                           const CellType* page,
                           const std::uint8_t* flags) noexcept {
    static_assert(kSubVoxels == 512 && kSubMaskWords == 8,
                  "fast classify expects 8x64=512 sub-voxels");
    if (m.full()) {
        if (!page) {
            return static_cast<std::uint8_t>(
                1u | ((mat_classify_flag(flags, type) & kClassifyLightPass)
                          ? VoxelMirror::kClassLightPass
                          : 0u));
        }
        for (int i = 0; i < kSubVoxels; i += 8) {
            const std::uint8_t any =
                mat_classify_flag(flags, page[i + 0]) |
                mat_classify_flag(flags, page[i + 1]) |
                mat_classify_flag(flags, page[i + 2]) |
                mat_classify_flag(flags, page[i + 3]) |
                mat_classify_flag(flags, page[i + 4]) |
                mat_classify_flag(flags, page[i + 5]) |
                mat_classify_flag(flags, page[i + 6]) |
                mat_classify_flag(flags, page[i + 7]);
            if ((any & kClassifyLightPass) != 0u)
                return static_cast<std::uint8_t>(1u | VoxelMirror::kClassLightPass);
        }
        return 1u;
    }
    if (m.empty()) {
        if (!page) {
            return (mat_classify_flag(flags, type) & kClassifyMedium) ? 3u : 0u;
        }
        for (int i = 0; i < kSubVoxels; i += 8) {
            const std::uint8_t any =
                mat_classify_flag(flags, page[i + 0]) |
                mat_classify_flag(flags, page[i + 1]) |
                mat_classify_flag(flags, page[i + 2]) |
                mat_classify_flag(flags, page[i + 3]) |
                mat_classify_flag(flags, page[i + 4]) |
                mat_classify_flag(flags, page[i + 5]) |
                mat_classify_flag(flags, page[i + 6]) |
                mat_classify_flag(flags, page[i + 7]);
            if ((any & kClassifyMedium) != 0u) return 3u;
        }
        return 0u;
    }
    if (!page) {
        return static_cast<std::uint8_t>(
            2u | ((mat_classify_flag(flags, type) & kClassifyLightPass)
                      ? VoxelMirror::kClassLightPass
                      : 0u));
    }
    std::uint8_t acc = 0u;
    for (int w = 0; w < 8 && acc != 3u; ++w) {
        const std::uint64_t word = m.words[w];
        const CellType* wp = page + (w << 6);
        if (word == ~std::uint64_t{0}) {
            if ((acc & kClassifyLightPass) == 0u) {
                for (int j = 0; j < 64; j += 8) {
                    const std::uint8_t any =
                        mat_classify_flag(flags, wp[j + 0]) |
                        mat_classify_flag(flags, wp[j + 1]) |
                        mat_classify_flag(flags, wp[j + 2]) |
                        mat_classify_flag(flags, wp[j + 3]) |
                        mat_classify_flag(flags, wp[j + 4]) |
                        mat_classify_flag(flags, wp[j + 5]) |
                        mat_classify_flag(flags, wp[j + 6]) |
                        mat_classify_flag(flags, wp[j + 7]);
                    if ((any & kClassifyLightPass) != 0u) {
                        acc |= kClassifyLightPass;
                        break;
                    }
                }
            }
            continue;
        }
        if (word == 0u) {
            if ((acc & kClassifyMedium) == 0u) {
                for (int j = 0; j < 64; j += 8) {
                    const std::uint8_t any =
                        mat_classify_flag(flags, wp[j + 0]) |
                        mat_classify_flag(flags, wp[j + 1]) |
                        mat_classify_flag(flags, wp[j + 2]) |
                        mat_classify_flag(flags, wp[j + 3]) |
                        mat_classify_flag(flags, wp[j + 4]) |
                        mat_classify_flag(flags, wp[j + 5]) |
                        mat_classify_flag(flags, wp[j + 6]) |
                        mat_classify_flag(flags, wp[j + 7]);
                    if ((any & kClassifyMedium) != 0u) {
                        acc |= kClassifyMedium;
                        break;
                    }
                }
            }
            continue;
        }
        for (int b = 0; b < 8 && acc != 3u; ++b) {
            const std::uint8_t mb = static_cast<std::uint8_t>(word >> (b * 8));
            const CellType* bp = wp + (b << 3);
            if (mb == 0xFFu) {
                if ((acc & kClassifyLightPass) == 0u) {
                    const std::uint8_t any =
                        mat_classify_flag(flags, bp[0]) |
                        mat_classify_flag(flags, bp[1]) |
                        mat_classify_flag(flags, bp[2]) |
                        mat_classify_flag(flags, bp[3]) |
                        mat_classify_flag(flags, bp[4]) |
                        mat_classify_flag(flags, bp[5]) |
                        mat_classify_flag(flags, bp[6]) |
                        mat_classify_flag(flags, bp[7]);
                    acc |= static_cast<std::uint8_t>(any & kClassifyLightPass);
                }
            } else if (mb == 0x00u) {
                if ((acc & kClassifyMedium) == 0u) {
                    const std::uint8_t any =
                        mat_classify_flag(flags, bp[0]) |
                        mat_classify_flag(flags, bp[1]) |
                        mat_classify_flag(flags, bp[2]) |
                        mat_classify_flag(flags, bp[3]) |
                        mat_classify_flag(flags, bp[4]) |
                        mat_classify_flag(flags, bp[5]) |
                        mat_classify_flag(flags, bp[6]) |
                        mat_classify_flag(flags, bp[7]);
                    acc |= static_cast<std::uint8_t>(any & kClassifyMedium);
                }
            } else {
                for (int k = 0; k < 8; ++k) {
                    const std::uint8_t s =
                        static_cast<std::uint8_t>((mb >> k) & 1u);
                    acc |= static_cast<std::uint8_t>(
                        mat_classify_flag(flags, bp[k]) & (2u - s));
                }
            }
        }
    }
    const std::uint8_t base = (acc & kClassifyMedium) ? 3u : 2u;
    return static_cast<std::uint8_t>(
        base | ((acc & kClassifyLightPass) ? VoxelMirror::kClassLightPass : 0u));
}

std::uint8_t classify(const SubMask& m, CellType type, const CellType* page) {
    return classify_fast(m, type, page, classify_mat_flags().data());
}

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
    static_assert(kMacroDim == 128 && VoxelMirror::kBrickDim == 8 &&
                      VoxelMirror::kBrickGridDim == 16,
                  "bit-shift indexing assumes 128^3 macro grid and 8^3 bricks");
    out.assign(VoxelMirror::kOccTotalBytes / sizeof(std::uint32_t), 0u);
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        if ((classes[ci] & VoxelMirror::kClassBaseMask) == 0u) continue;
        const std::size_t cx = ci & 127u;
        const std::size_t cy = (ci >> 7u) & 127u;
        const std::size_t cz = ci >> 14u;
        const std::size_t brickIdx =
            (cx >> 3u) | ((cy >> 3u) << 4u) | ((cz >> 3u) << 8u);
        const std::size_t localIdx =
            (cx & 7u) | ((cy & 7u) << 3u) | ((cz & 7u) << 6u);
        out[(brickIdx << 4u) + (localIdx >> 5u)] |=
            std::uint32_t{1} << (localIdx & 31u);
        out[VoxelMirror::kOccSummaryWordOffset + (brickIdx >> 5u)] |=
            std::uint32_t{1} << (brickIdx & 31u);
    }
}

void build_shield_from_masks(const FloorMasks& masks,
                             std::vector<std::uint32_t>& out,
                             std::vector<MaskCell>& merged,
                             bool* overflowLogged) {
    out.assign(VoxelMirror::kShieldTotalWords, 0u);
    const std::uint32_t nonePair =
        static_cast<std::uint32_t>(VoxelMirror::kShieldNone) |
        (static_cast<std::uint32_t>(VoxelMirror::kShieldNone) << 16u);
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(VoxelMirror::kShieldIdxOff),
              out.begin() + static_cast<std::ptrdiff_t>(VoxelMirror::kShieldPoolOff),
              nonePair);

    merged.clear();
    for (const MaskGroup& g : masks.groups) {
        for (const MaskCell& mc : g.cells) {
            if (mc.ci >= kMacroCells || mc.allow.empty()) continue;
            merged.push_back(mc);
        }
    }
    if (merged.empty()) return;

    std::sort(merged.begin(), merged.end(),
              [](const MaskCell& a, const MaskCell& b) { return a.ci < b.ci; });
    std::size_t uniqueCount = 0;
    for (std::size_t i = 0; i < merged.size(); ++i) {
        if (uniqueCount > 0 && merged[uniqueCount - 1].ci == merged[i].ci) {
            for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
                merged[uniqueCount - 1].allow.words[wd] |=
                    merged[i].allow.words[wd];
        } else {
            merged[uniqueCount++] = merged[i];
        }
    }
    merged.resize(uniqueCount);

    std::uint32_t nextSlot = 0;
    for (const MaskCell& mc : merged) {
        const std::uint32_t ci = mc.ci;
        out[ci >> 5u] |= std::uint32_t{1} << (ci & 31u);
        std::uint16_t code = VoxelMirror::kShieldFull;
        if (!mc.allow.full()) {
            if (nextSlot < VoxelMirror::kShieldSlotCap) {
                code = static_cast<std::uint16_t>(nextSlot++);
                std::memcpy(
                    &out[VoxelMirror::kShieldPoolOff +
                         static_cast<std::size_t>(code) * 16u],
                    mc.allow.words, VoxelMirror::kMaskBytesPerCell);
            } else {
                // Fail-closed: защита клетки целиком при исчерпании пула частичных щитов
                if (overflowLogged && !*overflowLogged) {
                    *overflowLogged = true;
                    std::fprintf(stderr,
                                 "[mirror] shield partial slot pool full (%u): "
                                 "promoting overflow cells to full-cell shield\n",
                                 VoxelMirror::kShieldSlotCap);
                }
                code = VoxelMirror::kShieldFull;
            }
        }
        std::uint32_t& idxWord = out[VoxelMirror::kShieldIdxOff + (ci >> 1u)];
        const std::uint32_t shift = (ci & 1u) != 0u ? 16u : 0u;
        idxWord = (idxWord & ~(0xFFFFu << shift)) |
                  (static_cast<std::uint32_t>(code) << shift);
    }
}

} // namespace

bool VoxelMirror::init(VulkanDevice& dev) {
    if (!check_ssbo_range(dev, kMasksBytes, "voxel-mirror masks") ||
        !check_ssbo_range(dev, kTypesBytes, "voxel-mirror types") ||
        !check_ssbo_range(dev, kPageIdxBytes, "voxel-mirror page-index") ||
        !check_ssbo_range(dev, kClassBytes, "voxel-mirror class") ||
        !check_ssbo_range(dev, kOccTotalBytes, "voxel-mirror occ") ||
        !check_ssbo_range(dev, kStainIdxBytes, "voxel-mirror stain-index") ||
        !check_ssbo_range(dev, kStainPoolBytes, "voxel-mirror stain-pool") ||
        !check_ssbo_range(dev, kShieldTotalBytes, "voxel-mirror shield"))
        return false;

    dev_ = &dev;

    auto setup = [&]() -> bool {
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
        if (!shield_.create_device_local_empty(dev, kShieldTotalBytes, usage,
                                               "voxel-mirror shield"))
            return false;
        for (int i = 0; i < kMaxFramesInFlight; ++i)
            if (!staging_[i].create_host_visible(dev, kStagingBytes,
                                                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                 "voxel-mirror staging"))
                return false;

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
        std::size_t initWant = 0u;
        const bool lazyPool =
            dev.surface == VK_NULL_HANDLE || std::getenv("GIGA_MIRROR_LAZY_POOL") != nullptr;
        if (!lazyPool) {
            const std::uint32_t ceil = pool_ceiling_pages_();
            std::size_t target = ceil;
            const DeviceLocalBudget b = device_local_budget(dev);
            if (b.limit > 0u) {
                constexpr VkDeviceSize kInitHeadroomBytes = 768ull * 1024ull * 1024ull;
                const VkDeviceSize spill = spill_threshold(b.limit);
                const VkDeviceSize reserved = b.used + kInitHeadroomBytes;
                const std::size_t safePages =
                    spill > reserved
                        ? static_cast<std::size_t>((spill - reserved) / kPageBytes)
                        : 1u;
                if (safePages < target) target = safePages;
            }
            if (target > 1u) initWant = std::bit_floor(target) - 1u;
        }
        if (!fit_pool_(initWant, false)) return false;

        {
            constexpr std::uint32_t kShadowBindings = 6;
            VkDescriptorSetLayoutBinding b[kShadowBindings]{};
            for (std::uint32_t i = 0; i < kShadowBindings; ++i) {
                b[i].binding = i;
                b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                b[i].descriptorCount = 1;
                b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
            }
            VkDescriptorSetLayoutCreateInfo li{};
            li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            li.bindingCount = kShadowBindings;
            li.pBindings = b;
            VK_TRY(vkCreateDescriptorSetLayout(dev.device, &li, nullptr,
                                               &shadowSetLayout_));

            VkDescriptorPoolSize ps{};
            ps.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            ps.descriptorCount = kShadowBindings;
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

            const VkBuffer bufs[kShadowBindings - 1] = {
                masks_.buffer, classes_.buffer, occ_.buffer, types_.buffer,
                pageIdx_.buffer};
            VkDescriptorBufferInfo bi[kShadowBindings - 1]{};
            VkWriteDescriptorSet w[kShadowBindings - 1]{};
            for (std::uint32_t i = 0; i < kShadowBindings - 1; ++i) {
                bi[i].buffer = bufs[i];
                bi[i].range = VK_WHOLE_SIZE;
                w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w[i].dstSet = shadowSet_;
                w[i].dstBinding = i;
                w[i].descriptorCount = 1;
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                w[i].pBufferInfo = &bi[i];
            }
            vkUpdateDescriptorSets(dev.device, kShadowBindings - 1, w, 0, nullptr);
            write_shadow_pool_(/*alreadyIdle=*/true);
        }
        return true;
    };

    if (!setup()) {
        destroy();
        return false;
    }

    dirtyBits_.assign((kMacroCells + 63u) / 64u, 0u);
    dirty_.clear();
    dirty_.reserve(4096);
    idxDirtyBits_.assign((kMacroCells + 63u) / 64u, 0u);
    idxDirty_.clear();
    idxDirty_.reserve(8192);
    lastFillCells_.clear();
    lastFillCells_.reserve(8192);
    lastOccPatches_.clear();
    lastOccPatches_.reserve(4096);
    lastAtomPatches_.clear();
    lastAtomPatches_.reserve(4096);
    maskCopies_.clear();
    maskCopies_.reserve(1024);
    typeCopies_.clear();
    typeCopies_.reserve(1024);
    idxCopies_.clear();
    idxCopies_.reserve(2048);
    poolCopies_.clear();
    poolCopies_.reserve(2048);
    classCopies_.clear();
    classCopies_.reserve(1024);
    stainIdxCopies_.clear();
    stainIdxCopies_.reserve(1024);
    stainPoolCopies_.clear();
    stainPoolCopies_.reserve(256);
    shieldScratch_.resize(kShieldTotalWords, 0u);
    shieldMergeScratch_.reserve(256);
    shieldOverflowLogged_ = false;
    markGen_.assign(kMacroCells, 0u);
    uploadGen_.assign(kMacroCells, 0u);
    baseOf_.assign(kMacroCells, kNoPage);
    flushGen_ = 1u;
    lastFlushCells_ = 0;
    lastFlushBytes_ = 0;
    poolOverflowLogs_ = 0;
    overflowEvents_ = 0;
    ready_ = true;
    return true;
}

void VoxelMirror::clear_dirty_() {
    dirty_.clear();
    std::fill(dirtyBits_.begin(), dirtyBits_.end(), 0u);
    idxDirty_.clear();
    std::fill(idxDirtyBits_.begin(), idxDirtyBits_.end(), 0u);
    std::fill(markGen_.begin(), markGen_.end(), 0u);
    std::fill(uploadGen_.begin(), uploadGen_.end(), 0u);
    lastFillCells_.clear();
    lastOccPatches_.clear();
    lastAtomPatches_.clear();
    maskCopies_.clear();
    typeCopies_.clear();
    idxCopies_.clear();
    poolCopies_.clear();
    classCopies_.clear();
    stainIdxCopies_.clear();
    stainPoolCopies_.clear();
    lastFlushCells_ = 0;
    lastFlushBytes_ = 0;
}

void VoxelMirror::base_release_(std::uint32_t ci) {
    if (ci >= baseOf_.size()) return;
    const std::uint32_t b = baseOf_[ci];
    if (b == kNoPage) return;
    baseFree_.push_back(b);
    baseOf_[ci] = kNoPage;
    --remoteCount_;
}

void VoxelMirror::remote_begin(SubField<CellType>& sub, std::uint32_t ci) {
    if (!ready_ || ci >= kMacroCells || ci >= baseOf_.size()) return;
    if (sub.remote(ci)) return;
    const CellType* pg = sub.page(ci);
    if (!pg) return;
    sub.set_remote(ci, true);
    base_release_(ci);
    std::uint32_t b = 0;
    if (!baseFree_.empty()) {
        b = baseFree_.back();
        baseFree_.pop_back();
    } else {
        b = baseTop_++;
        if (b / kBaseChunkPages >= baseChunks_.size())
            baseChunks_.emplace_back(new std::uint16_t[static_cast<std::size_t>(
                kBaseChunkPages) * kSubVoxels]);
    }
    baseOf_[ci] = b;
    std::memcpy(base_page_(b), pg, kPageBytes);
    ++remoteCount_;
}

void VoxelMirror::remote_begin(World& world, std::uint32_t ci) {
    if (!ready_ || ci >= kMacroCells || ci >= baseOf_.size()) return;
    SubField<CellType>* sub = world.subfields().find<CellType>(kSubMaterialName);
    if (!sub) return;
    remote_begin(*sub, ci);
}

void VoxelMirror::remote_end(SubField<CellType>& sub, std::uint32_t ci) {
    if (ci >= kMacroCells) return;
    sub.set_remote(ci, false);
    base_release_(ci);
}

void VoxelMirror::remote_end(World& world, std::uint32_t ci) {
    if (ci >= kMacroCells) return;
    if (SubField<CellType>* sub =
            world.subfields().find<CellType>(kSubMaterialName))
        remote_end(*sub, ci);
    else
        base_release_(ci);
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
    for (int i = 0; i < kMaxFramesInFlight; ++i)
        destroy_tallied_buffer(*dev_, staging_[i], "voxel-mirror staging");
    destroy_tallied_buffer(*dev_, bulkStaging_, "voxel-mirror bulk-staging");
    destroy_tallied_buffer(*dev_, shield_, "voxel-mirror shield");
    destroy_tallied_buffer(*dev_, stainPool_, "voxel-mirror stain-pool");
    destroy_tallied_buffer(*dev_, stainIdx_, "voxel-mirror stain-index");
    destroy_tallied_buffer(*dev_, occ_, "voxel-mirror occ");
    destroy_tallied_buffer(*dev_, classes_, "voxel-mirror class");
    destroy_tallied_buffer(*dev_, pagePool_, "voxel-mirror page-pool");
    destroy_tallied_buffer(*dev_, pageIdx_, "voxel-mirror page-index");
    destroy_tallied_buffer(*dev_, types_, "voxel-mirror types");
    destroy_tallied_buffer(*dev_, masks_, "voxel-mirror masks");
    clear_dirty_();
    dirtyBits_.clear();
    idxDirtyBits_.clear();
    markGen_.clear();
    uploadGen_.clear();
    baseOf_.clear();
    baseChunks_.clear();
    baseFree_.clear();
    baseTop_ = 0;
    remoteCount_ = 0;
    flushGen_ = 1u;
    poolPages_ = 0;
    poolCap_ = 0;
    poolGen_ = 0;
    poolOverflowLogs_ = 0;
    overflowEvents_ = 0;
    shieldOverflowLogged_ = false;
    pageOverflow_ = false;
    entryPending_ = false;
    entryPoolOff_ = 0;
    entryFrames_ = 0;
    entryStepMs_ = 0.0;
    held_ = nullptr;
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

std::uint32_t VoxelMirror::pool_ceiling_pages_() const {
    const VkDeviceSize maxRange =
        static_cast<VkDeviceSize>(dev_->props.limits.maxStorageBufferRange);
    const std::size_t bindPages = static_cast<std::size_t>(maxRange / kPageBytes);
    if (bindPages == 0) return 0u;
    std::size_t ceil = kPageCap;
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

void VoxelMirror::write_shadow_pool_(bool alreadyIdle) {
    if (shadowSet_ == VK_NULL_HANDLE || pagePool_.buffer == VK_NULL_HANDLE ||
        poolCap_ == 0u)
        return;
    if (!alreadyIdle) vkDeviceWaitIdle(dev_->device);
    VkDescriptorBufferInfo bi{pagePool_.buffer, 0, pool_bytes()};
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = shadowSet_;
    w.dstBinding = 5;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(dev_->device, 1, &w, 0, nullptr);
}

bool VoxelMirror::ensure_bulk_staging_(std::size_t wantBytes) {
    if (!dev_) return false;
    if (bulkStaging_.buffer != VK_NULL_HANDLE && bulkStaging_.mapped != nullptr)
        return true;
    std::size_t target =
        wantBytes > kBulkStagingBytes ? kBulkStagingBytes : wantBytes;
    if (target < 4096u) target = 4096u;
    const std::size_t minTarget =
        target < kMinBulkStagingBytes ? target : kMinBulkStagingBytes;
    while (true) {
        if (bulkStaging_.create_host_visible(*dev_, target,
                                             VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             "voxel-mirror bulk-staging"))
            return true;
        bulkStaging_.destroy(*dev_);
        if (target <= minTarget) return false;
        target >>= 1u;
        if (target < minTarget) target = minTarget;
    }
}

void VoxelMirror::release_bulk_staging_() {
    if (!dev_ || bulkStaging_.buffer == VK_NULL_HANDLE) return;
    destroy_tallied_buffer(*dev_, bulkStaging_, "voxel-mirror bulk-staging");
}

bool VoxelMirror::fit_pool_(std::size_t want, bool keep) {
    const std::uint32_t ceil = pool_ceiling_pages_();
    if (ceil == 0u) {
        std::fprintf(stderr,
                     "[mirror] ERROR: maxStorageBufferRange (%u B) < 1 page "
                     "(%zu B) — cannot allocate page pool\n",
                     dev_->props.limits.maxStorageBufferRange, kPageBytes);
        return false;
    }
    const std::size_t clampedWant = want < kPageCap ? want : kPageCap;
    std::size_t target = std::bit_ceil(clampedWant + 1u);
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
    const std::uint32_t oldCap = poolCap_;
    const std::uint32_t minNewCap = oldCap > 0u ? oldCap + 1u : 1u;
    std::uint32_t allocCap = cap;
    VulkanBuffer fresh;
    bool allocOk = false;
    while (true) {
        const VkDeviceSize allocBytes =
            static_cast<VkDeviceSize>(allocCap) * kPageBytes;
        if (!check_ssbo_range(*dev_, allocBytes, "voxel-mirror page-pool"))
            break;
        if (fresh.create_device_local_empty(*dev_, allocBytes, usage,
                                            "voxel-mirror page-pool")) {
            allocOk = true;
            break;
        }
        fresh.destroy(*dev_);
        if (allocCap <= minNewCap) break;
        allocCap >>= 1u;
        if (allocCap < minNewCap) {
            if (oldCap > 0u) break;
            allocCap = 1u;
        }
    }
    if (!allocOk) {
        std::fprintf(stderr,
                     "[mirror] пул страниц: аллокация %u страниц ОТКАЗАНА — "
                     "остаётся %u\n",
                     cap, poolCap_);
        return false;
    }
    bool deviceAlreadyIdle = false;
    if (pagePool_.buffer != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(dev_->device);
        deviceAlreadyIdle = true;
        if (keep && poolPages_ > 0) {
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
                destroy_tallied_buffer(*dev_, fresh, "voxel-mirror page-pool");
                return false;
            }
        }
        destroy_tallied_buffer(*dev_, pagePool_, "voxel-mirror page-pool");
    }
    pagePool_ = fresh;
    poolCap_ = allocCap;
    ++poolGen_;
    write_shadow_pool_(deviceAlreadyIdle);
    std::fprintf(stderr,
                 "[mirror] пул страниц по спросу: %u -> %u страниц (%.0f МиБ), "
                 "спрос %zu, потолок %u%s, %.1f мс\n",
                 oldCap, allocCap,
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
    if (dst.buffer == VK_NULL_HANDLE || src == nullptr) return false;
    if (!ensure_bulk_staging_(bytes)) return false;
    const std::size_t chunkCap = static_cast<std::size_t>(bulkStaging_.size);
    // Один буфер на все куски без гонки: one_shot_submit ждёт фенс до memcpy следующего куска
    const std::uint8_t* p = static_cast<const std::uint8_t*>(src);
    std::size_t off = 0;
    while (off < bytes) {
        const std::size_t take =
            bytes - off < chunkCap ? bytes - off : chunkCap;
        std::memcpy(bulkStaging_.mapped, p + off, take);
        if (!one_shot_begin()) return false;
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
        VkBufferCopy region{0, dstOff + off, take};
        vkCmdCopyBuffer(oneShotCmd_, bulkStaging_.buffer, dst.buffer, 1,
                        &region);
        barrier_transfer_to_shader(oneShotCmd_);
        if (!one_shot_submit()) return false;
        off += take;
    }
    return true;
}

bool VoxelMirror::upload_wholesale_(World& world, bool darkIdx) {
    if (!ready_) return false;

    clear_dirty_();
    entryPending_ = false;
    entryPoolOff_ = 0;
    entryFrames_ = 0;
    entryStepMs_ = 0.0;
    poolOverflowLogs_ = 0;
    overflowEvents_ = 0;
    if (remoteCount_ != 0 && held_ != &world)
        std::fprintf(stderr,
                     "[mirror] ПОТЕРЯ: %u страниц у автомата ушли со сменой "
                     "мира без сбора (pull_remote)\n",
                     remoteCount_);
    held_ = nullptr;
    std::fill(baseOf_.begin(), baseOf_.end(), kNoPage);
    baseTop_ = 0;
    baseFree_.clear();
    remoteCount_ = 0;
    if (SubField<CellType>* own =
            world.subfields().find<CellType>(kSubMaterialName))
        own->clear_remote();

    const MacroGrid& g = world.grid();
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);

    bool ok = upload_via_staging(masks_, g.masks().data(), kMasksBytes);
    ok = ok && upload_via_staging(types_, g.types().data(), kTypesBytes);

    const auto tClassify = std::chrono::steady_clock::now();
    classScratch_.resize(kMacroCells);
    {
        const std::uint8_t* flags = classify_mat_flags().data();
        const SubMask* masksPtr = g.masks().data();
        const CellType* typesPtr = g.types().data();
        const std::uint32_t* pageTab = sub ? sub->page_table() : nullptr;
        const CellType* pagesPtr = sub ? sub->pages_data() : nullptr;
        const std::size_t subPageCount = sub ? sub->page_count() : 0u;
        std::uint8_t* outClass = classScratch_.data();

        int hw = static_cast<int>(std::thread::hardware_concurrency());
        if (hw < 1) hw = 1;
        const int threads = hw / 2 < 2 ? 2 : hw / 2;
        auto classify_range = [&](std::size_t b, std::size_t e) {
            if (pageTab != nullptr && pagesPtr != nullptr && subPageCount > 0u) {
                for (std::size_t i = b; i < e; ++i) {
                    const std::uint32_t pid = pageTab[i];
                    const CellType* pg =
                        pid < subPageCount
                            ? (pagesPtr + static_cast<std::size_t>(pid) * kSubVoxels)
                            : nullptr;
                    outClass[i] = classify_fast(masksPtr[i], typesPtr[i], pg, flags);
                }
            } else {
                for (std::size_t i = b; i < e; ++i) {
                    outClass[i] = classify_fast(masksPtr[i], typesPtr[i], nullptr, flags);
                }
            }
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

    shieldOverflowLogged_ = false;
    build_shield_from_masks(world.masks(), shieldScratch_, shieldMergeScratch_,
                            &shieldOverflowLogged_);
    ok = ok && upload_via_staging(shield_, shieldScratch_.data(),
                                  kShieldTotalBytes);

    const std::uint32_t pageCount =
        sub ? static_cast<std::uint32_t>(sub->page_count()) : 0u;
    const bool fitted = fit_pool_(pageCount, /*keep=*/false);
    if (pagePool_.buffer == VK_NULL_HANDLE || poolCap_ == 0u) {
        poolPages_ = 0u;
        pageOverflow_ = pageCount > 0u;
        return false;
    }
    if (!fitted && pageCount > poolCap_ && (poolOverflowLogs_++ % 1024u) == 0u)
        std::fprintf(stderr,
                     "[mirror] upload_wholesale: pool growth OOM, clamped to %u/%u pages\n",
                     poolCap_, pageCount);
    poolPages_ = pageCount < poolCap_ ? pageCount : poolCap_;
    pageOverflow_ = pageCount > poolCap_;
    idxScratch_.assign(kMacroCells, kNoPage);
    if (sub && !darkIdx) {
        const std::uint32_t* tab = sub->page_table();
        for (std::size_t i = 0; i < kMacroCells; ++i)
            idxScratch_[i] = tab[i] < poolPages_ ? tab[i] : kNoPage;
    }
    ok = ok && upload_via_staging(pageIdx_, idxScratch_.data(), kPageIdxBytes);

    idxScratch_.assign(kMacroCells, kNoPage);
    ok = ok && upload_via_staging(stainIdx_, idxScratch_.data(), kStainIdxBytes);
    if (!ok) return false;
    held_ = &world;
    if (const SubField<StainRGB>* stainF =
            world.subfields().find<StainRGB>(kStainFieldName)) {
        const std::uint32_t* tab = stainF->page_table();
        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci)
            if (tab[ci] != kNoPage) mark_dirty(&ci, 1);
    }
    return true;
}

bool VoxelMirror::upload_all(World& world) {
    if (!ready_) return false;
    const auto tUpload = std::chrono::steady_clock::now();
    entryPending_ = false;
    entryPoolOff_ = 0;
    bool ok = upload_wholesale_(world, /*darkIdx=*/false);
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    if (ok && sub && poolPages_ > 0)
        ok = upload_via_staging(
            pagePool_, sub->pages_data(),
            static_cast<std::size_t>(poolPages_) * kPageBytes);
    if (!ok) {
        held_ = nullptr;
        clear_dirty_();
    }
    release_bulk_staging_();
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

bool VoxelMirror::upload_entry_begin(World& world) {
    if (!ready_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    bool ok = upload_wholesale_(world, /*darkIdx=*/true);
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    entryPending_ = ok && sub && poolPages_ > 0;
    if (!entryPending_) release_bulk_staging_();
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
    if (!sub || held_ != &world) { // этаж сменили под хвостом — опт нового входа всё перекроет
        entryPending_ = false;
        entryPoolOff_ = 0;
        held_ = nullptr;
        clear_dirty_();
        release_bulk_staging_();
        return false;
    }
    // Указатель и размер пула — заново каждый шаг: ensure_page мог переаллоцировать вектор
    const std::size_t total =
        std::min(static_cast<std::size_t>(poolPages_) * kPageBytes,
                 sub->page_count() * kPageBytes);
    if (entryPoolOff_ < total) {
        if (!ensure_bulk_staging_(total - entryPoolOff_)) {
            entryPending_ = false;
            entryPoolOff_ = 0;
            held_ = nullptr;
            clear_dirty_();
            release_bulk_staging_();
            return false;
        }
        const std::size_t take =
            std::min(static_cast<std::size_t>(bulkStaging_.size),
                     total - entryPoolOff_);
        const std::uint8_t* p =
            reinterpret_cast<const std::uint8_t*>(sub->pages_data());
        if (!upload_via_staging(pagePool_, p + entryPoolOff_, take,
                                /*dstOff=*/entryPoolOff_)) {
            entryPending_ = false;
            entryPoolOff_ = 0;
            held_ = nullptr;
            clear_dirty_();
            release_bulk_staging_();
            return false;
        }
        entryPoolOff_ += take;
        ++entryFrames_;
    }
    if (entryPoolOff_ >= total) {
        const std::uint32_t uploadedPages =
            static_cast<std::uint32_t>(total / kPageBytes);
        poolPages_ = uploadedPages;
        pageOverflow_ = sub->page_count() > poolCap_;
        idxScratch_.assign(kMacroCells, kNoPage);
        const std::uint32_t* tab = sub->page_table();
        for (std::size_t i = 0; i < kMacroCells; ++i)
            idxScratch_[i] = tab[i] < uploadedPages ? tab[i] : kNoPage;
        const bool ok =
            upload_via_staging(pageIdx_, idxScratch_.data(), kPageIdxBytes);
        entryPending_ = false;
        entryPoolOff_ = 0;
        if (!ok) {
            held_ = nullptr;
            clear_dirty_();
        }
        release_bulk_staging_();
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
        idxDirtyBits_[ci >> 6] &= ~bit;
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
    lastAtomPatches_.clear();
    // Клок кадров тикает КАЖДЫЙ флеш, включая пустые — поколения доставки
    // сравнимы со счётчиком паков автомата (оба 1/кадр, флеш до пака).
    const std::uint32_t thisFlush = flushGen_++;
    if (!ready_ || entryPending_ || held_ != &world) return;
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

    std::sort(dirty_.begin(), dirty_.end());
    std::sort(idxDirty_.begin(), idxDirty_.end());

    const MacroGrid& g = world.grid();
    const SubField<CellType>* sub =
        world.subfields().find<CellType>(kSubMaterialName);
    const std::uint32_t* pageTab = sub ? sub->page_table() : nullptr;
    const CellType* poolData = sub ? sub->pages_data() : nullptr;
    if (sub && sub->page_count() > poolCap_) {
        if (!fit_pool_(sub->page_count(), /*keep=*/true) &&
            (pagePool_.buffer == VK_NULL_HANDLE || poolCap_ == 0u))
            return;
    }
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

    // +3 Б на клетку — потолок выравнивания рана до 4 Б (ранов не больше клеток), иначе выход за staging
    std::size_t take = 0;
    std::size_t need = 0;
    static_assert(kMacroCells <= (1u << 21) && kSubVoxels <= (1 << 11));
    while (take < dirty_.size() && take < kMaxOccPatchPerFlush) {
        const std::uint32_t ci = dirty_[take];
        const bool remote =
            sub && sub->remote(ci) && baseOf_[ci] != kNoPage &&
            sub->page(ci) != nullptr;
        if (!remote && baseOf_[ci] != kNoPage) base_release_(ci);
        std::size_t c = kMaskBytesPerCell + sizeof(CellType) +
                        sizeof(std::uint32_t) * 2 + 1 /* class byte */ +
                        3 /* потолок выравнивания рана — вывод выше */;
        if (!remote && pageTab && pageTab[ci] < poolCount) c += kPageBytes;
        if (stainTab && stainTab[ci] < stainPages) c += kStainPageBytes;
        if (need + c > kStagingBytes) break;
        if (remote) {
            const CellType* pg = sub->page(ci);
            std::uint16_t* bp = base_page_(baseOf_[ci]);
            std::uint32_t n = 0;
            for (int b = 0; b < kSubVoxels; ++b) n += pg[b] != bp[b] ? 1u : 0u;
            if (lastAtomPatches_.size() / 2 + n > kMaxAtomPatchPerFlush) break;
            for (int b = 0; b < kSubVoxels; ++b) {
                if (pg[b] == bp[b]) continue;
                lastAtomPatches_.push_back(ci | (static_cast<std::uint32_t>(b) << 21));
                lastAtomPatches_.push_back(static_cast<std::uint32_t>(bp[b]) |
                                           (static_cast<std::uint32_t>(pg[b]) << 16));
                bp[b] = pg[b];
            }
        }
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
                if (slot >= poolCount ||
                    (sub->remote(c0 + k) && baseOf_[c0 + k] != kNoPage))
                    continue;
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
    if (off > kStagingBytes) {
        std::fprintf(stderr,
                     "[mirror] FATAL: staging overrun %zu > %zu (take %zu, idx %zu)\n",
                     off, static_cast<std::size_t>(kStagingBytes), take, takeIdx);
        std::abort();
    }

    {
        // Кадр в полёте ещё читает эти буферы (фрагмент/компьют) или пишет uOcc: WAR/WAW до TRANSFER_WRITE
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

bool VoxelMirror::pull_remote(World& world) {
    if (!ready_ || remoteCount_ == 0) return true;
    SubField<CellType>* sub = world.subfields().find<CellType>(kSubMaterialName);
    if (!sub || held_ != &world) return false;
    const auto t0 = std::chrono::steady_clock::now();
    const std::uint32_t poolCount =
        sub->page_count() < poolCap_ ? static_cast<std::uint32_t>(sub->page_count())
                                     : poolCap_;
    const std::uint32_t* tab = sub->page_table();
    std::vector<std::uint32_t> cells;
    std::vector<VkBufferCopy> regions;
    const std::vector<std::uint64_t>& bits = sub->remote_bits();
    for (std::size_t wi = 0; wi < bits.size(); ++wi)
        for (std::uint64_t w = bits[wi]; w != 0u; w &= w - 1u) {
            const auto ci = static_cast<std::uint32_t>(
                wi * 64u + static_cast<std::size_t>(std::countr_zero(w)));
            cells.push_back(ci);
            if (tab[ci] >= poolCount) continue;
            regions.push_back({static_cast<VkDeviceSize>(tab[ci]) * kPageBytes,
                               static_cast<VkDeviceSize>(regions.size()) * kPageBytes,
                               kPageBytes});
        }
    bool ok = true;
    if (!regions.empty()) {
        VulkanBuffer st;
        ok = st.create_host_readback(*dev_, regions.size() * kPageBytes,
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     "voxel-mirror pull");
        ok = ok && one_shot_begin();
        if (ok) {
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(oneShotCmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0,
                                 nullptr, 0, nullptr);
            vkCmdCopyBuffer(oneShotCmd_, pagePool_.buffer, st.buffer,
                            static_cast<std::uint32_t>(regions.size()),
                            regions.data());
            VkMemoryBarrier hb{};
            hb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            hb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            hb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(oneShotCmd_, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0,
                                 nullptr, 0, nullptr);
            ok = one_shot_submit();
        }
        if (ok) {
            const auto* src = static_cast<const std::uint8_t*>(st.mapped);
            std::size_t k = 0;
            for (std::uint32_t ci : cells) {
                if (tab[ci] >= poolCount) continue;
                std::memcpy(sub->page(ci), src + k * kPageBytes, kPageBytes);
                ++k;
            }
        }
        destroy_tallied_buffer(*dev_, st, "voxel-mirror pull");
    }
    if (!ok) return false;
    for (std::uint32_t ci : cells) remote_end(world, ci);
    std::fprintf(stderr, "[mirror] pull: %zu страниц у автомата забраны за %.2f ms\n",
                 cells.size(),
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count());
    return true;
}

bool VoxelMirror::verify(const World& world) {
    if (!ready_) return false;
    if (remoteCount_ != 0) {
        std::fprintf(stderr,
                     "[mirror] verify: %u страниц у автомата — сверка только "
                     "после pull_remote\n",
                     remoteCount_);
        return false;
    }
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
    std::uint32_t m5 = 0, m6 = 0, m8 = 0;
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
    build_shield_from_masks(world.masks(), shieldScratch_, shieldMergeScratch_,
                            nullptr);
    ok = readback_compare(shield_, shieldScratch_.data(), kShieldTotalBytes,
                          "shield", &m8) && ok;
    std::fprintf(stderr,
                 "[mirror] verify %s: %u+%u dirty queued | masks %u types %u "
                 "pageIdx %u pool %u class %u occ %u stainIdx %u stainPool %u "
                 "shield %u mismatching bytes\n",
                 ok ? "OK" : "FAIL", dirty_backlog(), idx_dirty_backlog(), m0,
                 m1, m2, m3, m4, m7, m5, m6, m8);
    return ok;
}

} // namespace giga::gpu
