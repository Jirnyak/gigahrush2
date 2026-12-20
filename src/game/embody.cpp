#include "game/embody.h"

#include <cmath>

#include "game/appearance.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/brain.h"
#include "game/effect.h"
#include "world/gravity.h"
#include "game/faction.h"
#include "game/prop_system.h"
#include "game/room.h"
#include "game/rpg.h"


namespace giga::game {

static_assert(kRoomBodiesPerCell ==
                  (kSubDim / kBodyClearanceSub) * (kSubDim / kBodyClearanceSub),
              "kRoomBodiesPerCell must match ceil(body_width / subvoxel) grid");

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

void body_forces(Climb& c, float bodyKg, float legsOfWeight, float gripOfWeight) {
    const float weight0 = bodyKg * length(GravityField{}.global);
    c.legs = legsOfWeight * weight0;
    c.grip = gripOfWeight * weight0;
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
    Climb climb;
    climb.stroke = jump_stroke_m(static_cast<float>(pool.height_mm(id)) * 0.001f);
    const float strength = sheet_quantity(pool.rpg(id), Quantity::Force);
    body_forces(climb, body_mass_kg(pool.height_mm(id)), kHumanLegsOfWeight * strength,
                kHumanGripOfWeight * strength);
    reg.emplace<Climb>(e, climb);

    reg.emplace<RpgStats>(e, pool.rpg(id));
    // без выбранного надетого компонента нет: читатели отличают «не выбирал» от «выбрал пустое»
    if (const Equipped& worn = pool.equipped(id);
        worn.at != equip_cells_none() || worn.off != 0)
        reg.emplace<Equipped>(e, worn);
    const EffectSlots& terms = pool.effects(id);
    for (const std::uint64_t until : terms.until)
        if (until != 0) {
            // тик 0: замок хода ставится по сроку как есть, истёкший срок замком не служит
            effect_restore(reg, e, terms, 0);
            break;
        }

    reg.emplace<Renderable>(e, Renderable{faction_color(pool.faction(id), id)});
    reg.emplace<BodyPlan>(e, BodyPlan{FormId::Humanoid});
    reg.emplace<Appearance>(e, appearance_of(pool.sex(id), pool.age(id),
                                             pool.faction(id), pool.look(id)));

    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Npc, true});
    claim_put(reg, e);

    pool.set_embodied(id, true);
    return e;
}

static void body_to_row(const Registry& reg, NpcPool& pool, NpcId id, Entity e) {
    if (const Transform* tr = reg.try_get<const Transform>(e)) {
        pool.cx(id) = cell_of_body(tr->pos.x);
        pool.cy(id) = cell_of_body(tr->pos.y);
        pool.cz(id) = cell_of_body(tr->pos.z);
    }
    if (const RpgStats* rs = reg.try_get<const RpgStats>(e)) pool.rpg(id) = *rs;
    const Equipped* worn = reg.try_get<const Equipped>(e);
    pool.equipped(id) = worn != nullptr ? *worn : Equipped{};
    const EffectSlots* terms = reg.try_get<const EffectSlots>(e);
    pool.effects(id) = terms != nullptr ? *terms : EffectSlots{};
}

void sheets_to_rows(const Registry& reg, NpcPool& pool) {
    auto view = reg.view<const NpcRef>();
    for (auto e : view) {
        const NpcRef& ref = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref)) continue;
        body_to_row(reg, pool, ref.id, e);
    }
}

void fold_back(Registry& reg, NpcPool& pool, const NpcRef& ref, Entity e) {
    const NpcId id = ref.id;
    if (npc_ref_current(pool, ref) && reg.valid(e)) {
        body_to_row(reg, pool, id, e);
        if (pool.hp(id) > pool.max_hp(id)) pool.hp(id) = pool.max_hp(id);
        pool.set_embodied(id, false);
        pool.set_player(id, false);
    }
    if (reg.valid(e)) reg.destroy(e);
}


} // namespace giga::game
