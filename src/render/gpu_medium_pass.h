#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_set>
#include <vector>
#include <vulkan/vulkan.h>

#include "core/math.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h"
#include "world/floor_awaken.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga {
class World;
}

namespace giga::gpu {

struct VulkanDevice;
class VoxelMirror;

// Зеркало Push в shaders/medium_sim.comp.
struct alignas(16) MediumPush {
    ivec4 downStep; // xyz = regime_down фрейма
    std::uint32_t params[4];
};
static_assert(sizeof(MediumPush) == 32, "MediumPush layout must be 32 bytes");

class GpuMediumPass {
public:
    // +1: apply_readback идёт до ожидания фенса кадра, в полёте ещё kMaxFramesInFlight паков
    static constexpr std::uint32_t kRbRegions = kMaxFramesInFlight + 1;
    static constexpr std::uint32_t kRbSlotCap = 8192;
    // = kBudgetDefault: сводки всех клеток, исполненных подтиком, ложатся одним паком
    static constexpr std::uint32_t kRbSumCap = 131072u;

    static constexpr std::uint32_t kPageReqCap = kRbSlotCap / 2;
    static constexpr std::uint32_t kPageReclaimCap = kRbSlotCap / 2;
    static constexpr std::uint32_t kFillCap = 131072u;
    static constexpr std::uint32_t kOccPatchCap = 131072u;
    static constexpr std::uint32_t kAtomPatchCap = 131072u;
    // Слоты uCnt — литералы-зеркала kCnt* в shaders/medium_sim.comp — менять парой
    static constexpr std::uint32_t kCntPageReq = 13;
    static constexpr std::uint32_t kCntPackSlots = 14;
    static constexpr std::uint32_t kCntPageSlots = 18;
    static constexpr std::uint32_t kCntPageReclaim = 19;
    static constexpr std::uint32_t kCntSubNo = 7;
    static constexpr std::uint32_t kCntScanArgs = 20;
    static constexpr std::uint32_t kCntCopyArgs = 24;
    static constexpr std::uint32_t kCounterWords = 32;

    // 1 полный 8-фазный цикл Марголюса: пустая страница гаснет раньше сна планировщика
    static constexpr std::uint32_t kPageDecaySubsteps = 8u;
    // 16 тихих подтиков ≈ 0.51 с при kSimHz / 4 = 31.25 Гц подтиков среды
    static constexpr std::uint32_t kSleepSubsteps = 16u;
    static_assert(kPageDecaySubsteps < kSleepSubsteps,
                  "page decay threshold must stay below scheduler sleep threshold");

    GpuMediumPass() = default;
    ~GpuMediumPass() { destroy(); }
    GpuMediumPass(const GpuMediumPass&) = delete;
    GpuMediumPass& operator=(const GpuMediumPass&) = delete;

    bool init(VulkanDevice* dev, const char* shaderDir,
              const VoxelMirror& mirror);
    void destroy() noexcept;
    bool ready() const noexcept { return pipeline_ != VK_NULL_HANDLE; }

    void wake_cells(const std::uint32_t* cells, std::size_t n, World& world,
                    VoxelMirror& mirror);

    void drain_wakes(World& world, VoxelMirror& mirror);

    void open_frontier(World& world, VoxelMirror& mirror,
                       const std::uint32_t* cells, std::size_t n);

    void apply_readback(World& world, VoxelMirror& mirror,
                        std::vector<std::uint32_t>* changedMasks = nullptr,
                        std::vector<std::uint32_t>* changedPages = nullptr,
                        const CellType* litNow = nullptr);

    bool sync_world(World& world, VoxelMirror& mirror,
                    std::vector<std::uint32_t>* changedMasks = nullptr,
                    std::vector<std::uint32_t>* changedPages = nullptr,
                    const CellType* litNow = nullptr);

    // Смена слоя/этажа: GPU-список указывает в старый мир — гасим всё
    // (счётчики и биты обнулит клир на ближайшем record).
    void clear_live() noexcept {
        appendPending_.clear();
        wakeQueue_.clear();
        std::fill(wakeBits_.begin(), wakeBits_.end(), 0ull);
        overflow_ = false;
        rbWindowWarned_ = false;
        wakeCapWarned_ = false;
        actNeedsClear_ = true;
        frontierMs_ = 0.0;
        frontierPages_ = 0;
        frontierProbes_ = 0;
        std::fill(frontierDone_.begin(), frontierDone_.end(), 0ull);
        lastCount_ = 0;
        lastQuanta_ = 0;
        if (pageReqBack_.mapped)
            *static_cast<std::uint32_t*>(pageReqBack_.mapped) = 0u;
        if (pageReclaimBack_.mapped)
            *static_cast<std::uint32_t*>(pageReclaimBack_.mapped) = 0u;
        pageReqAsked_ = 0;
        pageReqTaken_ = 0;
        pageReqPages_ = 0;
        pageReqFrames_ = 0;
        pageReclaimAsked_ = 0;
        pageReclaimCollapsed_ = 0;
        reclaimPending_.clear();
        reclaimDirty_.clear();
        std::fill(reclaimBits_.begin(), reclaimBits_.end(), 0ull);
        lastPatchFlushGen_ = 0xFFFFFFFFu;
        for (auto& r : rbRing_) r.valid = false;
        // Части снимка уехавшего этажа в канон нового не ложатся, а счёт
        // стоявших подтиков GPU начнёт с нуля вместе с клиром счётчиков.
        snapCis_.clear();
        snapDigest_.clear();
        snapHarm_.clear();
        snapPageAt_.clear();
        snapPages_.clear();
        snapMasks_.clear();
        snapFlush_.clear();
        frozenSeen_ = 0;
        frozenOwed_ = 0;
        frozenTotal_ = 0;
        seamWaitFrames_ = 0;
        seamSnapMax_ = 0;
        seamWaitWarned_ = false;
        // Поколение шва — В НОЛЬ СИНХРОННО (гейт свежести живёт на клоке
        // ЗЕРКАЛА и смену слоя переживает сам — flushGen монотонен).
        rbGen_ = 0;
        // Курсор схлопывания и держ-решётка 16³ (ход B): сбрасываем вместе
        // со слоем, чтобы старые блоки не держали новый этаж.
        holdGrid_.fill(0u);
        collapseCursor_ = 0;
        substepsPending_ = 0;
        collapseScannedTotal_ = 0;
        collapseMatTotal_ = 0;
        collapseStainTotal_ = 0;
    }

    void record_substeps(VkCommandBuffer cmd, std::uint32_t n,
                         const CellStep& downStep, std::uint64_t substepBase,
                         const World& world, std::uint32_t frameSlot,
                         std::uint32_t mirrorFlushGen);

    std::uint64_t page_req_asked() const noexcept { return pageReqAsked_; }
    std::uint64_t page_req_taken() const noexcept { return pageReqTaken_; }
    std::uint64_t page_req_pages() const noexcept { return pageReqPages_; }
    std::uint32_t page_req_frames() const noexcept { return pageReqFrames_; }
    std::uint64_t page_reclaim_asked() const noexcept { return pageReclaimAsked_; }
    std::uint64_t page_reclaim_collapsed() const noexcept { return pageReclaimCollapsed_; }
    std::size_t page_reclaim_pending() const noexcept { return reclaimPending_.size(); }

    std::uint64_t collapse_scanned_total() const noexcept {
        return collapseScannedTotal_;
    }
    std::uint64_t collapse_mat_total() const noexcept {
        return collapseMatTotal_;
    }
    std::uint64_t collapse_stain_total() const noexcept {
        return collapseStainTotal_;
    }
    std::size_t collapse_cursor() const noexcept { return collapseCursor_; }

    bool wakes_pending() const noexcept { return !wakeQueue_.empty(); }

    std::uint64_t take_frozen_substeps() noexcept {
        const std::uint64_t n = frozenOwed_;
        frozenOwed_ = 0;
        return n;
    }
    // Приборы снимка за этаж: кадров, когда пак увёз лишь часть снимка
    // (автомат стоял), и самый большой снимок в клетках.
    std::uint32_t seam_wait_frames() const noexcept { return seamWaitFrames_; }
    std::uint32_t seam_snapshot_max() const noexcept { return seamSnapMax_; }
    std::uint64_t frozen_substeps_total() const noexcept { return frozenTotal_; }

    std::uint32_t live_count() const noexcept { return lastCount_; }
    std::uint32_t live_quanta() const noexcept { return lastQuanta_; }

    static constexpr std::uint32_t kBudgetDefault = 131072u;
    static_assert(kRbSumCap == kBudgetDefault && kRbSumCap >= kRbSlotCap);
    void set_budget(std::uint32_t b) noexcept { budget_ = b; }
    std::uint32_t budget() const noexcept { return budget_; }
    std::uint32_t woken_total() const noexcept { return wokenTotal_; }
    std::uint32_t slept_total() const noexcept { return sleptTotal_; }
    std::uint32_t active_count() const noexcept { return activeTotal_; }
    bool overflowed() const noexcept { return overflow_; }
    std::uint32_t lazy_total() const noexcept { return lazyTotal_; }
    std::uint32_t list_total() const noexcept { return listTotal_; }
    std::uint32_t fade_total() const noexcept { return fadeTotal_; }
    std::uint32_t stale_skips() const noexcept { return staleSkips_; }
    bool wake_cap_hit() const noexcept { return wakeCapHit_; }
    // Диагноз (GIGA_POUR): побывала ли клетка в применённых регионах шва.
    bool seam_seen(std::uint32_t ci) const { return seamSeen_.count(ci) != 0; }
    bool seam_lazy(std::uint32_t ci) const { return seamLazy_.count(ci) != 0; }

    VkBuffer active_bits_buffer() const noexcept { return shadowBits_.buffer; }
    VkBuffer exec_list_buffer() const noexcept { return listA_.buffer; }
    VkBuffer counters_buffer() const noexcept { return counters_.buffer; }

private:
    bool create_buffers() noexcept;
    bool create_descriptors(const VoxelMirror& mirror) noexcept;
    bool create_pipeline(const char* shaderDir) noexcept;
    void drain_page_requests(World& world, VoxelMirror& mirror);
    void drain_page_reclaims(World& world, VoxelMirror& mirror);
    void apply_region(std::uint32_t region, World& world, VoxelMirror& mirror,
                      std::vector<std::uint32_t>* changedMasks,
                      std::vector<std::uint32_t>* changedPages,
                      const CellType* litNow);

    VulkanDevice* dev_ = nullptr;
    const VoxelMirror* mirror_ = nullptr;

    // Поколение пула страниц зеркала, привязанное в sets_ (биндинг 3): пул
    // живёт по спросу и меняет буфер ([voxel_mirror.h] pool_generation).
    std::uint32_t poolGen_ = 0;
    VkBuffer mirrorMasks_ = VK_NULL_HANDLE; // masks зеркала

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet sets_[kMaxFramesInFlight]{}; // слот кадра: свой append
    VkPipelineLayout pipeLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;

    // GPU-резидентная петля (Автомат-2): битсет активности + список-
    // однодневка от гейта + счётчики-indirect (биндинги 5..13).
    VulkanBuffer listA_;    // список-однодневка исполнимых (2М слотов, 8 МиБ)
    VulkanBuffer counters_; // 16 u32; usage INDIRECT — диспатч от них
    VulkanBuffer cellAct_;  // device-local: uint32 x kMacroCells (8 МиБ)
    VulkanBuffer shadowBits_; // БИТСЕТ АКТИВНОСТИ (256 КиБ) — нерв автомата
    // Инжект писателей: слот на кадр в полёте.
    static constexpr std::uint32_t kAppendCap = 8192u;
    VulkanBuffer appendBuf_[kMaxFramesInFlight];
    VulkanBuffer fillBuf_[kMaxFramesInFlight];     // Ход I: список ci для kModeFill
    VulkanBuffer occPatchBuf_[kMaxFramesInFlight]; // Ход D: (ci | nonEmpty<<31) для kModeOccPatch
    VulkanBuffer atomPatchBuf_[kMaxFramesInFlight];
    std::vector<std::uint32_t> appendPending_;
    std::uint32_t lastPatchFlushGen_ = 0xFFFFFFFFu;
    double frontierMs_ = 0.0;
    std::uint64_t frontierPages_ = 0;
    std::uint64_t frontierProbes_ = 0;
    // Очередь пробуждений с переносом + битсет «уже в очереди» (256 КиБ).
    std::vector<std::uint32_t> wakeQueue_;
    std::vector<std::uint64_t> wakeBits_ =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    // «Вниз» последнего прогона — для печати: разбор живого набора по z верен только при NegZ
    CellStep lastDown_{0, 0, -1};

    std::vector<std::uint8_t> colEdge_ =
        std::vector<std::uint8_t>(kMacroDim * kMacroDim, 0);
    std::vector<std::uint8_t> colStill_ =
        std::vector<std::uint8_t>(kMacroDim * kMacroDim, 0);
    std::vector<std::uint8_t> colScanEdge_ =
        std::vector<std::uint8_t>(kMacroDim * kMacroDim, 0);
    std::vector<std::uint8_t> colScanSeen_ =
        std::vector<std::uint8_t>(kMacroDim * kMacroDim, 0);
    std::uint32_t stuckScans_ = 0;
    std::uint32_t stuckReports_ = 0;

public:
    // Сколько колонн детектор объявил застрявшими за прогон — для сводки.
    std::uint32_t stuck_reports() const noexcept { return stuckReports_; }

private:

    std::vector<std::uint64_t> frontierDone_ =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    std::vector<std::uint32_t> lazyDirty_; // материализованные новички шва
    std::vector<std::uint32_t> pageReqCells_; // канал: клетки этого кадра
    std::vector<std::uint32_t> frontierDirty_; // scratch для open_frontier
    std::vector<std::uint32_t> applyLiveCis_; // scratch для apply_readback
    std::array<std::uint8_t, kHoldGridCells> holdGrid_{};
    std::size_t collapseCursor_ = 0;
    std::uint64_t substepsPending_ = 0;
    std::vector<std::uint32_t> collapseDirty_;
    std::uint64_t collapseScannedTotal_ = 0;
    std::uint64_t collapseMatTotal_ = 0;
    std::uint64_t collapseStainTotal_ = 0;
    std::uint32_t budget_ = kBudgetDefault; // бюджет диспатча (см. set_budget)

    VulkanBuffer pageDev_;  // цель pack-пасса: VRAM
    VulkanBuffer maskDev_;
    VulkanBuffer listDev_;
    VulkanBuffer pageBack_; // приёмник копии: хост, кэшируемый
    VulkanBuffer maskBack_;
    VulkanBuffer listBack_;
    VulkanBuffer pageReqDev_;
    VulkanBuffer pageReqBack_;
    VulkanBuffer pageReclaimDev_;
    VulkanBuffer pageReclaimBack_;
    std::vector<std::uint32_t> reclaimPending_;
    std::vector<std::uint64_t> reclaimBits_ =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    std::vector<std::uint32_t> reclaimDirty_;
    std::uint64_t pageReclaimAsked_ = 0;
    std::uint64_t pageReclaimCollapsed_ = 0;
    struct RbRecord {
        bool valid = false;
        std::uint32_t flushCount = 0;
        std::uint32_t packGen = 0; // ВРЕМЕННО: ожидаемый ген в header[2]
    };
    RbRecord rbRing_[kRbRegions];
    std::uint64_t rbGen_ = 0;
    bool actNeedsClear_ = true;

    std::uint32_t lazyTotal_ = 0; // ленивые материализации шва (диагноз)
    std::unordered_set<std::uint32_t> seamSeen_, seamLazy_; // GIGA_POUR
    std::uint32_t listTotal_ = 0;   // честный размер списка до окна пака
    std::uint32_t fadeTotal_ = 0;
    std::uint32_t activeTotal_ = 0;
    std::uint32_t dryLiveTotal_ = 0;
    // Прибор канала запроса страниц (ход E), за этаж — сброс в clear_live().
    std::uint64_t pageReqAsked_ = 0;  // полный счётчик GPU (до капа)
    std::uint64_t pageReqTaken_ = 0;  // сколько адресов CPU реально взял
    std::uint64_t pageReqPages_ = 0;  // страниц раскрыто по этим адресам
    std::uint32_t pageReqFrames_ = 0; // кадров с непустым списком

public:
    float apply_loop_ms() const noexcept { return applyLoopMs_; }
    float apply_frontier_ms() const noexcept { return applyFrontierMs_; }
    std::uint32_t apply_window() const noexcept { return applyWindow_; }
    std::uint32_t apply_carried() const noexcept { return applyCarried_; }
    std::uint32_t apply_seq() const noexcept { return applySeq_; }
    std::uint32_t apply_cmp_only() const noexcept { return applyCmpOnly_; }
    std::uint32_t apply_copied() const noexcept { return applyCopied_; }
    std::uint32_t apply_bits_laid() const noexcept { return applyBitsLaid_; }
    std::uint32_t apply_bits_gone() const noexcept { return applyBitsGone_; }
    std::uint32_t apply_lazy() const noexcept { return applyLazy_; }
    std::uint32_t apply_skip_fresh() const noexcept { return applySkipFresh_; }

private:
    float applyLoopMs_ = 0.0f;      // цикл по окну: гейты+memcmp+копии
    float applyFrontierMs_ = 0.0f;  // open_frontier по liveCis в хвосте
    std::uint32_t applyWindow_ = 0;    // клеток в применённом окне (скан)
    std::uint32_t applyCarried_ = 0;   // из них с нагрузкой (ход A)
    std::uint32_t applySeq_ = 0;       // паков применено (гейт выборки)
    std::uint32_t applyCmpOnly_ = 0;   // страница+маска НЕ менялись (чистый memcmp)
    std::uint32_t applyCopied_ = 0;    // страница менялась (memcpy+recount)
    std::uint32_t applyBitsLaid_ = 0;  // битов маски встало (улеглось)
    std::uint32_t applyBitsGone_ = 0;  // битов маски погасло (ушло)
    std::uint32_t applyLazy_ = 0;      // ленивые материализации
    std::uint32_t applySkipFresh_ = 0; // скипы гейта свежести/write_pending
    std::uint32_t staleSkips_ = 0;  // регионы с чужой подписью (шов ждал GPU)
    bool wakeCapHit_ = false;       // wake_next упирался в kListCap
    bool rbWindowWarned_ = false, wakeCapWarned_ = false;
    std::uint32_t lastCount_ = 0;
    std::uint32_t lastQuanta_ = 0;
    std::uint32_t wokenTotal_ = 0;
    std::uint32_t sleptTotal_ = 0;
    bool overflow_ = false;      // очередь пробуждений несёт остаток (см. drain_wakes)
    std::vector<std::uint32_t> snapCis_;
    std::vector<std::uint32_t> snapDigest_; // слово разбора страницы на часть
    std::vector<std::uint32_t> snapHarm_;
    std::vector<std::uint32_t> snapPageAt_;
    std::vector<std::uint8_t> snapPages_;
    std::vector<std::uint8_t> snapMasks_;
    std::vector<std::uint32_t> snapFlush_;
    std::uint32_t frozenSeen_ = 0;   // последний счёт стоявших из заголовка
    std::uint32_t lastOwe_ = 0;
    std::uint64_t frozenOwed_ = 0;   // стоявшие, ещё не отданные вызывающему
    std::uint64_t frozenTotal_ = 0;  // стоявших за этаж (прибор)
    std::uint32_t seamWaitFrames_ = 0;
    std::uint32_t seamSnapMax_ = 0;
    bool seamWaitWarned_ = false;
    std::uint32_t wakeCarryEvents_ = 0; // рейт-лимит строки wake carry
};

} // namespace giga::gpu
