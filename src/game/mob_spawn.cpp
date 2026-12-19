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
        {0.90f, 0.31f, 0.36f}, // Elite  — signal red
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

std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer) {
    std::uint32_t n = 0;
    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) ++n;
    return n;
}

} // namespace giga::game
