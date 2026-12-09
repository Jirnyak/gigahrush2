#include "game/damage.h"

#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/item_charge.h"
#include "game/mob_ref.h"
#include "game/npc_ref.h"
#include "world/materials.h"
#include "world/stain.h"
#include "world/world.h"

namespace giga::game {

namespace {

// Percentage mitigation, clamped. A negative resist is a vulnerability, which is
// why this does not clamp the low end at zero.
int clamp_resist(std::int8_t resistPct) {
    int r = resistPct;
    if (r > 95) r = 95;    // never fully immune; a 100% wall is unkillable content
    if (r < -100) r = -100;
    return r;
}

std::int16_t mitigate(std::int16_t raw, std::int8_t resistPct) {
    const int r = clamp_resist(resistPct);
    int out = raw - (raw * r) / 100;
    if (out < 0) out = 0;
    return static_cast<std::int16_t>(out);
}

} // namespace

float armour_keep(const Registry& reg, Entity target, DamageChannel ch) {
    const Armour* a = reg.try_get<Armour>(target);
    const std::size_t i = static_cast<std::size_t>(ch);
    if (a == nullptr || i >= kDamageChannels) return 1.0f;
    return static_cast<float>(100 - clamp_resist(a->resist[i])) * 0.01f;
}

DamageResult apply_damage(Registry& reg, NpcPool& pool, Entity target,
                          std::int16_t raw, DamageChannel ch, Entity source,
                          const MacroGrid* grid, ParticleBurstQueue* particles,
                          const GravityField* gravity, std::uint8_t flags,
                          const StainSink* stain, std::uint64_t tick) {
    DamageResult out;
    if (!reg.valid(target) || raw <= 0) return out;
    if (reg.all_of<Dead>(target)) return out;  // already scheduled to die
    if (reg.all_of<GodMode>(target)) return out; // console god mode: untouchable

    // Mitigation happens exactly once, here. Nothing downstream sees `raw`.
    std::int16_t dmg = raw;

    if ((flags & kDmgPremitigated) == 0u)
        if (const Armour* a = reg.try_get<Armour>(target)) {
            std::size_t i = static_cast<std::size_t>(ch);
            if (i < kDamageChannels) dmg = mitigate(dmg, a->resist[i]);
        }

    out.blocked = static_cast<std::int16_t>(raw - dmg);

    if (out.blocked > 0)
        if (const NpcRef* tn = reg.try_get<NpcRef>(target))
            if (pool.valid(tn->id))
                if (const Equipped* teq = reg.try_get<Equipped>(target)) {
                    if (wear_equipped(pool.inventory(tn->id), *teq, EquipSlot::Armor))
                        sync_armour(reg, pool, target);
                }

    // Where the HP lives depends on what the target is, and that is the only
    // branch: everything above and below is common.
    std::int16_t* hp = nullptr;
    if (MobRef* m = reg.try_get<MobRef>(target)) {
        hp = &m->hp;
    } else if (NpcRef* n = reg.try_get<NpcRef>(target)) {
        if (pool.valid(n->id)) hp = &pool.hp(n->id);
    }
    if (!hp) return out;  // nothing to damage; `hit` stays false

    out.hit = true;
    const std::int16_t before = *hp;
    std::int16_t after = static_cast<std::int16_t>(before - dmg);
    if (after < 0) after = 0;
    *hp = after;

    out.applied = static_cast<std::int16_t>(before - after);

    if (out.applied > 0 && reg.all_of<Velocity, Transform>(target)) {
        if (reg.valid(source) && reg.all_of<Transform>(source)) {
            const vec3& srcPos = reg.get<Transform>(source).pos;
            const vec3& tgtPos = reg.get<Transform>(target).pos;
            // Toroidal on every axis — the world wraps in z exactly as in x/y
            // ([AGENTS.md]), and a knockback across the seam must not reverse.
            vec3 d{wrap_delta_f(srcPos.x, tgtPos.x, kWorldExtent),
                   wrap_delta_f(srcPos.y, tgtPos.y, kWorldExtent),
                   wrap_delta_f(srcPos.z, tgtPos.z, kWorldExtent)};
            if (gravity) {
                const vec3 g = gravity->at(tgtPos);
                const float gLen = length(g);
                if (gLen > 1e-6f) {
                    // Strip the component along gravity: what is left is the floor plane.
                    const vec3 up = g * (-1.0f / gLen);
                    d = d - up * dot(d, up);
                }
            }
            const float lenSq = dot(d, d);
            if (lenSq > 0.001f) {
                const Mass* km = reg.try_get<Mass>(target);
                const float kmass = km != nullptr && km->kg > 1.0f
                                        ? km->kg
                                        : kKnockbackRefMassKg;
                const float impulse = 2.5f * (kKnockbackRefMassKg / kmass);
                auto& vel = reg.get<Velocity>(target);
                vel.v = vel.v + d * (impulse / std::sqrt(lenSq));
            }
        }
    }
    out.lethal = (after == 0 && before > 0);

    if (tick != kNoTick && out.applied > 0 && source != target && reg.valid(source) &&
        reg.any_of<NpcRef, MobRef>(source))
        if (const Transform* st = reg.try_get<Transform>(source))
            reg.emplace_or_replace<Offence>(target, Offence{source, st->pos, tick});

    const bool bleeds = stain != nullptr && stain->world != nullptr && stain->dirty != nullptr;
    if ((particles || bleeds) && out.applied > 0 && ch != DamageChannel::Psi) {
        if (const Transform* tt = reg.try_get<Transform>(target)) {
            vec3 up{0.0f, 0.0f, 1.0f};
            if (gravity) {
                const vec3 g = gravity->at(tt->pos);
                const float gLen = length(g);
                if (gLen > 1e-6f) up = g * (-1.0f / gLen);
            }
            vec3 dir = up * 0.45f;
            if (reg.valid(source)) {
                if (const Transform* st = reg.try_get<Transform>(source)) {
                    vec3 away{wrap_delta_f(st->pos.x, tt->pos.x, kWorldExtent),
                              wrap_delta_f(st->pos.y, tt->pos.y, kWorldExtent),
                              wrap_delta_f(st->pos.z, tt->pos.z, kWorldExtent)};
                    away = away - up * dot(away, up);  // drop the vertical part
                    const float len = length(away);
                    if (len > 1e-3f) dir = dir + away * (0.8f / len);
                }
            }
            const int n = 2 + out.applied / 3;
            const int drops = n > 18 ? 18 : n;
            const std::uint32_t seed =
                static_cast<std::uint32_t>(entt::to_integral(target)) ^
                (static_cast<std::uint32_t>(before) << 16) ^
                static_cast<std::uint32_t>(out.applied);
            if (particles)
                particles->push(tt->pos + up * 0.9f, dir, ParticleKind::Blood,
                                static_cast<std::uint8_t>(drops), kMatBlood, seed);
            if (bleeds) {
                const CellStep down = regime_down(stain->world->gravity().effective_regime());
                const vec3 bias{static_cast<float>(down.x) * 0.35f,
                                static_cast<float>(down.y) * 0.35f,
                                static_cast<float>(down.z) * 0.35f};
                stain_splat(*stain->world, tt->pos, bias, 1.6f, drops, kStainBlood, seed,
                            *stain->dirty);
            }
        }
    }

    if (out.applied > 0 && static_cast<std::size_t>(ch) < kDamageChannels)
        if (Acting* act = reg.try_get<Acting>(target))
            (void)break_flow(*act, ActSlot::Body, kBreakHurt);

    if (out.lethal)
        reg.emplace<Dead>(target,
                          Dead{source, static_cast<std::uint8_t>(ch)});
    return out;
}

std::int16_t apply_heal(Registry& reg, NpcPool& pool, Entity target, std::int16_t amount) {
    if (amount <= 0 || !reg.valid(target) || reg.any_of<Dead, Corpse>(target)) return 0;
    std::int16_t* hp = nullptr;
    std::int16_t cap = 0;
    if (MobRef* m = reg.try_get<MobRef>(target)) {
        hp = &m->hp;
        cap = m->maxHp;
    } else if (NpcRef* n = reg.try_get<NpcRef>(target)) {
        if (pool.valid(n->id)) {
            hp = &pool.hp(n->id);
            cap = pool.max_hp(n->id);
        }
    }
    if (hp == nullptr || *hp >= cap) return 0;
    const std::int16_t room = static_cast<std::int16_t>(cap - *hp);
    const std::int16_t got = amount < room ? amount : room;
    *hp = static_cast<std::int16_t>(*hp + got);
    return got;
}

ItemId equipped_armour(const Inventory& inv, const Equipped* eq) {
    // Strict decision read, same rule as equipped_melee above. [equip.h]
    if (eq) return equipped_item(inv, *eq, EquipSlot::Armor);
    ItemId best = kInvalidItem;
    int bestSum = 0;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        const ItemDef& d = item_def(s.item);
        if (d.equipSlot != static_cast<std::uint8_t>(EquipSlot::Armor)) continue;
        int sum = 0;
        for (std::size_t c = 0; c < kItemResistChannels; ++c) sum += d.resist[c];
        if (sum > bestSum) { bestSum = sum; best = s.item; }
    }
    return best;
}

void sync_armour(Registry& reg, const NpcPool& pool, Entity e) {
    if (!reg.valid(e)) return;
    const NpcRef* n = reg.try_get<NpcRef>(e);
    if (!n || !pool.valid(n->id)) return;

    const Equipped* eq = reg.try_get<Equipped>(e);
    const Inventory& inv = pool.inventory(n->id);
    const ItemId worn = equipped_armour(inv, eq);
    if (worn == kInvalidItem) {
        if (reg.all_of<Armour>(e)) reg.remove<Armour>(e);
        return;
    }
    std::uint8_t cond = 255;
    if (eq) {
        const int ai = equipped_index(inv, *eq, EquipSlot::Armor);
        if (ai >= 0) cond = wear255(worn, inv.slots[ai].charge);
    }
    const ItemDef& d = item_def(worn);
    Armour a{};
    for (std::size_t c = 0; c < kDamageChannels; ++c)
        a.resist[c] = wear_resist_scale(d.resist[c], cond);
    reg.emplace_or_replace<Armour>(e, a);
}

} // namespace giga::game
