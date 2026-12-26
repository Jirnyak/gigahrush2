#include "game/land.h"

#include <algorithm>
#include <utility>

#include "core/wrap.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/body_sheet.h"
#include "game/charge.h"
#include "game/container.h"
#include "game/deed.h"
#include "game/effect.h"
#include "game/prey.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "game/rpg.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/material_props.h"

namespace giga::game {

namespace {

void arm_now(Registry& reg, Entity prop, Entity source) {
    if (ChargeArmed* arm = reg.try_get<ChargeArmed>(prop)) {
        arm->atTick = 0u;
        if (arm->source == entt::null) arm->source = source;
        return;
    }
    reg.emplace<ChargeArmed>(
        prop, ChargeArmed{0u, source, static_cast<std::uint8_t>(DamageChannel::Kinetic)});
}

CellType thing_material(const Registry& reg, Entity e, Entity owner) {
    if (const PropOf* po = reg.try_get<const PropOf>(e); po != nullptr && prop_valid(po->id))
        return static_cast<CellType>(prop_def(po->id).matId);
    if (const BodySegment* bs = reg.try_get<const BodySegment>(e))
        return kFormSegs[form_def(bs->form).first + bs->seg].matId;
    if (const BodyPlan* plan = reg.try_get<const BodyPlan>(owner)) {
        const FormDef& def = form_def(plan->form);
        if (def.count > 0) return kFormSegs[def.first].matId;
    }
    return kCellAir;
}

}

void strike_noise(const HitSinks& s, const vec3& at, CellType mat, float energy, Entity source) {
    if (mat >= kMaterialStepCount || kMaterialImpact[mat] == SoundRow::Count) return;
    noise_publish(*s.noise, s.layer, at, sound_noise_energy(kMaterialImpact[mat], energy),
                  noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(source))));
}

Contact contact(const Registry& reg, float kg, const vec3& v, Entity target) {
    vec3 rel = v;
    if (target != entt::null && reg.valid(target))
        if (const Velocity* tv = reg.try_get<const Velocity>(target)) rel = v - tv->v;
    return Contact{0.5f * kg * dot(rel, rel), rel * kg};
}

void forget_holdings(Registry& reg, Entity e) {
    if (const Pickup* pk = reg.try_get<const Pickup>(e))
        publish_item_supply(reg, e, pk->item, -static_cast<std::int32_t>(pk->count));
    if (const Container* box = reg.try_get<const Container>(e))
        for (const ItemSlot& sl : box->inv.slots)
            if (sl.item != kInvalidItem && sl.count > 0)
                publish_item_supply(reg, e, sl.item, -static_cast<std::int32_t>(sl.count));
}

namespace {

void break_body_part(Registry& reg, Entity part, Entity root) {
    // Суставы ушедшего звена остаются висеть: решатель снимает их на своём шаге и будит соседей
    if (part != root) {
        reg.destroy(part);
        return;
    }
    if (root_take_segment(reg, root)) return;
    forget_holdings(reg, root);
    reg.destroy(root);
}

}

void land_thing(Registry& reg, const HitSinks& s, Entity e, Entity owner, const MatterHit& strike,
                const vec3& push, Entity source, std::uint32_t seed) {
    if (!reg.valid(e)) return;
    MatterHit h = strike;
    h.mat = thing_material(reg, e, owner);
    const Transform* tr = reg.try_get<const Transform>(e);
    const bool shielded = tr != nullptr && s.world->masks().shielded_at(tr->pos);
    strike_noise(s, h.at, h.mat, h.energy, source);
    if (shielded ||
        !carve_roll(carve_hash(seed, static_cast<std::uint32_t>(entt::to_integral(e)), 0u),
                    strike_power(h.energy, 0.0f), material_hardness(h.mat))) {
        impulse_at(reg, e, push, h.at);
        return;
    }
    const PropOf* po = reg.try_get<const PropOf>(e);
    if (po == nullptr || !prop_valid(po->id)) {
        const vec3 g = s.gravity->at(h.at);
        const float gl = length(g);
        const vec3 up = gl > 1e-6f ? g * (-1.0f / gl) : vec3{};
        const float speed = length(h.vel);
        const vec3 along = speed > 1e-3f ? h.vel * (1.0f / speed) : vec3{};
        push_broken(*s.particles, h.mat, h.at, along * 0.8f + up * 0.45f,
                    static_cast<std::uint32_t>(hp_of_energy(h.energy)), seed);
        break_body_part(reg, e, owner);
        return;
    }
    const auto& pd = prop_def(po->id);
    if (prop_blast_mps(pd) > 0.0f) {
        arm_now(reg, e, source);
        return;
    }
    if (reg.all_of<StaticPropTag>(e)) {
        prop_shot(reg, e, push, h.at, *s.bus, s.particles, seed, s.world, s.dirtyCells);
        return;
    }
    forget_holdings(reg, e);
    destroy_prop(reg, s.world, e, push, *s.bus, s.particles, s.dirtyCells, seed);
    if (pd.matId < kMaterialStepCount) {
        const SoundRow st = kMaterialStep[pd.matId];
        const SoundRow row =
            (st == SoundRow::StepWood || st == SoundRow::StepParquet) ? SoundRow::WoodBreak
            : st == SoundRow::StepGlass                                ? SoundRow::GlassShatter
                                                                       : SoundRow::Count;
        if (row != SoundRow::Count)
            noise_publish(*s.noise, s.layer, h.at, sound_noise(row),
                          noise_actor_token(
                              static_cast<std::uint32_t>(entt::to_integral(source))));
    }
}

void land_matter(const HitSinks& s, const MatterHit& h, std::uint32_t carveSeed,
                 Entity source) {
    s.carves->push(h.at.x, h.at.y, h.at.z, h.energy, carveSeed);
    strike_noise(s, h.at, h.mat, h.energy, source);
}

// разность долей, а не доля снятого: округления сходятся, и сумма ударов до нуля равна цене тела
static std::uint32_t wound_price(const Registry& reg, const BodySheetView& s, Entity target,
                                 std::int16_t applied, std::uint64_t tick) {
    const int full = body_ceiling(reg, target, Quantity::Hpmax, tick);
    if (full <= 0 || s.hp == nullptr) return 0u;
    const auto part = [&](int hp) {
        return std::uint64_t{kill_price(s)} * static_cast<std::uint64_t>(std::clamp(hp, 0, full)) /
               static_cast<std::uint64_t>(full);
    };
    return static_cast<std::uint32_t>(part(*s.hp + applied) - part(*s.hp));
}

void harm_land(Registry& reg, NpcPool& pool, EventBus& bus, Entity target, Entity source,
               const DamageResult& dmg, const vec3& at, std::uint64_t tick) {
    if (!dmg.hit || source == entt::null || !reg.valid(source)) return;
    const BodySheetView hurt = body_sheet(std::as_const(reg), pool, target);
    const std::uint32_t price = wound_price(reg, hurt, target, dmg.applied, tick);
    if (dmg.applied > 0 && source != target && reg.all_of<BodyKind>(source))
        if (const Transform* st = reg.try_get<const Transform>(source);
            st != nullptr && vec3_finite(st->pos))
            reg.emplace_or_replace<Struck>(target, Struck{tick, st->pos});
    deed_publish(bus, Deed{body_ref(pool, hurt), 0, kVerbStrike}, source, at, tick, price, 0,
                 DeedRefusal::None, target);
}

DamageResult act_land(Registry& reg, NpcPool& pool, ActionId action, Entity target,
                      std::int16_t raw, Entity source, const LandCtx& c) {
    DamageResult out;
    if (action >= kActionCount) return out;
    if (target != entt::null && reg.valid(target) &&
        !reg.any_of<Dead, Corpse, GodMode>(target)) {
        if (body_sheet(std::as_const(reg), pool, target).hp != nullptr)
            for (const EffectId id : act_effects(action))
                effect_apply(reg, target, id, c.tick);
    }
    const DamageChannel ch = kActionChannel[action];
    if (ch >= DamageChannel::Count) return out;
    out = apply_damage(reg, pool, target, raw, ch, source, c.particles, c.gravity, 0u, c.noise,
                       &c.at, c.part);
    if (!out.hit) return out;
    if (source == entt::null || !reg.valid(source)) return out;
    if (out.lethal)
        if (PlayerMelee* pm = reg.try_get<PlayerMelee>(source)) ++pm->kills;
    harm_land(reg, pool, *c.bus, target, source, out, c.at, c.tick);
    return out;
}

static void carve_particles(ParticleBurstQueue& q, const World& w, const CarveProposal& pr,
                            const CarveResult& res) {
    const std::size_t n = res.destroyed.size();
    const std::size_t left = q.count < kMaxParticleBursts ? kMaxParticleBursts - q.count : 0u;
    if (n == 0 || left == 0) return;
    const std::size_t bursts = std::min(n, std::max<std::size_t>(left / 2, 1u));
    const vec3 at{pr.x, pr.y, pr.z};
    for (std::size_t k = 0; k < bursts; ++k) {
        const std::size_t i0 = k * n / bursts;
        const std::size_t i1 = (k + 1) * n / bursts;
        const CarvedVoxel& v = res.destroyed[i0];
        const int cx = static_cast<int>(v.cell % kMacroDim);
        const int cy = static_cast<int>((v.cell / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(v.cell / (kMacroDim * kMacroDim));
        const vec3 atom{(static_cast<float>(cx * kSubDim + (v.bit & 7)) + 0.5f) * kVoxelSize,
                        (static_cast<float>(cy * kSubDim + ((v.bit >> 3) & 7)) + 0.5f) * kVoxelSize,
                        (static_cast<float>(cz * kSubDim + (v.bit >> 6)) + 0.5f) * kVoxelSize};
        const vec3 out = wrap_delta3(at, atom, kWorldExtent);
        const float len = length(out);
        const vec3 dir = len > 1e-3f ? out * (kBurstAim / len)
                                     : w.gravity().at(atom) * (-kBurstAim / std::max(
                                           length(w.gravity().at(atom)), 1e-6f));
        push_broken(q, v.mat, atom, dir, static_cast<std::uint32_t>(i1 - i0),
                    pr.seed ^ v.cell ^ static_cast<std::uint32_t>(k));
    }
}

CarveApplied apply_carve_proposal(World& w, const CarveProposal& pr,
                                  CarveScratch& scratch, CarveResult& res,
                                  std::vector<std::uint32_t>& matterDirty,
                                  ParticleBurstQueue* particles) {
    CarveOp op;
    op.x = pr.x;
    op.y = pr.y;
    op.z = pr.z;
    op.energy = pr.energy;
    op.seed = pr.seed;
    CarveApplied out;
    out.removed = carve_sphere(w, op, scratch, res);
    if (particles != nullptr && out.removed > 0) carve_particles(*particles, w, pr, res);
    if (pr.pourAtoms > 0u)
        out.poured = pour_matter(w, vec3{pr.x, pr.y, pr.z},
                                 static_cast<CellType>(pr.pourMat),
                                 static_cast<int>(pr.pourAtoms), matterDirty);
    return out;
}

}
