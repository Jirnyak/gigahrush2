#include "render/gpu_medium_pass.h"

#include <bit>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"
#include "render/voxel_mirror.h"
#include "world/destruct.h"
#include "world/floor_awaken.h"
#include "world/macro_grid.h"
#include "world/medium.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga::gpu {

namespace {

bool check_ssbo_range(const VulkanDevice& dev, VkDeviceSize bytes,
                      const char* label) {
    const VkDeviceSize limit =
        static_cast<VkDeviceSize>(dev.props.limits.maxStorageBufferRange);
    if (bytes > limit) {
        std::fprintf(stderr,
                     "[medium] ERROR: SSBO '%s' (%" PRIu64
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

std::string path_join(const char* dir, const char* file) {
    std::string s = dir ? dir : "";
    if (!s.empty() && s.back() != '/' && s.back() != '\\') s += '/';
    s += file;
    return s;
}

bool read_spv(const char* path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0 || (n % 4) != 0) { std::fclose(f); return false; }
    out.resize(static_cast<std::size_t>(n));
    std::size_t rd = std::fread(out.data(), 1, static_cast<std::size_t>(n), f);
    std::fclose(f);
    return rd == static_cast<std::size_t>(n);
}

// Слоты обратного шва: страница 1 КиБ + маска 64 Б, зеркало шейдера.
constexpr VkDeviceSize kPageBytesBack = kSubVoxels * sizeof(std::uint16_t);
constexpr VkDeviceSize kMaskBytesBack = 64;
// Зеркало литерала kRbHeader = 16u в shaders/medium_sim.comp — менять оба
constexpr std::uint32_t kListHeader = 16;
constexpr std::uint32_t kListDirOff = kListHeader + GpuMediumPass::kRbSlotCap;
constexpr std::uint32_t kListDigOff = kListDirOff + GpuMediumPass::kRbSumCap;
constexpr std::uint32_t kListHarmOff = kListDigOff + GpuMediumPass::kRbSumCap;
constexpr std::uint32_t kListPageAtOff = kListHarmOff + GpuMediumPass::kRbSumCap;
constexpr std::uint32_t kListStride = kListPageAtOff + GpuMediumPass::kRbSumCap;
// Слоты заголовка, которые читаются по имени (run_pack_header).
constexpr std::uint32_t kHdrPackGen = 8;  // подпись пака
constexpr std::uint32_t kHdrSeamOwe = 12; // меченых, не влезших в этот пак
constexpr std::uint32_t kHdrFrozen = 13;  // стоявших подтиков всего
constexpr std::uint32_t kHdrPagesCarried = 14;
constexpr std::uint32_t kNoPageAt = 0xFFFFFFFFu;
constexpr std::uint32_t kPageAtDeferred = 0xFFFFFFFEu;
constexpr std::uint32_t kPageAtNone = 0xFFFFFFFDu;
constexpr std::uint32_t kDigQuantaMask = 0x3FFu; // 10 бит: 0..512
constexpr std::uint32_t kDigGasShift = 10;
constexpr std::uint32_t kDigMobile = 1u << 20;  // kMatDigestFlags бит 0
constexpr std::uint32_t kDigEmits = 1u << 22;   // бит 2 — излучает свет

// Режимы шейдера ([shaders/medium_sim.comp] pc.params.y).
constexpr std::uint32_t kModePrepare = 0;
constexpr std::uint32_t kModeMove = 1;
constexpr std::uint32_t kModeSettle = 2;
constexpr std::uint32_t kModeInject = 3;
constexpr std::uint32_t kModePack = 4;
constexpr std::uint32_t kModePackHeader = 5;
constexpr std::uint32_t kModeGate = 6;     // словный гейт битсета
constexpr std::uint32_t kModeFinalize = 7; // счёт гейта -> 2D indirect
constexpr std::uint32_t kModeFill = 8;     // Ход I: 4 Б фронтир заполняет uPagePool
constexpr std::uint32_t kModeOccPatch = 9; // Ход D: атомарный патч uOcc от CPU dirty
constexpr std::uint32_t kModeOccSummary = 10; // Ход D: точная OR-сводка 16³ бриков
constexpr std::uint32_t kModePackScan = 11;
constexpr std::uint32_t kModePackArgs = 12;
constexpr std::uint32_t kModePackCopy = 13;
constexpr std::uint32_t kModeAtomPatch = 14;

static_assert(GpuMediumPass::kFillCap == VoxelMirror::kMaxFillPerFlush,
              "kFillCap must match VoxelMirror::kMaxFillPerFlush");
static_assert(GpuMediumPass::kOccPatchCap == VoxelMirror::kMaxOccPatchPerFlush,
              "kOccPatchCap must match VoxelMirror::kMaxOccPatchPerFlush");
static_assert(GpuMediumPass::kAtomPatchCap == VoxelMirror::kMaxAtomPatchPerFlush);
static_assert(GpuMediumPass::kPageReclaimCap == GpuMediumPass::kRbSlotCap / 2u,
              "kPageReclaimCap must match medium_sim.comp");
static_assert(GpuMediumPass::kPageDecaySubsteps == 8u,
              "kPageDecaySubsteps must match kMatureSubsteps in medium_sim.comp");
static_assert(static_cast<std::uint64_t>(GpuMediumPass::kRbRegions) *
                      GpuMediumPass::kRbSlotCap * kPageBytesBack <=
                  VoxelMirror::kVulkanMinStorageRange,
              "medium page readback SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");
static_assert(static_cast<std::uint64_t>(GpuMediumPass::kRbRegions) *
                      kListStride * sizeof(std::uint32_t) <=
                  VoxelMirror::kVulkanMinStorageRange,
              "medium list readback SSBO exceeds Vulkan 1.0 minimum maxStorageBufferRange");

static_assert(kFrontierRadius ==
                  static_cast<int>(GpuMediumPass::kRbRegions) + 2 + 1,
              "радиус фронтира выведен из круга доставки страницы: "
              "(kRbRegions + 2) кадров * 8 подтиков / 8 субвокселей + 1 запаса");

} // namespace

void GpuMediumPass::open_frontier(World& world, VoxelMirror& mirror,
                                  const std::uint32_t* cells, std::size_t n) {
    if (cells == nullptr || n == 0) return;
    std::size_t firstNew = n;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t lc = cells[i];
        if (lc < kMacroCells &&
            ((frontierDone_[lc >> 6] >> (lc & 63u)) & 1ull) == 0ull) {
            firstNew = i;
            break;
        }
    }
    if (firstNew == n) return;
    const auto tFrontier = std::chrono::steady_clock::now();
    frontierDirty_.clear();
    for (std::size_t i = firstNew; i < n; ++i) {
        const std::uint32_t lc = cells[i];
        if (lc >= kMacroCells) continue;
        if ((frontierDone_[lc >> 6] >> (lc & 63u)) & 1ull) continue;
        frontierDone_[lc >> 6] |= 1ull << (lc & 63u);
        open_frontier_cube(world, lc, &frontierDirty_);
        frontierProbes_ += static_cast<std::uint64_t>(2 * kFrontierRadius + 1) *
                           (2 * kFrontierRadius + 1) * (2 * kFrontierRadius + 1);
    }
    if (!frontierDirty_.empty())
        mirror.mark_page_idx_dirty(frontierDirty_.data(), frontierDirty_.size());
    frontierPages_ += frontierDirty_.size();
    frontierMs_ += std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - tFrontier)
                       .count();
}

void GpuMediumPass::drain_page_requests(World& world, VoxelMirror& mirror) {
    if (!pageReqBack_.mapped) return;
    auto* req = static_cast<std::uint32_t*>(pageReqBack_.mapped);
    const std::uint32_t asked = req[0];
    if (asked == 0u) return; // НОРМА: канал молчит
    // Голову гасит CPU: кадр без новой копии оставил бы её прежней, и список обслужился бы дважды
    req[0] = 0u;
    const std::uint32_t taken = std::min(asked, kPageReqCap);
    pageReqAsked_ += asked;
    pageReqTaken_ += taken;
    ++pageReqFrames_;
    SubField<CellType>* f = world.subfields().find<CellType>(kSubMaterialName);
    pageReqCells_.clear();
    for (std::uint32_t i = 0; i < taken; ++i) {
        const std::uint32_t ci = req[1 + i];
        if (ci >= kMacroCells) continue;
        // GPU отстаёт от CPU на кольцо шва: страницу могли уже выделить
        // (фронтир, ленивый путь, писатель) — тогда работы нет совсем.
        if (f && f->paged(ci)) continue;
        frontierDone_[ci >> 6] &= ~(1ull << (ci & 63u));
        pageReqCells_.push_back(ci);
    }
    const std::uint64_t pagesBefore = frontierPages_;
    if (!pageReqCells_.empty()) {
        const std::uint32_t chunks = std::max<std::uint32_t>(
            1u, (listTotal_ + kRbSlotCap - 1u) / kRbSlotCap);
        const auto ttl = static_cast<std::uint8_t>(std::min<std::uint32_t>(
            255u, std::max<std::uint32_t>(kRbRegions + 2u, chunks + 2u)));
        std::uint64_t stamped[kHoldGridCells / 64]{};
        for (std::uint32_t ci : pageReqCells_)
            stamp_hold_block_27(holdGrid_.data(), stamped, ci, ttl);
        open_frontier(world, mirror, pageReqCells_.data(),
                      pageReqCells_.size());
    }
    pageReqPages_ += frontierPages_ - pagesBefore;
    if ((pageReqFrames_ % 64u) == 1u)
        std::fprintf(stderr,
                     "[medium] канал страниц: запрошено %" PRIu64
                     ", взято %" PRIu64 " (кап %u), раскрыто %" PRIu64
                     " страниц за %u кадров%s\n",
                     pageReqAsked_, pageReqTaken_, kPageReqCap, pageReqPages_,
                     pageReqFrames_,
                     asked > kPageReqCap ? "  [СПИСОК ПОЛОН — ЛАТЕНТНОСТЬ]"
                                         : "");
}

void GpuMediumPass::drain_page_reclaims(World& world, VoxelMirror& mirror) {
    if (pageReclaimBack_.mapped) {
        auto* rec = static_cast<std::uint32_t*>(pageReclaimBack_.mapped);
        const std::uint32_t asked = rec[0];
        if (asked != 0u) {
            rec[0] = 0u;
            const std::uint32_t taken = std::min(asked, kPageReclaimCap);
            pageReclaimAsked_ += asked;
            for (std::uint32_t i = 0; i < taken; ++i) {
                const std::uint32_t ci = rec[1u + i];
                if (ci >= kMacroCells) continue;
                std::uint64_t& w = reclaimBits_[ci >> 6];
                const std::uint64_t bit = 1ull << (ci & 63u);
                if ((w & bit) != 0ull) continue;
                w |= bit;
                reclaimPending_.push_back(ci);
            }
        }
    }
    if (reclaimPending_.empty()) return;
    SubField<CellType>* f = world.subfields().find<CellType>(kSubMaterialName);
    if (!f) {
        for (std::uint32_t ci : reclaimPending_)
            reclaimBits_[ci >> 6] &= ~(1ull << (ci & 63u));
        reclaimPending_.clear();
        return;
    }
    reclaimDirty_.clear();
    std::size_t write = 0;
    for (std::size_t r = 0; r < reclaimPending_.size(); ++r) {
        const std::uint32_t ci = reclaimPending_[r];
        const std::uint64_t bit = 1ull << (ci & 63u);
        if ((reclaimBits_[ci >> 6] & bit) == 0ull) continue;
        if (!f->paged(ci)) {
            reclaimBits_[ci >> 6] &= ~bit;
            continue;
        }
        if (holdGrid_[hold_block_of_cell(ci)] != 0u ||
            mirror.write_pending(ci) || f->remote(ci)) {
            reclaimPending_[write++] = ci;
            continue;
        }
        reclaimBits_[ci >> 6] &= ~bit;
        frontierDone_[ci >> 6] &= ~bit;
        if (settle_sub_page(world, ci)) {
            reclaimDirty_.push_back(ci);
            ++pageReclaimCollapsed_;
            ++collapseMatTotal_;
        }
    }
    reclaimPending_.resize(write);
    if (!reclaimDirty_.empty())
        mirror.mark_dirty(reclaimDirty_.data(), reclaimDirty_.size());
}

bool GpuMediumPass::init(VulkanDevice* dev, const char* shaderDir,
                         const VoxelMirror& mirror) {
    if (dev_ != nullptr) destroy();
    if (!dev || dev->device == VK_NULL_HANDLE) return false;
    dev_ = dev;
    mirror_ = &mirror;
    poolGen_ = mirror.pool_generation();
    mirrorMasks_ = mirror.masks_buffer();
    if (const char* e = std::getenv("GIGA_MEDIUM_BUDGET"))
        budget_ = static_cast<std::uint32_t>(std::atol(e));
    probeDiag_ = std::getenv("GIGA_POUR") != nullptr;
    mediumDbg_ = std::getenv("GIGA_MEDIUM_DBG") != nullptr;
    if (const char* dbgEnv = std::getenv("GIGA_SEAM_DBG"))
        seamDbgCell_ = static_cast<std::uint32_t>(std::atoi(dbgEnv));
    else
        seamDbgCell_ = 0xFFFFFFFFu;
    if (!create_buffers() || !create_descriptors(mirror) ||
        !create_pipeline(shaderDir)) {
        destroy();
        return false;
    }
    appendPending_.reserve(kAppendCap);
    reclaimPending_.reserve(kPageReclaimCap);
    reclaimDirty_.reserve(kPageReclaimCap);
    frontierDirty_.reserve(8192);
    lazyDirty_.reserve(1024);
    pageReqCells_.reserve(kPageReqCap);
    applyLiveCis_.reserve(kRbSlotCap);
    collapseDirty_.reserve(kCollapseCellsPerSubstep);
    snapCis_.reserve(kRbSlotCap);
    snapDigest_.reserve(kRbSlotCap);
    snapHarm_.reserve(kRbSlotCap);
    snapPageAt_.reserve(kRbSlotCap);
    snapFlush_.reserve(kRbSlotCap);
    return true;
}

void GpuMediumPass::destroy() noexcept {
    if (!dev_) return;
    VkDevice d = dev_->device;
    if (d != VK_NULL_HANDLE) {
        if (pipeline_) vkDestroyPipeline(d, pipeline_, nullptr);
        if (pipeLayout_) vkDestroyPipelineLayout(d, pipeLayout_, nullptr);
        if (pool_) vkDestroyDescriptorPool(d, pool_, nullptr);
        if (setLayout_) vkDestroyDescriptorSetLayout(d, setLayout_, nullptr);
        destroy_tallied_buffer(*dev_, listA_, "medium-exec-list");
        destroy_tallied_buffer(*dev_, counters_, "medium-counters");
        destroy_tallied_buffer(*dev_, shadowBits_, "medium-shadow-bits");
        destroy_tallied_buffer(*dev_, cellAct_, "medium-cell-act");
        for (auto& b : appendBuf_) destroy_tallied_buffer(*dev_, b, "medium-append");
        for (auto& b : fillBuf_) destroy_tallied_buffer(*dev_, b, "medium-fill");
        for (auto& b : occPatchBuf_) destroy_tallied_buffer(*dev_, b, "medium-occ-patch");
        for (auto& b : atomPatchBuf_) destroy_tallied_buffer(*dev_, b, "medium-atom-patch");
        destroy_tallied_buffer(*dev_, pageDev_, "medium-page-dev");
        destroy_tallied_buffer(*dev_, maskDev_, "medium-mask-dev");
        destroy_tallied_buffer(*dev_, listDev_, "medium-list-dev");
        destroy_tallied_buffer(*dev_, pageBack_, "medium-page-back");
        destroy_tallied_buffer(*dev_, maskBack_, "medium-mask-back");
        destroy_tallied_buffer(*dev_, listBack_, "medium-list-back");
        destroy_tallied_buffer(*dev_, pageReqDev_, "medium-pagereq-dev");
        destroy_tallied_buffer(*dev_, pageReqBack_, "medium-pagereq-back");
        destroy_tallied_buffer(*dev_, pageReclaimDev_, "medium-pagereclaim-dev");
        destroy_tallied_buffer(*dev_, pageReclaimBack_, "medium-pagereclaim-back");
    }
    pipeline_ = VK_NULL_HANDLE;
    pipeLayout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    for (auto& s : sets_) s = VK_NULL_HANDLE;
    mirrorMasks_ = VK_NULL_HANDLE;
    poolGen_ = 0;
    mirror_ = nullptr;
    dev_ = nullptr;
}

bool GpuMediumPass::create_buffers() noexcept {
    const VkBufferUsageFlags st = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    const VkDeviceSize listABytes = kMacroCells * sizeof(std::uint32_t);
    const VkDeviceSize counterBytes = kCounterWords * sizeof(std::uint32_t);
    const VkDeviceSize shadowBytes = kMacroCells / 8;
    const VkDeviceSize cellActBytes = kMacroCells * sizeof(std::uint32_t);
    const VkDeviceSize appendBytes =
        static_cast<VkDeviceSize>(1u + kAppendCap) * sizeof(std::uint32_t);
    const VkDeviceSize fillBytes =
        static_cast<VkDeviceSize>(1u + kFillCap) * sizeof(std::uint32_t);
    const VkDeviceSize occPatchBytes =
        static_cast<VkDeviceSize>(1u + kOccPatchCap) * sizeof(std::uint32_t);
    const VkDeviceSize atomPatchBytes =
        static_cast<VkDeviceSize>(1u + 2u * kAtomPatchCap) * sizeof(std::uint32_t);
    const VkDeviceSize pageBytes =
        static_cast<VkDeviceSize>(kRbRegions) * kRbSlotCap * kPageBytesBack;
    const VkDeviceSize maskBytes =
        static_cast<VkDeviceSize>(kRbRegions) * kRbSlotCap * kMaskBytesBack;
    const VkDeviceSize listBytes = static_cast<VkDeviceSize>(kRbRegions) *
                                   kListStride * sizeof(std::uint32_t);
    const VkDeviceSize reqSlotBytes =
        static_cast<VkDeviceSize>(kPageReqCap) * sizeof(std::uint32_t);
    const VkDeviceSize reclaimSlotBytes =
        static_cast<VkDeviceSize>(kPageReclaimCap) * sizeof(std::uint32_t);

    if (!check_ssbo_range(*dev_, listABytes, "medium-exec-list") ||
        !check_ssbo_range(*dev_, counterBytes, "medium-counters") ||
        !check_ssbo_range(*dev_, shadowBytes, "medium-shadow-bits") ||
        !check_ssbo_range(*dev_, cellActBytes, "medium-cell-act") ||
        !check_ssbo_range(*dev_, appendBytes, "medium-append") ||
        !check_ssbo_range(*dev_, fillBytes, "medium-fill") ||
        !check_ssbo_range(*dev_, occPatchBytes, "medium-occ-patch") ||
        !check_ssbo_range(*dev_, atomPatchBytes, "medium-atom-patch") ||
        !check_ssbo_range(*dev_, pageBytes, "medium-page-dev") ||
        !check_ssbo_range(*dev_, maskBytes, "medium-mask-dev") ||
        !check_ssbo_range(*dev_, listBytes, "medium-list-dev") ||
        !check_ssbo_range(*dev_, reqSlotBytes, "medium-pagereq-dev") ||
        !check_ssbo_range(*dev_, reclaimSlotBytes, "medium-pagereclaim-dev"))
        return false;

    // TRANSFER_SRC — лишь для readback exec_list_buffer() в tests/medium_test.cpp; боевой путь не копирует
    if (!listA_.create_device_local_empty(
            *dev_, listABytes,
            st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "medium-exec-list"))
        return false;
    if (!counters_.create_device_local_empty(
            *dev_, counterBytes,
            st | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-counters"))
        return false;
    if (!shadowBits_.create_device_local_empty(
            *dev_, shadowBytes,
            st | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-shadow-bits"))
        return false;
    if (!cellAct_.create_device_local_empty(
            *dev_, cellActBytes,
            st | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "medium-cell-act"))
        return false;
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        if (!appendBuf_[i].create_host_visible(*dev_, appendBytes, st,
                                               "medium-append"))
            return false;
        if (!fillBuf_[i].create_host_visible(*dev_, fillBytes, st,
                                             "medium-fill"))
            return false;
        if (!occPatchBuf_[i].create_host_visible(*dev_, occPatchBytes, st,
                                                 "medium-occ-patch"))
            return false;
        if (!atomPatchBuf_[i].create_host_visible(*dev_, atomPatchBytes, st,
                                                  "medium-atom-patch"))
            return false;
    }
    if (!pageDev_.create_device_local_empty(
            *dev_, pageBytes, st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-page-dev"))
        return false;
    if (!maskDev_.create_device_local_empty(
            *dev_, maskBytes, st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-mask-dev"))
        return false;
    if (!pageBack_.create_host_readback(*dev_, pageBytes,
                                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        "medium-page-back"))
        return false;
    if (!maskBack_.create_host_readback(*dev_, maskBytes,
                                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        "medium-mask-back"))
        return false;
    if (!listDev_.create_device_local_empty(
            *dev_, listBytes, st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-list-dev"))
        return false;
    if (!listBack_.create_host_readback(*dev_, listBytes,
                                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        "medium-list-back"))
        return false;
    if (!pageReqDev_.create_device_local_empty(
            *dev_, reqSlotBytes, st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-pagereq-dev"))
        return false;
    if (!pageReqBack_.create_host_readback(
            *dev_, reqSlotBytes + sizeof(std::uint32_t),
            VK_BUFFER_USAGE_TRANSFER_DST_BIT, "medium-pagereq-back"))
        return false;
    if (pageReqBack_.mapped)
        std::memset(pageReqBack_.mapped, 0,
                    static_cast<std::size_t>(reqSlotBytes) +
                        sizeof(std::uint32_t));
    if (!pageReclaimDev_.create_device_local_empty(
            *dev_, reclaimSlotBytes, st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-pagereclaim-dev"))
        return false;
    if (!pageReclaimBack_.create_host_readback(
            *dev_, reclaimSlotBytes + sizeof(std::uint32_t),
            VK_BUFFER_USAGE_TRANSFER_DST_BIT, "medium-pagereclaim-back"))
        return false;
    if (pageReclaimBack_.mapped)
        std::memset(pageReclaimBack_.mapped, 0,
                    static_cast<std::size_t>(reclaimSlotBytes) +
                        sizeof(std::uint32_t));
    return true;
}

bool GpuMediumPass::create_descriptors(const VoxelMirror& mirror) noexcept {
    VkDevice d = dev_->device;
    constexpr std::uint32_t kBindings = 20;

    VkDescriptorSetLayoutBinding bindings[kBindings]{};
    for (std::uint32_t b = 0; b < kBindings; ++b) {
        bindings[b].binding = b;
        bindings[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[b].descriptorCount = 1;
        bindings[b].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = kBindings;
    dslci.pBindings = bindings;
    VK_TRY(vkCreateDescriptorSetLayout(d, &dslci, nullptr, &setLayout_));

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                  kBindings * kMaxFramesInFlight};
    VkDescriptorPoolCreateInfo poolci{};
    poolci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolci.maxSets = kMaxFramesInFlight;
    poolci.poolSizeCount = 1;
    poolci.pPoolSizes = &poolSize;
    VK_TRY(vkCreateDescriptorPool(d, &poolci, nullptr, &pool_));

    // Один сет на слот кадра — отличается только append-буфером.
    VkDescriptorSetLayout layouts[kMaxFramesInFlight];
    for (int i = 0; i < kMaxFramesInFlight; ++i) layouts[i] = setLayout_;
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = pool_;
    ai.descriptorSetCount = kMaxFramesInFlight;
    ai.pSetLayouts = layouts;
    VK_TRY(vkAllocateDescriptorSets(d, &ai, sets_));

    if (!check_ssbo_range(*dev_, mirror.pool_bytes(), "voxel-mirror page-pool"))
        return false;
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        VkDescriptorBufferInfo bufs[kBindings]{};
        bufs[0] = {mirror.masks_buffer(), 0, VK_WHOLE_SIZE};
        bufs[1] = {mirror.types_buffer(), 0, VK_WHOLE_SIZE};
        bufs[2] = {mirror.page_index_buffer(), 0, VK_WHOLE_SIZE};
        bufs[3] = {mirror.page_pool_buffer(), 0, mirror.pool_bytes()};
        bufs[4] = {mirror.class_buffer(), 0, VK_WHOLE_SIZE};
        bufs[5] = {listA_.buffer, 0, VK_WHOLE_SIZE};
        bufs[6] = {cellAct_.buffer, 0, VK_WHOLE_SIZE};
        bufs[7] = {counters_.buffer, 0, VK_WHOLE_SIZE};
        bufs[8] = {appendBuf_[f].buffer, 0, VK_WHOLE_SIZE};
        bufs[9] = {pageDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[10] = {maskDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[11] = {listDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[12] = {shadowBits_.buffer, 0, VK_WHOLE_SIZE};
        bufs[13] = {pageReqDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[14] = {fillBuf_[f].buffer, 0, VK_WHOLE_SIZE};
        bufs[15] = {mirror.occ_buffer(), 0, VK_WHOLE_SIZE};
        bufs[16] = {occPatchBuf_[f].buffer, 0, VK_WHOLE_SIZE};
        bufs[17] = {atomPatchBuf_[f].buffer, 0, VK_WHOLE_SIZE};
        bufs[18] = {mirror.shield_buffer(), 0, VK_WHOLE_SIZE};
        bufs[19] = {pageReclaimDev_.buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet writes[kBindings]{};
        for (std::uint32_t b = 0; b < kBindings; ++b) {
            writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[b].dstSet = sets_[f];
            writes[b].dstBinding = b;
            writes[b].descriptorCount = 1;
            writes[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[b].pBufferInfo = &bufs[b];
        }
        vkUpdateDescriptorSets(d, kBindings, writes, 0, nullptr);
    }
    return true;
}

bool GpuMediumPass::create_pipeline(const char* shaderDir) noexcept {
    VkDevice d = dev_->device;
    const std::string spvPath = path_join(shaderDir, "medium_sim.comp.spv");
    std::vector<char> code;
    if (!read_spv(spvPath.c_str(), code)) {
        std::fprintf(stderr, "[medium] failed to load %s\n", spvPath.c_str());
        return false;
    }
    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = code.size();
    smci.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    VkShaderModule mod = VK_NULL_HANDLE;
    VK_TRY(vkCreateShaderModule(d, &smci, nullptr, &mod));

    VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                sizeof(MediumPush)};
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &setLayout_;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcRange;
    if (vkCreatePipelineLayout(d, &plci, nullptr, &pipeLayout_) != VK_SUCCESS) {
        vkDestroyShaderModule(d, mod, nullptr);
        return false;
    }
    VkComputePipelineCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = mod;
    cpci.stage.pName = "main";
    cpci.layout = pipeLayout_;
    VkResult res =
        vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &cpci, nullptr, &pipeline_);
    vkDestroyShaderModule(d, mod, nullptr);
    return res == VK_SUCCESS;
}

void GpuMediumPass::wake_cells(const std::uint32_t* cells, std::size_t n,
                               World& world, VoxelMirror&) {
    if (!ready() || cells == nullptr || n == 0) return;
    std::uint64_t stamped[kHoldGridCells / 64]{};
    const auto wakeHoldTtl =
        static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, kRbRegions + 2u));
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        // Не будим только полную СТАТИКУ (полный рыхлый подвижен — В2).
        if (cell_full_static(world, ci)) continue;
        stamp_hold_block_27(holdGrid_.data(), stamped, ci, wakeHoldTtl);
        std::uint64_t& w = wakeBits_[ci >> 6];
        const std::uint64_t bit = 1ull << (ci & 63u);
        frontierDone_[ci >> 6] &= ~bit;
        reclaimBits_[ci >> 6] &= ~bit;
        if (w & bit) continue;
        w |= bit;
        wakeQueue_.push_back(ci);
    }
}

void GpuMediumPass::drain_wakes(World& world, VoxelMirror& mirror) {
    if (!ready()) return;
    if (wakeHead_ < wakeQueue_.size()) {
        auto touch = [&](std::uint32_t ci) {
            if (ci >= kMacroCells) return;
            if (cell_full_static(world, ci)) return;
            if (appendPending_.size() < kAppendCap) appendPending_.push_back(ci);
        };
        const std::size_t start = wakeHead_;
        std::size_t take = start;
        while (take < wakeQueue_.size() &&
               appendPending_.size() + 7u <= kAppendCap) {
            const std::uint32_t ci = wakeQueue_[take++];
            wakeBits_[ci >> 6] &= ~(1ull << (ci & 63u));
            touch(ci);
            const int cx = static_cast<int>(ci & 127u);
            const int cy = static_cast<int>((ci >> 7u) & 127u);
            const int cz = static_cast<int>(ci >> 14u);
            touch(static_cast<std::uint32_t>(
                macro_index(wrap_macro(cx - 1), cy, cz)));
            touch(static_cast<std::uint32_t>(
                macro_index(wrap_macro(cx + 1), cy, cz)));
            touch(static_cast<std::uint32_t>(
                macro_index(cx, wrap_macro(cy - 1), cz)));
            touch(static_cast<std::uint32_t>(
                macro_index(cx, wrap_macro(cy + 1), cz)));
            touch(static_cast<std::uint32_t>(
                macro_index(cx, cy, wrap_macro(cz - 1))));
            touch(static_cast<std::uint32_t>(
                macro_index(cx, cy, wrap_macro(cz + 1))));
        }
        const std::size_t drained = take - start;
        open_frontier(world, mirror, wakeQueue_.data() + start, drained);
        if (take == wakeQueue_.size()) {
            wakeQueue_.clear();
            wakeHead_ = 0;
            if (frontierProbes_ != 0)
                std::fprintf(stderr,
                             "[medium] фронтир за этаж: %.1f ms, %" PRIu64
                             " страниц раскрыто, %" PRIu64 " проб\n",
                             frontierMs_, frontierPages_, frontierProbes_);
            overflow_ = false;
        } else {
            wakeHead_ = take;
            if (wakeHead_ >= 4096u) {
                wakeQueue_.erase(wakeQueue_.begin(),
                                 wakeQueue_.begin() +
                                     static_cast<std::ptrdiff_t>(wakeHead_));
                wakeHead_ = 0;
            }
            overflow_ = true;
            std::uint64_t stamped[kHoldGridCells / 64]{};
            const auto wakeHoldTtl = static_cast<std::uint8_t>(
                std::min<std::uint32_t>(255u, kRbRegions + 2u));
            for (std::size_t i = wakeHead_; i < wakeQueue_.size(); ++i)
                stamp_hold_block_27(holdGrid_.data(), stamped, wakeQueue_[i], wakeHoldTtl);
            if ((wakeCarryEvents_++ % 64u) == 0u)
                std::fprintf(stderr,
                             "[medium] wake carry: %zu cells queued to next "
                             "frames (drained %zu)\n",
                             wakeQueue_.size() - wakeHead_, drained);
        }
    }

    if (substepsPending_ > 0u) {
        const std::size_t toScan = static_cast<std::size_t>(
            std::min<std::uint64_t>(
                substepsPending_ * kCollapseCellsPerSubstep, kMacroCells));
        substepsPending_ = 0u;
        collapseDirty_.clear();
        const PageCollapseStats cs = collapse_uniform_cursor_step(
            world, collapseCursor_, toScan, holdGrid_.data(), &frontierDone_,
            collapseDirty_);
        collapseScannedTotal_ += cs.scanned;
        collapseMatTotal_ += cs.matCollapsed;
        collapseStainTotal_ += cs.stainCollapsed;
        if (!collapseDirty_.empty())
            mirror.mark_dirty(collapseDirty_.data(), collapseDirty_.size());
    }
}

void GpuMediumPass::apply_readback(World& world, VoxelMirror& mirror,
                                   std::vector<std::uint32_t>* changedMasks,
                                   std::vector<std::uint32_t>* changedPages,
                                   const CellType* litNow) {
    if (!ready() || !pageBack_.mapped || !maskBack_.mapped ||
        !listBack_.mapped)
        return;
    drain_page_requests(world, mirror);
    if (rbGen_ >= kRbRegions)
        apply_region(static_cast<std::uint32_t>(rbGen_ % kRbRegions), world,
                     mirror, changedMasks, changedPages, litNow);
    drain_page_reclaims(world, mirror);
}

bool GpuMediumPass::sync_world(World& world, VoxelMirror& mirror,
                               std::vector<std::uint32_t>* changedMasks,
                               std::vector<std::uint32_t>* changedPages,
                               const CellType* litNow) {
    if (!ready() || !mirror.holds(world) || !pageBack_.mapped ||
        !maskBack_.mapped || !listBack_.mapped)
        return false;
    const auto t0 = std::chrono::steady_clock::now();
    if (mirror.sync_begin() == VK_NULL_HANDLE || !mirror.sync_submit())
        return false;
    const auto drain_ring = [&]() {
        for (std::uint64_t g = rbGen_ > kRbRegions ? rbGen_ - kRbRegions : 0u;
             g < rbGen_; ++g)
            apply_region(static_cast<std::uint32_t>(g % kRbRegions), world,
                         mirror, changedMasks, changedPages, litNow);
    };
    drain_ring();
    // Кап — вывод: проход увозит окно страниц, а меченых не больше клеток мира
    constexpr std::uint32_t kPassCap = kMacroCells / kRbSlotCap + 2u;
    std::uint32_t passes = 0;
    while (passes < kPassCap) {
        VkCommandBuffer cmd = mirror.sync_begin();
        if (cmd == VK_NULL_HANDLE) return false;
        mirror.flush(cmd, 0u, world);
        record_substeps(cmd, 0u, lastDown_, 0u, world, 0u, mirror.flush_gen());
        if (!mirror.sync_submit()) return false;
        ++passes;
        drain_ring();
        if (lastOwe_ == 0u && mirror.dirty_backlog() == 0u &&
            mirror.idx_dirty_backlog() == 0u)
            break;
    }
    const std::uint32_t remote = mirror.remote_count();
    const bool ok = mirror.pull_remote(world);
    std::fprintf(stderr,
                 "[medium] сбор шва: %u проходов пака, %u страниц у автомата "
                 "забрано, долг %u, %.1f ms%s\n",
                 passes, remote, lastOwe_,
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count(),
                 passes >= kPassCap ? "  [КАП ПРОХОДОВ]" : "");
    return ok && lastOwe_ == 0u;
}

void GpuMediumPass::apply_region(std::uint32_t region, World& world,
                                 VoxelMirror& mirror,
                                 std::vector<std::uint32_t>* changedMasks,
                                 std::vector<std::uint32_t>* changedPages,
                                 const CellType* litNow) {
    RbRecord& rec = rbRing_[region];
    if (!rec.valid) return;
    rec.valid = false;

    const auto* list = static_cast<const std::uint32_t*>(listBack_.mapped) +
                       static_cast<std::size_t>(region) * kListStride;
    const std::uint32_t count = std::min(list[0], kRbSlotCap);
    if (list[kHdrPackGen] != rec.packGen) {
        rec.valid = true; // вернуть — попробуем на следующем кадре
        ++staleSkips_;
        return;
    }
    wokenTotal_ = list[2];
    sleptTotal_ = list[3];
    listTotal_ = list[4];
    activeTotal_ = list[9];   // активные биты (зомби-класс мёртв инкр. 2)
    dryLiveTotal_ = list[11]; // голоса «живая с нулём квантов»
    lastCount_ = list[4];
    lastQuanta_ = list[1];
    wakeCapHit_ = list[5] != 0;
    const std::uint32_t owe = list[kHdrSeamOwe];
    lastOwe_ = owe;
    const std::uint32_t frozenNow = list[kHdrFrozen];
    frozenOwed_ += frozenNow - frozenSeen_;
    frozenTotal_ += frozenNow - frozenSeen_;
    frozenSeen_ = frozenNow;
    if (list[4] > kRbSlotCap && !rbWindowWarned_) {
        rbWindowWarned_ = true;
        std::fprintf(stderr,
                     "[medium] rb window: %u live > %u slots\n", list[4],
                     kRbSlotCap);
    }
    if (wakeCapHit_ && !wakeCapWarned_) {
        wakeCapWarned_ = true;
        std::fprintf(stderr, "[medium] WAKE CAP HIT: список полон\n");
    }

    SubField<CellType>* f =
        world.subfields().find<CellType>(kSubMaterialName);
    if (!f) return;
    const auto* src = static_cast<const std::uint8_t*>(pageBack_.mapped) +
                      static_cast<std::size_t>(region) * kRbSlotCap *
                          kPageBytesBack;
    const auto* msrc = static_cast<const std::uint8_t*>(maskBack_.mapped) +
                       static_cast<std::size_t>(region) * kRbSlotCap *
                           kMaskBytesBack;
    lazyDirty_.clear();
    applyLiveCis_.clear();
    applyLiveCis_.reserve(count);
    auto& liveCis = applyLiveCis_;
    const bool probeDiag = probeDiag_;
    const std::uint32_t dbgCell = seamDbgCell_;
    const std::uint32_t carried = std::min(list[10], kRbSumCap);
    const std::uint32_t pagesCarried = std::min(list[kHdrPagesCarried], kRbSlotCap);
    const std::uint32_t* dir = list + kListDirOff;
    const std::uint32_t* dig = list + kListDigOff;
    const std::uint32_t* harmw = list + kListHarmOff;
    const std::uint32_t* pageAt = list + kListPageAtOff;
    // Агрегаты клетки кладутся через поля, разрешённые ОДИН раз на применение
    // (прежде — три поиска по имени на страницу, 5% цены шва).
    const MediumFields mf = medium_fields(world);
    applyWindow_ = count;
    applyCarried_ = carried;
    ++applySeq_;
    applyCmpOnly_ = applyCopied_ = applyLazy_ = applySkipFresh_ = 0;
    applyBitsLaid_ = applyBitsGone_ = 0;
    const auto applyLoopT0 = std::chrono::steady_clock::now();
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t word = list[kListHeader + i];
        const std::uint32_t ci = word & 0x7FFFFFFFu;
        if (ci >= kMacroCells) continue;
        liveCis.push_back(ci);
        if (probeDiag) {
            seamSeen_.insert(ci);
            if (word & 0x80000000u) seamLazy_.insert(ci);
        }
        if ((word & 0x80000000u) == 0u) continue;
        if (mirror.write_pending(ci) ||
            rec.flushCount <= mirror.upload_gen(ci)) {
            ++applySkipFresh_;
            continue;
        }
        if (!f->paged(ci)) {
            materialize_sub_page(world, ci);
            lazyDirty_.push_back(ci);
            ++applyLazy_;
        }
    }
    auto apply_payload = [&](std::uint32_t ci, const std::uint8_t* np,
                             const std::uint8_t* nm, std::uint32_t digest,
                             std::uint32_t harm, std::uint32_t flushCount) {
        if (ci >= kMacroCells) return;
        if (ci == dbgCell) {
            const auto* rpg = reinterpret_cast<const std::uint16_t*>(np);
            int packSolid = -1;
            if (rpg) {
                packSolid = 0;
                for (int b2 = 0; b2 < static_cast<int>(kSubVoxels); ++b2)
                    if (rpg[b2] != 0) ++packSolid;
            }
            int cpuSolid = 0;
            if (const CellType* cpg = f->page(ci))
                for (int b2 = 0; b2 < static_cast<int>(kSubVoxels); ++b2)
                    if (cpg[b2] != 0) ++cpuSolid;
            std::fprintf(stderr,
                         "[seam-dbg] payload recFlush %u upload %u "
                         "mark-pend %d packAtoms %d cpuAtoms %d\n",
                         flushCount, mirror.upload_gen(ci),
                         mirror.write_pending(ci) ? 1 : 0, packSolid,
                         cpuSolid);
        }
        if (mirror.write_pending(ci) || flushCount <= mirror.upload_gen(ci)) {
            ++applySkipFresh_;
            return;
        }
        CellType* pg = f->page(ci);
        if (!pg) return;
        MediumDigest d;
        d.liq = digest & kDigQuantaMask;
        d.gas = (digest >> kDigGasShift) & kDigQuantaMask;
        d.mobile = (digest & kDigMobile) != 0u;
        d.harm = harm;
        medium_store(mf, ci, d);
        if (!np || !nm) {
            if (!np) mirror.remote_begin(*f, ci);
            return;
        }
        static_assert(kMacroDim == 128 && kMacroCells == (1u << 21),
                      "bit-shift cell unpacking assumes 128^3 macro grid");
        const int cx = static_cast<int>(ci & 127u);
        const int cy = static_cast<int>((ci >> 7u) & 127u);
        const int cz = static_cast<int>(ci >> 14u);
        SubMask& m = world.grid().mask(cx, cy, cz);
        SubMask incoming;
        std::memcpy(incoming.words, nm, kMaskBytesBack);
        bool maskSame = true;
        for (std::size_t k = 0; k < kSubMaskWords; ++k) {
            if (m.words[k] != incoming.words[k]) {
                maskSame = false;
                break;
            }
        }
        constexpr std::size_t kPageWords64 = kPageBytesBack / sizeof(std::uint64_t);
        static_assert(kPageWords64 * sizeof(std::uint64_t) == kPageBytesBack);
        auto* pgBytes = reinterpret_cast<std::uint8_t*>(pg);
        std::size_t firstDiff = kPageWords64;
        for (std::size_t w = 0; w < kPageWords64; ++w) {
            std::uint64_t a = 0, b = 0;
            std::memcpy(&a, pgBytes + w * 8u, 8u);
            std::memcpy(&b, np + w * 8u, 8u);
            if (a != b) {
                firstDiff = w;
                break;
            }
        }
        const bool pageSame = firstDiff == kPageWords64;
        if (f->remote(ci)) mirror.remote_end(*f, ci);
        if (pageSame && maskSame) {
            ++applyCmpOnly_;
            return;
        }
        if (!pageSame) {
            ++applyCopied_;
            const std::size_t offBytes = firstDiff * 8u;
            std::memcpy(pgBytes + offBytes, np + offBytes,
                        kPageBytesBack - offBytes);
            if (changedPages &&
                (litNow == nullptr || (digest & kDigEmits) != 0u ||
                 litNow[ci] != 0))
                changedPages->push_back(ci);
        }
        if (!maskSame) {
            for (std::size_t k = 0; k < kSubMaskWords; ++k) {
                applyBitsLaid_ += static_cast<std::uint32_t>(
                    std::popcount(incoming.words[k] & ~m.words[k]));
                applyBitsGone_ += static_cast<std::uint32_t>(
                    std::popcount(m.words[k] & ~incoming.words[k]));
            }
            m = incoming;
            if (changedMasks) changedMasks->push_back(ci);
        }
    };
    if (owe != 0u) {
        const auto pagesBefore =
            static_cast<std::uint32_t>(snapPages_.size() / kPageBytesBack);
        snapCis_.insert(snapCis_.end(), dir, dir + carried);
        snapDigest_.insert(snapDigest_.end(), dig, dig + carried);
        snapHarm_.insert(snapHarm_.end(), harmw, harmw + carried);
        snapFlush_.insert(snapFlush_.end(), carried, rec.flushCount);
        snapPageAt_.reserve(snapPageAt_.size() + carried);
        for (std::uint32_t j = 0; j < carried; ++j)
            snapPageAt_.push_back(pageAt[j] < pagesCarried ? pagesBefore + pageAt[j]
                                                           : pageAt[j]);
        // Копия без обнуления: resize заполнял нулями то, что тут же
        // перезаписывала копия (профиль этажа 4: 2% цены шва).
        snapPages_.insert(snapPages_.end(), src,
                          src + static_cast<std::size_t>(pagesCarried) * kPageBytesBack);
        snapMasks_.insert(snapMasks_.end(), msrc,
                          msrc + static_cast<std::size_t>(pagesCarried) * kMaskBytesBack);
        ++seamWaitFrames_;
        if (!seamWaitWarned_) {
            seamWaitWarned_ = true;
            std::fprintf(stderr,
                         "[medium] снимок шва: меченых больше окна (сводок "
                         "%u, страниц %u) — автомат ждёт, пока уедет "
                         "остаток %u (печать раз за этаж; счёт — в строке "
                         "[medium] под GIGA_MEDIUM_DBG)\n",
                         kRbSumCap, kRbSlotCap, owe);
        }
    } else {
        fadeTotal_ = list[7];
        for (std::size_t k = 0; k < snapCis_.size(); ++k) {
            const std::uint32_t at = snapPageAt_[k];
            if (at == kPageAtDeferred || at == kPageAtNone) continue;
            apply_payload(snapCis_[k],
                          at == kNoPageAt ? nullptr : snapPages_.data() + std::size_t{at} * kPageBytesBack,
                          at == kNoPageAt ? nullptr : snapMasks_.data() + std::size_t{at} * kMaskBytesBack,
                          snapDigest_[k], snapHarm_[k], snapFlush_[k]);
        }
        const auto snapCells =
            static_cast<std::uint32_t>(snapCis_.size()) + carried;
        if (snapCells > seamSnapMax_) seamSnapMax_ = snapCells;
        snapCis_.clear();
        snapDigest_.clear();
        snapHarm_.clear();
        snapPageAt_.clear();
        snapFlush_.clear();
        snapPages_.clear();
        snapMasks_.clear();
        for (std::uint32_t j = 0; j < carried; ++j) {
            const std::uint32_t at = pageAt[j];
            if (at == kPageAtDeferred || at == kPageAtNone) continue;
            apply_payload(dir[j],
                          at < pagesCarried ? src + std::size_t{at} * kPageBytesBack : nullptr,
                          at < pagesCarried ? msrc + std::size_t{at} * kMaskBytesBack : nullptr,
                          dig[j], harmw[j], rec.flushCount);
        }
    }
    applyLoopMs_ = std::chrono::duration<float, std::milli>(
                       std::chrono::steady_clock::now() - applyLoopT0)
                       .count();
    const auto applyFrontT0 = std::chrono::steady_clock::now();
    if (!liveCis.empty())
        open_frontier(world, mirror, liveCis.data(), liveCis.size());
    applyFrontierMs_ = std::chrono::duration<float, std::milli>(
                           std::chrono::steady_clock::now() - applyFrontT0)
                           .count();
    for (std::uint8_t& h : holdGrid_)
        if (h > 0u) --h;
    if (!liveCis.empty()) {
        const std::uint32_t chunks = std::max<std::uint32_t>(
            1u, (listTotal_ + kRbSlotCap - 1u) / kRbSlotCap);
        const auto ttl = static_cast<std::uint8_t>(
            std::min<std::uint32_t>(255u, chunks + 1u));
        std::uint64_t stamped[kHoldGridCells / 64]{};
        for (std::uint32_t ci : liveCis)
            stamp_hold_block_27(holdGrid_.data(), stamped, ci, ttl);
    }
    if (!liveCis.empty() && (++stuckScans_ % 32u) == 0u) {
        const int depthAxis = lastDown_.x != 0   ? 0
                              : lastDown_.y != 0 ? 1
                                                 : 2;
        const int crossA = (depthAxis + 1) % 3;
        const int crossB = (depthAxis + 2) % 3;
        const bool deeperIsLess =
            (depthAxis == 0 ? lastDown_.x : depthAxis == 1 ? lastDown_.y
                                                           : lastDown_.z) < 0;
        auto coord_of = [](std::uint32_t ci, int axis) -> std::uint32_t {
            const std::uint32_t d = kMacroDim;
            return axis == 0 ? ci % d : axis == 1 ? (ci / d) % d : ci / (d * d);
        };
        auto& edge = colScanEdge_;
        auto& seen = colScanSeen_;
        std::fill(edge.begin(), edge.end(), std::uint8_t{0});
        std::fill(seen.begin(), seen.end(), std::uint8_t{0});
        for (std::uint32_t ci : liveCis) {
            const std::uint32_t key =
                coord_of(ci, crossA) + coord_of(ci, crossB) * kMacroDim;
            const auto d = static_cast<std::uint8_t>(coord_of(ci, depthAxis));
            if (!seen[key]) { seen[key] = 1; edge[key] = d; continue; }
            if (deeperIsLess ? (d < edge[key]) : (d > edge[key])) edge[key] = d;
        }
        constexpr std::uint8_t kStuckScans = 8;
        for (std::uint32_t key = 0; key < kMacroDim * kMacroDim; ++key) {
            if (!seen[key]) { colStill_[key] = 0; continue; }
            if (edge[key] == colEdge_[key]) {
                if (colStill_[key] < 255) ++colStill_[key];
            } else {
                colEdge_[key] = edge[key];
                colStill_[key] = 0;
                continue;
            }
            if (colStill_[key] == kStuckScans) {
                static const char kAxisName[3] = {'x', 'y', 'z'};
                ++stuckReports_;
                std::fprintf(
                    stderr,
                    "[medium-stuck] колонна %c=%u %c=%u ЖИВА и НЕ ДВИЖЕТСЯ "
                    "%u замеров: край %c=%u | живых в окне %zu, активных %u, "
                    "бюджет %u\n",
                    kAxisName[crossA], key % kMacroDim, kAxisName[crossB],
                    key / kMacroDim, static_cast<std::uint32_t>(kStuckScans),
                    kAxisName[depthAxis], static_cast<std::uint32_t>(edge[key]),
                    liveCis.size(), activeTotal_, budget_);
            }
        }
    }
    if (mediumDbg_ && !liveCis.empty()) {
        static std::uint32_t applies = 0;
        if (++applies % 128u == 0u) {
            std::uint32_t dry = 0, liq = 0, gas = 0, mixed = 0;
            const int depthAxis = lastDown_.x != 0   ? 0
                                  : lastDown_.y != 0 ? 1
                                                     : 2;
            const int crossA = (depthAxis + 1) % 3;
            const int crossB = (depthAxis + 2) % 3;
            auto coord_of = [](std::uint32_t ci, int axis) -> std::uint32_t {
                const std::uint32_t d = kMacroDim;
                return axis == 0 ? ci % d
                       : axis == 1 ? (ci / d) % d
                                   : ci / (d * d);
            };
            static std::uint32_t depthHist[kMacroDim];
            std::memset(depthHist, 0, sizeof depthHist);
            for (std::uint32_t ci : liveCis) {
                const std::uint32_t lvl = medium_level_at(world, ci);
                const std::uint32_t l = lvl & 0xFFFFu, g = lvl >> 16;
                if (l == 0 && g == 0) ++dry;
                else if (l > 0 && g > 0) ++mixed;
                else if (l > 0) ++liq;
                else ++gas;
                ++depthHist[coord_of(ci, depthAxis)];
            }
            static const char kAxisName[3] = {'x', 'y', 'z'};
            std::fprintf(stderr,
                         "[medium-dbg] live window %zu (list %u, active %u): "
                         "dry %u liq %u gas %u mixed %u | dry-votes %u\n",
                         liveCis.size(), lastCount_, activeTotal_, dry, liq,
                         gas, mixed, dryLiveTotal_);
            for (int pass = 0; pass < 5; ++pass) {
                std::uint32_t bestD = 0, bestN = 0;
                for (std::uint32_t d = 0; d < kMacroDim; ++d)
                    if (depthHist[d] > bestN) { bestN = depthHist[d]; bestD = d; }
                if (bestN == 0) break;
                std::fprintf(stderr, "[medium-dbg]   глубина %c=%u: %u cells\n",
                             kAxisName[depthAxis], bestD, bestN);
                depthHist[bestD] = 0;
            }
            // Топ КОЛОНН вдоль гравитации — водопады видны адресами столбов.
            // Ключ колонны = пара поперечных координат, тоже от фрейма.
            static std::uint32_t colHist[kMacroDim * kMacroDim];
            std::memset(colHist, 0, sizeof colHist);
            for (std::uint32_t ci : liveCis)
                ++colHist[coord_of(ci, crossA) +
                          coord_of(ci, crossB) * kMacroDim];
            for (int pass = 0; pass < 4; ++pass) {
                std::uint32_t bestI = 0, bestN = 0;
                for (std::uint32_t i = 0; i < kMacroDim * kMacroDim; ++i)
                    if (colHist[i] > bestN) { bestN = colHist[i]; bestI = i; }
                if (bestN == 0) break;
                std::fprintf(stderr,
                             "[medium-dbg]   колонна %c=%u %c=%u: %u cells\n",
                             kAxisName[crossA], bestI % kMacroDim,
                             kAxisName[crossB], bestI / kMacroDim, bestN);
                colHist[bestI] = 0;
            }
        }
    }
    if (!lazyDirty_.empty()) {
        mirror.mark_dirty(lazyDirty_.data(), lazyDirty_.size());
        lazyTotal_ += static_cast<std::uint32_t>(lazyDirty_.size());
        wake_cells(lazyDirty_.data(), lazyDirty_.size(), world, mirror);
    }
}

void GpuMediumPass::record_substeps(VkCommandBuffer cmd, std::uint32_t n,
                                    const CellStep& downStep,
                                    std::uint64_t substepBase,
                                    const World&, std::uint32_t frameSlot,
                                    std::uint32_t mirrorFlushGen) {
    if (!ready()) return;
    const std::uint32_t slot = frameSlot % kMaxFramesInFlight;
    if (mirror_ && mirror_->pool_generation() != poolGen_) {
        const VkDeviceSize poolBytes = mirror_->pool_bytes();
        if (check_ssbo_range(*dev_, poolBytes, "voxel-mirror page-pool")) {
            VkDescriptorBufferInfo bi{mirror_->page_pool_buffer(), 0, poolBytes};
            VkWriteDescriptorSet w[kMaxFramesInFlight]{};
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                w[f].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w[f].dstSet = sets_[f];
                w[f].dstBinding = 3;
                w[f].descriptorCount = 1;
                w[f].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                w[f].pBufferInfo = &bi;
            }
            vkUpdateDescriptorSets(dev_->device, kMaxFramesInFlight, w, 0, nullptr);
            poolGen_ = mirror_->pool_generation();
        }
    }

    const bool fullClear = actNeedsClear_;
    if (actNeedsClear_) {
        vkCmdFillBuffer(cmd, cellAct_.buffer, 0, VK_WHOLE_SIZE, 0u);
        vkCmdFillBuffer(cmd, counters_.buffer, 0, VK_WHOLE_SIZE, 0u);
        vkCmdFillBuffer(cmd, shadowBits_.buffer, 0, VK_WHOLE_SIZE, 0u);
        {
            VkBufferMemoryBarrier ff{};
            ff.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            ff.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            ff.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            ff.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            ff.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            ff.buffer = counters_.buffer;
            ff.offset = 0;
            ff.size = VK_WHOLE_SIZE;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                                 1, &ff, 0, nullptr);
        }
        vkCmdFillBuffer(cmd, counters_.buffer,
                        kCntSubNo * sizeof(std::uint32_t),
                        sizeof(std::uint32_t),
                        static_cast<std::uint32_t>(substepBase));
        actNeedsClear_ = false;
        rbGen_ = 0;
        for (auto& r : rbRing_) r.valid = false;
    }

    static_assert(kCntPackSlots == kCntPageReq + 1,
                  "кадровые счётчики обязаны быть соседями: их обнуляет один "
                  "vkCmdFillBuffer на 8 байт");
    static_assert(kCntPageReclaim == kCntPageSlots + 1,
                  "kCntPageSlots и kCntPageReclaim обязаны быть соседями для "
                  "одного 8-байтного vkCmdFillBuffer");
    if (!fullClear) {
        vkCmdFillBuffer(cmd, counters_.buffer,
                        kCntPageReq * sizeof(std::uint32_t),
                        2 * sizeof(std::uint32_t), 0u);
        vkCmdFillBuffer(cmd, counters_.buffer,
                        kCntPageSlots * sizeof(std::uint32_t),
                        2 * sizeof(std::uint32_t), 0u);
    }

    VkMemoryBarrier inBar{};
    inBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    inBar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    inBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd,
                         VK_PIPELINE_STAGE_TRANSFER_BIT |
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &inBar, 0,
                         nullptr, 0, nullptr);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeLayout_, 0,
                            1, &sets_[slot], 0, nullptr);

    VkMemoryBarrier c2c{};
    c2c.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    c2c.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    c2c.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    auto barrier_c2c = [&]() {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &c2c,
                             0, nullptr, 0, nullptr);
    };
    VkBufferMemoryBarrier cntInd{};
    cntInd.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    cntInd.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    cntInd.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                           VK_ACCESS_SHADER_WRITE_BIT |
                           VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    cntInd.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cntInd.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cntInd.buffer = counters_.buffer;
    cntInd.offset = 0;
    cntInd.size = VK_WHOLE_SIZE;
    auto barrier_indirect_counters = [&]() {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                 VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                             0, 0, nullptr, 1, &cntInd, 0, nullptr);
    };
    VkMemoryBarrier c2cInd{};
    c2cInd.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    c2cInd.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    c2cInd.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                           VK_ACCESS_SHADER_WRITE_BIT |
                           VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    auto barrier_c2c_indirect = [&]() {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                 VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                             0, 1, &c2cInd, 0, nullptr, 0, nullptr);
    };

    MediumPush push{};
    lastDown_ = downStep;
    substepsPending_ += n;
    push.downStep = ivec4{downStep.x, downStep.y, downStep.z,
                          static_cast<std::int32_t>(budget_)};
    auto dispatch_mode = [&](std::uint32_t mode, std::uint32_t sel,
                             std::uint32_t region, std::uint32_t groups) {
        push.params[0] = static_cast<std::uint32_t>(substepBase);
        push.params[1] = mode;
        push.params[2] = sel;
        push.params[3] = region;
        vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(push), &push);
        vkCmdDispatch(cmd, groups, 1, 1);
    };
    auto dispatch_2d = [&](std::uint32_t mode, std::uint32_t groups) {
        constexpr std::uint32_t kMaxGroupsX = 32768u;
        const std::uint32_t gx = groups < kMaxGroupsX ? groups : kMaxGroupsX;
        const std::uint32_t gy = (groups + kMaxGroupsX - 1u) / kMaxGroupsX;
        push.params[0] = static_cast<std::uint32_t>(substepBase);
        push.params[1] = mode;
        push.params[2] = 0;
        push.params[3] = 0;
        vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(push), &push);
        vkCmdDispatch(cmd, gx, gy, 1);
    };
    auto dispatch_indirect = [&](std::uint32_t mode) {
        push.params[0] = 0;
        push.params[1] = mode;
        push.params[2] = 0;
        push.params[3] = 0;
        vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(push), &push);
        vkCmdDispatchIndirect(cmd, counters_.buffer, 0);
    };

    const bool newMirrorFlush = mirrorFlushGen != lastPatchFlushGen_;
    lastPatchFlushGen_ = mirrorFlushGen;

    bool prepDispatched = false;
    if (newMirrorFlush && mirror_ && !mirror_->last_fill_cells().empty() &&
        fillBuf_[slot].mapped) {
        const auto& fc = mirror_->last_fill_cells();
        const auto cnt = static_cast<std::uint32_t>(
            std::min<std::size_t>(fc.size(), kFillCap));
        if (cnt > 0u) {
            auto* fp = static_cast<std::uint32_t*>(fillBuf_[slot].mapped);
            fp[0] = cnt;
            std::memcpy(fp + 1, fc.data(),
                        std::size_t{cnt} * sizeof(std::uint32_t));
            dispatch_2d(kModeFill, cnt);
            prepDispatched = true;
        }
    }

    bool occDirty = false;
    if (newMirrorFlush && mirror_ && !mirror_->last_occ_patches().empty() &&
        occPatchBuf_[slot].mapped) {
        const auto& op = mirror_->last_occ_patches();
        const auto cnt = static_cast<std::uint32_t>(
            std::min<std::size_t>(op.size(), kOccPatchCap));
        if (cnt > 0u) {
            auto* pp = static_cast<std::uint32_t*>(occPatchBuf_[slot].mapped);
            pp[0] = cnt;
            std::memcpy(pp + 1, op.data(),
                        std::size_t{cnt} * sizeof(std::uint32_t));
            dispatch_mode(kModeOccPatch, 0, 0, (cnt + 63u) / 64u);
            prepDispatched = true;
            occDirty = true;
        }
    }
    if (prepDispatched) barrier_c2c();

    if (newMirrorFlush && mirror_ && !mirror_->last_atom_patches().empty() &&
        atomPatchBuf_[slot].mapped) {
        const auto& ap = mirror_->last_atom_patches();
        const auto cnt = static_cast<std::uint32_t>(
            std::min<std::size_t>(ap.size() / 2, kAtomPatchCap));
        if (cnt > 0u) {
            auto* pp = static_cast<std::uint32_t*>(atomPatchBuf_[slot].mapped);
            pp[0] = cnt;
            std::memcpy(pp + 1, ap.data(),
                        std::size_t{2u} * cnt * sizeof(std::uint32_t));
            dispatch_mode(kModeAtomPatch, 0, 0, (cnt + 63u) / 64u);
            barrier_c2c();
            occDirty = true;
        }
    }

    if (!appendPending_.empty() && appendBuf_[slot].mapped) {
        auto* ap = static_cast<std::uint32_t*>(appendBuf_[slot].mapped);
        const auto cnt = static_cast<std::uint32_t>(
            std::min<std::size_t>(appendPending_.size(), kAppendCap));
        if (cnt > 0u) {
            ap[0] = cnt;
            std::memcpy(ap + 1, appendPending_.data(),
                        std::size_t{cnt} * sizeof(std::uint32_t));
            appendPending_.clear();
            dispatch_mode(kModeInject, 0, 0, (cnt + 63u) / 64u);
            barrier_c2c();
        }
    }

    for (std::uint32_t s = 0; s < n; ++s) {
        dispatch_mode(kModePrepare, 0, 1, 1);
        barrier_c2c();
        dispatch_mode(kModeGate, 0, 0,
                      static_cast<std::uint32_t>(kMacroCells / 32 / 64));
        barrier_c2c();
        dispatch_mode(kModeFinalize, 0, 0, 1);
        barrier_indirect_counters();
        dispatch_indirect(kModeMove);
        barrier_c2c();
        dispatch_indirect(kModeSettle);
        barrier_c2c();
        occDirty = true;
    }

    const auto region = static_cast<std::uint32_t>(rbGen_ % kRbRegions);
    rbRing_[region].valid = true;
    rbRing_[region].flushCount = mirrorFlushGen;
    rbRing_[region].packGen = static_cast<std::uint32_t>(rbGen_);
    push.params[0] = static_cast<std::uint32_t>(rbGen_);
    ++rbGen_;
    push.params[3] = region;
    auto pack_pass = [&](std::uint32_t mode, std::uint32_t sel) {
        push.params[1] = mode;
        push.params[2] = sel;
        vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(push), &push);
    };
    if (occDirty) {
        pack_pass(kModeOccSummary, 0);
        vkCmdDispatch(cmd,
                      static_cast<std::uint32_t>(
                          VoxelMirror::kBrickSummaryWords),
                      1, 1);
    }
    pack_pass(kModePack, 0);
    vkCmdDispatchIndirect(cmd, counters_.buffer, 0);
    pack_pass(kModePackArgs, 0);
    vkCmdDispatch(cmd, 1, 1, 1);
    barrier_c2c_indirect();
    pack_pass(kModePackScan, 0);
    vkCmdDispatchIndirect(cmd, counters_.buffer,
                          kCntScanArgs * sizeof(std::uint32_t));
    barrier_c2c();
    pack_pass(kModePackArgs, 1);
    vkCmdDispatch(cmd, 1, 1, 1);
    barrier_indirect_counters();
    pack_pass(kModePackCopy, 0);
    vkCmdDispatchIndirect(cmd, counters_.buffer,
                          kCntCopyArgs * sizeof(std::uint32_t));
    barrier_c2c();
    pack_pass(kModePackHeader, 0);
    vkCmdDispatch(cmd, 1, 1, 1);

    const VkDeviceSize pageRegion =
        static_cast<VkDeviceSize>(kRbSlotCap) * kPageBytesBack;
    const VkDeviceSize maskRegion =
        static_cast<VkDeviceSize>(kRbSlotCap) * kMaskBytesBack;
    const VkDeviceSize listRegion =
        static_cast<VkDeviceSize>(kListStride) * sizeof(std::uint32_t);
    const VkDeviceSize off = static_cast<VkDeviceSize>(region);

    auto make_buf_bar = [](VkBuffer buf, VkDeviceSize offset, VkDeviceSize size,
                           VkAccessFlags src, VkAccessFlags dst) {
        VkBufferMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.buffer = buf;
        b.offset = offset;
        b.size = size;
        return b;
    };

    const VkBufferMemoryBarrier xferBars[8] = {
        make_buf_bar(pageDev_.buffer, off * pageRegion, pageRegion,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(maskDev_.buffer, off * maskRegion, maskRegion,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(listDev_.buffer, off * listRegion, listRegion,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(counters_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(pageReqDev_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(pageReclaimDev_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(shadowBits_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        make_buf_bar(listA_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 8,
                         xferBars, 0, nullptr);

    VkBufferMemoryBarrier shaderBars[8]{};
    std::uint32_t shaderBarCount = 0;
    const VkAccessFlags rwShader =
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    shaderBars[shaderBarCount++] = make_buf_bar(
        shadowBits_.buffer, 0, VK_WHOLE_SIZE, VK_ACCESS_SHADER_WRITE_BIT,
        rwShader);
    shaderBars[shaderBarCount++] = make_buf_bar(
        listA_.buffer, 0, VK_WHOLE_SIZE, VK_ACCESS_SHADER_WRITE_BIT, rwShader);
    shaderBars[shaderBarCount++] = make_buf_bar(
        cellAct_.buffer, 0, VK_WHOLE_SIZE, VK_ACCESS_SHADER_WRITE_BIT,
        rwShader);
    shaderBars[shaderBarCount++] = make_buf_bar(
        counters_.buffer, 0, VK_WHOLE_SIZE, VK_ACCESS_SHADER_WRITE_BIT,
        rwShader);
    if (mirror_ != nullptr) {
        shaderBars[shaderBarCount++] = make_buf_bar(
            mirror_->masks_buffer(), 0, VK_WHOLE_SIZE,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        shaderBars[shaderBarCount++] = make_buf_bar(
            mirror_->page_pool_buffer(), 0, VK_WHOLE_SIZE,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        shaderBars[shaderBarCount++] = make_buf_bar(
            mirror_->class_buffer(), 0, VK_WHOLE_SIZE,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        shaderBars[shaderBarCount++] = make_buf_bar(
            mirror_->occ_buffer(), 0, VK_WHOLE_SIZE,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, shaderBarCount, shaderBars, 0, nullptr);

    const VkBufferCopy pageCopy{off * pageRegion, off * pageRegion, pageRegion};
    const VkBufferCopy maskCopy{off * maskRegion, off * maskRegion, maskRegion};
    const VkBufferCopy listCopy{off * listRegion, off * listRegion, listRegion};
    vkCmdCopyBuffer(cmd, pageDev_.buffer, pageBack_.buffer, 1, &pageCopy);
    vkCmdCopyBuffer(cmd, maskDev_.buffer, maskBack_.buffer, 1, &maskCopy);
    vkCmdCopyBuffer(cmd, listDev_.buffer, listBack_.buffer, 1, &listCopy);
    const VkBufferCopy reqCntCopy{kCntPageReq * sizeof(std::uint32_t), 0,
                                  sizeof(std::uint32_t)};
    const VkBufferCopy reqListCopy{
        0, sizeof(std::uint32_t),
        static_cast<VkDeviceSize>(kPageReqCap) * sizeof(std::uint32_t)};
    vkCmdCopyBuffer(cmd, counters_.buffer, pageReqBack_.buffer, 1,
                    &reqCntCopy);
    vkCmdCopyBuffer(cmd, pageReqDev_.buffer, pageReqBack_.buffer, 1,
                    &reqListCopy);
    const VkBufferCopy reclaimCntCopy{kCntPageReclaim * sizeof(std::uint32_t), 0,
                                      sizeof(std::uint32_t)};
    const VkBufferCopy reclaimListCopy{
        0, sizeof(std::uint32_t),
        static_cast<VkDeviceSize>(kPageReclaimCap) * sizeof(std::uint32_t)};
    vkCmdCopyBuffer(cmd, counters_.buffer, pageReclaimBack_.buffer, 1,
                    &reclaimCntCopy);
    vkCmdCopyBuffer(cmd, pageReclaimDev_.buffer, pageReclaimBack_.buffer, 1,
                    &reclaimListCopy);

    const VkBufferMemoryBarrier hostBars[5] = {
        make_buf_bar(pageBack_.buffer, off * pageRegion, pageRegion,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT),
        make_buf_bar(maskBack_.buffer, off * maskRegion, maskRegion,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT),
        make_buf_bar(listBack_.buffer, off * listRegion, listRegion,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT),
        make_buf_bar(pageReqBack_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT),
        make_buf_bar(pageReclaimBack_.buffer, 0, VK_WHOLE_SIZE,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT),
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 5, hostBars,
                         0, nullptr);
}

} // namespace giga::gpu
