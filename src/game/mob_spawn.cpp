#include "game/mob_spawn.h"

#include <numeric>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_mesh_table.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/fast_travel.h"
#include "game/npc_ref.h"
#include "game/settle.h"
#include "game/tier.h"
#include "game/wander.h"
#include "sim/physics.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/surface.h"
#include "world/world.h"

namespace giga::game {

namespace {

vec3 tier_color(std::uint8_t tier, std::uint32_t jitterKey) {
    constexpr std::size_t kHues = 6;
    static const vec3 kTierHue[kHues] = {
        {0.30f, 0.26f, 0.22f}, // Trash  — near-black; chaff should barely register
        {0.42f, 0.30f, 0.18f}, // Light  — dark olive
        {0.56f, 0.26f, 0.15f}, // Medium — dark rust
        {0.68f, 0.14f, 0.13f}, // Heavy  — deep blood
        {0.90f, 0.31f, 0.36f}, // Elite  — signal red
        {1.00f, 0.58f, 0.52f}, // Boss   — red-shifted near-white, unmistakable
    };
    vec3 c = kTierHue[static_cast<std::size_t>(tier) * kHues / 256u];
    std::uint32_t h = hash_u32(jitterKey);
    float j = (static_cast<float>(h & 0xFFu) / 255.0f - 0.5f) * 0.14f;
    return vec3{clamp01(c.x + j), clamp01(c.y + j), clamp01(c.z + j)};
}

// деление, а не умножение на 0.0005: 600 / 2000 даёт тот же float, что литерал 0.30f
vec3 mob_half_extents(const MobDef& def) {
    const float halfXy = static_cast<float>(def.widthMm) / 2000.0f;
    return vec3{halfXy, halfXy, static_cast<float>(def.heightMm) / 2000.0f};
}

MobKind mob_row_by_tier(std::uint8_t floorTier, std::uint32_t roll,
                        std::uint32_t fitWidthMm, std::uint32_t fitHeightMm) {
    auto weight = [&](const MobDef& def) -> std::uint32_t {
        return def.widthMm <= fitWidthMm && def.heightMm <= fitHeightMm
                   ? tier_match(def.tier, floorTier)
                   : 0u;
    };
    std::uint32_t total = 0;
    for (const MobDef& def : kMobTable) total += weight(def);
    if (total == 0) return MobKind::Count;
    roll %= total;
    for (const MobDef& def : kMobTable) {
        const std::uint32_t w = weight(def);
        if (roll < w) return static_cast<MobKind>(def.kind);
        roll -= w;
    }
    return MobKind::Count;
}

vec3 place_foot(const World& world, Place at) {
    const std::size_t cell = place_cell(at);
    const int atom = place_atom(at);
    const int c[3] = {static_cast<int>(cell % kMacroDim),
                      static_cast<int>(cell / kMacroDim % kMacroDim),
                      static_cast<int>(cell / kMacroDim / kMacroDim)};
    const int a[3] = {atom % kSubDim, atom / kSubDim % kSubDim,
                      atom / kSubDim / kSubDim};
    const CellStep d = regime_down(world.gravity().effective_regime());
    const float down[3] = {static_cast<float>(d.x), static_cast<float>(d.y),
                           static_cast<float>(d.z)};
    float m[3];
    for (int i = 0; i < 3; ++i)
        m[i] = static_cast<float>(c[i]) * kCellSize +
               (static_cast<float>(a[i]) + 0.5f + 0.5f * down[i]) * kVoxelSize;
    return vec3{m[0], m[1], m[2]};
}

// headHash — на голову: общий хеш стаи дал бы всей комнате один цвет и один такт удара
Entity emplace_mob(Registry& reg, LayerId layer, MobKind kind,
                   const MobDef& def, const vec3& pos, std::uint32_t headHash,
                   std::uint8_t packId, std::uint64_t tick) {
    const vec3 half = mob_half_extents(def);
    const std::uint16_t hp = def.hp;

    Entity e = reg.create();
    Transform tr;
    tr.pos = pos;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{half});
    if (!has_flag(def.aiFlags, AiFlag::Immobile)) {
        reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
        reg.emplace<WanderTarget>(e, WanderTarget{kNoRoom, 0, packId});
    }
    reg.emplace<Renderable>(e, Renderable{tier_color(def.tier, headHash)});
    if (def.silhouette < kSilhouetteCount) {
        const SilhouetteDef& sd = kSilhouettes[def.silhouette];
        reg.emplace<BodyPlan>(e, BodyPlan{sd.planForm});
        std::uint16_t mobLayer = 0;
        for (std::uint16_t i = 0; i < kBodyAtlasLayers; ++i) {
            if (kLookRows[i].silhouette == def.silhouette &&
                kLookRows[i].layer != 0) {
                mobLayer = kLookRows[i].layer;
                break;
            }
        }
        reg.emplace<Appearance>(
            e, Appearance{def.silhouette, 0u, 0u, 0u, headHash, mobLayer,
                          mobLayer, kMeshNone});
    } else {
        reg.emplace<BodyPlan>(e, BodyPlan{FormId::Humanoid});
    }

    // Universal mass ([ecs/components.h]): the table's authored kilograms.
    reg.emplace<Mass>(e, Mass{static_cast<float>(def.massG) * 0.001f});
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(kind), packId,
                                  static_cast<std::int16_t>(hp),
                                  static_cast<std::int16_t>(hp)});
    Acting act{};
    const std::uint32_t staggerMs = headHash % (def.attackCdMs + 1u);
    act_start(act, kActMaul, ActCarrier{.lenMs = staggerMs}, tick);
    reg.emplace<Acting>(e, act);
    return e;
}

} // namespace

EmbodyCensus embody_points(Registry& reg, const World& world, LayerId layer,
                           const SpawnPoints& pts, std::uint32_t first,
                           std::uint32_t last, const EmbodyOrder& order,
                           std::uint64_t tick, std::vector<Entity>& bodies) {
    EmbodyCensus census;
    if (last > pts.count) last = pts.count;
    std::vector<std::uint32_t> mobPoints;
    for (std::uint32_t i = first; i < last; ++i)
        if (pts.at[i].who == SpawnWho::Mob || pts.at[i].who == SpawnWho::MobRow)
            mobPoints.push_back(i);
    const std::uint32_t n = static_cast<std::uint32_t>(mobPoints.size());
    census.mobPoints = n;
    if (n == 0) return census;

    // шаг по списку точек около золотого сечения и взаимно прост с n: n тел занимают n разных точек
    std::uint32_t stride = n * 618u / 1000u;
    if (stride == 0) stride = 1;
    while (std::gcd(stride, n) != 1u) ++stride;
    const std::uint32_t start = hash_u32(order.seed ^ 0x6D6F6273u) % n;

    for (std::uint32_t k = 0; k < order.mobs; ++k) {
        const SpawnPoint& pt = pts.at[mobPoints[static_cast<std::size_t>(
            (start + static_cast<std::uint64_t>(k) * stride) % n)]];
        const std::uint32_t head = hash2(order.seed ^ 0x6D6F6273u, k);
        const std::uint32_t atomMm = static_cast<std::uint32_t>(kVoxelSize * 1000.0f);
        const MobKind kind =
            pt.who == SpawnWho::MobRow
                ? static_cast<MobKind>(pt.row)
                : pt.row == 0
                      ? mob_row_by_tier(order.tier, hash_u32(head ^ 0x74696572u),
                                        0xFFFFFFFFu, 0xFFFFFFFFu)
                      : mob_row_by_tier(order.tier, hash_u32(head ^ 0x74696572u),
                                        (pt.row & 0xFFu) * atomMm,
                                        (pt.row >> 8) * atomMm);
        if (static_cast<std::size_t>(kind) >= kMobKindCount) {
            ++census.unfit;
            continue;
        }
        const MobDef& def = mob_def(kind);
        const vec3 pos = wrap_pos(
            stand_centre(world, place_foot(world, pt.at), mob_half_extents(def)),
            kWorldExtent);
        bodies.push_back(emplace_mob(reg, layer, kind, def, pos, head, 0, tick));
        ++census.mobs;
    }
    return census;
}

std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer) {
    std::uint32_t n = 0;
    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) ++n;
    return n;
}

} // namespace giga::game
