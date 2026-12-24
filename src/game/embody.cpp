#include "game/embody.h"

#include <cmath>

#include "game/appearance.h"
#include "game/body_const.h"
#include "game/body_kind.h"
#include "game/body_mesh_table.h"
#include "game/body_pose.h"
#include "game/brain.h"
#include "game/damage.h"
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

}

float body_half_height(std::uint16_t height_mm) {
    return static_cast<float>(resolved_height_mm(height_mm)) / 2000.0f;
}

static float stature(const MobDef& row, std::uint16_t height_mm) {
    return height_mm != 0 ? static_cast<float>(height_mm) / static_cast<float>(row.heightMm) : 1.0f;
}

vec3 body_half_of(const MobDef& row, std::uint16_t height_mm) {
    const float hw = static_cast<float>(row.widthMm) / 2000.0f * stature(row, height_mm);
    return vec3{hw, hw, body_half_height(height_mm != 0 ? height_mm : row.heightMm)};
}

float body_mass_kg(const MobDef& row, std::uint16_t height_mm) {
    const float k = stature(row, height_mm);
    return static_cast<float>(row.massG) * 0.001f * k * k;
}

float body_eye_height(std::uint16_t height_mm) {
    return eye_lift_of_height(resolved_height_mm(height_mm) * 0.001f);
}

float body_reach(std::uint16_t height_mm) {
    // Вывод коэффициента — в заголовке: середина табличной полосы 2.2-2.6 м
    // у медианного роста, 2.4 / 1.75 = 1.37 (до центра цели вдоль луча).
    return resolved_height_mm(height_mm) * 0.001f * 1.37f;
}

float body_walk_scale(const MobDef& row, std::uint16_t height_mm, float gravityMps2) {
    const float g0 = length(GravityField{}.global);
    if (gravityMps2 <= 0.0f || g0 <= 0.0f) return 0.0f;
    return std::sqrt(stature(row, height_mm) * (gravityMps2 / g0));
}

Entity body_put(Registry& reg, LayerId layer, const vec3& pos, MobKind kind,
                std::uint16_t height_mm, const vec3& color) {
    const MobDef& row = mob_def(kind);
    const Entity e = reg.create();
    Transform tr;
    tr.pos = pos;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{body_half_of(row, height_mm)});
    reg.emplace<Mass>(e, Mass{body_mass_kg(row, height_mm)});
    if (!has_flag(row.aiFlags, AiFlag::Immobile))
        reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
    reg.emplace<Renderable>(e, Renderable{color});
    reg.emplace<BodyPlan>(e, BodyPlan{row.silhouette < kSilhouetteCount
                                          ? kSilhouettes[row.silhouette].planForm
                                          : FormId::Humanoid});
    claim_put(reg, e);
    kind_put(reg, e, kind);
    return e;
}

Entity embody(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    if (!pool.valid(id)) return entt::null;

    const Entity e = body_put(reg, layer, embody_cell_centre(pool, id), pool.body_kind(id),
                              pool.height_mm(id), faction_color(pool.faction(id), id));
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
    reg.emplace<Equipped>(e, pool.equipped(id));
    effect_restore(reg, e, pool.effects(id));

    // вид со своим силуэтом пола и причёски не носит
    const std::uint8_t silhouette = pool.body(id).silhouette;
    reg.emplace<Appearance>(
        e, appearance_of(silhouette < kSilhouetteCount ? SexUnset : pool.sex(id), pool.age(id),
                         pool.faction(id), pool.look(id), silhouette, pool.hair(id)));

    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Npc, true});

    pool.set_embodied(id, true);
    sync_armour(reg, pool, e);
    return e;
}

static void body_to_row(const Registry& reg, NpcPool& pool, NpcId id, Entity e) {
    if (const Transform* tr = reg.try_get<const Transform>(e)) {
        pool.cx(id) = cell_of_body(tr->pos.x);
        pool.cy(id) = cell_of_body(tr->pos.y);
        pool.cz(id) = cell_of_body(tr->pos.z);
    }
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
        pool.set_embodied(id, false);
    }
    if (reg.valid(e)) reg.destroy(e);
}

}
