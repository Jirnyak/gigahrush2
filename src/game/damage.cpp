#include "game/damage.h"

#include <cmath>
#include <limits>

#include "core/calendar.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/item_charge.h"
#include "game/mob_ref.h"
#include "game/noise.h"
#include "game/npc_ref.h"
#include "game/verb_table.h"
#include "world/materials.h"
#include "world/stain.h"
#include "world/world.h"

namespace giga::game {

namespace {

// 900 с × 125 Гц × 365 / 2^22 = 9,79 суток: обида гаснет на 10-й границе суток, живёт 9–10 суток
constexpr std::uint64_t kGrudgeDaysWide =
    calendar_day(static_cast<std::uint64_t>(kVerbMemTtlS[kVerbCombat]) *
                 static_cast<std::uint64_t>(kSimHz)) +
    1u;
static_assert(kGrudgeDaysWide <= 255u, "срок обиды — байт слота отношений записи");
constexpr std::uint8_t kGrudgeDays = static_cast<std::uint8_t>(kGrudgeDaysWide);

// Percentage mitigation, clamped. A negative resist is a vulnerability, which is
// why this does not clamp the low end at zero.
int clamp_resist(std::int8_t resistPct) {
    int r = resistPct;
    if (r > 95) r = 95;    // never fully immune; a 100% wall is unkillable content
    if (r < -100) r = -100;
    return r;
}

bool vec3_finite(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

std::int16_t mitigate(std::int16_t raw, std::int8_t resistPct) {
    const int r = clamp_resist(resistPct);
    int out = raw - (raw * r) / 100;
    if (out < 0) out = 0;
    const int kMax = std::numeric_limits<std::int16_t>::max();
    if (out > kMax) out = kMax;
    return static_cast<std::int16_t>(out);
}

} // namespace

float armour_keep(const Registry& reg, Entity target, DamageChannel ch,
                  const NpcPool* pool, FormRole extraRole) {
    if (!reg.valid(target)) return 1.0f;
    const std::size_t i = static_cast<std::size_t>(ch);
    if (i >= kDamageChannels) return 1.0f;
    const Armour* a = reg.try_get<const Armour>(target);
    int resist = a != nullptr ? static_cast<int>(a->resist[i]) : 0;
    if (pool != nullptr && extraRole != FormRole::Count && i < kItemResistChannels) {
        const EquipSlot extraSlot = role_slot(extraRole);
        const NpcRef* n = reg.try_get<const NpcRef>(target);
        const Equipped* eq = reg.try_get<const Equipped>(target);
        if (n != nullptr && eq != nullptr && npc_ref_current(*pool, *n) &&
            pool->alive(n->id)) {
            const Inventory& inv = pool->inventory(n->id);
            const int idx = equipped_intact_index(inv, *eq, extraSlot);
            if (idx >= 0) {
                const ItemSlot& s = inv.slots[idx];
                const int sr = static_cast<int>(wear_resist_scale(
                    item_def(s.item).resist[i], wear255(s.item, s.charge)));
                if (sr > resist) resist = sr;
            }
        }
    }
    return static_cast<float>(100 - clamp_resist(static_cast<std::int8_t>(resist))) * 0.01f;
}

DamageResult apply_damage(Registry& reg, NpcPool& pool, Entity target,
                          std::int16_t raw, DamageChannel ch, Entity source,
                          const MacroGrid* grid, ParticleBurstQueue* particles,
                          const GravityField* gravity, std::uint8_t flags,
                          const StainSink* stain, std::uint64_t tick,
                          NoiseField* noise) {
    DamageResult out;
    if (!reg.valid(target) || raw <= 0) return out;
    if (reg.any_of<Dead, Corpse, GodMode>(target)) return out;

    // Where the HP lives depends on what the target is, and that is the only
    // branch: everything above and below is common.
    std::int16_t* hp = nullptr;
    NpcId aliveNpc = kInvalidNpc;
    if (MobRef* m = reg.try_get<MobRef>(target)) {
        hp = &m->hp;
    } else if (NpcRef* n = reg.try_get<NpcRef>(target)) {
        if (npc_ref_current(pool, *n) && pool.alive(n->id)) {
            hp = &pool.hp(n->id);
            aliveNpc = n->id;
        }
    }
    if (!hp) return out;  // nothing to damage; `hit` stays false

    // Mitigation happens exactly once, here. Nothing downstream sees `raw`.
    std::int16_t dmg = raw;

    if ((flags & kDmgPremitigated) == 0u)
        if (const Armour* a = reg.try_get<const Armour>(target)) {
            std::size_t i = static_cast<std::size_t>(ch);
            if (i < kDamageChannels) dmg = mitigate(dmg, a->resist[i]);
        }

    out.blocked = static_cast<std::int16_t>(raw - dmg);

    if (out.blocked > 0 && aliveNpc != kInvalidNpc)
        if (const Equipped* teq = reg.try_get<const Equipped>(target)) {
            if (wear_equipped(pool.inventory(aliveNpc), *teq, kTorsoSlot))
                sync_armour(reg, pool, target);
        }

    out.hit = true;
    const std::int16_t before = *hp;
    const int afterInt = static_cast<int>(before) - static_cast<int>(dmg);
    const std::int16_t after =
        afterInt > 0 ? static_cast<std::int16_t>(afterInt) : std::int16_t{0};
    *hp = after;

    out.applied = before > after ? static_cast<std::int16_t>(before - after)
                                 : std::int16_t{0};

    if (out.applied > 0 && reg.all_of<Velocity, Transform>(target)) {
        if (reg.valid(source) && reg.all_of<Transform>(source)) {
            const Transform& srcTr = reg.get<const Transform>(source);
            const Transform& tgtTr = reg.get<const Transform>(target);
            const vec3& srcPos = srcTr.pos;
            const vec3& tgtPos = tgtTr.pos;
            if (srcTr.layer == tgtTr.layer && vec3_finite(srcPos) && vec3_finite(tgtPos)) {
                // Toroidal on every axis — the world wraps in z exactly as in x/y
                // ([AGENTS.md]), and a knockback across the seam must not reverse.
                vec3 d{wrap_delta_f(srcPos.x, tgtPos.x, kWorldExtent),
                       wrap_delta_f(srcPos.y, tgtPos.y, kWorldExtent),
                       wrap_delta_f(srcPos.z, tgtPos.z, kWorldExtent)};
                if (gravity) {
                    const vec3 g = gravity->at(tgtPos);
                    const float gLen = length(g);
                    if (std::isfinite(gLen) && gLen > 1e-6f) {
                        // Strip the component along gravity: what is left is the floor plane.
                        const vec3 up = g * (-1.0f / gLen);
                        d = d - up * dot(d, up);
                    }
                }
                const float lenSq = dot(d, d);
                if (std::isfinite(lenSq) && lenSq > 0.001f) {
                    const Mass* km = reg.try_get<const Mass>(target);
                    const float kmass =
                        km != nullptr && std::isfinite(km->kg) && km->kg > 1.0f
                            ? km->kg
                            : kKnockbackRefMassKg;
                    const float dmgScale = std::fmax(
                        0.45f,
                        std::fmin(2.2f, 0.45f + static_cast<float>(out.applied) * 0.035f));
                    const float impulse = 2.5f * dmgScale * (kKnockbackRefMassKg / kmass);
                    auto& vel = reg.get<Velocity>(target);
                    if (vec3_finite(vel.v))
                        vel.v = vel.v + d * (impulse / std::sqrt(lenSq));
                }
            }
        }
    }
    out.lethal = (after == 0 && before > 0);

    if (noise != nullptr && ch != DamageChannel::Psi) {
        if (const Transform* tt = reg.try_get<const Transform>(target);
            tt != nullptr && vec3_finite(tt->pos)) {
            const std::uint32_t actor = noise_actor_token(
                static_cast<std::uint32_t>(entt::to_integral(target)));
            if (out.blocked > 0)
                noise_publish(*noise, tt->layer, tt->pos,
                              sound_noise(SoundRow::ArmorHit), actor);
            if (out.applied > 0 && !out.lethal)
                noise_publish(*noise, tt->layer, tt->pos,
                              sound_noise(SoundRow::PlayerHurt), actor);
        }
    }

    if (tick != kNoTick && out.applied > 0 && source != target && reg.valid(source) &&
        reg.any_of<NpcRef, MobRef>(source))
        if (const Transform* st = reg.try_get<const Transform>(source);
            st != nullptr && vec3_finite(st->pos)) {
            NpcHandle srcHandle = kInvalidHandle;
            if (const NpcRef* sr = reg.try_get<const NpcRef>(source);
                sr != nullptr && npc_ref_current(pool, *sr)) {
                srcHandle = npc_handle(sr->id, sr->gen);
                if (aliveNpc != kInvalidNpc && sr->id != aliveNpc && !out.lethal) {
                    (void)pool.set_relation(aliveNpc, sr->id, kRelHostile, RelKind::None,
                                            kGrudgeDays);
                    (void)pool.set_relation(sr->id, aliveNpc, kRelHostile, RelKind::None,
                                            kGrudgeDays);
                }
            }
            const Offence* srcOff = reg.try_get<const Offence>(source);
            const bool retaliatory = srcOff != nullptr && srcOff->who == target &&
                                     !srcOff->retaliatory;
            reg.emplace_or_replace<Offence>(
                target, Offence{source, st->pos, tick, srcHandle, retaliatory});
        }

    const bool bleeds = stain != nullptr && stain->world != nullptr && stain->dirty != nullptr;
    if ((particles || bleeds) && out.applied > 0 && ch != DamageChannel::Psi) {
        if (const Transform* tt = reg.try_get<const Transform>(target);
            tt != nullptr && vec3_finite(tt->pos)) {
            vec3 up{0.0f, 0.0f, 1.0f};
            if (gravity) {
                const vec3 g = gravity->at(tt->pos);
                const float gLen = length(g);
                if (std::isfinite(gLen) && gLen > 1e-6f) up = g * (-1.0f / gLen);
            }
            vec3 dir = up * 0.45f;
            if (reg.valid(source)) {
                if (const Transform* st = reg.try_get<const Transform>(source);
                    st != nullptr && vec3_finite(st->pos)) {
                    vec3 away{wrap_delta_f(st->pos.x, tt->pos.x, kWorldExtent),
                              wrap_delta_f(st->pos.y, tt->pos.y, kWorldExtent),
                              wrap_delta_f(st->pos.z, tt->pos.z, kWorldExtent)};
                    away = away - up * dot(away, up);  // drop the vertical part
                    const float len = length(away);
                    if (std::isfinite(len) && len > 1e-3f) dir = dir + away * (0.8f / len);
                }
            }
            const int n = 2 + out.applied / 3;
            const int drops = n > 18 ? 18 : n;
            const std::uint32_t seed =
                static_cast<std::uint32_t>(entt::to_integral(target)) ^
                (static_cast<std::uint32_t>(before) << 16) ^
                static_cast<std::uint32_t>(out.applied);
            if (particles != nullptr)
                if (const BodyParts* bp = reg.try_get<const BodyParts>(target);
                    bp != nullptr && bp->count > 0u)
                    push_broken(*particles, bp->part[0].matId, tt->pos + up * 0.9f, dir,
                                static_cast<std::uint32_t>(out.applied), seed);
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
        if (npc_ref_current(pool, *n) && pool.alive(n->id)) {
            hp = &pool.hp(n->id);
            cap = pool.max_hp(n->id);
        }
    }
    if (hp == nullptr || *hp >= cap) return 0;
    const int room = static_cast<int>(cap) - static_cast<int>(*hp);
    const int got = static_cast<int>(amount) < room ? static_cast<int>(amount) : room;
    *hp = static_cast<std::int16_t>(static_cast<int>(*hp) + got);
    return static_cast<std::int16_t>(got);
}

static ItemId equipped_armour(const Inventory& inv, const Equipped* eq) {
    // Strict decision read, same rule as equipped_melee above. [equip.h]
    if (eq) return equipped_item(inv, *eq, kTorsoSlot);
    ItemId best = kInvalidItem;
    int bestSum = 0;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        const ItemDef& d = item_def(s.item);
        if (d.equipRole != FormRole::Rigid) continue;
        int sum = 0;
        for (std::size_t c = 0; c < kItemResistChannels; ++c) sum += d.resist[c];
        if (sum > bestSum) { bestSum = sum; best = s.item; }
    }
    return best;
}

void sync_armour(Registry& reg, const NpcPool& pool, Entity e) {
    if (!reg.valid(e)) return;
    const NpcRef* n = reg.try_get<const NpcRef>(e);
    if (!n || !npc_ref_current(pool, *n) || !pool.alive(n->id)) return;

    const Equipped* eq = reg.try_get<const Equipped>(e);
    const Inventory& inv = pool.inventory(n->id);
    const ItemId worn = equipped_armour(inv, eq);
    if (worn == kInvalidItem) {
        if (reg.all_of<Armour>(e)) reg.remove<Armour>(e);
        return;
    }
    std::uint8_t cond = 255;
    if (eq) {
        const int ai = equipped_index(inv, *eq, kTorsoSlot);
        if (ai >= 0) cond = wear255(worn, inv.slots[ai].charge);
    }
    const ItemDef& d = item_def(worn);
    Armour a{};
    for (std::size_t c = 0; c < kDamageChannels; ++c)
        a.resist[c] = wear_resist_scale(d.resist[c], cond);
    reg.emplace_or_replace<Armour>(e, a);
}

} // namespace giga::game
