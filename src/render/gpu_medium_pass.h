// МИР-АВТОМАТ (CANON S16) — двигатель материи над зеркалом VoxelMirror.
//
// GPU-часть — shaders/medium_sim.comp (Margolus-блоки IN-PLACE в каноническом
// pagePool: живой брик = страница sub_material, отдельного пула нет — см.
// шапку шейдера). Этот класс владеет:
//
//   * CPU live-набором — какие клетки диспатчатся. Спящая материя не стоит
//     НИЧЕГО ни на одном процессоре (S16.1): пустой live-набор = ноль
//     диспатчей, страницы осевшей материи остаются каноническим форматом
//     зеркала и рендерятся даром.
//   * Протоколом пробуждения: писатели (sphere, карв, эмиттеры) будят клетки;
//     автомат репортит активность (ActOut: изменение / касание +октанта /
//     материя у грани / кванты), CPU будит соседей и усыпляет тихие клетки.
//     Пробуждение обязано РАСКРЫТЬ страницу в CPU-каноне (ensure_page +
//     mark_dirty зеркала): GPU не умеет выделять страницы, а автомат пишет
//     только в страницы.
//   * Тактом НЕ владеет: подтики считает вызывающий от сим-тиков (решение
//     владельца 2026-08-24: подтик = каждый 4-й сим-тик, 31.25 Гц — падение
//     0.25 м × 31.25 = 7.8 м/с; детерминизм и пауза бесплатно, потому что
//     стоят сим-часы — стоит материя).
//
// ЧЕСТНОСТЬ ЧТЕНИЯ АКТИВНОСТИ: ActOut читается без фенса, с отставанием до
// кадра в полёте. Рваное слово даёт лишний wake (безвреден — заснёт) или
// пропущенный changed (quiet++ ложно); порог сна в 16 подтиков делает ложный
// сон статистически безобидным, а соседи будят обратно. Точный шов GPU→CPU
// с фенсом — инкремент 3 (осевшие брики в CPU-канон), не этот класс.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "world/floor_awaken.h" // kHoldGridCells — размер держ-решётки 16³
#include "world/types.h" // kMacroCells — битсет очереди пробуждений
#include <unordered_set>
#include <vector>
#include <vulkan/vulkan.h>

#include "core/math.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h" // kMaxFramesInFlight — регионы обратного шва
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::gpu {

struct VulkanDevice;
class VoxelMirror;

// Зеркало Push в shaders/medium_sim.comp.
struct alignas(16) MediumPush {
    ivec4 downStep; // xyz = regime_down фрейма
    // x = поколение кольца (пассы пака: подпись и фаза окна); ход и осадка
    // его не читают — номер подтика ведёт GPU (kCntSubNo). y = режим,
    // z = селектор (команды пака), w = индекс региона шва.
    std::uint32_t params[4];
};
static_assert(sizeof(MediumPush) == 32, "MediumPush layout must be 32 bytes");

class GpuMediumPass {
public:
    // Обратный шов, фенсовая дисциплина (детали у полей ниже): регионов на
    // один больше, чем кадров в полёте; запись кадра F применяется на топе
    // кадра F + kRbRegions — раньше её исполнение не гарантировано, и слот
    // нёс бы страницу чужой клетки (урок «мешанины» 2026-08-24).
    static constexpr std::uint32_t kRbRegions = kMaxFramesInFlight + 1;
    static constexpr std::uint32_t kRbSlotCap = 8192;

    // КАНАЛ ЗАПРОСА СТРАНИЦЫ (ход E, matwej.md §9.4/§10) — второй, НЕЗАВИСИМЫЙ
    // от пака путь доставки страницы: GPU кладёт в список адрес клетки, в
    // которую материя уже упёрлась, CPU раскрывает её в начале кадра МИМО
    // вращающегося окна пака. Лечит живой баг «рабл застывает в пустоте»:
    // при total > окна клетка попадает под фронтир раз в ceil(total/окна)
    // кадров, а материя идёт 1 субвоксель/подтик и через kSleepSubsteps
    // тихих подтиков УСЫПАЕТ — и больше её не будит никто.
    //
    // КАП — ВЫВОД: голодать может только ПОВЕРХНОСТЬ материи, не её объём
    // (атом в глубине стоит на уже раскрытых страницах, упирается ровно
    // передний слой). Замер §10: p99 live = 37 337 клеток, максимум
    // 62 919 ≈ куб 40³, ОДНА его грань = 40² = 1600 клеток < 4096, запас
    // 2.5× к ХУДШЕМУ замеренному фронту. Переполнение не теряет события:
    // предикат отказа повторяется каждый подтик, пока страницы нет, а CPU
    // читает канал каждый кадр ⇒ цена переполнения — ЛАТЕНТНОСТЬ, а не
    // потеря (§10: «теряется только латентность» — поэтому ни кольца с
    // отметкой потери, ни повтора на следующем кадре тут нет). Размер
    // буферов: 4096 × 4 Б = 16 КиБ, 0.2% от 8.5 МиБ шва.
    //
    // ВЫРАЖЕНИЕМ ОТ kRbSlotCap, А НЕ ЛИТЕРАЛОМ: мост -D несёт в GLSL ровно
    // те числа, которые CMakeLists парсит из этого хедера, и третья копия
    // «4096» в шейдере разъехалась бы с этой МОЛЧА (дефект К1-12). Та же
    // строка стоит в [shaders/medium_sim.comp] (kPageReqCap), источник один.
    static constexpr std::uint32_t kPageReqCap = kRbSlotCap / 2;
    // Капы Хода I (4 Б фронтир -> kModeFill) и Хода D (CPU occ-патчи ->
    // kModeOccPatch): синхронизированы с VoxelMirror::kMax*PerFlush.
    static constexpr std::uint32_t kFillCap = 131072u;
    static constexpr std::uint32_t kOccPatchCap = 131072u;
    // Слоты КАДРОВЫХ счётчиков в counters_ (свободными остались 6 и 7).
    // Соседство обязательно: обнуляются одним vkCmdFillBuffer на 8 байт, и
    // в record_substeps это закреплено static_assert'ом.
    static constexpr std::uint32_t kCntPageReq = 13;   // запросы страниц (E)
    static constexpr std::uint32_t kCntPackSlots = 14; // меченых за кадр (A)
    // СНИМОК ШВА (2026-12-02) — зеркало констант [shaders/medium_sim.comp]:
    // номер подтика ведёт GPU (стоявший подтик номера не тратит), его
    // стартовое значение кладёт CPU при полном клире счётчиков.
    static constexpr std::uint32_t kCntSubNo = 7;
    static constexpr std::uint32_t kCntScanArgs = 20; // indirect скана пака
    static constexpr std::uint32_t kCntCopyArgs = 24; // indirect копии пака
    static constexpr std::uint32_t kCounterWords = 32;

    // Порог сна: 16 тихих подтиков = 0.51 с на 31.25 Гц. Сон — НАБЛЮДЕНИЕ
    // планировщика («ни одного свопа»), правило о нём не знает (чистый
    // Марков, закон владельца 2026-08-24). Спят: осевший щебень, запертая в
    // породе вода, интерьер глубокой воды (нет пары с воздухом — нет ходов).
    // ПОВЕРХНОСТЬ открытой лужи диффундирует и живёт вечно — осознанная
    // цена («всё равно же GPU»): live растёт с ПОВЕРХНОСТЬЮ материи, не с
    // объёмом.
    static constexpr std::uint32_t kSleepSubsteps = 16u;

    GpuMediumPass() = default;
    ~GpuMediumPass() { destroy(); }
    GpuMediumPass(const GpuMediumPass&) = delete;
    GpuMediumPass& operator=(const GpuMediumPass&) = delete;

    bool init(VulkanDevice* dev, const char* shaderDir,
              const VoxelMirror& mirror);
    void destroy() noexcept;
    bool ready() const noexcept { return pipeline_ != VK_NULL_HANDLE; }

    // Писатель разбудил клетки (flat macro-индексы): источники ложатся в
    // ДЕДУП-ОЧЕРЕДЬ С ПЕРЕНОСОМ (битсет по kMacroCells — клетка стоит в
    // очереди один раз). Раскрытие граней (×7), материализация фронтира и
    // инжект происходят в drain_wakes — порцией под бюджет кадра, остаток
    // честно ПЕРЕНОСИТСЯ, не выбрасывается. До 2026-08-27 всё сверх
    // kAppendCap за кадр молча терялось (будильник этажа терял ~86%
    // пробуждений), а фронтир на всю пачку разом давал разовый
    // 18-миллионный проход — хитч.
    void wake_cells(const std::uint32_t* cells, std::size_t n, World& world,
                    VoxelMirror& mirror);

    // Дренаж очереди пробуждений: порция источников под бюджет
    // инжект-буфера (kAppendCap touch-ей с гранями), фронтир — только
    // порции. Звать раз в кадр ПЕРЕД voxelMirror.flush (страницы фронтира
    // обязаны уехать этим же кадром) и до record_substeps. Бит-идентичность
    // каденса держится, пока пачка писателя укладывается в бюджет кадра
    // (стенды под капом); суб-степовый инжект — отдельное решение владельца.
    void drain_wakes(World& world, VoxelMirror& mirror);

    // Раскрыть страницы вокруг клеток БЕЗ пробуждения (фронтир впереди
    // материи, закон «ничего не зависит от кадра» 2026-08-27): радиус и его
    // вывод — kFrontierRadius в .cpp. Зовут писатель (wake_cells) и шов
    // (apply_readback); пустые страницы в живой список не входят.
    void open_frontier(World& world, VoxelMirror& mirror,
                       const std::uint32_t* cells, std::size_t n);

    // Применить готовый (по фенсовой дисциплине) регион шва в CPU-канон:
    // СПИСОК живых клеток пришёл ИЗ РЕГИОНА (его собрал pack-пасс GPU —
    // CPU-протокола диспетчеризации не существует, решение владельца
    // 2026-08-24). ДВА ПРОХОДА С ХОДА A (§9.4): по окну списка —
    // liveCis фронтиру, приборы и ленивая материализация (4 Б на клетку);
    // по ДИРЕКТОРИИ НАГРУЗКИ — все изменившиеся с прошлого пака клетки мира,
    // им страницы и маски memcpy слот-в-слот, агрегаты пересчитываются.
    // СНИМОК ШВА (2026-12-02): нагрузка пака — снимок GPU на один момент;
    // снимок не влез в kRbSlotCap — пак несёт ДОЛГ, автомат стоит, а части
    // копятся здесь и ложатся в канон разом, на паке без долга. Канон
    // поэтому никогда не видит полснимка: атом, ушедший из A в B, приезжает
    // в обе клетки одним применением. Звать в
    // начале кадра, ДО сим-писателей. changedMasks — клетки с реально
    // изменившейся маской (нав-долг вызывающего; судья связности сюда НЕ
    // подключён — ход автомата не может осиротить статику по закону
    // опоры S20.5, см. [world/destruct.h] detach_judge_cells).
    // `changedPages` (2026-12-01) — клетки, где сменился МАТЕРИАЛ атомов при
    // неизменной маске или вместе с ней (текучее сдвинулось): долг поля
    // излучателей, когда светящаяся подвижная материя есть в словаре. С
    // `litNow` (материал излучателя клетки по мнению поля, 0 — не светит)
    // в долг идут лишь клетки, где полю есть что менять: новая страница несёт
    // излучатель (пометка пака) или поле считает клетку светящейся; без него
    // — все клетки со сменившимся материалом.
    void apply_readback(World& world, VoxelMirror& mirror,
                        std::vector<std::uint32_t>* changedMasks = nullptr,
                        std::vector<std::uint32_t>* changedPages = nullptr,
                        const CellType* litNow = nullptr);

    // Смена слоя/этажа: GPU-список указывает в старый мир — гасим всё
    // (счётчики и биты обнулит клир на ближайшем record).
    void clear_live() noexcept {
        appendPending_.clear();
        wakeQueue_.clear();
        std::fill(wakeBits_.begin(), wakeBits_.end(), 0ull);
        // Предупреждения — ПО-ЭТАЖНО, не раз за процесс: молчащий после
        // первого раза кап неотличим от здорового (аудит 2026-08-27).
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
        // Канал запроса страницы: счётчик GPU обнулит клир counters_ на
        // ближайшем record, а ХОСТОВУЮ голову гасим здесь — иначе первый
        // кадр нового этажа раскрыл бы округу клеток УЕХАВШЕГО мира. Копия
        // прошлого этажа, застигнутая в полёте, безвредна: раскрытая не по
        // делу страница стоит памяти, а не правды (клетку она не меняет).
        if (pageReqBack_.mapped)
            *static_cast<std::uint32_t*>(pageReqBack_.mapped) = 0u;
        pageReqAsked_ = 0;
        pageReqTaken_ = 0;
        pageReqPages_ = 0;
        pageReqFrames_ = 0;
        lastPatchFlushGen_ = 0xFFFFFFFFu;
        for (auto& r : rbRing_) r.valid = false;
        // Части снимка уехавшего этажа в канон нового не ложатся, а счёт
        // стоявших подтиков GPU начнёт с нуля вместе с клиром счётчиков.
        snapCis_.clear();
        snapDigest_.clear();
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

    // Записать n подтиков GPU-петли (inject -> [prepare, move, settle] x n)
    // + pack шва. Вне рендер-пасса, ПОСЛЕ voxelMirror.flush(); frameSlot =
    // renderer.currentFrame — слот append-буфера (буфер прошлого кадра GPU
    // ещё может читать).
    void record_substeps(VkCommandBuffer cmd, std::uint32_t n,
                         const CellStep& downStep, std::uint64_t substepBase,
                         const World& world, std::uint32_t frameSlot,
                         std::uint32_t mirrorFlushGen);

    // КАНАЛ ЗАПРОСА СТРАНИЦЫ — прибор (ход E §10). Числа за этаж: сколько
    // запросов GPU подал (ПОЛНЫЙ счётчик, до капа), сколько CPU взял,
    // сколько страниц этим раскрыл и сколько кадров канал был непуст. В
    // норме все нули — список пуст, и цена кадра ровно ноль. Читают
    // печать шва и пин test_page_request_channel.
    std::uint64_t page_req_asked() const noexcept { return pageReqAsked_; }
    std::uint64_t page_req_taken() const noexcept { return pageReqTaken_; }
    std::uint64_t page_req_pages() const noexcept { return pageReqPages_; }
    std::uint32_t page_req_frames() const noexcept { return pageReqFrames_; }

    // КУРСОР СХЛОПЫВАНИЯ ОДНОРОДНЫХ СТРАНИЦ — прибор (ход B, matwej.md §9.3).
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

    // Очередь пробуждений ещё несёт остаток — «этаж не допробужен».
    // Читает лифт: двери кабины ждут пустой очереди (решение владельца
    // 2026-08-27 — лавина будильника этажа целиком уходит за закрытые
    // двери бесшовной загрузки; суб-степовый инжект не нужен по построению).
    bool wakes_pending() const noexcept { return !wakeQueue_.empty(); }

    // СНИМОК ШВА — доигрыш. Подтики, простоявшие под долгом шва, номера не
    // тратят, и вызывающий обязан выдать их заново (каденс S16.3: эволюция —
    // функция номера подтика, а не нарезки кадров). Возвращает стоявшие с
    // прошлого вызова и обнуляет счёт; приходят с лагом кольца.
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

    // Числа для печати каждый прогон (S11) — с лагом фенсового кольца.
    std::uint32_t live_count() const noexcept { return lastCount_; }
    // ОГОВОРКА БЮДЖЕТА: uCnt[8] суммируют только ИСПОЛНЕННЫЕ в подтик
    // клетки — при live > budget метрика занижена в ~stride раз (полная
    // ≈ quanta × ceil(live/budget)). Потребители — только диагностика.
    std::uint32_t live_quanta() const noexcept { return lastQuanta_; }

    // БЮДЖЕТНЫЙ ДИСПАТЧ: клетка исполняется с p = budget/активные
    // (стохастический закон, [medium_sim.comp] cell_budgeted; знаменатель —
    // АКТИВНЫЕ биты, не исполнимые с гало — гало душило этаж втрое жирнее
    // закона). 0 = без бюджета. ДЕФОЛТ 2^17 — решение владельца 2026-09-02
    // («бюджетов не жалко ради блага», ближайшая к 100k степень двойки
    // сверху): из стенда bitmask_stand 2М исполнений ≈ 7.3 мс/подтик на
    // M2 Pro => 131072 ≈ 0.46 мс/подтик ≈ 3.7 мс/кадр при ПОЛНОМ насыщении
    // — потолок закона «fps не зависит от live»; обычный этаж-водопад
    // (актив ~10-15k) живёт p=1, замедленная съёмка остаётся только на
    // катастрофах >131k активных. GIGA_MEDIUM_BUDGET — A/B-ручка.
    static constexpr std::uint32_t kBudgetDefault = 131072u;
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

    // БИТСЕТ АКТИВНОСТИ (эпик «Автомат-2», medium-bitmask.md) — нервная
    // система автомата: словный гейт пересобирает из него список-однодневку
    // исполнимых клеток каждый подтик. Аксессоры — только для гейт-сверки
    // test_bitset_execution («список == дилатация битсета» после idle).
    VkBuffer active_bits_buffer() const noexcept { return shadowBits_.buffer; }
    VkBuffer exec_list_buffer() const noexcept { return listA_.buffer; }
    VkBuffer counters_buffer() const noexcept { return counters_.buffer; }

private:
    bool create_buffers() noexcept;
    bool create_descriptors(const VoxelMirror& mirror) noexcept;
    bool create_pipeline(const char* shaderDir) noexcept;
    // Канал запроса страницы (ход E §10): вычитать список, раскрыть округу
    // названных клеток МИМО окна пака. Зовётся первым делом в
    // apply_readback — то есть в начале кадра, до сим-писателей. В норме
    // список пуст и функция уходит на первой проверке.
    void drain_page_requests(World& world, VoxelMirror& mirror);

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
    std::vector<std::uint32_t> appendPending_;
    std::uint32_t lastPatchFlushGen_ = 0xFFFFFFFFu;
    // ПРИБОР ФРОНТИРА (перф-заход 2026-09-23): цена раскрытия округи за этаж
    // — мс и страниц. Печатается, когда очередь будильника допита: «сколько
    // стоил транзиент входа» одним числом, а не догадкой. Сброс — clear_live().
    double frontierMs_ = 0.0;
    std::uint64_t frontierPages_ = 0;
    std::uint64_t frontierProbes_ = 0;
    // Очередь пробуждений с переносом + битсет «уже в очереди» (256 КиБ).
    std::vector<std::uint32_t> wakeQueue_;
    std::vector<std::uint64_t> wakeBits_ =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    // Битсет «округа клетки уже раскрыта» (256 КиБ): скан R=6 = 2197 проб,
    // и open_frontier звался на всё окно каждый кадр — 4-8 мс при 85-100%
    // повторной работы (замер 2026-08-30). Скан идемпотентен, страницы сами
    // не исчезают (схлопыватели — CPU-писатели, их wake-путь раскрывает
    // округу записи заново по своим клеткам) — раз на клетку за этаж
    // достаточно, набор страниц по таймлайну подтиков не меняется
    // (пин test_cadence_equivalence). Сброс — clear_live().
    // ФРЕЙМ ПОСЛЕДНЕГО ПРОГОНА — для диагностики, и это не удобство, а закон
    // изотропии: «вниз» у нас одно из ВОСЬМИ значений GravityRegime, и ни одна
    // ось не особенная. Разбор живого набора «слоями z и колоннами xy» (как он
    // печатался до 2026-09-23) читается верно ровно при NegZ и врёт при всех
    // прочих. Пишется в record_substeps, читается только печатью.
    CellStep lastDown_{0, 0, -1};

    // ДЕТЕКТОР ЗАСТРЕВАНИЯ (problems.md §72.5). Ловит жалобу «материя живая,
    // но никуда не едет»: по каждой КОЛОННЕ вдоль гравитации помнит
    // координату переднего края и сколько замеров подряд она не менялась.
    // Печатает ТОЛЬКО при аварии — поэтому включён всегда, а не под флагом:
    // событие редкое, условное и разрушается наблюдением вблизи (владелец:
    // «не могу подлететь — она сразу активизируется»), значит прибор обязан
    // работать, пока игрока рядом НЕТ.
    // Ключ колонны — пара ПОПЕРЕЧНЫХ осей фрейма, не xy: ось выводится из
    // regime_down (§73, закон изотропии).
    std::vector<std::uint8_t> colEdge_ =
        std::vector<std::uint8_t>(kMacroDim * kMacroDim, 0);
    std::vector<std::uint8_t> colStill_ =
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
    // ХОД B (matwej.md §9.3–§9.4): держ-решётка 16³ (4096 байт) + кольцевой
    // курсор схлопывания однородных страниц по подтикам.
    std::array<std::uint8_t, kHoldGridCells> holdGrid_{};
    std::size_t collapseCursor_ = 0;
    std::uint64_t substepsPending_ = 0;
    std::vector<std::uint32_t> collapseDirty_;
    std::uint64_t collapseScannedTotal_ = 0;
    std::uint64_t collapseMatTotal_ = 0;
    std::uint64_t collapseStainTotal_ = 0;
    std::uint32_t budget_ = kBudgetDefault; // бюджет диспатча (см. set_budget)

    // Обратный шов (фенсовое кольцо kRbRegions): страницы/маски/СПИСОК
    // регионов пишет pack-пасс GPU — CPU только читает готовые.
    //
    // ДВА ЭТАЖА, а не один, и это лечение виндового замера. Раньше pack-пасс
    // писал ПРЯМО в host-visible буферы: на едином поле Apple это бесплатно,
    // а на дискретной карте host-visible без device-local — системная память
    // за PCIe, и шейдер долбил в неё по записи на клетку. Замер владельца
    // (RTX 3080, 2026-09-14): simphys 53.8 мс при рисовании мира в 1.2 мс,
    // кадр 101 мс, окно шва при этом ПОЛНОЕ (8415 живых > 8192 слотов) —
    // то есть 8 МиБ через шину каждый кадр, врассыпную.
    //
    // Теперь шейдер пишет в *Dev_ (настоящая VRAM), а на хост регион кадра
    // уезжает ОДНОЙ vkCmdCopyBuffer — пачкой DMA вместо тысяч разрозненных
    // записей. Хостовая половина просится КЭШИРУЕМОЙ
    // ([vk_buffer.h] create_host_readback): её читает процессор, а чтение из
    // write-combining памяти — вторая половина того же замера.
    VulkanBuffer pageDev_;  // цель pack-пасса: VRAM
    VulkanBuffer maskDev_;
    VulkanBuffer listDev_;
    VulkanBuffer pageBack_; // приёмник копии: хост, кэшируемый
    VulkanBuffer maskBack_;
    // Регион списка: 16 u32 заголовка + ОКНО СКАНИРОВАНИЯ (kRbSlotCap ci
    // живых, 4 Б на клетку — их читает фронтир и приборы) + ДИРЕКТОРИЯ
    // НАГРУЗКИ (kRbSlotCap ci, по слоту страницы/маски — ход A). Нагрузку
    // возят только изменившиеся с прошлого пака клетки ВСЕГО мира (скан
    // пака), директория говорит кто где.
    VulkanBuffer listBack_;
    // КАНАЛ ЗАПРОСА СТРАНИЦЫ (ход E) — те же ДВА ЭТАЖА и по той же причине:
    // шейдер пишет в VRAM, на хост регион уезжает одной копией. Кольца
    // регионов у канала НЕТ и фенсовая дисциплина ему не нужна: гонка
    // чтения с копией в полёте стоит либо кадр латентности (запрос
    // приедет следующим), либо дубль (CPU его отсеет по paged) — ровно
    // поэтому канал не возит страниц, только адреса.
    VulkanBuffer pageReqDev_;  // kPageReqCap слотов ci, цель шейдера
    VulkanBuffer pageReqBack_; // [0] = счёт из uCnt[13], дальше слоты
    struct RbRecord {
        bool valid = false;
        // Счётчик ФЛЕШЕЙ ЗЕРКАЛА на момент записи пака (клок кадров зеркала,
        // флеш до пака): гейт свежести сравнивает пак с ДОСТАВКОЙ CPU-записи
        // — гейт от записи ломался остатком окна стейджинга («дыра
        // заросла», 2026-08-26: пак между записью и её доставкой нёс
        // до-карвное состояние и воскрешал атомы).
        std::uint32_t flushCount = 0;
        std::uint32_t packGen = 0; // ВРЕМЕННО: ожидаемый ген в header[2]
    };
    RbRecord rbRing_[kRbRegions];
    std::uint64_t rbGen_ = 0;
    bool actNeedsClear_ = true;

    std::uint32_t lazyTotal_ = 0; // ленивые материализации шва (диагноз)
    std::unordered_set<std::uint32_t> seamSeen_, seamLazy_; // GIGA_POUR
    std::uint32_t listTotal_ = 0;   // честный размер списка до окна пака
    std::uint32_t fadeTotal_ = 0;   // истаявшие одиночки (закон 2026-08-25)
    // АКТИВНЫЕ биты на момент пака (слот 9 заголовка; зомби-класс мёртв
    // инкрементом 2): отношение live/active = цена гало «+7», active —
    // честный знаменатель p бюджета. Печать в [medium]/[medium-dbg].
    std::uint32_t activeTotal_ = 0;
    std::uint32_t dryLiveTotal_ = 0;
    // Прибор канала запроса страниц (ход E), за этаж — сброс в clear_live().
    std::uint64_t pageReqAsked_ = 0;  // полный счётчик GPU (до капа)
    std::uint64_t pageReqTaken_ = 0;  // сколько адресов CPU реально взял
    std::uint64_t pageReqPages_ = 0;  // страниц раскрыто по этим адресам
    std::uint32_t pageReqFrames_ = 0; // кадров с непустым списком

public:
    // СОСТАВ med_apply (замер по добру владельца 2026-08-30, §63: куда
    // уходят 11 мс шва — прежде чем трогать run_move). Значения ПОСЛЕДНЕГО
    // применения; [prof] в main.cpp кладёт мс в кольца и печатает свод.
    float apply_loop_ms() const noexcept { return applyLoopMs_; }
    float apply_frontier_ms() const noexcept { return applyFrontierMs_; }
    std::uint32_t apply_window() const noexcept { return applyWindow_; }
    // ХОД A (§9.4): сколько клеток окна реально привезли КИЛОБАЙТ. Отношение
    // carried/window — та самая доля полезного, которую прибор
    // med-apply-mix мерил снаружи по copied (11% при окне 548-627, 17-31%
    // при полном окне 8192). Теперь её называет сам шов.
    std::uint32_t apply_carried() const noexcept { return applyCarried_; }
    // Номер применённого пака: потребитель, которому нужно «по одному числу
    // НА ПАК» (кольцо med_carried для решения о капе окна, §10), обязан
    // сверять seq, а не читать каждый кадр — иначе один пак весит в
    // статистике столько кадров, сколько он пролежал последним.
    std::uint32_t apply_seq() const noexcept { return applySeq_; }
    std::uint32_t apply_cmp_only() const noexcept { return applyCmpOnly_; }
    std::uint32_t apply_copied() const noexcept { return applyCopied_; }
    // Знак изменения масок последним apply_readback (CANON S16.10): битов
    // встало (рыхлое улеглось) и погасло (рыхлое ушло с места).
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
    // СНИМОК ШВА: части снимка, увезённые паками с долгом, ждут здесь пака
    // без долга и ложатся в канон вместе с ним (см. apply_readback). Гейт
    // свежести судит каждую часть по флешу СВОЕГО пака — snapFlush_.
    std::vector<std::uint32_t> snapCis_;
    std::vector<std::uint32_t> snapDigest_; // слово разбора страницы на часть
    std::vector<std::uint8_t> snapPages_;
    std::vector<std::uint8_t> snapMasks_;
    std::vector<std::uint32_t> snapFlush_;
    std::uint32_t frozenSeen_ = 0;   // последний счёт стоявших из заголовка
    std::uint64_t frozenOwed_ = 0;   // стоявшие, ещё не отданные вызывающему
    std::uint64_t frozenTotal_ = 0;  // стоявших за этаж (прибор)
    std::uint32_t seamWaitFrames_ = 0;
    std::uint32_t seamSnapMax_ = 0;
    bool seamWaitWarned_ = false;
    std::uint32_t wakeCarryEvents_ = 0; // рейт-лимит строки wake carry
};

} // namespace giga::gpu
