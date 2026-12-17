#include "game/mob_spawn.h"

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
#include "game/wander.h"
#include "sim/physics.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/surface.h"
#include "world/world.h"

namespace giga::game {

// Легаси-заселение снесено (Б14/З11): перебор клеток, exclusion-радиусы, Roster,
// V-бюджет ушли со spawn_floor_mobs. Остались: точечный спавн, ценз самосбора, фог (В1а).

namespace {

vec3 tier_color(MobTier tier, std::uint32_t jitterKey) {
    static const vec3 kTierHue[static_cast<std::size_t>(MobTier::Count)] = {
        {0.30f, 0.26f, 0.22f}, // Trash  — near-black; chaff should barely register
        {0.42f, 0.30f, 0.18f}, // Light  — dark olive
        {0.56f, 0.26f, 0.15f}, // Medium — dark rust
        {0.68f, 0.14f, 0.13f}, // Heavy  — deep blood
        {0.90f, 0.31f, 0.36f}, // Elite  — samosbor red (kSamosborRed)
        {1.00f, 0.58f, 0.52f}, // Boss   — red-shifted near-white, unmistakable
    };
    std::size_t i = static_cast<std::size_t>(tier);
    if (i >= static_cast<std::size_t>(MobTier::Count)) i = 0;
    vec3 c = kTierHue[i];
    std::uint32_t h = hash_u32(jitterKey);
    float j = (static_cast<float>(h & 0xFFu) / 255.0f - 0.5f) * 0.14f;
    return vec3{clamp01(c.x + j), clamp01(c.y + j), clamp01(c.z + j)};
}

vec3 mob_half_extents(MobTier tier) {
    switch (tier) {
        case MobTier::Trash:  return vec3{0.30f, 0.30f, 0.35f};
        case MobTier::Light:  return vec3{0.35f, 0.35f, 0.55f};
        case MobTier::Medium: return vec3{0.42f, 0.42f, 0.80f};
        case MobTier::Heavy:  return vec3{0.55f, 0.55f, 1.00f};
        case MobTier::Elite:  return vec3{0.60f, 0.60f, 1.20f};
        case MobTier::Boss:   return vec3{0.90f, 0.90f, 1.70f};
        default:              return vec3{0.40f, 0.40f, 0.70f};
    }
}

vec3 mob_stand_pos(int cx, int cy, int cz, const vec3& half) {
    return wrap_pos(
        vec3{(static_cast<float>(wrap_macro(cx)) + 0.5f) * kCellSize,
             (static_cast<float>(wrap_macro(cy)) + 0.5f) * kCellSize,
             static_cast<float>(wrap_macro(cz)) * kCellSize + half.z},
        kWorldExtent);
}

vec3 mob_stand_pos(const World& world, int cx, int cy, int cz, const vec3& half) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    vec3 pos{(static_cast<float>(wx) + 0.5f) * kCellSize,
             (static_cast<float>(wy) + 0.5f) * kCellSize,
             (static_cast<float>(wz) + 0.5f) * kCellSize};

    const CellStep d = regime_down(world.gravity().regime);
    if (d.x == 0 && d.y == 0 && d.z == 0) return pos;

    const int upAxis = d.z != 0 ? 2 : (d.y != 0 ? 1 : 0);
    const int upSign = -(d.x + d.y + d.z);
    const int sx = wrap_macro(wx + d.x);
    const int sy = wrap_macro(wy + d.y);
    const int sz = wrap_macro(wz + d.z);
    const SurfaceFace sf = surface_face_at(
        world.grid(), sx, sy, sz, anchor_face_pack(upAxis, upSign));

    float standM = 0.0f;
    if (sf.columns > 0) {
        const int supCoord = upAxis == 0 ? sx : (upAxis == 1 ? sy : sz);
        const int edgeSub =
            upSign > 0 ? static_cast<int>(sf.layer) + 1
                       : static_cast<int>(sf.layer);
        standM = static_cast<float>(supCoord) * kCellSize +
                 static_cast<float>(edgeSub) * kVoxelSize;
    } else {
        const int cellCoord = upAxis == 0 ? wx : (upAxis == 1 ? wy : wz);
        standM = static_cast<float>(cellCoord + (upSign > 0 ? 0 : 1)) * kCellSize;
    }

    if (upAxis == 0) pos.x = standM;
    else if (upAxis == 1) pos.y = standM;
    else pos.z = standM;

    return wrap_pos(stand_centre(world, pos, half), kWorldExtent);
}

// headHash — на голову: общий хеш стаи дал бы всей комнате один цвет и один такт удара
Entity emplace_mob(Registry& reg, const World* world, LayerId layer,
                   MobKind kind, const MobDef& def, std::uint8_t level,
                   int cx, int cy, int cz, std::uint32_t headHash,
                   std::uint8_t packId, std::uint64_t tick) {
    const MobTier tier = static_cast<MobTier>(def.tier);
    const vec3 half = mob_half_extents(tier);
    const std::uint16_t hp = mob_hp_at_level(def.hp, level);

    Entity e = reg.create();
    Transform tr;
    // Centre the body on the cell and sit it on the real support surface.
    tr.pos = world ? mob_stand_pos(*world, cx, cy, cz, half)
                   : mob_stand_pos(cx, cy, cz, half);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{half});
    if (!has_flag(def.aiFlags, AiFlag::Immobile)) {
        reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
        reg.emplace<WanderTarget>(e, WanderTarget{kNoRoom, 0, packId});
    }
    reg.emplace<Renderable>(e, Renderable{tier_color(tier, headHash)});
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
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(kind), level,
                                  static_cast<std::int16_t>(hp),
                                  static_cast<std::int16_t>(hp), packId});
    Acting act{};
    const std::uint32_t staggerMs = headHash % (def.attackCdMs + 1u);
    act_start(act, kActMaul, ActCarrier{.lenMs = staggerMs}, tick);
    reg.emplace<Acting>(e, act);
    return e;
}

// Annulus cell for a fog arrival: tangent plane of the gravity frame, between
// the census radii. The exact standing centre checks stand_point_in_cell.
bool annulus_cell(const GravityFrame& gf, int cell[3], vec3 around,
                  const vec3& half, const World& world, std::uint32_t r) {
    const int anchorCell[3] = {
        cell_of_metres(around.x),
        cell_of_metres(around.y),
        cell_of_metres(around.z),
    };
    const std::uint32_t span =
        static_cast<std::uint32_t>(2 * kThreatOuterRadiusCells + 1);
    const float nearR2 = kThreatNearRadiusM * kThreatNearRadiusM;
    const float outerR2 = kThreatOuterRadiusM * kThreatOuterRadiusM;

    int c[3] = {anchorCell[0], anchorCell[1], anchorCell[2]};
    c[gf.tanA] = wrap_macro(anchorCell[gf.tanA] +
                            static_cast<int>((r >> 7) % span) -
                            kThreatOuterRadiusCells);
    c[gf.tanB] = wrap_macro(anchorCell[gf.tanB] +
                            static_cast<int>((r >> 19) % span) -
                            kThreatOuterRadiusCells);
    const vec3 at = mob_stand_pos(world, c[0], c[1], c[2], half);
    const float d2 = wrap_dist2(around, at, kWorldExtent);
    if (d2 < nearR2 || d2 > outerR2) return false;
    cell[0] = c[0];
    cell[1] = c[1];
    cell[2] = c[2];
    return true;
}

} // namespace

Entity spawn_mob_at(Registry& reg, LayerId layer, MobKind kind,
                    std::uint8_t level, int cx, int cy, int cz,
                    std::uint32_t salt, std::uint64_t tick) {
    if (static_cast<std::size_t>(kind) >= kMobKindCount) return entt::null;
    const MobDef& def = mob_def(kind);
    const std::uint8_t lv = level < 1 ? 1 : (level > 12 ? 12 : level);
    // Same scramble family the pack placer feeds emplace_mob, so two console
    // spawns in a row do not share colour jitter or swing in lockstep.
    const std::uint32_t headHash =
        (salt ^ 0x9e3779b9u) * 0x85ebca6bu + static_cast<std::uint32_t>(kind);
    return emplace_mob(reg, /*world=*/nullptr, layer, kind, def, lv, cx, cy, cz,
                       headHash, /*packId=*/0, tick);
}

std::uint8_t danger_for_hostility(float hostility) {
    float h = hostility < 0.0f ? 0.0f : (hostility > 1.0f ? 1.0f : hostility);
    // 0..1 -> 1..5, so a spec's 0.05 hub reads danger 1 and its 0.90 derelict 5.
    int d = 1 + static_cast<int>(h * 4.0f + 0.5f);
    return static_cast<std::uint8_t>(d < 1 ? 1 : (d > 5 ? 5 : d));
}

std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer) {
    std::uint32_t n = 0;
    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) ++n;
    return n;
}

namespace {

constexpr std::uint32_t kFogSalt = 0xF0605EEDu;

ThreatCensus fog_census(const Registry& reg, LayerId layer, vec3 around) {
    ThreatCensus out;
    auto view = reg.view<const Transform>();
    for (auto e : view) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        samosbor_census_add(out, around, tr.pos);
    }
    return out;
}

} // namespace

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around,
                             const MacroGrid* /*grid*/) {
    return fog_census(reg, layer, around);
}

std::uint32_t fold_layer_fog_records(Registry& reg, NpcPool& pool, LayerId layer) {
    // Collect first, then fold: folding destroys entities while iterating.
    // The NpcRef generation check inside fold_back keeps the record honest.
    std::vector<Entity> tagged;
    auto view = reg.view<const FogSpawn, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) tagged.push_back(e);
    for (Entity e : tagged) {
        const NpcRef* ref = reg.try_get<const NpcRef>(e);
        if (ref != nullptr) fold_back(reg, pool, *ref, e);
        else reg.destroy(e);
    }
    return static_cast<std::uint32_t>(tagged.size());
}

std::uint32_t count_layer_fog_records(const Registry& reg, LayerId layer) {
    std::uint32_t n = 0;
    auto view = reg.view<const FogSpawn, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) ++n;
    return n;
}

FogTickReport samosbor_fog_tick_at(Registry& reg, NpcPool& pool, const World& world,
                                   const FloorRooms& rooms, const SamosborState& st,
                                   const SamosborTransition& tr, LayerId layer,
                                   vec3 around, int floorNumber,
                                   std::uint8_t danger, std::uint64_t simTick) {
    // Судья точечной постановки — геометрия клетки (stand_point_in_cell).
    (void)rooms;
    FogTickReport out;
    // A phase edge is the A-life exit: the fog arrivals leave the active floor
    // and fold back into the cold pool, wherever the pressure stood.
    if (tr.activeEnded || tr.warningBegan) {
        out.folded = fold_layer_fog_records(reg, pool, layer);
        return out;
    }

    if (!samosbor_active(st)) return out;

    if (!tr.activeBegan && (simTick % kFogSpawnPeriodTicks) != 0u) return out;

    const SamosborVariant variant = static_cast<SamosborVariant>(st.variant);
    const bool highRisk = danger >= kFogHighRiskDanger;

    out.census = fog_census(reg, layer, around);
    out.censused = true;
    out.target = samosbor_threat_target(floorNumber, variant, highRisk);
    out.headroom = samosbor_threat_headroom(out.census, highRisk);

    const std::uint8_t demand =
        out.census.withinOuter < out.target
            ? static_cast<std::uint8_t>(out.target - out.census.withinOuter)
            : static_cast<std::uint8_t>(0);
    out.wanted = std::min(demand, out.headroom);
    if (out.wanted == 0) return out;

    // The bridge is per-floor: candidates are the cold records whose home label
    // is this floor. Embodied-or-not is the only state the walk filters on.
    const std::vector<NpcId>& bucket =
        pool.floor_bucket(static_cast<std::int16_t>(floorNumber));
    if (bucket.empty()) return out;

    const GravityFrame gf = regime_frame(world.gravity().regime);

    std::uint32_t arrived = 0;
    const std::uint32_t wanted = out.wanted;
    // Кольцо переписи — 47.8% квадрата 41²: 32 пробы мажут по геометрии с вероятностью ~1e-9
    constexpr int kFogPlaceTries = 32;
    for (std::uint32_t i = 0; i < wanted; ++i) {
        if (!samosbor_fog_spawn_allowed(out.census, highRisk)) break;
        if (out.census.withinOuter >= out.target) break;

        const std::uint32_t r =
            hash_u32(kFogSalt ^ (static_cast<std::uint32_t>(simTick) * 0x9e3779b9u) ^
                ((i + 1u) * 0x85ebca6bu) ^
                (static_cast<std::uint32_t>(floorNumber) * 0x27220a95u));

        // Walk the bucket in hash order; embodied slots (residents already on
        // the floor, the player) are skipped until a cold one turns up.
        NpcId id = kInvalidNpc;
        for (std::uint32_t k = 0; k < bucket.size(); ++k) {
            const NpcId cand = bucket[(r + k) % static_cast<std::uint32_t>(bucket.size())];
            if (pool.valid(cand) && pool.alive(cand) && !pool.embodied(cand)) {
                id = cand;
                break;
            }
        }
        if (id == kInvalidNpc) break;  // the pool's cold reserve for this floor is dry

        const vec3 half{0.40f, 0.40f, body_half_height(pool.height_mm(id))};

        // A standable cell in the ANNULUS between the census radii: 24..40 m,
        // tangent plane — the census's own arithmetic, on the position to be written.
        vec3 centre{};
        int cell[3] = {0, 0, 0};
        bool placed = false;
        for (int t = 0; t < kFogPlaceTries && !placed; ++t) {
            const std::uint32_t h =
                hash_u32(r ^ (static_cast<std::uint32_t>(t + 1) * 0xc2b2ae35u));
            if (!annulus_cell(gf, cell, around, half, world, h)) continue;
            if (!stand_point_in_cell(world, half, cell[0], cell[1], cell[2],
                                     centre))
                continue;
            placed = true;
        }
        if (!placed) continue;

        const Entity e = embody(reg, pool, id, layer);
        if (e == entt::null) continue;
        reg.get<Transform>(e).pos = centre;
        reg.emplace<FogSpawn>(e);
        ++arrived;

        if (out.census.withinOuter < 0xFFu) ++out.census.withinOuter;
    }
    out.arrived = arrived;

    return out;
}

FogTickReport samosbor_fog_tick(Registry& reg, NpcPool& pool, const World& world,
                                const FloorRooms& rooms, const SamosborState& st,
                                const SamosborTransition& tr, LayerId layer,
                                Entity anchor, int floorNumber,
                                std::uint8_t danger, std::uint64_t simTick) {
    const Transform* tf =
        reg.valid(anchor) ? reg.try_get<const Transform>(anchor) : nullptr;
    if (tf == nullptr || tf->layer != layer) {
        // Якоря нет, но уборка фазы обязательна: смерть посреди самосбора оставила бы туман-прибывших
        FogTickReport out;
        if (tr.activeEnded || tr.warningBegan)
            out.folded = fold_layer_fog_records(reg, pool, layer);
        return out;
    }
    return samosbor_fog_tick_at(reg, pool, world, rooms, st, tr, layer, tf->pos,
                                floorNumber, danger, simTick);
}

} // namespace giga::game
