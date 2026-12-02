#include "render/gpu_medium_pass.h"

#include <bit>    // std::popcount — знак изменения маски (S16.10)
#include <chrono> // состав med_apply — фазовый замер §63
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"
#include "render/voxel_mirror.h"
#include "world/destruct.h" // kSubMaterialName, materialize_sub_page
#include "world/floor_awaken.h" // kFrontierRadius, cell_full_static, open_frontier_cube
#include "world/macro_grid.h"
#include "world/material_props.h" // material_is_medium — фильтр будильников
#include "world/medium.h"   // medium_recount — агрегаты S16.4 на шве
#include "world/subfield.h"
#include "world/world.h"

namespace giga::gpu {

namespace {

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
    if (n <= 0) { std::fclose(f); return false; }
    out.resize(static_cast<std::size_t>(n));
    std::size_t rd = std::fread(out.data(), 1, static_cast<std::size_t>(n), f);
    std::fclose(f);
    return rd == static_cast<std::size_t>(n);
}

// Слоты обратного шва: страница 1 КиБ + маска 64 Б, зеркало шейдера.
constexpr VkDeviceSize kPageBytesBack = kSubVoxels * sizeof(std::uint16_t);
constexpr VkDeviceSize kMaskBytesBack = 64;
// Регион списка: 16 u32 заголовка (count ОТСКАНИРОВАННЫХ, quanta, woken,
// slept, честный размер списка, флаг капа, start окна, истаявшие, ПОДПИСЬ
// ПАКА (ген), активные биты, CARRIED — слоты нагрузки хода A, сухие-живые,
// ДОЛГ ШВА, стоявшие подтики, два резерва) + ТРИ площадки по kRbSlotCap:
// окно сканирования (ci живых), директория нагрузки (ci на слот
// страницы/маски) и слово разбора страницы на слот (run_pack_copy). Зеркало
// kRbHeader в [shaders/medium_sim.comp] — там та же арифметика записана как
// `3u * kRbSlotCap + kRbHeader`.
constexpr std::uint32_t kListHeader = 16;
constexpr std::uint32_t kListStride =
    kListHeader + 3 * GpuMediumPass::kRbSlotCap;
// Слоты заголовка, которые читаются по имени (run_pack_header).
constexpr std::uint32_t kHdrPackGen = 8;  // подпись пака
constexpr std::uint32_t kHdrSeamOwe = 12; // меченых, не влезших в этот пак
constexpr std::uint32_t kHdrFrozen = 13;  // стоявших подтиков всего
// Слово разбора страницы на слот (run_pack_copy): целые агрегаты клетки,
// посчитанные паком, и пометки для законов CPU.
constexpr std::uint32_t kDigQuantaMask = 0x3FFu; // 10 бит: 0..512
constexpr std::uint32_t kDigGasShift = 10;
constexpr std::uint32_t kDigMobile = 1u << 20;  // kMatDigestFlags бит 0
constexpr std::uint32_t kDigHarm = 1u << 21;    // бит 1 — несёт урон
constexpr std::uint32_t kDigEmits = 1u << 22;   // бит 2 — излучает свет

// Режимы шейдера ([shaders/medium_sim.comp] pc.params.y).
constexpr std::uint32_t kModePrepare = 0;
constexpr std::uint32_t kModeMove = 1;
constexpr std::uint32_t kModeSettle = 2;
constexpr std::uint32_t kModeInject = 3;
constexpr std::uint32_t kModePack = 4;
// Мода 5 была kModeRelease и умерла с ping-pong протоколом списка
// (инкремент 2 «Автомат-2»: членство = бит в uActiveBits). Ход A занял её
// заголовком пака: счёт увезённых килобайтов известен только ПОСЛЕ
// компактации, то есть после пак-пасса.
constexpr std::uint32_t kModePackHeader = 5;
constexpr std::uint32_t kModeGate = 6;     // словный гейт битсета
constexpr std::uint32_t kModeFinalize = 7; // счёт гейта -> 2D indirect
constexpr std::uint32_t kModeFill = 8;     // Ход I: 4 Б фронтир заполняет uPagePool
constexpr std::uint32_t kModeOccPatch = 9; // Ход D: атомарный патч uOcc от CPU dirty
constexpr std::uint32_t kModeOccSummary = 10; // Ход D: точная OR-сводка 16³ бриков
// СНИМОК ШВА (2026-12-02): нагрузка пака — скан ВСЕГО мира по меткам, а не
// окна списка; команды скана и копии считает однопоточный пасс.
constexpr std::uint32_t kModePackScan = 11;
constexpr std::uint32_t kModePackArgs = 12;
constexpr std::uint32_t kModePackCopy = 13;

static_assert(GpuMediumPass::kFillCap == VoxelMirror::kMaxFillPerFlush,
              "kFillCap must match VoxelMirror::kMaxFillPerFlush");
static_assert(GpuMediumPass::kOccPatchCap == VoxelMirror::kMaxOccPatchPerFlush,
              "kOccPatchCap must match VoxelMirror::kMaxOccPatchPerFlush");

// РАДИУС ФРОНТИРА и предикат «полная статика» живут в ядре
// ([world/floor_awaken.h]): фронтир рождения этажа раскрывает страницы в
// воркере пребилда тем же законом, что писатель и шов здесь. Вывод радиуса
// стоит на kRbRegions, которого ядро не видит, — равенство стережётся тут.
static_assert(kFrontierRadius ==
                  static_cast<int>(GpuMediumPass::kRbRegions) + 2 + 1,
              "радиус фронтира выведен из круга доставки страницы: "
              "(kRbRegions + 2) кадров * 8 подтиков / 8 субвокселей + 1 запаса");

} // namespace

// Раскрыть (материализовать) страницы вокруг клеток БЕЗ пробуждения: пустые
// страницы не входят в живой список (пробуждение пустых плодило каскад —
// live 51 -> 5428 на одном наливе), материя будит цели сама wake-протоколом
// move. Дедуп бесплатен: материализация делает клетку paged, повторный сосед
// отсеивается первой проверкой; полнотвёрдые не трогаем — входа материи нет.
void GpuMediumPass::open_frontier(World& world, VoxelMirror& mirror,
                                  const std::uint32_t* cells, std::size_t n) {
    const auto tFrontier = std::chrono::steady_clock::now();
    frontierDirty_.clear();
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t lc = cells[i];
        if (lc >= kMacroCells) continue;
        // Раз на клетку за этаж ([gpu_medium_pass.h] frontierDone_): скан
        // идемпотентен, повторы на живом окне были 85-100% цены фронтира.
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

// КАНАЛ ЗАПРОСА СТРАНИЦЫ (ход E, matwej.md §10) — CPU-половина. GPU кладёт
// в список адреса клеток, в которые материя УЖЕ упёрлась (отказ can_swap
// ровно по writable, см. request_page в шейдере), здесь они раскрываются
// МИМО вращающегося окна пака.
//
// Почему это лечит баг, а подъём kRbSlotCap нет: окно возит СТРАНИЦЫ (1 КиБ
// на слот), и чтобы оно покрывало замеренный p99 live, слотов нужно 175 661
// = 573 МиБ буферов; канал возит АДРЕС (4 Б) и ровно тех клеток, кому он
// нужен сейчас. Окно остаётся как было — оно про шов, не про фронтир.
//
// ЦЕНА КАДРА В НОРМЕ — РОВНО НОЛЬ: одно чтение слова и выход. Работа есть
// только когда материя голодает, то есть в режиме, где сегодня она
// застывает насмерть.
void GpuMediumPass::drain_page_requests(World& world, VoxelMirror& mirror) {
    if (!pageReqBack_.mapped) return;
    auto* req = static_cast<std::uint32_t*>(pageReqBack_.mapped);
    const std::uint32_t asked = req[0];
    if (asked == 0u) return; // НОРМА: канал молчит
    // Голова ГАСИТСЯ ЗДЕСЬ, а не на GPU: счётчик uCnt[kCntPageReq] обнуляет
    // трансфер в начале кадра (record_substeps), но между двумя чтениями CPU
    // может не случиться ни одной копии — без этой строки тот же список
    // обслуживался бы дважды. Потерять запрос из-за гонки с копией не
    // страшно: предикат отказа повторяется каждый подтик, пока страницы
    // нет, — это латентность кадра, а не потеря события.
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
        // Бит «округа раскрыта» СНИМАЕТСЯ: без этого канал был бы бессилен
        // ровно там, где он нужен — у клетки, чей шар однажды раскрывали, а
        // страницу потом схлопнул CPU-писатель. Повторного скана не будет:
        // после раскрытия клетка paged, и фильтр выше её отсечёт.
        frontierDone_[ci >> 6] &= ~(1ull << (ci & 63u));
        pageReqCells_.push_back(ci);
    }
    const std::uint64_t pagesBefore = frontierPages_;
    // Дубли в списке законны (дедуп шейдера — на блок, не на клетку):
    // open_frontier идемпотентен по frontierDone_, повтор стоит одну
    // проверку бита. Цена худшего кадра: 4096 шаров × 2197 проб = 9 млн,
    // то есть половина замеренного полного окна (18 млн = 4-8 мс, замер
    // 2026-08-30) — и платится она только в режиме застывания.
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
    // ПРИБОР: печатаем ПЕРВОЕ событие этажа и дальше раз в 64 непустых
    // кадра (рейт-лимит как у wake carry). Молчащий канал не печатает ничего
    // — в норме список пуст, и строка в логе означает «фронтир отстал».
    if ((pageReqFrames_ % 64u) == 1u)
        std::fprintf(stderr,
                     "[medium] канал страниц: запрошено %llu, взято %llu "
                     "(кап %u), раскрыто %llu страниц за %u кадров%s\n",
                     static_cast<unsigned long long>(pageReqAsked_),
                     static_cast<unsigned long long>(pageReqTaken_),
                     kPageReqCap,
                     static_cast<unsigned long long>(pageReqPages_),
                     pageReqFrames_,
                     asked > kPageReqCap ? "  [СПИСОК ПОЛОН — ЛАТЕНТНОСТЬ]"
                                         : "");
}

bool GpuMediumPass::init(VulkanDevice* dev, const char* shaderDir,
                         const VoxelMirror& mirror) {
    dev_ = dev;
    mirror_ = &mirror;
    if (!dev_) return false;
    poolGen_ = mirror.pool_generation(); // сеты ниже пишутся текущим пулом
    mirrorMasks_ = mirror.masks_buffer();
    // A/B-ручка бюджета диспатча ([gpu_medium_pass.h] set_budget); дефолт
    // kRbSlotCap уже стоит в поле.
    if (const char* e = std::getenv("GIGA_MEDIUM_BUDGET"))
        budget_ = static_cast<std::uint32_t>(std::atol(e));
    if (!create_buffers()) return false;
    if (!create_descriptors(mirror)) return false;
    if (!create_pipeline(shaderDir)) return false;
    appendPending_.reserve(kAppendCap);
    return true;
}

void GpuMediumPass::destroy() noexcept {
    if (!dev_) return;
    VkDevice d = dev_->device;
    if (pipeline_) vkDestroyPipeline(d, pipeline_, nullptr);
    if (pipeLayout_) vkDestroyPipelineLayout(d, pipeLayout_, nullptr);
    if (pool_) vkDestroyDescriptorPool(d, pool_, nullptr);
    if (setLayout_) vkDestroyDescriptorSetLayout(d, setLayout_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    pipeLayout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    listA_.destroy(*dev_);
    counters_.destroy(*dev_);
    cellAct_.destroy(*dev_);
    shadowBits_.destroy(*dev_);
    for (auto& b : appendBuf_) b.destroy(*dev_);
    for (auto& b : fillBuf_) b.destroy(*dev_);
    for (auto& b : occPatchBuf_) b.destroy(*dev_);
    pageDev_.destroy(*dev_);
    maskDev_.destroy(*dev_);
    listDev_.destroy(*dev_);
    pageBack_.destroy(*dev_);
    maskBack_.destroy(*dev_);
    listBack_.destroy(*dev_);
    pageReqDev_.destroy(*dev_);
    pageReqBack_.destroy(*dev_);
    mirror_ = nullptr;
    dev_ = nullptr;
}

bool GpuMediumPass::create_buffers() noexcept {
    const VkBufferUsageFlags st = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    // СПИСОК-ОДНОДНЕВКА (Автомат-2 инкр. 2): пересобирается гейтом каждый
    // подтик из битсета, вмещает ВСЕ 2М клеток по построению — кап списка
    // и его переполнение мертвы. TRANSFER_SRC — гейт-сверка битсета
    // (test_bitset_execution) читает после queue-idle; боевой путь копий
    // не делает. ListB умер вместе с ping-pong протоколом.
    if (!listA_.create_device_local_empty(
            *dev_, kMacroCells * sizeof(std::uint32_t),
            st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "medium-exec-list"))
        return false;
    if (!counters_.create_device_local_empty(
            *dev_, kCounterWords * sizeof(std::uint32_t),
            st | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-counters"))
        return false;
    // БИТСЕТ АКТИВНОСТИ (Автомат-2 инкр. 2): 1 бит/клетку = 256 КиБ. Имя
    // поля осталось от инкремента 1, где бит был ТЕНЬЮ слова активности
    // (kActInList) и держался парой shadow_or/shadow_and в шейдере. Ни того
    // бита, ни той пары больше нет: битсет САМ стал членством в исполнении
    // (medium_sim.comp wake_next/sleep_cell), а словный гейт каждый подтик
    // строит из него список-однодневку. Комментарий звал читателя к двум
    // функциям, которых в шейдере не существует — поправлено 2026-11-06.
    if (!shadowBits_.create_device_local_empty(
            *dev_, kMacroCells / 8,
            st | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-shadow-bits"))
        return false;
    if (!cellAct_.create_device_local_empty(
            *dev_, kMacroCells * sizeof(std::uint32_t),
            st | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "medium-cell-act"))
        return false;
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        if (!appendBuf_[i].create_host_visible(
                *dev_, (1 + kAppendCap) * sizeof(std::uint32_t), st,
                "medium-append"))
            return false;
        if (!fillBuf_[i].create_host_visible(
                *dev_, (1 + kFillCap) * sizeof(std::uint32_t), st,
                "medium-fill"))
            return false;
        if (!occPatchBuf_[i].create_host_visible(
                *dev_, (1 + kOccPatchCap) * sizeof(std::uint32_t), st,
                "medium-occ-patch"))
            return false;
    }
    // ДВА ЭТАЖА ШВА (см. gpu_medium_pass.h): *Dev_ — цель pack-пасса, живёт в
    // VRAM; *Back_ — приёмник копии, живёт на хосте и КЭШИРУЕМ, потому что его
    // читает процессор. Размеры попарно равны — копия идёт регион в регион.
    const VkDeviceSize pageBytes =
        static_cast<VkDeviceSize>(kRbRegions) * kRbSlotCap * kPageBytesBack;
    const VkDeviceSize maskBytes =
        static_cast<VkDeviceSize>(kRbRegions) * kRbSlotCap * kMaskBytesBack;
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
    const VkDeviceSize listBytes = static_cast<VkDeviceSize>(kRbRegions) *
                                   kListStride * sizeof(std::uint32_t);
    if (!listDev_.create_device_local_empty(
            *dev_, listBytes, st | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            "medium-list-dev"))
        return false;
    if (!listBack_.create_host_readback(*dev_, listBytes,
                                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        "medium-list-back"))
        return false;
    // КАНАЛ ЗАПРОСА СТРАНИЦЫ (ход E §10): 16 КиБ адресов, два этажа тем же
    // законом, что и шов — шейдер пишет в VRAM (на дискретной карте прямая
    // запись шейдера в host-visible и была половиной виндового замера, см.
    // шапку полей *Dev_/*Back_ в хедере), на хост регион уезжает копией.
    // Хостовая половина несёт ЛИШНЕЕ слово в голове — туда ложится счётчик
    // uCnt[kCntPageReq] тем же трансфером: счёт и список обязаны приехать
    // вместе, иначе CPU прочитал бы длину от одного кадра, а адреса от
    // другого.
    const VkDeviceSize reqSlotBytes =
        static_cast<VkDeviceSize>(kPageReqCap) * sizeof(std::uint32_t);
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
    return true;
}

bool GpuMediumPass::create_descriptors(const VoxelMirror& mirror) noexcept {
    VkDevice d = dev_->device;
    // 14: канал запроса страницы (E), 15: kModeFill (I), 16: uOcc (D), 17: occPatch (D).
    constexpr std::uint32_t kBindings = 17;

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

    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        VkDescriptorBufferInfo bufs[kBindings]{};
        bufs[0] = {mirror.masks_buffer(), 0, VK_WHOLE_SIZE};
        bufs[1] = {mirror.types_buffer(), 0, VK_WHOLE_SIZE};
        bufs[2] = {mirror.page_index_buffer(), 0, VK_WHOLE_SIZE};
        bufs[3] = {mirror.page_pool_buffer(), 0, VK_WHOLE_SIZE};
        bufs[4] = {mirror.class_buffer(), 0, VK_WHOLE_SIZE};
        bufs[5] = {listA_.buffer, 0, VK_WHOLE_SIZE};
        bufs[6] = {cellAct_.buffer, 0, VK_WHOLE_SIZE};
        bufs[7] = {counters_.buffer, 0, VK_WHOLE_SIZE};
        bufs[8] = {appendBuf_[f].buffer, 0, VK_WHOLE_SIZE};
        // Шейдеру видны ТОЛЬКО VRAM-этажи: хостовые ниже он больше не знает
        // вовсе, туда их привозит vkCmdCopyBuffer в конце record_substeps.
        bufs[9] = {pageDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[10] = {maskDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[11] = {listDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[12] = {shadowBits_.buffer, 0, VK_WHOLE_SIZE};
        bufs[13] = {pageReqDev_.buffer, 0, VK_WHOLE_SIZE};
        bufs[14] = {fillBuf_[f].buffer, 0, VK_WHOLE_SIZE};
        bufs[15] = {mirror.occ_buffer(), 0, VK_WHOLE_SIZE};
        bufs[16] = {occPatchBuf_[f].buffer, 0, VK_WHOLE_SIZE};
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
                               World& world, VoxelMirror& mirror) {
    if (!ready()) return;
    (void)mirror;
    std::uint64_t stamped[kHoldGridCells / 64]{};
    const auto wakeHoldTtl =
        static_cast<std::uint8_t>(std::min<std::uint32_t>(255u, kRbRegions + 2u));
    // Только постановка в дедуп-очередь: раскрытие граней (×7), фронтир и
    // инжект — в drain_wakes, порцией под бюджет кадра. Клетка стоит в
    // очереди один раз (битсет), повторная запись того же кадра бесплатна —
    // это и убивает прежнюю ×7-амплификацию дублей в инжект-буфере.
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        // Не будим только полную СТАТИКУ (полный рыхлый подвижен — В2).
        if (cell_full_static(world, ci)) continue;
        stamp_hold_block_27(holdGrid_.data(), stamped, ci, wakeHoldTtl);
        std::uint64_t& w = wakeBits_[ci >> 6];
        const std::uint64_t bit = 1ull << (ci & 63u);
        // Запись раскрывает округу ЗАНОВО (писатель мог схлопнуть страницу
        // соседа/свою): бит «фронтир уже открыт» снимается, drain_wakes
        // пересканирует R=6 этой клетки.
        frontierDone_[ci >> 6] &= ~bit;
        if (w & bit) continue;
        w |= bit;
        wakeQueue_.push_back(ci);
    }
}

void GpuMediumPass::drain_wakes(World& world, VoxelMirror& mirror) {
    if (!ready()) return;
    if (!wakeQueue_.empty()) {
        // Бюджет кадра — инжект-буфер: источник стоит до 7 touch-ей (сам + 6
        // граней), порция режется так, чтобы влезли все. Остаток ПЕРЕНОСИТСЯ.
        auto touch = [&](std::uint32_t ci) {
            if (ci >= kMacroCells) return;
            if (cell_full_static(world, ci)) return; // полный рыхлый — будим (В2)
            if (appendPending_.size() < kAppendCap) appendPending_.push_back(ci);
        };
        std::size_t take = 0;
        while (take < wakeQueue_.size() &&
               appendPending_.size() + 7u <= kAppendCap) {
            const std::uint32_t ci = wakeQueue_[take++];
            wakeBits_[ci >> 6] &= ~(1ull << (ci & 63u));
            touch(ci);
            // Закон писателя: запись меняет и свободу материи соседей.
            const int cx = static_cast<int>(ci % kMacroDim);
            const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
            const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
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
        // Закон писателя, продолжение (2026-08-27): запись РАСКРЫВАЕТ округу —
        // фронтир только ПОРЦИИ кадра, не всей пачке (прежний вызов на всю
        // пачку будильника = разовый ~18-миллионный проход, хитч).
        open_frontier(world, mirror, wakeQueue_.data(), take);
        if (take == wakeQueue_.size()) {
            wakeQueue_.clear();
            // ПРИБОР: очередь допита — печатаем, во что обошёлся транзиент входа
            // целиком. Молчим, если фронтир ничего не пробовал (ровный кадр).
            // Условие — ПРОБЫ, не страницы: с фронтиром рождения этажа
            // ([world/floor_awaken.h]) честный ответ входа — «0 страниц», и
            // молчание вместо него прятало бы саму приёмку шага.
            if (frontierProbes_ != 0)
                std::fprintf(stderr,
                             "[medium] фронтир за этаж: %.1f ms, %llu страниц "
                             "раскрыто, %llu проб\n",
                             frontierMs_,
                             static_cast<unsigned long long>(frontierPages_),
                             static_cast<unsigned long long>(frontierProbes_));
            overflow_ = false;
        } else {
            wakeQueue_.erase(wakeQueue_.begin(),
                             wakeQueue_.begin() +
                                 static_cast<std::ptrdiff_t>(take));
            overflow_ = true;
            // Освежаем держ-решётку недренированного хвоста, чтобы его блоки
            // не остыли, пока очередь пробуждений ждёт своего кадра.
            std::uint64_t stamped[kHoldGridCells / 64]{};
            const auto wakeHoldTtl = static_cast<std::uint8_t>(
                std::min<std::uint32_t>(255u, kRbRegions + 2u));
            for (std::uint32_t ci : wakeQueue_)
                stamp_hold_block_27(holdGrid_.data(), stamped, ci, wakeHoldTtl);
            if ((wakeCarryEvents_++ % 64u) == 0u)
                std::fprintf(stderr,
                             "[medium] wake carry: %zu cells queued to next "
                             "frames (drained %zu)\n",
                             wakeQueue_.size(), take);
        }
    }

    // ХОД B (matwej.md §9.3–§9.4): инкрементальное схлопывание однородных
    // страниц курсором по подтикам (substepsPending_), строго вне держ-решётки
    // 16³ и ДО voxelMirror.flush(), чтобы GPU получил kNoPage тем же кадром.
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
    // КАНАЛ ЗАПРОСА СТРАНИЦЫ (ход E §10) — ПЕРВЫМ ДЕЛОМ и ДО всех выходов
    // ниже: он не зависит ни от кольца регионов, ни от гейта подписи (он
    // возит адреса, а не состояние — применять нечего, значит и стеречь
    // свежесть нечего). Раньше шва он стоит ещё и по делу: страницы,
    // раскрытые здесь, попадают в ту же очередь зеркала ПЕРЕД ленивыми
    // материализациями шва, то есть уезжают первыми в окне стейджинга.
    drain_page_requests(world, mirror);
    if (rbGen_ < kRbRegions) return;
    RbRecord& rec = rbRing_[rbGen_ % kRbRegions];
    if (!rec.valid) return;
    rec.valid = false;
    const auto region = static_cast<std::uint32_t>(rbGen_ % kRbRegions);

    const auto* list = static_cast<const std::uint32_t*>(listBack_.mapped) +
                       static_cast<std::size_t>(region) * kListStride;
    const std::uint32_t count = std::min(list[0], kRbSlotCap);
    // ГЕЙТ ПОДПИСИ (корень «зарастаний», 2026-08-26): применяем регион,
    // только если GPU РЕАЛЬНО записал в него ожидаемый пак. Счёт кадров
    // (kRbRegions) в рантайме не держится: канарейка показала чужие паки
    // с лагом 3-45 кадров в 167 из 168 применений — шов возил старьё
    // (все «мешанины» и «дыра заросла» — этот корень). Непринятый регион
    // остаётся valid и добирается, когда GPU догонит.
    if (list[kHdrPackGen] != rec.packGen) {
        rec.valid = true; // вернуть — попробуем на следующем кадре
        ++staleSkips_;
        return;
    }
    // Метрики — ПОСЛЕ гейта подписи (аудит 2026-08-27: стейл-регион успевал
    // переписать их чужими числами) и ЧЕСТНЫЕ: live = полный список list[4],
    // не оконный count — при переливе rb-окна оконный счёт показывал
    // 8192/12 попеременно.
    wokenTotal_ = list[2];
    sleptTotal_ = list[3];
    listTotal_ = list[4];
    activeTotal_ = list[9];   // активные биты (зомби-класс мёртв инкр. 2)
    dryLiveTotal_ = list[11]; // голоса «живая с нулём квантов»
    lastCount_ = list[4];
    lastQuanta_ = list[1];
    wakeCapHit_ = list[5] != 0;
    // СНИМОК ШВА: долг этого пака и стоявшие под долгом подтики. Счёт
    // стоявших — накопительный на GPU (с нуля на клире этажа), сюда приходит
    // разность: её вызывающий доигрывает (take_frozen_substeps).
    const std::uint32_t owe = list[kHdrSeamOwe];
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
    const bool probeDiag = std::getenv("GIGA_POUR") != nullptr;
    // ХОД A: СКОЛЬКО КИЛОБАЙТОВ ПРИЕХАЛО (слот 10 заголовка) против
    // отсканированного окна. Директория нагрузки лежит за окном
    // сканирования — ci на каждый слот страницы/маски.
    const std::uint32_t carried = std::min(list[10], kRbSlotCap);
    const std::uint32_t* dir = list + kListHeader + kRbSlotCap;
    const std::uint32_t* dig = list + kListHeader + 2 * kRbSlotCap;
    // Агрегаты клетки кладутся через поля, разрешённые ОДИН раз на применение
    // (прежде — три поиска по имени на страницу, 5% цены шва).
    const MediumFields mf = medium_fields(world);
    // Состав med_apply (§63, добро владельца 2026-08-30): фазовый замер —
    // прежде чем трогать run_move, шов обязан назвать, кто ест его 11 мс.
    applyWindow_ = count;
    applyCarried_ = carried;
    ++applySeq_;
    applyCmpOnly_ = applyCopied_ = applyLazy_ = applySkipFresh_ = 0;
    applyBitsLaid_ = applyBitsGone_ = 0;
    const auto applyLoopT0 = std::chrono::steady_clock::now();
    // ПРОХОД 1 — ПО СПИСКУ (4 Б на клетку, читается целиком). Он даёт
    // liveCis фронтиру и приборам и материализует безстраничных. Тяжёлого
    // здесь нет и никогда не было: килобайты разбирает проход 2.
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
        // ГЕЙТ СВЕЖЕСТИ ОТ ДОСТАВКИ (2026-08-26 v2: стейл-регион с меткой
        // «бесстраничная» материализовал по маскам МИМО гейта —
        // маскированные биты заливались базой; баг «дыра заросла»):
        // CPU-запись честна на GPU только после её ФЛЕША, и окно стейджинга
        // возит остаток кадрами.
        if (mirror.write_pending(ci) ||
            rec.flushCount <= mirror.upload_gen(ci)) {
            ++applySkipFresh_;
            continue;
        }
        // GPU видел клетку безстраничной: материализуем лениво — flush
        // довезёт страницу, материя подождёт у границы кадр-два. ПОСЛЕ
        // ХОДА A эта ветка стала почти мёртвой и это ВЫВОД, а не наблюдение:
        // пометку kActDirty ставят store_atom и зрелость тишины в settle
        // (S16.10), и оба пишут лишь в писуемые (paged) клетки, значит
        // безстраничная клетка в нагрузку не попадает никогда. Живой остаток — клетка, помеченная меченой и
        // потерявшая страницу от CPU-писателя до своего пака. Голодный фронт
        // лечит не эта ветка, а канал запроса страницы (ход E).
        if (!f->paged(ci)) {
            materialize_sub_page(world, ci);
            lazyDirty_.push_back(ci);
            ++applyLazy_;
        }
    }
    // ПРОХОД 2 — ПО НАГРУЗКЕ (1088 Б на клетку). Ровно изменённые с прошлого
    // пака: два memcmp и memcpy с пересчётом агрегатов платятся только за
    // них. Это и есть ход A §9.4 — прибор med-apply-mix мерил здесь 11-31%
    // полезного, остальное окно разбиралось зря.
    auto apply_payload = [&](std::uint32_t ci, const std::uint8_t* np,
                             const std::uint8_t* nm, std::uint32_t digest,
                             std::uint32_t flushCount) {
        if (ci >= kMacroCells) return;
        static const char* dbgEnv = std::getenv("GIGA_SEAM_DBG");
        static const std::uint32_t dbgCell =
            dbgEnv ? static_cast<std::uint32_t>(std::atoi(dbgEnv))
                   : 0xFFFFFFFFu;
        if (ci == dbgCell) {
            const auto* rpg = reinterpret_cast<const std::uint16_t*>(np);
            int packSolid = 0;
            for (int b2 = 0; b2 < static_cast<int>(kSubVoxels); ++b2)
                if (rpg[b2] != 0) ++packSolid;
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
        // Тот же гейт свежести: пак между CPU-записью и её доставкой несёт
        // до-записное состояние и воскресил бы выбитые карвом атомы. Часть
        // снимка судится по флешу СВОЕГО пака (flushCount), не последнего.
        //
        // ХОД A ДОБАВЛЯЕТ ЗДЕСЬ НЕОЧЕВИДНЫЙ ИНВАРИАНТ, и он держится: GPU
        // погасил бит, когда положил килобайт в регион, а мы этот килобайт
        // сейчас ВЫБРАСЫВАЕМ — то есть повторной доставки не будет. Потери
        // правды нет, потому что гейт срабатывает РОВНО когда свежее
        // CPU-запись: канон уже держит истину, а зеркало получило её флешем,
        // так что GPU и канон совпадают БЕЗ этой доставки. Если же автомат
        // тронет клетку после записи — он поставит бит заново, и килобайт
        // приедет снова. То же про ветку `!pg` ниже: страницу схлопнул
        // CPU-писатель, зеркало об этом узнало тем же флешем.
        if (mirror.write_pending(ci) || flushCount <= mirror.upload_gen(ci)) {
            ++applySkipFresh_;
            return;
        }
        CellType* pg = f->page(ci);
        if (!pg) return; // CPU-писатель схлопнул — его решение свежее
        SubMask& m = world.grid().masks_mut()[ci];
        // Два memcmp ОСТАЮТСЯ и после хода A, и это не перестраховка:
        // «изменилась с прошлого ПАКА» (бит GPU) и «отличается от того, что
        // лежит в каноне» (memcmp) — разные утверждения. Расходятся они
        // законно: применение региона отстаёт на кольцо, CPU-писатель мог
        // положить ровно то же, а маска могла не измениться при изменившейся
        // странице. Сравнение дешевле копии с пересчётом агрегатов (замер
        // 2026-08-25: apply 5-7 мс/кадр при полном окне, почти весь —
        // memcpy+recount неизменённых страниц).
        const bool pageSame = std::memcmp(pg, np, kPageBytesBack) == 0;
        const bool maskSame = std::memcmp(m.words, nm, kMaskBytesBack) == 0;
        if (pageSame && maskSame) {
            ++applyCmpOnly_;
            return;
        }
        if (!pageSame) {
            ++applyCopied_;
            std::memcpy(pg, np, kPageBytesBack);
            // СЧЁТ НА GPU (решение владельца 2026-12-02): целые агрегаты
            // посчитал пак. Страница с вредным атомом — разбор CPU целиком
            // (урон — его закон, ровно medium_digest_page); без вредного вклад
            // урона ровно ноль, и 512 атомов CPU не перебирает.
            if ((digest & kDigHarm) != 0u) {
                medium_store(mf, ci, medium_digest_page(pg));
            } else {
                MediumDigest d;
                d.liq = digest & kDigQuantaMask;
                d.gas = (digest >> kDigGasShift) & kDigQuantaMask;
                d.mobile = (digest & kDigMobile) != 0u;
                medium_store(mf, ci, d);
            }
            // Долг поля излучателей — только там, где ему есть что менять:
            // новая страница светит (пометка пака) или поле считает клетку
            // светящейся сейчас (litNow). Остальным поле должно ровно ничего.
            if (changedPages &&
                (litNow == nullptr || (digest & kDigEmits) != 0u ||
                 litNow[ci] != 0))
                changedPages->push_back(ci);
        }
        if (!maskSame) {
            // Знак записи (S16.10): бит встал — рыхлое улеглось, бит погас —
            // рыхлое ушло с места. Третьего события у маски от автомата нет.
            SubMask incoming;
            std::memcpy(incoming.words, nm, kMaskBytesBack);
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
    // СНИМОК ШВА. Пак с ДОЛГОМ увёз лишь часть снимка (меченых больше, чем
    // слотов): автомат на GPU стоит, пока остаток не уедет, а части копятся
    // здесь и в канон НЕ ложатся — полснимка и есть та потеря/удвоение,
    // которую шов лечит (атом ушёл из A в B, а приехала одна A). Пак без
    // долга закрывает снимок: сначала копленные части по порядку паков,
    // потом его собственная нагрузка — одним применением, до читателей
    // кадра.
    if (owe != 0u) {
        snapCis_.insert(snapCis_.end(), dir, dir + carried);
        snapDigest_.insert(snapDigest_.end(), dig, dig + carried);
        snapFlush_.insert(snapFlush_.end(), carried, rec.flushCount);
        // Копия без обнуления: resize заполнял нулями то, что тут же
        // перезаписывала копия (профиль этажа 4: 2% цены шва).
        snapPages_.insert(snapPages_.end(), src,
                          src + static_cast<std::size_t>(carried) * kPageBytesBack);
        snapMasks_.insert(snapMasks_.end(), msrc,
                          msrc + static_cast<std::size_t>(carried) * kMaskBytesBack);
        ++seamWaitFrames_;
        if (!seamWaitWarned_) {
            seamWaitWarned_ = true;
            std::fprintf(stderr,
                         "[medium] снимок шва: меченых больше окна %u — "
                         "автомат ждёт, пока уедет остаток %u (печать раз "
                         "за этаж; счёт — в строке [medium] под "
                         "GIGA_MEDIUM_DBG)\n",
                         kRbSlotCap, owe);
        }
    } else {
        // Истаявшие — ЧАСТЬ МАССЫ, поэтому их счёт берётся с того же пака,
        // что закрывает снимок: канон + истаявшие == налитому на каждом
        // применении (часть снимка с долгом несла бы счёт ВПЕРЕДИ канона).
        fadeTotal_ = list[7];
        for (std::size_t k = 0; k < snapCis_.size(); ++k)
            apply_payload(snapCis_[k], snapPages_.data() + k * kPageBytesBack,
                          snapMasks_.data() + k * kMaskBytesBack,
                          snapDigest_[k], snapFlush_[k]);
        const auto snapCells =
            static_cast<std::uint32_t>(snapCis_.size()) + carried;
        if (snapCells > seamSnapMax_) seamSnapMax_ = snapCells;
        snapCis_.clear();
        snapDigest_.clear();
        snapFlush_.clear();
        snapPages_.clear();
        snapMasks_.clear();
        for (std::uint32_t j = 0; j < carried; ++j)
            apply_payload(dir[j], src + static_cast<std::size_t>(j) * kPageBytesBack,
                          msrc + static_cast<std::size_t>(j) * kMaskBytesBack,
                          dig[j], rec.flushCount);
    }
    // ФРОНТИР СТРОИТСЯ ВПЕРЁД МАТЕРИИ (закон владельца 2026-08-27: «в игре
    // ничего не должно зависеть от кадра»). Ленивый путь выше ждёт страницу
    // КАДРАМИ («материя подождёт у границы кадр-два») — скорость фронта
    // через границы клеток зависела от fps (test_cadence_equivalence: 125
    // против 121 кванта на тех же 200 подтиках). Лечение: страницы соседей
    // живых клеток строятся ВПЕРЕДИ материи (радиус и вывод — у
    // kFrontierRadius), стартовую округу раскрывает сам писатель
    // (wake_cells), ленивый путь остаётся фолбэком на экстремальный догон.
    applyLoopMs_ = std::chrono::duration<float, std::milli>(
                       std::chrono::steady_clock::now() - applyLoopT0)
                       .count();
    const auto applyFrontT0 = std::chrono::steady_clock::now();
    if (!liveCis.empty())
        open_frontier(world, mirror, liveCis.data(), liveCis.size());
    applyFrontierMs_ = std::chrono::duration<float, std::milli>(
                           std::chrono::steady_clock::now() - applyFrontT0)
                           .count();
    // ДЕРЖ-РЕШЁТКА 16³ (ход B, matwej.md §9.3): стареем счётчик на 1 после
    // применённого пака и перестемпливаем блоки живых клеток (+ 26 соседей).
    // TTL = chunks + 1 удерживает все блоки при вращении окна (live > 8192).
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
    // ГИСТОГРАММА СОСТАВА live-набора (§63 problems.md, инструмент вопроса 1:
    // «кто эти 8k клеток и почему 108 мокрых не осели в 108 спящих»).
    // Оконная выборка (rb-окно вращается по всему списку — за несколько
    // секунд покрывает всё). Классы — по агрегату сред: СУХАЯ живая клетка
    // ДЕТЕКТОР ЗАСТРЕВАНИЯ (problems.md §72.5) — всегда включён, печатает
    // только при аварии. Раз в 32 применения шва (амортизация: сам скан
    // линеен по живым, а живых бывает десять тысяч).
    //
    // ЧТО СЧИТАЕТСЯ АВАРИЕЙ: колонна вдоль гравитации остаётся ЖИВОЙ, но её
    // передний край не сдвинулся ни на клетку kStuckScans замеров подряд.
    // Живая и неподвижная — это ровно жалоба владельца, и ровно то, чего не
    // видит ни один существующий счётчик: live_count() считает клетки, а не
    // их движение, поэтому зависшая куча выглядит в нём как здоровая работа.
    //
    // Порог 8 замеров = 256 применений шва. Вывод: honest fall у нас идёт не
    // медленнее 1 субвокселя за подтик (Марголус), то есть клетку за 8
    // подтиков; 256 применений — это сотни подтиков, за которые честно
    // падающая материя обязана пройти десятки клеток. Всё, что не сдвинулось
    // за такой срок, стоит, а не «медленно едет».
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
        // Передний край каждой колонны: самая глубокая её живая клетка.
        static std::vector<std::uint8_t> edge(kMacroDim * kMacroDim);
        static std::vector<std::uint8_t> seen(kMacroDim * kMacroDim);
        std::fill(edge.begin(), edge.end(), 0);
        std::fill(seen.begin(), seen.end(), 0);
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
                    key / kMacroDim, static_cast<unsigned>(kStuckScans),
                    kAxisName[depthAxis], static_cast<unsigned>(edge[key]),
                    liveCis.size(), activeTotal_, budget_);
            }
        }
    }
    // (level 0 — щебень/маски без материи сред) против жидкости/газа/смеси;
    // плюс топ z-этажей — водопады шахт видны столбами. Только под флагом.
    if (std::getenv("GIGA_MEDIUM_DBG") != nullptr && !liveCis.empty()) {
        static std::uint32_t applies = 0;
        if (++applies % 128u == 0u) {
            std::uint32_t dry = 0, liq = 0, gas = 0, mixed = 0;
            // ОСЬ ФРЕЙМА, НЕ Z. Закон изотропии (CANON: «x/y/z равноправны,
            // геометрия — фрейм»): «глубина» — это координата вдоль
            // regime_down, а «колонна» — пара оставшихся осей. Печать,
            // прибитая к z и паре xy, верна ровно при NegZ и врёт при семи
            // остальных режимах — а гравитацию этажа задаёт модуль.
            // Найдено владельцем 2026-09-23 по этому самому выводу.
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
        // Закон писателя: материализация — это запись, она меняет свободу
        // материи соседей. Будим клетку И грани — иначе сосед-владелец
        // межклеточных блоков мог уснуть об неписуемую страницу, и обрыв
        // замерзает (тест frontier freeze).
        wake_cells(lazyDirty_.data(), lazyDirty_.size(), world, mirror);
    }
}

void GpuMediumPass::record_substeps(VkCommandBuffer cmd, std::uint32_t n,
                                    const CellStep& downStep,
                                    std::uint64_t substepBase,
                                    const World& world, std::uint32_t frameSlot,
                                    std::uint32_t mirrorFlushGen) {
    (void)world;
    if (!ready()) return;
    const std::uint32_t slot = frameSlot % kMaxFramesInFlight;
    // Пул зеркала сменил буфер (рост по спросу ждал устройство — сеты ничем
    // не заняты): перепривязать биндинг 3 во всех слотах ДО привязки ниже.
    if (mirror_ && mirror_->pool_generation() != poolGen_) {
        VkDescriptorBufferInfo bi{mirror_->page_pool_buffer(), 0, VK_WHOLE_SIZE};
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

    const bool fullClear = actNeedsClear_;
    if (actNeedsClear_) {
        vkCmdFillBuffer(cmd, cellAct_.buffer, 0, VK_WHOLE_SIZE, 0u);
        vkCmdFillBuffer(cmd, counters_.buffer, 0, VK_WHOLE_SIZE, 0u);
        vkCmdFillBuffer(cmd, shadowBits_.buffer, 0, VK_WHOLE_SIZE, 0u);
        // Номер подтика ведёт GPU (снимок шва): стартует с номера
        // вызывающего, и без простоев GPU-нумерация совпадает с прежней
        // CPU-нумерацией substepBase + s бит-в-бит. Пишет поверх полного
        // филла выше — порядок двух трансферов держит барьер между ними.
        {
            VkMemoryBarrier ff{};
            ff.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            ff.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            ff.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &ff, 0,
                                 nullptr, 0, nullptr);
        }
        vkCmdFillBuffer(cmd, counters_.buffer,
                        kCntSubNo * sizeof(std::uint32_t),
                        sizeof(std::uint32_t),
                        static_cast<std::uint32_t>(substepBase));
        VkMemoryBarrier fb{};
        fb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        fb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        fb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &fb,
                             0, nullptr, 0, nullptr);
        actNeedsClear_ = false;
        rbGen_ = 0;
        for (auto& r : rbRing_) r.valid = false;
    }

    // ДВА КАДРОВЫХ СЧЁТЧИКА — ОДНИМ ФИЛЛОМ: uCnt[13] запросы страниц (ход E)
    // и uCnt[14] выданные слоты нагрузки (ход A) лежат рядом СПЕЦИАЛЬНО,
    // чтобы обнуление было одной командой на 8 байт. Оба живут РОВНО КАДР:
    // запросы накапливаются по всем подтикам и вычитываются CPU один раз
    // (apply_readback), слоты раздаёт пак в конце кадра. В run_prepare
    // обнулять нельзя — он идёт КАЖДЫЙ подтик и стирал бы запросы раньше,
    // чем их прочли, а на спокойном кадре не идёт вовсе, и счётчик слотов
    // рос бы через кадры. Indirect-команда uCnt[0..2] не тронута. Свой
    // барьер не нужен: входной inBar ниже несёт TRANSFER_WRITE в
    // srcAccessMask. При fullClear слоты уже обнулены полным клиром, и
    // второй fill был бы перекрывающейся записью без синхронизации.
    static_assert(kCntPackSlots == kCntPageReq + 1,
                  "кадровые счётчики обязаны быть соседями: их обнуляет один "
                  "vkCmdFillBuffer на 8 байт");
    if (!fullClear)
        vkCmdFillBuffer(cmd, counters_.buffer,
                        kCntPageReq * sizeof(std::uint32_t),
                        2 * sizeof(std::uint32_t), 0u);

    // Вход: flush зеркала (трансфер) и прошлые читатели — до компьюта.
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
    c2c.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                        VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    auto barrier = [&]() {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                 VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                             0, 1, &c2c, 0, nullptr, 0, nullptr);
    };

    MediumPush push{};
    // downStep.w = бюджет диспатча (big-judge.md D): читают только
    // move/settle (cell_budgeted), остальным модам поле безразлично.
    lastDown_ = downStep; // фрейм для диагностики — закон изотропии, см. .h
    substepsPending_ += n; // курсор схлопывания шагает по подтикам (ход B)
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
    // Номер подтика ходу и осадке НЕ передаётся: его выдаёт prepare из
    // счётчика GPU (kCntSubNo), и подтик, простоявший под долгом шва, номера
    // не тратит.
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

    // ХОД I (4 Б фронтир): заполняем свежевыделенные страницы на GPU ДО
    // move/settle/raymarch — чтобы uPageIdx никогда не указывал на мусор.
    if (newMirrorFlush && mirror_ && !mirror_->last_fill_cells().empty() &&
        fillBuf_[slot].mapped) {
        const auto& fc = mirror_->last_fill_cells();
        const auto cnt = static_cast<std::uint32_t>(
            std::min<std::size_t>(fc.size(), kFillCap));
        auto* fp = static_cast<std::uint32_t*>(fillBuf_[slot].mapped);
        fp[0] = cnt;
        std::memcpy(fp + 1, fc.data(), cnt * sizeof(std::uint32_t));
        dispatch_2d(kModeFill, cnt);
        barrier();
    }

    // ХОД D (патч занятости от CPU dirty): атомарное обновление битов uOcc
    // без перезаписи соседних GPU-клеток целым uint32-словом.
    bool occDirty = false;
    if (newMirrorFlush && mirror_ && !mirror_->last_occ_patches().empty() &&
        occPatchBuf_[slot].mapped) {
        const auto& op = mirror_->last_occ_patches();
        const auto cnt = static_cast<std::uint32_t>(
            std::min<std::size_t>(op.size(), kOccPatchCap));
        auto* pp = static_cast<std::uint32_t*>(occPatchBuf_[slot].mapped);
        pp[0] = cnt;
        std::memcpy(pp + 1, op.data(), cnt * sizeof(std::uint32_t));
        dispatch_mode(kModeOccPatch, 0, 0, (cnt + 63u) / 64u);
        barrier();
        occDirty = true;
    }

    // ИНЖЕКТ писателей: просто биты в битсет активности (Автомат-2).
    if (!appendPending_.empty() && appendBuf_[slot].mapped) {
        auto* ap = static_cast<std::uint32_t*>(appendBuf_[slot].mapped);
        const auto cnt =
            static_cast<std::uint32_t>(appendPending_.size());
        ap[0] = cnt;
        std::memcpy(ap + 1, appendPending_.data(),
                    cnt * sizeof(std::uint32_t));
        appendPending_.clear();
        dispatch_mode(kModeInject, 0, 0, (cnt + 63) / 64);
        barrier();
    }

    // Подтики (Автомат-2 инкр. 2): prepare (сброс счёта) -> словный гейт
    // (список-однодневка исполнимых из битсета) -> finalize (2D indirect)
    // -> move -> settle. Release умер вместе с ping-pong протоколом. На
    // спокойном кадре (n == 0) не диспатчится ничего: pack показывает
    // список и кванты последнего исполненного подтика.
    for (std::uint32_t s = 0; s < n; ++s) {
        dispatch_mode(kModePrepare, 0, 1, 1);
        barrier();
        dispatch_mode(kModeGate, 0, 0,
                      static_cast<std::uint32_t>(kMacroCells / 32 / 64));
        barrier();
        dispatch_mode(kModeFinalize, 0, 0, 1);
        barrier();
        dispatch_indirect(kModeMove);
        barrier();
        dispatch_indirect(kModeSettle);
        barrier();
        occDirty = true;
    }

    // ХОД D: пересчёт 512 B summary 16³ бриков по 256 KiB uOcc после всех
    // патчей/подтиков кадра — без гонок 1->0 между потоками внутри брика.
    if (occDirty) {
        dispatch_mode(kModeOccSummary, 0, 0,
                      static_cast<std::uint32_t>(
                          VoxelMirror::kBrickSummaryWords));
        barrier();
    }

    // PACK шва: страницы/маски/список живых — в регион кольца, GPU-пассом.
    const auto region = static_cast<std::uint32_t>(rbGen_ % kRbRegions);
    rbRing_[region].valid = true;
    rbRing_[region].flushCount = mirrorFlushGen;
    rbRing_[region].packGen = static_cast<std::uint32_t>(rbGen_);
    // Поколение кольца — паку: вращает окно по списку (хвост не голодает).
    // Все пассы пака берут push-константы КАК ЕСТЬ: params[0] = поколение
    // кольца (из него и подпись региона, и start окна — заголовок обязан
    // назвать то же окно, которое пак только что обошёл), params[3] = регион.
    // Через dispatch_mode звать нельзя: он кладёт в params[0] номер подтика.
    push.params[0] = static_cast<std::uint32_t>(rbGen_);
    ++rbGen_;
    push.params[3] = region;
    auto pack_pass = [&](std::uint32_t mode, std::uint32_t sel) {
        push.params[1] = mode;
        push.params[2] = sel;
        vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(push), &push);
    };
    // 1) Окно списка исполнимых (indirect по счёту гейта) и команда скана —
    //    они не пересекаются ни по чтению, ни по записи.
    pack_pass(kModePack, 0);
    vkCmdDispatchIndirect(cmd, counters_.buffer, 0);
    pack_pass(kModePackArgs, 0);
    vkCmdDispatch(cmd, 1, 1, 1);
    barrier();
    // 2) СНИМОК ШВА: скан меток по всему миру (ноль групп, когда меченых нет)
    //    раздаёт слоты и пишет директорию; затем команда и копия килобайтов.
    pack_pass(kModePackScan, 0);
    vkCmdDispatchIndirect(cmd, counters_.buffer,
                          kCntScanArgs * sizeof(std::uint32_t));
    barrier();
    pack_pass(kModePackArgs, 1);
    vkCmdDispatch(cmd, 1, 1, 1);
    barrier();
    pack_pass(kModePackCopy, 0);
    vkCmdDispatchIndirect(cmd, counters_.buffer,
                          kCntCopyArgs * sizeof(std::uint32_t));
    // 3) ЗАГОЛОВОК ПАКА — ПОСЛЕДНИМ (ход A): счёт увезённых килобайтов и
    //    долг шва известны только когда скан закончен. Один поток, и он
    //    диспатчится ВСЕГДА — пустой список обязан записать «счёт 0» (урок
    //    ЗОМБИ-НОЛЯ: иначе CPU вечно видит последний ненулевой live).
    barrier();
    pack_pass(kModePackHeader, 0);
    vkCmdDispatch(cmd, 1, 1, 1);

    // Выход: пул/классы/маски читают фрагменты и компьюты; регионы шва —
    // хост (фенсовая дисциплина решает готовность). TRANSFER здесь — потому
    // что регион пака сейчас же поедет копией на хостовый этаж.
    VkMemoryBarrier outBar{};
    outBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    outBar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    outBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT |
                           VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                             VK_PIPELINE_STAGE_TRANSFER_BIT |
                             VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &outBar, 0, nullptr, 0, nullptr);

    // ПЕРЕВОЗ РЕГИОНА НА ХОСТ. Копируется РОВНО регион этого кадра, а не весь
    // буфер: пак писал только его, остальные два региона кольца в это время
    // читает процессор — трогать их значило бы гонку с самим собой.
    //
    // Три копии вместо тысяч разрозненных записей шейдера через шину. Цена на
    // дискретной карте — одна DMA-пачка (8.5 МиБ при полном окне, ~1 мс на
    // PCIe 3.0); на едином поле Apple это копия памяти в память на полной
    // пропускной способности, то есть десятки микросекунд. Замер владельца,
    // который это лечит: simphys 53.8 мс при рисовании мира в 1.2 мс.
    //
    // ХОД A СОКРАТИЛ РАЗБОР, НО НЕ ЭТУ КОПИЮ, и это честный остаток, а не
    // недоделка. Нагрузка лежит компактно в слотах [0, carried), и копировать
    // надо было бы ровно их — но CARRIED ЗНАЕТ ТОЛЬКО GPU, а индирект-копии
    // в Vulkan нет: размер vkCmdCopyBuffer пишется при записи команды, когда
    // пак ещё не считал. Два законных выхода, оба — отдельное решение, не
    // попутная правка: (1) CPU пушит БЮДЖЕТ слотов (params.z свободен), пак
    // пишет только slot < бюджета, а остаток держит ЛИПКИЙ БИТ и доезжает
    // следующим кадром — потерь нет по построению, появляется регулятор и
    // его режим насыщения; (2) опустить kRbSlotCap до выведенного §10
    // (p99 live 37 337 × доля изменений 0.31 = 11 574), после чего и окно, и
    // копия станут вровень со спросом. Пока копия полная — на едином поле
    // это десятки микросекунд, и доминанта §3.1 была не здесь, а в разборе.
    const VkDeviceSize pageRegion =
        static_cast<VkDeviceSize>(kRbSlotCap) * kPageBytesBack;
    const VkDeviceSize maskRegion =
        static_cast<VkDeviceSize>(kRbSlotCap) * kMaskBytesBack;
    const VkDeviceSize listRegion =
        static_cast<VkDeviceSize>(kListStride) * sizeof(std::uint32_t);
    const VkDeviceSize off = static_cast<VkDeviceSize>(region);
    const VkBufferCopy pageCopy{off * pageRegion, off * pageRegion, pageRegion};
    const VkBufferCopy maskCopy{off * maskRegion, off * maskRegion, maskRegion};
    const VkBufferCopy listCopy{off * listRegion, off * listRegion, listRegion};
    vkCmdCopyBuffer(cmd, pageDev_.buffer, pageBack_.buffer, 1, &pageCopy);
    vkCmdCopyBuffer(cmd, maskDev_.buffer, maskBack_.buffer, 1, &maskCopy);
    vkCmdCopyBuffer(cmd, listDev_.buffer, listBack_.buffer, 1, &listCopy);
    // КАНАЛ ЗАПРОСА СТРАНИЦЫ (ход E): СЧЁТ И СПИСОК ОДНИМ КАДРОМ. Счёт едет
    // из counters_ в голову хостового буфера, слоты — из своей VRAM-копии
    // сразу за ним: длина от одного кадра при адресах от другого дала бы
    // чтение мусорных слотов. Регион возится целиком (16 КиБ = 0.2% от 8.5
    // МиБ шва): длину CPU узнаёт только из этой же копии, выбирать объём
    // переноса ему нечем, а экономить 16 КиБ ценой второго сабмита — обмен
    // не в ту сторону.
    const VkBufferCopy reqCntCopy{kCntPageReq * sizeof(std::uint32_t), 0,
                                  sizeof(std::uint32_t)};
    const VkBufferCopy reqListCopy{
        0, sizeof(std::uint32_t),
        static_cast<VkDeviceSize>(kPageReqCap) * sizeof(std::uint32_t)};
    vkCmdCopyBuffer(cmd, counters_.buffer, pageReqBack_.buffer, 1,
                    &reqCntCopy);
    vkCmdCopyBuffer(cmd, pageReqDev_.buffer, pageReqBack_.buffer, 1,
                    &reqListCopy);

    // Доставка копии хосту. Без этого барьера чтение из .mapped — гонка,
    // которую фенс НЕ закрывает: фенс говорит «команды исполнены», а видимость
    // записи TRANSFER для хоста обязана быть объявлена отдельно.
    VkMemoryBarrier hostBar{};
    hostBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    hostBar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    hostBar.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hostBar, 0, nullptr,
                         0, nullptr);
}

} // namespace giga::gpu
