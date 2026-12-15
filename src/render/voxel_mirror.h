#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "render/vk_buffer.h"
#include "render/vk_common.h"
#include "world/mask.h"
#include "world/stain.h"
#include "world/types.h"

namespace giga {
class World;
template <typename T>
class SubField;
}

namespace giga::gpu {

struct VulkanDevice;

class VoxelMirror {
public:
    static constexpr std::uint32_t kNoPage = 0xFFFFFFFFu;
    // Потолок, не размер: страниц не больше, чем клеток; резидентная ёмкость — по спросу (fit_pool_)
    static constexpr std::uint32_t kPageCap =
        static_cast<std::uint32_t>(kMacroCells);

    static constexpr std::size_t kMaskBytesPerCell = 64;                    // 8x uint64
    static constexpr std::size_t kPageBytes = kSubVoxels * sizeof(std::uint16_t);
    static constexpr std::size_t kMasksBytes = kMacroCells * kMaskBytesPerCell;
    static constexpr std::size_t kTypesBytes = kMacroCells * sizeof(std::uint16_t);
    static constexpr std::size_t kPageIdxBytes = kMacroCells * sizeof(std::uint32_t);
    // Класс-байт общий с шейдерами: биты 0..1 — пусто/полна/частична/+среда, бит 2 — пропускает свет
    static constexpr std::uint8_t kClassBaseMask = 0x03u;
    static constexpr std::uint8_t kClassLightPass = 1u << 2;
    static constexpr std::size_t kClassBytes = kMacroCells;

    // Брик 8³ = 512 клеток = 16 u32 = 64 Б — одна кеш-линия; сводка бриков — хвостом того же SSBO
    static constexpr std::size_t kBrickDim = 8u;
    static constexpr std::size_t kBrickCells =
        kBrickDim * kBrickDim * kBrickDim;
    static constexpr std::size_t kBrickWords = kBrickCells / 32u;
    static constexpr std::size_t kBrickGridDim = kMacroDim / kBrickDim;
    static constexpr std::size_t kBrickCount =
        kBrickGridDim * kBrickGridDim * kBrickGridDim;
    static constexpr std::size_t kOccBitsBytes = kMacroCells / 8u;
    static constexpr std::size_t kBrickSummaryWords = kBrickCount / 32u;
    static constexpr std::size_t kBrickSummaryBytes =
        kBrickSummaryWords * sizeof(std::uint32_t);
    static constexpr std::size_t kOccTotalBytes =
        kOccBitsBytes + kBrickSummaryBytes;
    static constexpr std::size_t kOccSummaryWordOffset =
        kOccBitsBytes / sizeof(std::uint32_t);
    static_assert(kMacroDim % kBrickDim == 0,
                  "kMacroDim must be divisible by 8^3 brick dimension");
    static_assert(kBrickCount % 32u == 0,
                  "brick count must pack cleanly into 32-bit summary words");

    static constexpr std::uint16_t kShieldNone = 0xFFFFu;
    static constexpr std::uint16_t kShieldFull = 0xFFFEu;
    static constexpr std::uint32_t kShieldSlotCap = 16384u;
    static constexpr std::size_t kShieldBitsWords = kMacroCells / 32u;
    static constexpr std::size_t kShieldIdxOff = kShieldBitsWords;
    static constexpr std::size_t kShieldIdxWords = kMacroCells / 2u;
    static constexpr std::size_t kShieldPoolOff = kShieldIdxOff + kShieldIdxWords;
    static constexpr std::size_t kShieldPoolWords =
        static_cast<std::size_t>(kShieldSlotCap) *
        (kMaskBytesPerCell / sizeof(std::uint32_t));
    static constexpr std::size_t kShieldTotalWords =
        kShieldPoolOff + kShieldPoolWords;
    static constexpr std::size_t kShieldTotalBytes =
        kShieldTotalWords * sizeof(std::uint32_t);
    static_assert(kShieldSlotCap < kShieldFull,
                  "shield slot ids must stay below full/none sentinels");
    static_assert((kMacroCells % 32u) == 0u,
                  "kMacroCells must pack cleanly into 32-bit shield cell bitset");

    static constexpr std::uint32_t kMaxFillPerFlush = 131072u;
    static constexpr std::uint32_t kMaxOccPatchPerFlush = 131072u;
    static constexpr std::uint32_t kMaxAtomPatchPerFlush = 131072u;
    static constexpr std::uint32_t kStainPageCap =
        static_cast<std::uint32_t>(kStainPageBudget);
    static constexpr std::size_t kStainPageBytes = kSubVoxels * 4;
    static constexpr std::size_t kStainIdxBytes = kMacroCells * sizeof(std::uint32_t);
    static constexpr std::size_t kStainPoolBytes = kStainPageCap * kStainPageBytes;
    // 128 MiB: Vulkan 1.0 guaranteed minimum maxStorageBufferRange
    static constexpr std::uint64_t kVulkanMinStorageRange = 128ull * 1024ull * 1024ull;
    // UINT32_MAX: maxStorageBufferRange ceiling on 32-bit-range NVIDIA/AMD/Intel drivers
    static constexpr std::uint64_t kVulkanMaxStorageRange32 = 0xFFFFFFFFull;
    static_assert(kMasksBytes <= kVulkanMinStorageRange,
                  "masks SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kTypesBytes <= kVulkanMinStorageRange,
                  "types SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kPageIdxBytes <= kVulkanMinStorageRange,
                  "pageIdx SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kClassBytes <= kVulkanMinStorageRange,
                  "class SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kOccTotalBytes <= kVulkanMinStorageRange,
                  "occ SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kStainIdxBytes <= kVulkanMinStorageRange,
                  "stainIdx SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kStainPoolBytes <= kVulkanMinStorageRange,
                  "stainPool SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(kShieldTotalBytes <= kVulkanMinStorageRange,
                  "shield SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
    static_assert(static_cast<std::uint64_t>(kPageCap) * kPageBytes <=
                      kVulkanMaxStorageRange32,
                  "max page pool must stay below UINT32_MAX maxStorageBufferRange");
    // ~11k грязных клеток со страницей за кадр: 1 КиБ + маска 64 Б + 14 Б служебных
    static constexpr std::size_t kStagingBytes = 12u * 1024u * 1024u;

    bool init(VulkanDevice& dev);
    void destroy();
    bool ready() const { return ready_; }

    bool upload_all(World& world);
    bool upload_shields(const World& world);

    bool upload_entry_begin(World& world);
    bool upload_entry_step(const World& world);
    bool entry_upload_pending() const { return entryPending_; }

    bool holds(const World& world) const {
        return held_ == &world && !entryPending_;
    }

    void mark_dirty(const std::uint32_t* cells, std::size_t n);

    void mark_page_idx_dirty(const std::uint32_t* cells, std::size_t n);

    void flush(VkCommandBuffer cmd, std::uint32_t frameIndex, const World& world);

    bool verify(const World& world);

    void remote_begin(World& world, std::uint32_t ci);
    void remote_begin(SubField<CellType>& sub, std::uint32_t ci);
    void remote_end(World& world, std::uint32_t ci);
    void remote_end(SubField<CellType>& sub, std::uint32_t ci);
    std::uint32_t remote_count() const { return remoteCount_; }
    bool pull_remote(World& world);
    const std::vector<std::uint32_t>& last_atom_patches() const {
        return lastAtomPatches_;
    }
    VkCommandBuffer sync_begin() {
        return one_shot_begin() ? oneShotCmd_ : VK_NULL_HANDLE;
    }
    bool sync_submit() { return one_shot_submit(); }

    std::uint32_t last_flush_cells() const { return lastFlushCells_; }

    std::uint32_t flush_gen() const { return flushGen_; }
    bool write_pending(std::uint32_t ci) const {
        return ci < markGen_.size() && ci < uploadGen_.size() &&
               markGen_[ci] > uploadGen_[ci];
    }
    std::uint32_t upload_gen(std::uint32_t ci) const {
        return ci < uploadGen_.size() ? uploadGen_[ci] : 0u;
    }
    std::uint32_t last_flush_bytes() const { return lastFlushBytes_; }
    std::uint32_t dirty_backlog() const { return static_cast<std::uint32_t>(dirty_.size()); }
    std::uint32_t idx_dirty_backlog() const { return static_cast<std::uint32_t>(idxDirty_.size()); }
    std::uint32_t pages_in_pool() const { return poolPages_; }
    std::uint32_t pool_capacity() const { return poolCap_; }
    std::size_t pool_bytes() const {
        return static_cast<std::size_t>(poolCap_) * kPageBytes;
    }
    std::uint32_t pool_generation() const { return poolGen_; }
    bool page_overflowed() const { return pageOverflow_; }
    const std::vector<std::uint32_t>& last_fill_cells() const { return lastFillCells_; }
    const std::vector<std::uint32_t>& last_occ_patches() const { return lastOccPatches_; }

    VkBuffer masks_buffer() const { return masks_.buffer; }
    VkBuffer types_buffer() const { return types_.buffer; }
    VkBuffer page_index_buffer() const { return pageIdx_.buffer; }
    VkBuffer page_pool_buffer() const { return pagePool_.buffer; }
    VkBuffer class_buffer() const { return classes_.buffer; }
    VkBuffer occ_buffer() const { return occ_.buffer; }
    VkBuffer stain_index_buffer() const { return stainIdx_.buffer; }
    VkBuffer stain_pool_buffer() const { return stainPool_.buffer; }
    VkBuffer shield_buffer() const { return shield_.buffer; }

    VkDescriptorSetLayout shadow_set_layout() const { return shadowSetLayout_; }
    VkDescriptorSet shadow_set() const { return shadowSet_; }

private:
    bool upload_via_staging(VulkanBuffer& dst, const void* src,
                            std::size_t bytes, std::size_t dstOff = 0);
    bool readback_compare(VulkanBuffer& src, const void* expected,
                          std::size_t bytes, const char* label,
                          std::uint32_t* mismatches);
    bool one_shot_begin();
    bool one_shot_submit();
    bool fit_pool_(std::size_t want, bool keep);
    void write_shadow_pool_(bool alreadyIdle = false);
    std::uint32_t pool_ceiling_pages_() const;
    bool ensure_bulk_staging_(std::size_t wantBytes);
    void release_bulk_staging_();
    void clear_dirty_();

    VulkanDevice* dev_ = nullptr;
    bool ready_ = false;

    VulkanBuffer masks_;
    VulkanBuffer types_;
    VulkanBuffer pageIdx_;
    VulkanBuffer pagePool_;
    VulkanBuffer classes_;
    VulkanBuffer occ_;
    VulkanBuffer stainIdx_;
    VulkanBuffer stainPool_;
    VulkanBuffer shield_;
    VulkanBuffer staging_[kMaxFramesInFlight];
    // Пул ~1 ГиБ — за ≤ 16 сабмитов; кадровый staging_ не годится: его читает flush в полёте
    static constexpr std::size_t kBulkStagingBytes = 64u * 1024u * 1024u;
    static constexpr std::size_t kMinBulkStagingBytes = 4u * 1024u * 1024u;
    VulkanBuffer bulkStaging_;

    VkCommandPool oneShotPool_ = VK_NULL_HANDLE;
    VkCommandBuffer oneShotCmd_ = VK_NULL_HANDLE;
    VkFence oneShotFence_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout shadowSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool shadowPool_ = VK_NULL_HANDLE;
    VkDescriptorSet shadowSet_ = VK_NULL_HANDLE;

    std::vector<std::uint64_t> dirtyBits_;
    std::vector<std::uint32_t> dirty_;
    std::vector<std::uint64_t> idxDirtyBits_;
    std::vector<std::uint32_t> idxDirty_;
    std::vector<std::uint32_t> lastFillCells_;
    std::vector<std::uint32_t> lastOccPatches_;
    std::vector<std::uint32_t> lastAtomPatches_;

    // Куски, а не один вектор: рост одного вектора копирует весь слаб — рывок кадра
    static constexpr std::uint32_t kBaseChunkPages = 4096u;
    std::vector<std::unique_ptr<std::uint16_t[]>> baseChunks_;
    std::uint32_t baseTop_ = 0;
    std::uint16_t* base_page_(std::uint32_t b) {
        return baseChunks_[b / kBaseChunkPages].get() +
               static_cast<std::size_t>(b % kBaseChunkPages) * kSubVoxels;
    }
    std::vector<std::uint32_t> baseOf_;
    std::vector<std::uint32_t> baseFree_;
    std::uint32_t remoteCount_ = 0;
    void base_release_(std::uint32_t ci);

    std::vector<VkBufferCopy> maskCopies_;
    std::vector<VkBufferCopy> typeCopies_;
    std::vector<VkBufferCopy> idxCopies_;
    std::vector<VkBufferCopy> poolCopies_;
    std::vector<VkBufferCopy> classCopies_;
    std::vector<VkBufferCopy> stainIdxCopies_;
    std::vector<VkBufferCopy> stainPoolCopies_;
    bool upload_wholesale_(World& world, bool darkIdx);
    std::vector<std::uint32_t> idxScratch_;
    std::vector<std::uint8_t> classScratch_;
    std::vector<std::uint32_t> occScratch_;
    std::vector<std::uint32_t> shieldScratch_;
    std::vector<MaskCell> shieldMergeScratch_;
    std::vector<std::uint8_t> stainRepack_;
    bool shieldOverflowLogged_ = false;

    std::uint32_t lastFlushCells_ = 0;
    // >=1 чтобы первый флеш отличался от 0 в uploadGen_
    std::uint32_t flushGen_ = 1u;
    std::vector<std::uint32_t> markGen_;
    std::vector<std::uint32_t> uploadGen_;
    std::uint32_t lastFlushBytes_ = 0;
    std::uint32_t poolPages_ = 0;
    std::uint32_t poolCap_ = 0;
    std::uint32_t poolGen_ = 0;
    std::uint32_t poolOverflowLogs_ = 0;
    std::uint32_t overflowEvents_ = 0;
    bool pageOverflow_ = false;

    bool entryPending_ = false;
    const World* held_ = nullptr;
    std::size_t entryPoolOff_ = 0;
    std::uint32_t entryFrames_ = 0;
    double entryStepMs_ = 0.0;
};

} // namespace giga::gpu
