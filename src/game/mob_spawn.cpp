#include "game/mob_spawn.h"

#include <cstdio>
#include <numeric>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_mesh_table.h"
#include "game/body_pose.h"
#include "game/brain.h"
#include "game/combat.h"
#include "game/condition_body.h"
#include "game/embody.h"
#include "game/faction.h"
#include "game/fast_travel.h"
#include "game/loot.h"
#include "game/npc_ref.h"
#include "game/settle.h"
#include "game/tier.h"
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
        return def.widthMm <= fitWidthMm &&
               def.heightMm + static_cast<std::uint32_t>(kContactSkin * 1000.0f) <=
                   fitHeightMm
                   ? tier_weight(def.tier, floorTier)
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

void place_cell_xyz(Place at, int c[3]) {
    const std::size_t cell = place_cell(at);
    c[0] = static_cast<int>(cell % kMacroDim);
    c[1] = static_cast<int>(cell / kMacroDim % kMacroDim);
    c[2] = static_cast<int>(cell / kMacroDim / kMacroDim);
}

// шаг по списку точек около золотого сечения и взаимно прост с n: n тел занимают n разных точек
std::uint32_t point_stride(std::uint32_t n) {
    std::uint32_t stride = n * 618u / 1000u;
    if (stride == 0) stride = 1;
    while (std::gcd(stride, n) != 1u) ++stride;
    return stride;
}

vec3 place_foot(const World& world, Place at) {
    const int atom = place_atom(at);
    int c[3];
    place_cell_xyz(at, c);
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
        Climb climb;
        climb.stroke = jump_stroke_m(2.0f * half.z);
        body_forces(climb, static_cast<float>(def.massG) * 0.001f,
                    static_cast<float>(def.legsOfWeightE3) * 0.001f,
                    static_cast<float>(def.gripOfWeightE3) * 0.001f);
        reg.emplace<Climb>(e, climb);
    }
    claim_put(reg, e);
    words_put(reg, e);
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
    loot_request(reg, e, headHash);
    Acting act{};
    const std::uint32_t staggerMs = headHash % (def.attackCdMs + 1u);
    act_start(act, kActMaul, ActCarrier{.lenMs = staggerMs}, tick);
    reg.emplace<Acting>(e, act);
    return e;
}

} // namespace

EmbodyCensus embody_points(Registry& reg, NpcPool* pool, const FloorRooms* rooms,
                           const World& world, LayerId layer,
                           const SpawnPoints& pts, std::uint32_t first,
                           std::uint32_t last, const EmbodyOrder& order,
                           std::uint64_t tick, std::vector<Entity>& bodies) {
    EmbodyCensus census;
    if (last > pts.count) last = pts.count;

    if (pool != nullptr && order.residentCount != 0) {
        const auto stand = [&](NpcId id, const SpawnPoint& pt, bool seated) {
            const Entity e = seated ? order.seatedBody : embody(reg, *pool, id, layer);
            if (e == entt::null) return false;
            if (!pool->bag_filled(id)) loot_request(reg, e, id);
            reg.get<Transform>(e).pos = wrap_pos(
                stand_centre(world, place_foot(world, pt.at),
                             body_half_of(pool->height_mm(id))),
                kWorldExtent);
            bodies.push_back(e);
            ++census.residents;
            return true;
        };
        std::vector<std::uint8_t> claimed(order.residentCount, 0);
        const BodyView view{.reg = &reg, .pool = pool};
        for (std::uint32_t i = first; i < last; ++i) {
            const SpawnPoint& pt = pts.at[i];
            if (pt.who != SpawnWho::ResidentCond) continue;
            ++census.condPoints;
            const std::uint32_t start =
                hash2(order.seed ^ 0x636F6E64u, i) % order.residentCount;
            NpcId put = kInvalidNpc;
            for (std::uint32_t k = 0; k < order.residentCount && put == kInvalidNpc; ++k) {
                const std::uint32_t j = (start + k) % order.residentCount;
                const NpcId id = order.residents[j];
                if (claimed[j] != 0 || id == order.seated ||
                    !cond_holds_body(view, pt.row, CondWho{entt::null, pool->handle(id)}) ||
                    !stand(id, pt, false))
                    continue;
                claimed[j] = 1;
                put = id;
                ++census.condFilled;
            }
            const char* name = pt.row < kCondCount ? kCondIds[pt.row] : "?";
            if (put != kInvalidNpc)
                std::fprintf(stderr, "[voploshenie] точка по условию %s: запись %u\n", name,
                             put);
            else
                std::fprintf(stderr, "[voploshenie] точка по условию %s: никого\n", name);
        }
        constexpr std::size_t kAnyLand = kSocietyCount + 1;
        std::vector<std::uint32_t> land[kSocietyCount + 2];
        for (std::uint32_t i = first; i < last; ++i) {
            if (pts.at[i].who != SpawnWho::Resident) continue;
            int c[3];
            place_cell_xyz(pts.at[i].at, c);
            std::size_t owner =
                rooms != nullptr ? rooms->room_owner(room_at(*rooms, c[0], c[1], c[2]))
                                 : 0u;
            if (owner > kSocietyCount) owner = 0;
            land[owner].push_back(i);
            land[kAnyLand].push_back(i);
        }
        census.residentPoints = static_cast<std::uint32_t>(land[kAnyLand].size());
        std::uint32_t taken[kSocietyCount + 2] = {};
        for (std::uint32_t k = 0; k < order.residentCount; ++k) {
            if (claimed[k] != 0) continue;
            const NpcId id = order.residents[k];
            const std::size_t own = static_cast<std::size_t>(pool->faction(id)) + 1u;
            const std::size_t li = own <= kSocietyCount && !land[own].empty()
                                       ? own
                                       : (!land[0].empty() ? 0u : kAnyLand);
            const std::uint32_t n = static_cast<std::uint32_t>(land[li].size());
            if (n == 0) {
                ++census.noPoint;
                continue;
            }
            const std::uint32_t start =
                hash2(order.seed ^ 0x72657369u, static_cast<std::uint32_t>(li)) % n;
            const SpawnPoint& pt = pts.at[land[li][static_cast<std::size_t>(
                (start + static_cast<std::uint64_t>(taken[li]) * point_stride(n)) %
                n)]];
            const bool seated = id == order.seated;
            if (!stand(id, pt, seated)) continue;
            ++taken[li];
            if (li == own) ++census.ownLand;
            else if (li == 0) ++census.neutralLand;
            else ++census.otherLand;
            if (seated) census.seatedPlaced = true;
        }
    }

    std::vector<std::uint32_t> mobPoints;
    for (std::uint32_t i = first; i < last; ++i)
        if (pts.at[i].who == SpawnWho::Mob || pts.at[i].who == SpawnWho::MobRow)
            mobPoints.push_back(i);
    const std::uint32_t n = static_cast<std::uint32_t>(mobPoints.size());
    census.mobPoints = n;
    if (n == 0) return census;

    const std::uint32_t stride = point_stride(n);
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

} // namespace giga::game
