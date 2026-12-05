#include "game/embody.h"

#include <cmath>

#include "game/appearance.h"
#include "game/body_pose.h"
#include "game/equip.h"
#include "game/guide.h"
#include "world/gravity.h"
#include "world/clearance.h"
#include "world/macro_grid.h"
#include "game/faction.h"
#include "game/prop_system.h"
#include "game/rpg.h"
#include "game/combat.h"
// NOTE: #include "game/ai.h" (AiBrain) goes back here when the utility AI is
// adapted to main mob_table -- see tools/branch_port_pending/README.md


namespace giga::game {

namespace {

// Resolve a record's stature to millimetres, substituting a default adult
// height for an unset/blank (zeroed reserve) record so it still embodies sanely.
std::uint16_t resolved_height_mm(std::uint16_t stored) {
    return stored != 0 ? stored : kDefaultHeightMm;
}

} // namespace

bool body_wall_adjacent(const MacroGrid& grid, const vec3& pos) {
    const int cx = wrap_macro(static_cast<int>(pos.x / kCellSize));
    const int cy = wrap_macro(static_cast<int>(pos.y / kCellSize));
    const int cz = wrap_macro(static_cast<int>(pos.z / kCellSize));
    return face_clearance_at(grid, cx, cy, cz, 0) < kBodyClearanceSub ||
           face_clearance_at(grid, cx - 1, cy, cz, 0) < kBodyClearanceSub ||
           face_clearance_at(grid, cx, cy, cz, 1) < kBodyClearanceSub ||
           face_clearance_at(grid, cx, cy - 1, cz, 1) < kBodyClearanceSub;
}

float body_half_height(std::uint16_t height_mm) {
    return resolved_height_mm(height_mm) * 0.001f * 0.5f;
}

float body_mass_kg(std::uint16_t height_mm) {
    const float hm = resolved_height_mm(height_mm) * 0.001f;
    return 22.0f * hm * hm;
}

float eye_lift_of_height(float heightM) {
    // Eyes ~7% below the crown, measured from the body centre (Transform::pos).
    return heightM * 0.5f - heightM * 0.07f;
}

float body_eye_height(std::uint16_t height_mm) {
    return eye_lift_of_height(resolved_height_mm(height_mm) * 0.001f);
}

vec3 body_eye(const vec3& pos, const vec3& half, const GravityFrame& gf) {
    const float h = 2.0f * (gf.axis == 0 ? half.x : gf.axis == 1 ? half.y : half.z);
    const float lift = static_cast<float>(gf.upSign) * eye_lift_of_height(h);
    vec3 eye = pos;
    if (gf.axis == 0) eye.x += lift;
    else if (gf.axis == 1) eye.y += lift;
    else eye.z += lift;
    return eye;
}

float body_reach(std::uint16_t height_mm) {
    // Вывод коэффициента — в заголовке: середина табличной полосы 2.2-2.6 м
    // у медианного роста, 2.4 / 1.75 = 1.37 (до центра цели вдоль луча).
    return resolved_height_mm(height_mm) * 0.001f * 1.37f;
}

float body_walk_scale(std::uint16_t height_mm, float gravityMps2) {
    const float g0 = length(GravityField{}.global);
    if (gravityMps2 <= 0.0f || g0 <= 0.0f) return 0.0f;
    return std::sqrt(static_cast<float>(resolved_height_mm(height_mm)) /
                     static_cast<float>(kDefaultHeightMm) * (gravityMps2 / g0));
}

float body_strength(const RpgStats& sheet) {
    return static_cast<float>(carry_capacity_g(sheet)) /
           static_cast<float>(kCarryBaseG);
}

void body_forces(Climb& c, float bodyKg, const RpgStats& sheet) {
    const float weight0 = bodyKg * length(GravityField{}.global);
    const float str = body_strength(sheet);
    c.legs = kHumanLegsOfWeight * weight0 * str;
    c.grip = kHumanGripOfWeight * weight0 * str;
}

Entity embody(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    if (!pool.valid(id)) return entt::null;

    Entity e = reg.create();
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});

    Transform tr;
    tr.pos = embody_cell_centre(pool, id);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);

    // Stature drives the collider: half-width one for all (kBodyHalfWidth —
    // из него же выведен клиренс-габарит), half-height from height.
    float hh = body_half_height(pool.height_mm(id));
    reg.emplace<AABB>(e, AABB{vec3{kBodyHalfWidth, kBodyHalfWidth, hh}});
    reg.emplace<Mass>(e, Mass{body_mass_kg(pool.height_mm(id))});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
    reg.emplace<Jump>(e, Jump{});
    Climb climb;
    body_forces(climb, body_mass_kg(pool.height_mm(id)), pool.rpg(id));
    reg.emplace<Climb>(e, climb);

    reg.emplace<RpgStats>(e, pool.rpg(id));

    reg.emplace<Renderable>(e, Renderable{faction_color(pool.faction(id), id)});
    reg.emplace<BodyPlan>(e, BodyPlan{FormId::Humanoid});
    reg.emplace<Appearance>(e, appearance_of(pool.sex(id), pool.age(id),
                                             pool.faction(id), id));

    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Npc, true});

    pool.set_embodied(id, true);
    return e;
}

Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    Entity e = embody(reg, pool, id, layer);
    if (e == entt::null) return e;

    take_camera(reg, pool, e, id);

    reg.emplace_or_replace<Equipped>(e, Equipped{});
    return e;
}

void take_camera(Registry& reg, NpcPool& pool, Entity e, NpcId id) {
    // The camera sits at THIS body's eye height, so swapping into a shorter or
    // taller record immediately views from its stature.
    CameraTag cam;
    cam.eyeOffset = vec3{0.0f, 0.0f, body_eye_height(pool.height_mm(id))};
    reg.emplace_or_replace<CameraTag>(e, cam);
    reg.emplace_or_replace<Controller>(e,
                                       Controller{kWalkSpeedMps, {0, 0, 0}, false});
    (void)reg.get_or_emplace<PlayerMelee>(e);
    pool.set_player(id, true);
}

void sheets_to_rows(const Registry& reg, NpcPool& pool) {
    auto view = reg.view<const NpcRef, const RpgStats>();
    for (auto e : view) {
        const NpcRef& ref = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref)) continue;
        pool.rpg(ref.id) = view.get<const RpgStats>(e);
    }
}

SheetCensus sheet_census(const Registry& reg, const NpcPool& pool, LayerId layer) {
    SheetCensus out;
    auto view = reg.view<const NpcRef, const RpgStats, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const NpcRef& ref = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref) || !pool.alive(ref.id)) continue;
        const RpgStats& live = view.get<const RpgStats>(e);
        const RpgStats& row = pool.rpg(ref.id);
        ++out.bodies;
        if (live.level > out.top) out.top = live.level;
        if (live.level > row.level) out.levels += live.level - row.level;
        if (live.level > row.level || live.xp > row.xp) ++out.grown;
    }
    return out;
}

bool possessable(Registry& reg, const NpcPool& pool, Entity e) {
    const NpcRef* ref = reg.try_get<const NpcRef>(e);
    if (!ref) return false;
    if (!npc_ref_current(pool, *ref)) return false;
    if (!pool.alive(ref->id)) return false;
    if (reg.any_of<Corpse, Dead, RigidBody, BodySegment>(e)) return false;
    return true;
}

void fold_back(Registry& reg, NpcPool& pool, const NpcRef& ref, Entity e) {
    const NpcId id = ref.id;
    if (npc_ref_current(pool, ref) && reg.valid(e)) {
        // Freeze the live state back into the cold record: position -> macro
        // cell (clamped into the 0..255 cell range), then de-embody.
        if (auto* tr = reg.try_get<Transform>(e)) {
            pool.cx(id) = cell_of_body(tr->pos.x);
            pool.cy(id) = cell_of_body(tr->pos.y);
            pool.cz(id) = cell_of_body(tr->pos.z);
        }
        if (const RpgStats* rs = reg.try_get<const RpgStats>(e))
            pool.rpg(id) = *rs;
        pool.set_embodied(id, false);
        pool.set_player(id, false);
    }
    if (reg.valid(e)) reg.destroy(e);
}


} // namespace giga::game
