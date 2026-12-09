#include "render/body_instances.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_mesh_table.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/faction.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/prop_form_table.h"
#include "game/prop_system.h"
#include "render/body_atlas.h"
#include "render/prop_pass.h"
#include "world/types.h"

namespace giga::gpu {

static_assert(kActorContract == static_cast<std::uint32_t>(game::kMobBudgetCap),
              "render kActorContract must stay locked to sim kMobBudgetCap");

namespace {

void stamp_look(PropInstance& inst, const Appearance* ap, std::uint16_t layer) {
    inst.seed = ap != nullptr ? ap->seed : 0u;
    if (layer == 0) {
        inst.look = 0;
        return;
    }
    inst.look = static_cast<std::uint32_t>(layer);
    if (ap != nullptr)
        inst.look |= (static_cast<std::uint32_t>(ap->faction) << 16) |
                     (static_cast<std::uint32_t>(ap->age) << 24);
}

std::uint8_t human_part_material(game::FormRole role, const Appearance* ap,
                                 const game::Armour* armour) {
    const BodyMaterialIds& m = body_material_ids();
    int kin = 0;
    int chem = 0;
    if (armour != nullptr) {
        const auto pos = [](std::int8_t v) -> int { return v > 0 ? static_cast<int>(v) : 0; };
        kin = pos(armour->resist[static_cast<std::size_t>(game::DamageChannel::Kinetic)]) +
              pos(armour->resist[static_cast<std::size_t>(game::DamageChannel::Buckshot)]);
        chem = pos(armour->resist[static_cast<std::size_t>(game::DamageChannel::Chemistry)]) +
               pos(armour->resist[static_cast<std::size_t>(game::DamageChannel::Fire)]);
    }
    const bool isLiquidator =
        ap != nullptr && ap->faction == static_cast<std::uint8_t>(game::Faction::Liquidators);
    const bool hasOutfit = ap != nullptr && ap->outfitLayer != 0;

    switch (role) {
        case game::FormRole::Head:
            if (chem >= 25) return m.rubber;
            if (kin >= 50) return m.armorHeavy;
            return m.skin;
        case game::FormRole::Torso:
            if (kin >= 45) return m.armorHeavy;
            if (kin >= 20) return m.armorLight;
            if (chem >= 20) return m.rubber;
            return m.fabric;
        case game::FormRole::Root:
            if (kin >= 55) return m.armorLight;
            if (chem >= 25) return m.rubber;
            return m.fabric;
        case game::FormRole::Arm:
            if (kin >= 55) return m.armorLight;
            if (chem >= 25) return m.rubber;
            return m.fabric;
        case game::FormRole::Leg:
            if (chem >= 25 || kin >= 50) return m.boot;
            if (isLiquidator && !hasOutfit) return m.rubber;
            return m.fabric;
        case game::FormRole::Chain:
        case game::FormRole::Count:
        default:
            return m.fabric;
    }
}

std::uint8_t mob_part_material(game::MobKind kind, game::FormRole role) {
    const BodyMaterialIds& m = body_material_ids();
    const game::MobDef& def = game::mob_def(kind);
    const bool ranged = game::has_flag(def.aiFlags, game::AiFlag::Ranged);
    const bool immobile = game::has_flag(def.aiFlags, game::AiFlag::Immobile);
    const bool fastBallistic =
        ranged && def.projType == static_cast<std::uint8_t>(game::ProjType::Bullet) &&
        def.projSpeedDmps >= 180u;
    if (immobile && ranged) {
        return role == game::FormRole::Head ? m.glass : m.concrete;
    }
    if (fastBallistic) {
        if (role == game::FormRole::Head) return m.glass;
        if (def.massG >= 200000u) return m.armorHeavy;
    }
    return m.flesh;
}

game::FormRole segment_role_of(const Appearance* ap, const Renderable& rr,
                               bool isSphere, bool isRoot) {
    if (ap != nullptr && ap->silhouette < game::kSilhouetteCount) {
        const game::SilhouetteDef& sd = game::kSilhouettes[ap->silhouette];
        if ((ap->headMesh != kMeshNone && rr.mesh == ap->headMesh) ||
            (ap->hairLayer != 0 && rr.layer == ap->hairLayer) ||
            (sd.hairSeg != 0xFFu &&
             rr.mesh == static_cast<std::uint16_t>(sd.firstMesh + sd.hairSeg))) {
            return game::FormRole::Head;
        }
        if (rr.mesh >= sd.firstMesh && rr.mesh < sd.firstMesh + sd.segCount) {
            const game::FormDef& fd = game::form_def(sd.planForm);
            const std::uint16_t segIdx = static_cast<std::uint16_t>(rr.mesh - sd.firstMesh);
            if (segIdx < fd.count) return game::kFormSegs[fd.first + segIdx].partRole;
        }
    }
    if (isSphere) return game::FormRole::Head;
    return isRoot ? game::FormRole::Root : game::FormRole::Torso;
}

} // namespace

std::uint32_t collect_body_instances(const Registry& reg, LayerId layer,
                                     const vec3& camPos, float fogEnd,
                                     PropPass& out) {
    out.clear_dynamic();
    const float period = kWorldExtent;
    std::uint32_t bodies = 0;

    auto view = reg.view<const Transform, const AABB, const Renderable>();
    for (auto e : view) {
        if (reg.all_of<CameraTag>(e)) continue;
        if (reg.all_of<StaticPropTag>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const vec3 c{nearest_image(tr.pos.x, camPos.x, period),
                     nearest_image(tr.pos.y, camPos.y, period),
                     nearest_image(tr.pos.z, camPos.z, period)};
        const float dx = c.x - camPos.x, dy = c.y - camPos.y, dz = c.z - camPos.z;
        const float distSq = dx * dx + dy * dy + dz * dz;
        if (!std::isfinite(distSq)) continue;
        if (fogEnd > 0.0f) {
            const vec3& half = view.get<const AABB>(e).half;
            const float lim = fogEnd + std::fabs(half.x) + std::fabs(half.y) + std::fabs(half.z) + 0.1f;
            if (!(distSq <= lim * lim)) continue;
        }

        const auto* bp = reg.try_get<BodyParts>(e);
        const bool hasParts = bp != nullptr && bp->count != 0;
        if (out.dynamic_full()) {
            const std::uint32_t needed =
                hasParts ? static_cast<std::uint32_t>(std::min(bp->count, kMaxBodyParts))
                         : 1u;
            out.note_dynamic_overflow(needed);
            continue;
        }
        ++bodies;

        PropInstance inst{};
        inst.color = view.get<const Renderable>(e).color;

        if (hasParts) {
            const vec3 shift = c - tr.pos;
            const Appearance* ap = reg.try_get<Appearance>(e);
            const auto* mob = reg.try_get<game::MobRef>(e);
            const auto* armour = reg.try_get<game::Armour>(e);
            const auto* plan = reg.try_get<game::BodyPlan>(e);
            const game::FormDef& fdef =
                game::form_def(plan != nullptr ? plan->form : game::FormId::Humanoid);
            const std::uint8_t partCount = std::min(bp->count, kMaxBodyParts);
            for (std::uint8_t i = 0; i < partCount; ++i) {
                const BodyPart& p = bp->part[i];
                const game::FormRole role =
                    i < fdef.count ? game::kFormSegs[fdef.first + i].partRole
                                   : game::FormRole::Torso;
                inst.matId = mob != nullptr
                                 ? mob_part_material(static_cast<game::MobKind>(mob->kind), role)
                                 : human_part_material(role, ap, armour);
                stamp_look(inst, ap, p.layer);
                inst.origin = p.pos + shift;
                inst.rot = p.q;
                inst.scale = p.half * 2.0f;
                if (!out.add_dynamic(p.mesh, inst)) {
                    const std::uint32_t rem =
                        static_cast<std::uint32_t>(partCount - i - 1u);
                    out.note_dynamic_overflow(rem);
                    break;
                }
            }
            continue;
        }

        inst.origin = c;
        inst.scale = view.get<const AABB>(e).half * 2.0f;
        bool isSphere = false;
        if (const auto* rb = reg.try_get<RigidBody>(e)) {
            inst.rot = rb->q;
            isSphere = !reg.all_of<ContactForm>(e);
        }
        const Renderable& rr = view.get<const Renderable>(e);
        const std::uint16_t named = rr.mesh;
        const Appearance* ap = reg.try_get<Appearance>(e);
        stamp_look(inst, ap, rr.layer);
        if (const auto* pm = reg.try_get<game::PropMesh>(e)) {
            inst.matId = pm->matId;
            inst.flags = pm->flags;
            if (inst.matId == 0u && rr.layer > game::kBodyAtlasLayers &&
                rr.layer <= game::kAtlasLayers) {
                inst.matId = body_material_ids().metal;
            }
        } else {
            Entity bodyRoot = e;
            if (const auto* seg = reg.try_get<game::BodySegment>(e);
                seg != nullptr && reg.valid(seg->root)) {
                bodyRoot = seg->root;
            }
            const auto* corpse = reg.try_get<game::Corpse>(bodyRoot);
            const auto* mob = reg.try_get<game::MobRef>(bodyRoot);
            const Appearance* rootAp = ap != nullptr ? ap : reg.try_get<Appearance>(bodyRoot);
            if (corpse != nullptr || mob != nullptr || rootAp != nullptr) {
                const game::FormRole role =
                    segment_role_of(rootAp, rr, isSphere, bodyRoot == e);
                if (mob != nullptr) {
                    inst.matId = mob_part_material(static_cast<game::MobKind>(mob->kind), role);
                } else if (corpse != nullptr && corpse->mobKind < game::kMobKindCount) {
                    inst.matId = mob_part_material(static_cast<game::MobKind>(corpse->mobKind), role);
                } else {
                    inst.matId = human_part_material(role, rootAp, reg.try_get<game::Armour>(bodyRoot));
                }
            }
        }
        const std::uint16_t mesh =
            named != kMeshNone ? named : (isSphere ? kMeshSphere : kMeshBox);
        out.add_dynamic(mesh, inst);
    }
    return bodies;
}

} // namespace giga::gpu
