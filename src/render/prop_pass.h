// prop_pass.h — GPU-instanced arbitrary mesh pass.
//
// Renders the mesh catalog for TWO sets of instances — static props and
// dynamic bodies (MeshSet below) — each (set, mesh) pair as one indirect draw
// over its RANGE of a single shared instance buffer. One pipeline for both:
// prop.vert + prop.frag (step 2в — one look for every mesh, like the world).
//
// Who decides what is drawn: GpuCullPass (frustum + fog + torus wrap) and
// ONLY GpuCullPass. This pass stores everything the floor submitted (up to
// the root cap) and hands ranges to the culler; it never drops by insertion
// order. The old per-shape kMaxPropInstances=4096 did exactly that — silent
// insertion-order cuts BEFORE visibility ran, so a floor with 13k instances
// lost 2.5k ceiling lamp shades at random ("light without a shade").
//
// Integration:
//   1. Call init() once after VulkanDevice and the cube pipeline layout are up.
//   2. Call add_instance() / clear_instances() to populate the static set;
//      the body collector ([render/body_instances.h]) refills the dynamic
//      set every frame through add_dynamic() / clear_dynamic().
//   3. Before the render pass, call upload_instances(frame) and run
//      GpuCullPass::record_cull per range (kMeshRangeCount of them).
//   4. Inside the render pass, after the world draw, call record() once per
//      set with the same push constants the world pass received.
#pragma once

#include <vulkan/vulkan.h>
#include <array>
#include <bit>
#include <cstdint>
#include <vector>

#include "render/material_textures.h"   // CubePush (shared push-constant block)
#include "render/prop_mesh.h"
#include "render/vk_buffer.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h" // kMaxFramesInFlight

namespace giga::gpu {

// Root cap for prop instances — TOTAL across all shapes, not per shape.
// Owner's decision 2026-08-18 ([markoaudit/plans/light-perf.md], CANON S11
// root caps): kRootProps = 2^17. Derivation: the buffer must hold the whole
// floor's static skin (падик measures ~13k meshes + antourage), headroom to
// the owner's "на всё по 100к" round-up; buffer size follows from the cap,
// not the other way around: 131072 × sizeof(PropInstance)=64 B = 8 MiB per
// frame copy (src + culled ⇒ 4 × 8 MiB at 2 frames; 48→64 B: yaw→quat 11-30).
// Visibility is GpuCullPass's job; overflowing this cap is reported out loud
// (the light-grid overflowDropped_ pattern), never silently.
static constexpr uint32_t kRootPropInstances = 1u << 17; // 131072

// ДВА НАБОРА ОДНОГО БУФЕРА ([markoaudit/plans/bodies.md] «Одна система мешей»,
// шаг 2). Статика — кэш пропов этажа, пересобирается на смену набора. Динамика —
// тела, собираются каждый кадр сборщиком [render/body_instances.h]. Каталог
// мешей, экземпляр, отсечение GpuCullPass — общие; у набора свой корневой кап
// (две НАЗВАННЫЕ статьи, не одна слитая) и свой крик переполнения. Диапазон —
// пара (набор, меш): номер `set * kMeshCount + mesh`. Меш — номер каталога
// ([ecs/mesh_catalog.h], генератор tools/gen_mesh_pack.py, И5): первые номера —
// процедурные формы (PropShape), за ними — части моделей.
enum class MeshSet : uint8_t { Static = 0, Dynamic = 1 };
inline constexpr int kMeshSetCount = 2;
inline constexpr int kMeshRangeCount = kMeshCount * kMeshSetCount;
constexpr int mesh_range(MeshSet set, int mesh) {
    return static_cast<int>(set) * kMeshCount + mesh;
}
constexpr int range_mesh(int range) { return range % kMeshCount; }
constexpr int range_set(int range) { return range / kMeshCount; }

// КОРНЕВОЙ кап системы тел — статья ДИНАМИЧЕСКОГО набора (решение владельца
// 2026-09-05, caps-to-canon шаг 3; до шага 2 «Одной системы мешей» жил в
// анонимном пространстве имён снесённого `BodyPass`). С 2026-11-25 (И1б эпика тел, CANON
// S28) он не назначен, а ВЫВЕДЕН снизу вверх из статей ниже; с И2 (2026-11-26)
// живое тело тоже рисуется частями, и кап — 2^17. Память: 2^17 × 64 Б
// (PropInstance) × (исходный + отобранный) × 2 кадра в полёте = 32 МиБ
// host-visible (GPU в этом дереве — не дефицит, AGENTS «CPU is the only scarce
// resource»). Переполнение кричит вслух (S11, [prop_pass.cpp] add_dynamic).
//
// ---- ВЫВОД ПЕРЕПИСАН 2026-11-06 (F1, пузырь рагдоллов, matwej.md §17.2),
//      ПЕРЕВЁРНУТ 2026-11-25 (тело из семи частей), АКТОРЫ ЧАСТЯМИ 2026-11-26 ----
//
// ПРЕЖНИЙ ВЫВОД БЫЛ `kAwakeMeasured(4096) × kSleepMultiplier(8)`, где 4096 —
// ЗАМЕР одновременно бодрых тел (0.96 мс/тик, ragdoll.md, sim_bench
// kBodies=4096), а ×8 — «сотни активны, тысячи живут». Он устарел, когда под
// пузырём присутствия ([sim/presence.h], потребитель `ragdolls:chains`)
// физика перестала быть ограничителем, и кап стал вопросом РЕНДЕРА и памяти:
// ВЫВОД — ОТ ТОГО, ЧТО РИСУЕТСЯ, А НЕ ОТ ТОГО, ЧТО РЕШАЕТСЯ.
//   * 4096 акторов — КОНТРАКТ владельца (§16 решение 5). С И2 актор
//     рисуется не одним боксом, а частями своего плана (`BodyParts`,
//     [ecs/components.h]);
//   * 7168 застывших трупов — потолок F1 (§17.2 «до ~7000»), СОХРАНЁН
//     решением плана тел: потолок есть обещание игре, а части — подробность
//     формы;
//   * части на тело — самая длинная форма data/prop_forms.csv
//     (`kMaxFormSegs`; рендер `src/game` не видит, число держит гейт
//     `source_rules`), одна и та же у живого и у мёртвого: план тела один;
//   * кап — ближайшая степень двойки над суммой, а её остаток — ЗАПАС НА
//     ПРОПЫ И ПРОЧИЕ ТЕЛА, названная статья. До 2026-11-25 остатка не было
//     вовсе: при четырёх частях и акторах-боксах сумма ровно закрывала 2^15.
inline constexpr std::uint32_t kActorContract = 4096;        // §16 решение 5 — контракт
inline constexpr std::uint32_t kFrozenCorpseCeiling = 7168;  // F1, §17.2 — сохранён
inline constexpr std::uint32_t kPartsPerBody = 7;            // гуманоид, prop_forms.csv
inline constexpr std::uint32_t kMaxBodies = std::bit_ceil(
    (kActorContract + kFrozenCorpseCeiling) * kPartsPerBody); // = 131072
inline constexpr std::uint32_t kPropReserve =
    kMaxBodies - (kActorContract + kFrozenCorpseCeiling) * kPartsPerBody;
static_assert(kMaxBodies == (1u << 17) && kPropReserve == 52224,
              "кап инстансов = степень двойки над (контракт акторов + потолок "
              "трупов) × части на тело, остаток — запас на пропы. Разошлось — "
              "правили одно число из трёх, и проза вывода выше стала ложью "
              "(CANON S11)");

// Ёмкость статьи набора — по номеру набора.
constexpr uint32_t mesh_set_cap(MeshSet set) {
    return set == MeshSet::Static ? kRootPropInstances : kMaxBodies;
}

class PropPass {
public:
    PropPass()  = default;
    ~PropPass() { destroy(); }
    PropPass(const PropPass&)            = delete;
    PropPass& operator=(const PropPass&) = delete;

    // `pipelineLayout` is borrowed from MaterialTextures (same push-constant block).
    // `shaderDir` must contain prop.vert.spv and prop.frag.spv.
    bool init(VulkanDevice* dev, VkPipelineLayout pipelineLayout,
              VkRenderPass renderPass, const char* shaderDir);

    // Submit STATIC instances for the next record() call. Refused only past
    // the ROOT cap (total across shapes) — and that refusal is printed, with
    // numbers.
    void add_instance(PropShape shape, const PropInstance& inst);
    void clear_instances();

    // DYNAMIC set (bodies), refilled every frame by the body collector
    // ([render/body_instances.h]). `mesh` is a catalog number
    // ([ecs/mesh_catalog.h]); one past the catalog is skipped. Its own
    // article, kMaxBodies: false = the article is full, the refusal shouts
    // once, and the caller stops.
    bool add_dynamic(std::uint16_t mesh, const PropInstance& inst);
    void clear_dynamic();

    // Cut the ranges of BOTH sets over the shared buffer and memcpy every
    // range into instance_buffer(frameIndex) at its offset. Call once per
    // frame BEFORE record_cull / record(). Range starts are aligned so they are
    // legal SSBO descriptor offsets (minStorageBufferOffsetAlignment). It also
    // reads back what the culler let through the LAST time this frame slot ran
    // (culled_count) — the slot's fence has been waited, the numbers are final.
    void upload_instances(uint32_t frameIndex);

    // Record one SET's draws into `cmd` (the static set and the dynamic set sit
    // in their own GPU-timer brackets, bodies first as ever). Both sets bind
    // the SAME pipeline (prop.vert + prop.frag): one look for every mesh, the
    // world's ACES tone map included — owner's decision 2026-12-01, step 2в of
    // [markoaudit/plans/bodies.md]. Until then bodies shaded with cube.frag
    // (ACES) and statics with prop.frag (no tone map), so a detached prop
    // changed tone on the hop from the static set to the dynamic one.
    void record(VkCommandBuffer cmd, uint32_t frameIndex,
                const CubePush& push, MeshSet set,
                VkDescriptorSet lightGridSet = VK_NULL_HANDLE,
                VkDescriptorSet shadowSet = VK_NULL_HANDLE,
                VkDescriptorSet lookSet = VK_NULL_HANDLE);

    void destroy();
    bool ready() const { return pipeline_ != VK_NULL_HANDLE; }

    uint32_t last_draw_count() const { return lastDrawCount_; }
    uint32_t instance_count(int s) const { return static_cast<uint32_t>(cpuInst_[s].size()); }
    uint32_t total_instance_count() const { return totalInst_; }
    uint32_t dynamic_count() const { return dynTotal_; }
    // Instances of `set` that survived the GPU cull, read back from the
    // indirect commands kMaxFramesInFlight frames late (0 on the CPU path).
    uint32_t culled_count(MeshSet set) const {
        return lastCulled_[static_cast<int>(set)];
    }
    const PropMesh& mesh(int s) const { return meshes_[s]; }

    // Ranges over the shared buffers, valid after upload_instances(). `r` is a
    // range number (mesh_range); for the static set it equals the mesh.
    uint32_t     range_count(int r) const { return rangeCount_[r]; }
    VkDeviceSize range_offset_bytes(int r) const {
        return static_cast<VkDeviceSize>(rangeBase_[r]) * sizeof(PropInstance);
    }

    VkBuffer instance_buffer(uint32_t f) const { return instBuf_[f].buffer; }
    VkBuffer culled_instance_buffer(uint32_t f) const { return culledInstBuf_[f].buffer; }
    VkBuffer indirect_cmd_buffer(int r, uint32_t f) const { return indirectCmdBufs_[r][f].buffer; }
    void set_use_gpu_culling(bool enable) { useGpuCulling_ = enable; }
    bool use_gpu_culling() const { return useGpuCulling_; }

    std::vector<vec3> get_prop_positions(PropShape shape) const {
        std::vector<vec3> positions;
        const auto& insts = cpuInst_[static_cast<std::size_t>(shape)];
        for (const auto& inst : insts) {
            positions.push_back(inst.origin);
        }
        return positions;
    }

    // get_terminal_positions REMOVED ([jirnyak.md] section 18/20).
    // Sim + HUD must use game::collect_interactable_positions /
    // game::find_nearest_interactable / game::interaction_step. PropPass is a
    // passive GPU skin -- it must not be the source of truth for terminals.

private:
    bool create_pipeline(VkPipelineLayout layout, VkRenderPass rp,
                         const char* shaderDir);
    // Recompute rangeBase_/rangeCount_ of both sets from their CPU lists.
    void compute_ranges();
    // Cut one set's ranges inside its own region [regionBase, +cap).
    void cut_set(MeshSet set,
                 const std::array<std::vector<PropInstance>, kMeshCount>& lists,
                 uint32_t regionBase);

    // NOTE: tests/suite_props.inl mirrors this member prefix (through
    // cpuInst_) via a layout-compatible inspector — keep the order.
    VulkanDevice*    dev_ = nullptr;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_ = VK_NULL_HANDLE;

    // The whole mesh catalog, by number ([ecs/mesh_catalog.h]).
    std::array<PropMesh, kMeshCount> meshes_;

    // CPU-side instance lists, rebuilt each frame before upload. Grouped by
    // mesh (the draw needs contiguous per-mesh ranges) but capped only in
    // TOTAL by kRootPropInstances. Statics use the procedural numbers only.
    std::array<std::vector<PropInstance>, kMeshCount> cpuInst_;
    uint32_t totalInst_ = 0;
    // Instances refused because the ROOT cap was full, since the last clear.
    // Reported out loud — a silent drop reads as "the floor has this much
    // dressing" when it does not ([antourage.md] GPU ceilings). The totals go
    // out once per rebuild, on the first frame that cuts ranges.
    uint32_t overflowDropped_ = 0;
    bool overflowReported_ = false;

    // DYNAMIC set: per-shape lists refilled every frame, its own count and
    // its own shout; drawn with the same pipeline as the static set.
    std::array<std::vector<PropInstance>, kMeshCount> dynInst_;
    uint32_t dynTotal_ = 0;
    bool dynOverflowWarned_ = false;

    // Ranges over the shared instance buffer, in instances, by range number
    // (mesh_range). The static set lives in [0, kRootPropInstances), the
    // dynamic set in [kRootPropInstances, + kMaxBodies).
    std::array<uint32_t, kMeshRangeCount> rangeBase_{};
    std::array<uint32_t, kMeshRangeCount> rangeCount_{};
    // Range starts must be legal SSBO bind offsets: multiples of
    // lcm(minStorageBufferOffsetAlignment, sizeof(PropInstance)) — expressed
    // here in instances. Computed in init() from the device limit.
    uint32_t alignInstances_ = 1;

    // ONE shared instance buffer per frame in flight (src + culled), sized by
    // the two articles together. Per range only the indirect command remains.
    std::array<VulkanBuffer, kMaxFramesInFlight> instBuf_;
    std::array<VulkanBuffer, kMaxFramesInFlight> culledInstBuf_;
    std::array<std::array<VulkanBuffer, kMaxFramesInFlight>, kMeshRangeCount> indirectCmdBufs_;
    // What each frame slot's last upload handed the culler, per range — the
    // readback of that slot's indirect commands is only meaningful for ranges
    // that were culled then (an empty range's command is never written).
    std::array<std::array<uint32_t, kMeshRangeCount>, kMaxFramesInFlight> cutCount_{};
    std::array<uint32_t, kMeshSetCount> lastCulled_{};

    uint32_t lastDrawCount_ = 0;
    bool useGpuCulling_ = false;
};

} // namespace giga::gpu

// ---- ЗАКОН СТЕПЕНИ ДВОЙКИ У КОРНЕВОГО КАПА ПРОПОВ -------------------------
// Второй из пяти корневых капов CANON S11 (пропы 131072 итого). Шапка файла
// выше рассказывает, как умер пер-шейповый `kMaxPropInstances = 4096` —
// «silent truncation by insertion order». Корневой кап пришёл ему на замену и
// записан как `1u << 17`, то есть степенью двойки ПО ФОРМЕ ЗАПИСИ. Форма
// записи гейтом не является.
#include "core/po2.h"

GIGA_PO2(giga::gpu::kRootPropInstances);
GIGA_PO2(giga::gpu::kMaxBodies);
