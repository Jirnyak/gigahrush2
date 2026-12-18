#include "game/embody.h"

#include <cmath>
#include <cstdio>

#include "game/appearance.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "world/gravity.h"
#include "game/faction.h"
#include "game/prop_system.h"
#include "game/rpg.h"


namespace giga::game {

namespace {

// Resolve a record's stature to millimetres, substituting a default adult
// height for an unset/blank (zeroed reserve) record so it still embodies sanely.
std::uint16_t resolved_height_mm(std::uint16_t stored) {
    return stored != 0 ? stored : kDefaultHeightMm;
}

} // namespace

float body_half_height(std::uint16_t height_mm) {
    return resolved_height_mm(height_mm) * 0.001f * 0.5f;
}

vec3 body_half_of(std::uint16_t height_mm) {
    const float scale = static_cast<float>(resolved_height_mm(height_mm)) /
                        static_cast<float>(kDefaultHeightMm);
    const float hw = kBodyHalfWidth * scale;
    return vec3{hw, hw, body_half_height(height_mm)};
}

float body_mass_kg(std::uint16_t height_mm) {
    const float hm = resolved_height_mm(height_mm) * 0.001f;
    return 22.0f * hm * hm;
}

float body_eye_height(std::uint16_t height_mm) {
    return eye_lift_of_height(resolved_height_mm(height_mm) * 0.001f);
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

void body_forces(Climb& c, float bodyKg, float strength) {
    const float weight0 = bodyKg * length(GravityField{}.global);
    c.legs = kHumanLegsOfWeight * weight0 * strength;
    c.grip = kHumanGripOfWeight * weight0 * strength;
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

    // Stature drives the collider proportionally (width scales with height/1.8m).
    reg.emplace<AABB>(e, AABB{body_half_of(pool.height_mm(id))});
    reg.emplace<Mass>(e, Mass{body_mass_kg(pool.height_mm(id))});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
    reg.emplace<Jump>(e, Jump{});
    Climb climb;
    body_forces(climb, body_mass_kg(pool.height_mm(id)),
                sheet_quantity(pool.rpg(id), Quantity::Force));
    reg.emplace<Climb>(e, climb);

    reg.emplace<RpgStats>(e, pool.rpg(id));

    reg.emplace<Renderable>(e, Renderable{faction_color(pool.faction(id), id)});
    reg.emplace<BodyPlan>(e, BodyPlan{FormId::Humanoid});
    reg.emplace<Appearance>(e, appearance_of(pool.sex(id), pool.age(id),
                                             pool.faction(id), pool.look(id)));

    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Npc, true});

    pool.set_embodied(id, true);
    // Горячая арена — канонический носитель DEMAND-строк воплощённого тела
    // ([npcs.md]); исчерпание её бюджета — явный отказ воплощения, не аллокация
    if (!pool.arena_bind(id)) {
        std::fprintf(stderr,
                     "[embody] WARN: hot arena exhausted (cap %u) — тело %u "
                     "остаётся холодным\n",
                     kHotSlots, id);
        pool.set_embodied(id, false);
        reg.destroy(e);
        return entt::null;
    }
    return e;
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
        if (const RpgStats* rs = reg.try_get<const RpgStats>(e)) {
            pool.rpg(id) = *rs;
            if (pool.hp(id) > pool.max_hp(id)) pool.hp(id) = pool.max_hp(id);
        }
        // Горячие DEMAND-строки возвращаются в холодный чанк, слот арены свободен
        pool.arena_fold_back(id);
        pool.set_embodied(id, false);
        pool.set_player(id, false);
    }
    if (reg.valid(e)) reg.destroy(e);
}


} // namespace giga::game
