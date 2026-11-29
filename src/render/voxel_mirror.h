// GPU mirror of the active floor's voxel truth — stage 1 of the raymarch
// migration (the DDA pass of stage 2 is its first consumer; the GPU field
// engine of [performance.md] §The compute split is the second).
//
// Four device-local SSBOs hold, verbatim, what the CPU sim owns:
//
//   masks     kMacroCells x 64 B    SubMask words. Shaders view them as
//                                   uint[16] per cell — NO shaderInt64, because
//                                   MoltenVK/Metal has no 64-bit integer type.
//   types     kMacroCells x 2 B     CellType — the per-cell uniform material.
//   pageIdx   kMacroCells x 4 B     "sub_material" page slot, kNoPage = uniform.
//   pagePool  ёмкость     x 1 KiB   the SubField page pool, slot-for-slot the
//                                   CPU pool ([world/subfield.h]) so no
//                                   remapping logic exists to go wrong.
//                                   Ёмкость — по спросу, ≤ kPageCap (fit_pool_).
//
// ШОВ ДВУСТОРОННИЙ с 2026-08-24 (CANON S16.3; «ONE-WAY FLOW» умер, как канон
// и обещал): CPU->GPU — писатели ниже; GPU->CPU — мир-автомат двигает материю
// в pagePool, и страницы живых клеток каждый кадр текут НАЗАД байт-копией
// ([render/gpu_medium_pass.h] record_readback/apply_readback, слот-в-слот).
// CPU-вид остаётся каноном same-tick вопросов (коллизия, рейкасты, сейв);
// материя В ПОЛЁТЕ видна ему с отставанием до кадра — допуск канона.
// CPU->GPU released fresh by exactly the seams the sim already publishes:
//
//   * wholesale (floor build / arrival / F9 / teleport)  -> upload_all()
//   * carve ([world/destruct.h] CarveResult::dirtyCells) -> mark_dirty()
//   * (двери — МОГИЛА 2026-08-28; новая система придёт со своим дренажом)
//   * any future grid mutator owes the same debt the carve table in
//     [destruct.md] already states. (The cellular sandpile module that used to
//     be named here was deleted 2026-08-10: 1492 lines, zero reachable.)
//
// Dirty cells are re-uploaded as byte ranges (64 B mask + 2 B type + 4 B page
// index + 1 KiB page when mixed) through a per-frame staging window — so the
// render-side cost of destruction is O(dirtied cells), never a rescan. That is
// the entire point of the migration: mass destruction by hundreds of NPCs is
// bandwidth (64 B/cell), not a 2.1 M-cell rebuild.
//
// Overflow is honest ("no silent caps"): dirty cells that do not fit this
// frame's staging window stay queued for the next frame, and a page demand past
// the pool's ceiling logs loudly while the affected cells fall back to their
// uniform CellType on the GPU side only.
#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "render/vk_buffer.h"
#include "render/vk_common.h" // kMaxFramesInFlight
#include "world/types.h"      // kMacroCells, kSubVoxels

namespace giga {
class World;
}

namespace giga::gpu {

struct VulkanDevice;

class VoxelMirror {
public:
    // Mirrors SubField<T>::kNoPage — asserted equal in the .cpp.
    static constexpr std::uint32_t kNoPage = 0xFFFFFFFFu;
    // Page-pool capacity, slots. **768 MiB** at 1 KiB per page.
    //
    // MEASURED, not guessed (2026-08-06, floor 0, Release): the padic sandwich
    // gives almost every cell a floor material and a different ceiling material,
    // so the cell is genuinely non-uniform and earns a page. A pristine floor
    // holds **689,958** pages = 706 MB. The old cap of 65,536 (64 MiB) was
    // therefore oversubscribed **10.5x**, and the overflow was not academic:
    // `upload_all` clamped `poolPages_` to the cap and handed every cell past it
    // `kNoPage`, so **90.5% of the floor rendered as flat uniform CellType** —
    // all the sub-voxel carving the generator emitted, invisible. It printed
    // `[mirror] page pool OVERFLOW` on every single run and nobody read it.
    //
    // 786,432 slots = exactly 768 MiB, ~14% headroom over the measured need.
    // Affordable by contract: [performance.md] budgets the GPU as "effectively
    // unlimited - draw AND compute", and this host reports a 16 GiB heap.
    // Transient cost is higher than resident: `upload_via_staging` allocates a
    // staging buffer the size of the payload, so a full snapshot peaks at
    // ~706 MB device + ~706 MB host-visible before the staging buffer is freed.
    //
    // 690k pages is NOT a defect to design away — it is what the design costs. A
    // cell genuinely holds 8^3 material atoms, and the sandwich genuinely gives it
    // a floor of one material and a ceiling of another, so the page is honest. An
    // earlier revision of this comment proposed promoting common combinations
    // ("concrete floor + plaster ceiling") to their own CellType so the cell would
    // read uniform. That idea is WRONG and is recorded here so nobody revives it:
    // CellTypes are a finite vocabulary and sub-voxel combinations are not, so it
    // hardcodes an arbitrary subset of mixes and breaks the moment a surface chips
    // — which is the entire premise of a floor built from destructible atoms.
    //
    // The page COUNT is therefore correct and this cap simply has to cover it. What
    // was actually oversized was the ENCODING on disk, and that was fixed where it
    // belonged: the floor snapshot run-length-encodes pages now ([save.h] v2), 736
    // -> 125 MB and 6.6 -> 1.3 s, with the material model untouched.
    // 1048576 -> 4194304 (2026-08-17, решение владельца): 4 GiB пула — «не со
    // всем его же спорить»; кап больше не может переполниться ни при каком
    // контенте (превышает даже все-клетки-смешанные), цена — резидентные
    // 4 GiB на 16-GiB куче, что владелец счёл приемлемым. Громкий OVERFLOW-лог
    // остаётся на месте как исторический сторож формата.
    // 4194304 -> 4194303 (2026-09-13): МИНУС ОДНА СТРАНИЦА, и это не косметика.
    // Пул биндится ЦЕЛИКОМ одним storage buffer (raymarch_pass.cpp: range =
    // kPoolBytes), а 4194304 x 1 КиБ = 4 294 967 296 = ровно 2^32 байта.
    // maxStorageBufferRange у NVIDIA/AMD/Intel = 4 294 967 295 — ровно на
    // ОДИН байт меньше. Значит на каждом десктопном драйвере привязка была
    // вне спеки, а чтение пула из шейдера — UB; MoltenVK на маке это
    // проглатывал, поэтому дефект восемь месяцев жил невидимым и всплыл
    // первым же виндовым билдом (стим-аудит B4, [markoaudit/plans/
    // steam-readiness.md]). Одна страница возвращает привязку в спеку
    // (4 294 966 272 байта) и НЕ трогает исходный вывод капа: он и так брался
    // с запасом «превышает даже все-клетки-смешанные» против измеренных ~690k
    // страниц — шесть порядков запаса не замечают вычета единицы.
    // 4194303 -> kMacroCells (2026-09-30, решение владельца): кап СТАНОВИТСЯ
    // ВЫВОДОМ, а не назначением (S11). Вывод в одну строку: по S16.9 страница
    // существует ⟺ клетка неоднородна, клеток ровно kMacroCells = 128^3 =
    // 2 097 152, значит страниц НЕ МОЖЕТ БЫТЬ БОЛЬШЕ ЧЕМ КЛЕТОК. Это та самая
    // граница, которую решение 2026-08-17 уже назвало словами
    // («превышает даже все-клетки-смешанные»), только взяло вдвое больше неё:
    // 4194303 — это 2.0x НЕДОСТИЖИМОГО максимума, и та половина не могла быть
    // занята ни при каком контенте.
    //
    // Что меняется от затягивания:
    //  * пул 4 ГиБ -> ровно 2 ГиБ (2 097 152 x 1 КиБ = 2^31 байт), то есть
    //    привязка уходит ДАЛЕКО от maxStorageBufferRange = 4 294 967 295,
    //    вокруг которого крутится вся история выше. Зазор был ОДИН байт, стал
    //    2 ГиБ, и вычет «минус одна страница» больше ничего не держит — кап
    //    снова круглое выводимое число, а не 4194303;
    //  * громкий OVERFLOW-лог (voxel_mirror.cpp) перестаёт быть «историческим
    //    сторожем формата» и становится СТОРОЖЕМ ИНВАРИАНТА: переполниться
    //    теперь можно ровно тогда, когда страниц стало больше, чем клеток, то
    //    есть когда аллокатор потёк. Это готовый прибор течи (§76.5: 1000
    //    страниц/с в живой игре) — он кричит на причину, а не на симптом;
    //  * замеренный спрос: свежий этаж 689 958 страниц, slot5 после
    //    схлопывания призраков 934 381 — запас к 2 097 152 больше двукратного,
    //    при минспеке «дискретка 8+ ГБ» 2 ГиБ пула проходят с запасом
    //    (остальное зеркало 182 МиБ + medium-пасс 42 МиБ + светосетка 128 МиБ).
    //
    // 2026-11-29 — ПУЛ ПО СПРОСУ (решение владельца, problems.md §89.5 п.4).
    // kPageCap остаётся ПОТОЛКОМ ИНВАРИАНТА, а не размером: резидентным пул
    // держит ровно столько, сколько просит этаж. Замер на вершине того дня:
    // падик 770 513 страниц (752 МиБ), хрущи 40 846 (40 МиБ), блейм 23 468
    // (23 МиБ) — при пуле 2048 МиБ на любом этаже, то есть стартовый этаж
    // переплачивал в 50 раз, а «0,66–0,89 ГиБ на этаж» из плана устарели.
    // Закон ёмкости — fit_pool_ (voxel_mirror.cpp), вывод там же: степень
    // двойки над спросом, рост удвоением, без сжатия за сессию.
    static constexpr std::uint32_t kPageCap =
        static_cast<std::uint32_t>(kMacroCells);

    static constexpr std::size_t kMaskBytesPerCell = 64;                    // 8x uint64
    static constexpr std::size_t kPageBytes = kSubVoxels * sizeof(std::uint16_t);
    static constexpr std::size_t kMasksBytes = kMacroCells * kMaskBytesPerCell;
    static constexpr std::size_t kTypesBytes = kMacroCells * sizeof(std::uint16_t);
    static constexpr std::size_t kPageIdxBytes = kMacroCells * sizeof(std::uint32_t);
    // Per-cell classification byte:
    //   bits 0..1: 0 empty / 1 full / 2 partial / 3 partial + medium matter
    //   bit 2 (kClassLightPass): >= 1 solid (masked) sub-voxel passes light
    //   (kMatLightPass != 0 — glass / neon / air). Shadows skip uPageIdx +
    //   uPagePool when (cls & kClassLightPass) == 0.
    static constexpr std::uint8_t kClassBaseMask = 0x03u;
    static constexpr std::uint8_t kClassLightPass = 1u << 2;
    static constexpr std::size_t kClassBytes = kMacroCells;

    // ХОД D (matwej.md §9.2, §9.4): 256 КиБ битовая занятость с переплётом по
    // брикам 8³ (16×16×16 = 4096 бриков; каждый брик = 512 клеток = 16 u32 =
    // 64 Б кеш-линия) + 512 Б верхний уровень summary 16³ (128 u32) в одном SSBO.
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

    // Кап батча одного флеша для Хода I (4 Б pageIdx + kModeFill) и Хода D
    // (kModeOccPatch): гарантирует, что uPageIdx на GPU никогда не укажет на
    // незаполненную страницу и что буферы патчей не переполнятся.
    static constexpr std::uint32_t kMaxFillPerFlush = 131072u;
    static constexpr std::uint32_t kMaxOccPatchPerFlush = 131072u;
    // kFluidBytes/fluid_ УМЕРЛИ (чистка 2026-08-24): fluid-поле вычищено,
    // воду двигает и рисует мир-автомат её собственными атомами.
    // The "stain" SubField ([world/stain.h]): same paged mirror as
    // sub_material. GPU pages are RGBA8 (512 x 4 B) so the shader indexes one
    // u32 per atom; the CPU's 3 B atoms are repacked during upload. Stains are
    // painted, never load-bulk, so the pool is smaller than sub_material's.
    // NOT covered by verify() yet — the repack has no CPU twin to memcmp.
    static constexpr std::uint32_t kStainPageCap = 16384u; // 32 MiB
    static constexpr std::size_t kStainPageBytes = kSubVoxels * 4;
    static constexpr std::size_t kStainIdxBytes = kMacroCells * sizeof(std::uint32_t);
    static constexpr std::size_t kStainPoolBytes = kStainPageCap * kStainPageBytes;
    // Per-frame dirty staging window; остаток очередь довозит следующими
    // кадрами. ВЫВОД ПЕРЕПИСАН (К5-C9, 2026-08-26): прежняя проза выводила
    // 12 МиБ из «клетки + целый fluid-образ», а fluid вырезан 2026-08-24.
    // Честный вывод: худший разовый потребитель — вход на этаж/массовый
    // карв; окно = ~10k dirty-клеток за кадр (10240 x (1 КиБ страница +
    // 64 Б маски + типы/классы) ~ 11.3 МиБ) — измеренный вход падика
    // проходит за 2-3 кадра, что и наблюдалось при 12 МиБ до чистки.
    static constexpr std::size_t kStagingBytes = 12u * 1024u * 1024u;

    bool init(VulkanDevice& dev);
    void destroy();
    bool ready() const { return ready_; }

    // Full snapshot of `world` into EVERY mirrored buffer (there are eight, not
    // the four this line said for as long as the mirror had four). Own one-shot submit +
    // fence wait — a load-screen moment (floor build/arrival/load), never a
    // per-frame call. Clears the dirty queue: everything is fresh.
    bool upload_all(const World& world);

    // МАШИННЫЙ вход (лифт, лифт-лимб 2 2026-11-07): begin льёт всё, КРОМЕ
    // пула страниц, а индекс страниц кладёт ТЁМНЫМ (сплошь kNoPage —
    // частичная клетка рендерится своим однородным типом; происходит это ЗА
    // ЗАКРЫТЫМИ СТВОРКАМИ, видеть некому). Пул обжитого этажа (904 МиБ,
    // 925600 страниц) прежде уезжал ОДНИМ куском кадра SwapUpload — теперь
    // кусками kBulkStagingBytes, по одному вызову upload_entry_step() на
    // кадр WaitFresh; последний шаг кладёт настоящий индекс. Страницы,
    // родившиеся/мутировавшие ПОЗЖЕ begin, чинит обычный flush по dirty —
    // контракт «любой мутатор сетки должен dirty» уже записан в шапке.
    // Пока entry_upload_pending():
    //   * drain_wakes НЕ зовётся (очередь честно несёт) — инжект сред не
    //     смеет читать недолитые страницы; створки и так ждут пустую
    //     очередь, так что цепочка «пул -> пробуждения -> створки» выходит
    //     даром, закон дверей не тронут;
    //   * flush и verify пропускаются (dirty-очередь несёт, гейты у
    //     вызывающих).
    // Дев-швы (console ft / --floor / F9) остаются на синхронном
    // upload_all — это прибор; upload_all сам гасит pending (опт свежее
    // любого хвоста).
    bool upload_entry_begin(const World& world);
    bool upload_entry_step(const World& world);
    bool entry_upload_pending() const { return entryPending_; }

    // ЗЕРКАЛО ДЕРЖИТ ЭТОТ МИР ЦЕЛИКОМ: последняя оптовая заливка была с него,
    // и хвост пула уже лёг. Только при этом автомату сред можно читать зеркало,
    // а писателям — класть в него клетки. Вопрос появился с поездкой на лифте:
    // активный слой публикуется раньше, чем зеркало перезаливается (между ними
    // несколько кадров свопа), и всё это время зеркало несёт ПОКИНУТЫЙ этаж.
    // Автомат, шагавший по нему с будильником нового этажа, двигал чужую
    // материю, а обратный шов клал её байты в новый мир: биты маски над
    // воздухом — стены, которых нет (замер 2026-11-12: после двух поездок 9–15
    // тыс. таких битов, а с фронтиром рождения, который дал новому этажу
    // страницы воздуха вокруг подвижной материи, — 46–72 тыс.).
    bool holds(const World& world) const {
        return held_ == &world && !entryPending_;
    }

    // Queue macro cells (flat macro_index values) for the next flush(). Dedup'd
    // against a bitset, so feeding the same cell twice a frame costs nothing.
    void mark_dirty(const std::uint32_t* cells, std::size_t n);

    // Ход I (matwej.md §9.4): лёгкая пометка для свежематериализованных
    // страниц фронтира (4 Б pageIdx/клетку вместо 1102 Б). Клетка, уже
    // стоящая в полном dirty_ (или помеченная mark_dirty позже), идёт полным
    // путём; для остальных flush грузит только pageIdx и публикует ci в
    // last_fill_cells() для kModeFill в GpuMediumPass.
    void mark_page_idx_dirty(const std::uint32_t* cells, std::size_t n);

    // Record this frame's dirty-cell copies into `cmd` — call OUTSIDE the render
    // pass, before begin_pass. Reads the fresh bytes from `world`; consumed
    // cells leave the queue, overflow stays queued.
    void flush(VkCommandBuffer cmd, std::uint32_t frameIndex, const World& world);

    // --mirror-verify: read every buffer back and memcmp against the CPU truth.
    // Queue-idles on a fence per buffer — a diagnostic, never a frame-path call.
    // Returns true when every mirrored buffer matches bit-exactly. `fluid_` was
    // missing from this comparison until 2026-08-06 — the same present-in-upload,
    // absent-from-verify split that [problems.md] section 7 blames for the white
    // pixels. Stain pages are still uncovered: their GPU form is a repack, so
    // there is no CPU twin to memcmp.
    bool verify(const World& world);

    // HUD stats.
    std::uint32_t last_flush_cells() const { return lastFlushCells_; }

    // ПОКОЛЕНИЯ ЗАПИСИ/ДОСТАВКИ на клетку (баг «дыра заросла», 2026-08-26):
    // окно стейджинга возит остаток следующими кадрами, и пак автомата,
    // записанный между CPU-записью и её ДОСТАВКОЙ на GPU, несёт до-записи
    // состояние — применять его назад нельзя. flush_gen — счётчик флешей
    // (клок кадров); write_pending — запись ещё в очереди; upload_gen —
    // флеш, доставивший последнюю запись.
    std::uint32_t flush_gen() const { return flushGen_; }
    bool write_pending(std::uint32_t ci) const {
        return markGen_[ci] > uploadGen_[ci];
    }
    std::uint32_t upload_gen(std::uint32_t ci) const { return uploadGen_[ci]; }
    std::uint32_t last_flush_bytes() const { return lastFlushBytes_; }
    std::uint32_t dirty_backlog() const { return static_cast<std::uint32_t>(dirty_.size()); }
    std::uint32_t idx_dirty_backlog() const { return static_cast<std::uint32_t>(idxDirty_.size()); }
    std::uint32_t pages_in_pool() const { return poolPages_; }
    // Ёмкость пула по спросу (страниц) и её байты — диапазон привязки пула.
    std::uint32_t pool_capacity() const { return poolCap_; }
    std::size_t pool_bytes() const {
        return static_cast<std::size_t>(poolCap_) * kPageBytes;
    }
    // Растёт на каждую замену буфера пула: потребитель, привязавший пул в свой
    // дескриптор (раймарч, автомат), сверяет его ДО записи кадра и
    // перепривязывает. Замена ждёт GPU, поэтому к тому моменту ни один сет не
    // занят кадром в полёте.
    std::uint32_t pool_generation() const { return poolGen_; }
    bool page_overflowed() const { return pageOverflow_; }
    const std::vector<std::uint32_t>& last_fill_cells() const { return lastFillCells_; }
    const std::vector<std::uint32_t>& last_occ_patches() const { return lastOccPatches_; }

    // Buffer handles for the raymarch pass's descriptor set.
    VkBuffer masks_buffer() const { return masks_.buffer; }
    VkBuffer types_buffer() const { return types_.buffer; }
    VkBuffer page_index_buffer() const { return pageIdx_.buffer; }
    VkBuffer page_pool_buffer() const { return pagePool_.buffer; }
    VkBuffer class_buffer() const { return classes_.buffer; }
    VkBuffer occ_buffer() const { return occ_.buffer; }
    VkBuffer stain_index_buffer() const { return stainIdx_.buffer; }
    VkBuffer stain_pool_buffer() const { return stainPool_.buffer; }

    // Теневой сет ([ddalight.md]): masks + class для DDA-луча giga_shadow в
    // РАСТРОВЫХ пассах (тела/пропсы) — только занятость, без материалов.
    // Владелец буферов владеет и их дескрипторами; raymarch держит свой
    // полный сет отдельно, как и раньше.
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
    // Ёмкость под спрос `want` страниц; keep — сохранить содержимое (рост
    // посреди игры: GPU-копия старого пула), иначе оптовая заливка следом.
    bool fit_pool_(std::size_t want, bool keep);
    std::uint32_t pool_ceiling_pages_() const;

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
    VulkanBuffer staging_[kMaxFramesInFlight];
    // ОПТОВЫЙ СТЕЙДЖИНГ — свой, не кадровый (§80, 2026-09-24). До этого
    // upload_via_staging создавал буфер ПОЛНОГО размера на каждый вызов: для
    // пула страниц обжитого этажа это аллокация host-visible на ~954 МБ,
    // memcpy гигабайта, копия гигабайта и освобождение гигабайта — 3593 мс на
    // входе и транзиентный пик в два гигабайта. Теперь возим кусками через
    // постоянный буфер.
    //
    // РАЗМЕР — вывод, не выбор: крупнейшая заливка это пул страниц, у обжитого
    // этажа ~1 ГБ, и цена складывается из memcpy (пропорционален объёму,
    // куском не правится) плюс round-trip на кусок (submit + фенс, единицы мс
    // на MoltenVK). 64 МиБ дают ≤16 round-trip'ов на такую заливку — их доля
    // падает ниже memcpy, — а резидентная цена остаётся мелочью против одних
    // только масок в 128 МиБ. Кадровый staging_ переиспользовать НЕЛЬЗЯ: его
    // может читать ещё не завершённый flush кадра.
    static constexpr std::size_t kBulkStagingBytes = 64u * 1024u * 1024u;
    VulkanBuffer bulkStaging_;

    VkCommandPool oneShotPool_ = VK_NULL_HANDLE;
    VkCommandBuffer oneShotCmd_ = VK_NULL_HANDLE;
    VkFence oneShotFence_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout shadowSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool shadowPool_ = VK_NULL_HANDLE;
    VkDescriptorSet shadowSet_ = VK_NULL_HANDLE;

    // Dirty queue: dedup bitset (kMacroCells bits = 256 KiB) + the cell list.
    std::vector<std::uint64_t> dirtyBits_;
    std::vector<std::uint32_t> dirty_;
    // Lightweight pageIdx-only queue (Move I) + per-flush outputs for GpuMediumPass.
    std::vector<std::uint64_t> idxDirtyBits_;
    std::vector<std::uint32_t> idxDirty_;
    std::vector<std::uint32_t> lastFillCells_;
    std::vector<std::uint32_t> lastOccPatches_;

    // Reused per-flush region scratch (no per-frame allocation after warmup).
    std::vector<VkBufferCopy> maskCopies_;
    std::vector<VkBufferCopy> typeCopies_;
    std::vector<VkBufferCopy> idxCopies_;
    std::vector<VkBufferCopy> poolCopies_;
    std::vector<VkBufferCopy> classCopies_;
    std::vector<VkBufferCopy> stainIdxCopies_;
    std::vector<VkBufferCopy> stainPoolCopies_;
    // Общая часть оптовой заливки (upload_all и машинный begin): маски,
    // типы, classify+классы, индекс (тёмный или настоящий), сброс пятен.
    // Пул страниц — ЗА вызывающим: upload_all льёт его тут же одним куском,
    // машинный вход — кадрами через upload_entry_step.
    bool upload_wholesale_(const World& world, bool darkIdx);
    // Reused expectation scratch for upload_all/verify's pageIdx image.
    std::vector<std::uint32_t> idxScratch_;
    std::vector<std::uint8_t> classScratch_;
    std::vector<std::uint32_t> occScratch_;
    std::vector<std::uint8_t> stainRepack_;

    std::uint32_t lastFlushCells_ = 0;
    std::uint32_t flushGen_ = 1u;             // клок флешей (1/кадр; >=1 чтобы первый флеш отличался от 0)
    std::vector<std::uint32_t> markGen_;      // flushGen_ на момент записи
    std::vector<std::uint32_t> uploadGen_;    // flushGen_ доставившего флеша
    std::uint32_t lastFlushBytes_ = 0;
    std::uint32_t poolPages_ = 0;
    std::uint32_t poolCap_ = 0;      // ёмкость буфера пула, страниц
    std::uint32_t poolGen_ = 0;      // поколение буфера пула (pool_generation)
    std::uint32_t poolOverflowLogs_ = 0; // сколько раз крикнул о потолке
    std::uint32_t overflowEvents_ = 0;
    bool pageOverflow_ = false;

    // Машинный вход: пул в полёте (см. upload_entry_begin).
    bool entryPending_ = false;
    const World* held_ = nullptr; // чей мир лежит в зеркале (holds)
    std::size_t entryPoolOff_ = 0;  // байт пула уже уехало
    std::uint32_t entryFrames_ = 0; // кадров-шагов — для строки прибора
    double entryStepMs_ = 0.0;      // суммарная цена шагов, мс
};

} // namespace giga::gpu
