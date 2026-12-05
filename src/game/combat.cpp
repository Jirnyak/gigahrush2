#include "game/combat.h"
#include <cstdio>

#include <cmath>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/container.h"
#include "game/room_supply.h"
#include "game/embody.h"
#include "game/hunt.h"
#include "game/inventory.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "game/deed.h"
#include "sim/cell_bins.h"
#include "world/medium.h"
#include "sim/rigid.h"
#include "world/material_props.h"
#include "core/tick.h"


#include "game/ai.h"
#include "game/prey.h"
#include "game/mob_behaviour.h"
#include "game/place.h"
#include "game/patrol.h"
#include "game/wander.h"
#include "game/mob_table.h"
#include "game/monster_traits.h"
#include "game/ranged_pick.h"
#include "game/ranged_table.h"
#include "game/rpg.h"
#include "game/effect.h"
#include "game/weapon_table.h"
#include "sim/camera.h"
#include "sim/drag.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/destruct.h"
#include "world/los.h"
#include "world/stain.h"
#include "world/world.h"
#include "world/types.h"


namespace giga::game {

namespace {

inline float& axis(vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }

vec3 muzzle_point(const vec3& from, const vec3& unitDir, const vec3& sourcePos) {
    // Clearance, not just contact: the hit test is `<=`, and the shot's own first
    // integration step must not walk it back in.
    const float r = kProjHitRadius + 0.05f;
    const vec3 d{wrap_delta_f(sourcePos.x, from.x, kWorldExtent),
                 wrap_delta_f(sourcePos.y, from.y, kWorldExtent),
                 wrap_delta_f(sourcePos.z, from.z, kWorldExtent)};
    const float b = dot(unitDir, d);
    const float c = dot(d, d) - r * r;
    const float disc = b * b - c;
    float t = kMuzzleForward;
    if (disc > 0.0f) {
        const float exit = -b + std::sqrt(disc);
        if (exit > t) t = exit;
    }
    return vec3{wrapf(from.x + unitDir.x * t, kWorldExtent),
                wrapf(from.y + unitDir.y * t, kWorldExtent),
                wrapf(from.z + unitDir.z * t, kWorldExtent)};
}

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

inline GravityRegime resolve_regime(const GravityField& gf) {
    return gf.regime == GravityRegime::Custom ? regime_from_vector(gf.global)
                                              : gf.regime;
}

} // namespace

bool entity_health(const Registry& reg, const NpcPool& pool, Entity e,
                   std::int16_t& hp, std::int16_t& maxHp) {
    if (!reg.valid(e)) return false;
    if (const MobRef* m = reg.try_get<MobRef>(e)) {
        hp = m->hp;
        maxHp = m->maxHp;
        return true;
    }
    if (const NpcRef* n = reg.try_get<NpcRef>(e)) {
        if (!pool.valid(n->id)) return false;
        // const_cast: NpcPool's accessors are non-const by design (it is an SoA
        // table meant to be written through), but reading is genuinely const here.
        NpcPool& p = const_cast<NpcPool&>(pool);
        hp = p.hp(n->id);
        maxHp = p.max_hp(n->id);
        return true;
    }
    return false;
}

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

    // Counterplay Vulnerability Floor (e.g. Fire vs Plant/Shark/Swarm monsters)
    if ((flags & kDmgNoFloor) == 0u)
        if (const MobRef* m = reg.try_get<MobRef>(target)) {
            dmg = trait_counterplay_damage(m->kind, static_cast<std::uint8_t>(ch), dmg, m->maxHp);
        }

    if ((flags & kDmgPremitigated) == 0u)
        if (const Armour* a = reg.try_get<Armour>(target)) {
            std::size_t i = static_cast<std::size_t>(ch);
            if (i < kDamageChannels) dmg = mitigate(dmg, a->resist[i]);
        }

    // Defender behaviour incoming damage multiplier (e.g. WallBrace armour against walls)
    if (grid && reg.all_of<MobRef>(target)) {
        if (const MobRef* m = reg.try_get<MobRef>(target)) {
            if (static_cast<std::size_t>(m->kind) < kMobKindCount) {
                const MobDef& def = kMobTable[m->kind];
                const auto beh = static_cast<MobBehaviour>(def.behaviour);
                if (wall_query_needed(def.aiFlags, beh)) {
                    if (const Transform* tr = reg.try_get<Transform>(target)) {
                        const bool nearWall = body_wall_adjacent(*grid, tr->pos);
                        const float incMult = behaviour_incoming_mult(beh, nearWall);
                        if (incMult != 1.0f) {
                            int mitigated = static_cast<int>(static_cast<float>(dmg) * incMult + 0.5f);
                            if (mitigated < 1 && dmg > 0) mitigated = 1;
                            dmg = static_cast<std::int16_t>(mitigated);
                        }
                    }
                }
            }
        }
    }

    out.blocked = static_cast<std::int16_t>(raw - dmg);

    if (out.blocked > 0)
        if (const NpcRef* tn = reg.try_get<NpcRef>(target))
            if (pool.valid(tn->id))
                if (const Equipped* teq = reg.try_get<Equipped>(target)) {
                    const std::uint32_t seed =
                        hash3(tn->id, static_cast<std::uint32_t>(
                                          pool.hp(tn->id) + 32768),
                              static_cast<std::uint32_t>(out.blocked));
                    if (wear_equipped(pool.inventory(tn->id), *teq,
                                      EquipSlot::Armor, seed))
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
                                static_cast<std::uint8_t>(drops), 0, seed);
            if (bleeds) {
                const CellStep down = regime_down(resolve_regime(stain->world->gravity()));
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

DeathCause death_cause(const Registry& reg, Entity victim, const Dead& d) {
    if (d.killer == kWorldActor)
        return d.channel == static_cast<std::uint8_t>(kDamageChannels)
                   ? DeathCause::Attrition
                   : DeathCause::World;
    if (!reg.valid(d.killer)) return DeathCause::Unknown;
    if (reg.all_of<MobRef>(d.killer)) return DeathCause::Monster;
    if (reg.all_of<CameraTag>(d.killer)) return DeathCause::Human;
    if (reg.all_of<NpcRef>(d.killer)) return DeathCause::Resident;
    return DeathCause::Unknown;
}

std::uint32_t finalize_deaths(Registry& reg, const LevelStack& stack,
                              NpcPool& pool, EventBus& bus,
                              std::uint64_t tick, NoiseField* noise,
                              DeathCauses* causes) {
    // Collect before destroying: mutating while iterating a view invalidates it.
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    for (auto e : reg.view<const Dead>()) doomed.push_back(e);

    // ПРИЧИНЫ — ПРЕД-ПРОХОДОМ (довод в заголовке): цикл ниже меняет убийц
    // того же пакета.
    if (causes != nullptr)
        for (Entity e : doomed) {
            const std::size_t c = static_cast<std::size_t>(
                death_cause(reg, e, reg.get<const Dead>(e)));
            if (reg.all_of<MobRef>(e))
                ++causes->mob[c];
            else if (reg.all_of<NpcRef>(e))
                ++causes->resident[c];
        }

    for (Entity e : doomed) {
        const Dead& d = reg.get<const Dead>(e);

        // актор шума — жертва, а не убийца: иначе моб-убийца отбросил бы этот шум как свой
        if (noise)
            if (const Transform* tr = reg.try_get<Transform>(e))
                noise_publish(*noise, tr->layer, tr->pos, body_fall_noise(),
                              static_cast<std::uint32_t>(entt::to_integral(e)));

        std::uint32_t victim = kInvalidNpc;
        NpcHandle victimHandle = kDeedNotPerson;
        std::uint32_t kind = 0xFFu;
        Inventory spilledInv{};
        if (const NpcRef* n = reg.try_get<NpcRef>(e)) {
            victim = n->id;
            if (pool.valid(n->id)) victimHandle = npc_handle(n->id, n->gen);
            if (pool.valid(n->id)) {
                Inventory& live = pool.inventory(n->id);
                spilledInv = live;
                for (ItemSlot& s : live.slots) {
                    s.item = kInvalidItem;
                    s.count = 0;
                }
                pool.kill(n->id);
            }
        }

        std::uint8_t victimLevel = 1;
        if (const MobRef* m = reg.try_get<MobRef>(e)) {
            kind = m->kind;
            victimLevel = m->level;
        } else if (const RpgStats* vs = reg.try_get<const RpgStats>(e)) {
            victimLevel = vs->level;
        } else if (victim != kInvalidNpc && pool.valid(victim)) {
            victimLevel = pool.level(victim);
        }

        bus.publish(EventType::NpcDied, victim, kind,
                    static_cast<std::uint32_t>(entt::to_integral(d.killer)), tick);
        if (const Transform* vt = reg.try_get<Transform>(e)) {
            const std::uint32_t price =
                d.killer == e ? 0u
                : kind != 0xFFu
                    ? xp_for_monster_kill(static_cast<MobKind>(kind), victimLevel)
                    : xp_for_npc_kill(victimLevel);
            deed_publish(bus, kVerbKill, d.killer, victimHandle, vt->pos, tick, price);
        }

        if (reg.all_of<CameraTag>(e)) {
            reg.remove<CameraTag, Controller>(e);
            if (reg.all_of<GodMode>(e)) reg.remove<GodMode>(e);
            if (reg.all_of<NoClip>(e)) reg.remove<NoClip>(e);
        }

        // Convert NPC/mob entity to a persistent fallen Corpse on the floor
        if (reg.valid(e)) {
            // Pure NPC deaths carry NpcRef only — MobRef is optional.
            if (reg.all_of<MobRef>(e)) reg.remove<MobRef>(e);
            if (reg.all_of<Acting>(e)) reg.remove<Acting>(e);
            reg.remove<Dead>(e);
            if (reg.all_of<AiBrain>(e)) reg.remove<AiBrain>(e);
            if (reg.all_of<WanderTarget>(e)) reg.remove<WanderTarget>(e);
            if (reg.all_of<ErrandPlan>(e)) reg.remove<ErrandPlan>(e);
            if (reg.all_of<PatrolPlan>(e)) reg.remove<PatrolPlan>(e);

            if (!reg.all_of<Velocity>(e)) reg.emplace<Velocity>(e);
            reg.emplace_or_replace<PropFallMode>(e, PropFallMode::RagdollRoll);
            reg.emplace_or_replace<DynamicBodyTag>(e);
            const vec3 bodyHalf = reg.all_of<AABB>(e)
                                      ? reg.get<AABB>(e).half
                                      : vec3{0.4f, 0.4f, 0.9f};
            {
                const float kg =
                    reg.all_of<Mass>(e) ? reg.get<Mass>(e).kg : Mass{}.kg;
                const Transform* btr = reg.try_get<const Transform>(e);
                const GravityFrame gf =
                    (btr && stack.valid(btr->layer))
                        ? steer_frame_of(&stack.layer(btr->layer).gravity())
                        : regime_frame(GravityRegime::Zero);
                const Look* lk = reg.try_get<const Look>(e);
                const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
                const FormId form = plan ? plan->form : FormId::Humanoid;
                spawn_form_segments(reg, e, form, bodyHalf, kg,
                                    kFleshRestitution, kFleshFriction, gf,
                                    lk ? lk->dir : vec3{0.0f, 0.0f, 0.0f});
            }
            if (auto* rend = reg.try_get<Renderable>(e)) {
                // Darken & desaturate tint to read as a cold fallen body
                rend->color = vec3{rend->color.x * 0.35f, rend->color.y * 0.35f, rend->color.z * 0.40f};
            }

            Corpse corpse;
            corpse.mobKind = static_cast<std::uint8_t>(kind);
            corpse.deathTick = static_cast<std::uint32_t>(tick);
            corpse.bodyHalf = bodyHalf;
            if (!reg.all_of<Container>(e)) reg.emplace<Container>(e);
            Container& lootBox = reg.get<Container>(e);

            {
                const Transform* bodyTr = reg.try_get<const Transform>(e);
                const LayerId bodyLayer = bodyTr ? bodyTr->layer : LayerId{0};
                const vec3 bodyPos = bodyTr ? bodyTr->pos : vec3{0.0f, 0.0f, 0.0f};
                const float cs = static_cast<float>(kCellSize);
                const int bx = wrap_macro(static_cast<int>(std::floor(bodyPos.x / cs)));
                const int by = wrap_macro(static_cast<int>(std::floor(bodyPos.y / cs)));
                const int bz = wrap_macro(static_cast<int>(std::floor(bodyPos.z / cs)));

                auto push_corpse = [&](ItemId id, std::uint16_t count,
                                       std::uint8_t cond) -> std::uint16_t {
                    if (id == kInvalidItem || count == 0) return 0;
                    const std::uint16_t left =
                        inventory_give(lootBox.inv, id, count, cond);
                    if (bodyTr != nullptr && left < count)
                        supply_item_at(reg, bodyPos, id,
                                       static_cast<int>(count - left));
                    return left;
                };
                auto push_cell_containers = [&](ItemId id, std::uint16_t count,
                                                std::uint8_t cond) -> std::uint16_t {
                    if (id == kInvalidItem || count == 0 || !bodyTr) return count;
                    std::uint16_t left = count;
                    for (auto ce : reg.view<Container, const Transform>()) {
                        if (left == 0) break;
                        const Transform& ct = reg.get<const Transform>(ce);
                        if (ct.layer != bodyLayer || container_lock(reg, ce) != kNoCond)
                            continue;
                        const int cx = wrap_macro(static_cast<int>(std::floor(ct.pos.x / cs)));
                        const int cy = wrap_macro(static_cast<int>(std::floor(ct.pos.y / cs)));
                        const int cz = wrap_macro(static_cast<int>(std::floor(ct.pos.z / cs)));
                        if (cx != bx || cy != by || cz != bz) continue;
                        Container& c = reg.get<Container>(ce);
                        const std::uint16_t before = left;
                        left = inventory_give(c.inv, id, left, cond);
                        if (left < before)
                            supply_item_at(reg, ct.pos, id,
                                           static_cast<int>(before - left));
                    }
                    return left;
                };

                for (const ItemSlot& s : spilledInv.slots) {
                    if (s.item == kInvalidItem || s.count == 0) continue;
                    std::uint16_t left = push_corpse(s.item, s.count, s.condition);
                    if (left > 0)
                        (void)push_cell_containers(s.item, left, s.condition);
                }
            }


            reg.emplace<Corpse>(e, corpse);
            reg.emplace_or_replace<Interactable>(
                e, Interactable{Interactable::Kind::Corpse, true});

        }


    }
    return static_cast<std::uint32_t>(doomed.size());
}



std::uint32_t mob_attack_step(Registry& reg, const MacroGrid& grid,
                             NpcPool& pool, EventBus& bus,
                             LayerId layer, float dt, std::uint64_t tick,
                             ParticleBurstQueue* particles,
                             const GravityField* gravity,
                             bool samosborFrenzy, const StainSink* stain) {
    Entity player = entt::null;
    vec3 playerPos{0, 0, 0};
    for (auto e : reg.view<const CameraTag, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (const NpcRef* nr = reg.try_get<NpcRef>(e))
            if (!mob_hostile_to(pool, nr->id)) continue;
        player = e;
        playerPos = tr.pos;
        break;
    }

    std::uint16_t elapsedMs =
        static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);
    if (elapsedMs == 0) elapsedMs = 1;
    if (samosborFrenzy) {
        // Active Samosbor blood frenzy: monsters swing ~15% faster (the rounded
        // integer step lands at +12.5% for the 125 Hz 8 ms tick).
        elapsedMs = static_cast<std::uint16_t>(elapsedMs + (elapsedMs * 15u + 50u) / 100u);
    }

    struct Swing {
        Entity mob;
        // Per-swing now, not one shared victim: a monster may be hunting a resident
        // while its neighbour is hunting the player ([hunt.h]).
        Entity target;
        std::int16_t raw;
        std::uint16_t cd;
        bool ranged;         // launch a projectile instead of touching the victim
        vec3 from;           // launch origin, captured while the view was alive
        vec3 to;             // aim point, captured with it
        std::uint16_t projSpeedCmps;
        std::uint8_t proj;   // ProjType, copied off the row so the launch can read it
    };
    static thread_local std::vector<Swing> queued;
    queued.clear();
    static thread_local CellBins preyBins8m;
    bool preyBinsBuilt = false;

    for (auto e : reg.view<const MobRef, const Transform, Acting>()) {
        Acting& act = reg.get<Acting>(e);

        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const MobRef& mr = reg.get<const MobRef>(e);
        if (static_cast<std::size_t>(mr.kind) >= kMobKindCount) continue;
        const MobDef& def = kMobTable[mr.kind];

        const ActionId doing = acting_what(act, ActSlot::Body, tick);
        const bool aiming =
            doing == kActShot && !acting_applied(act, ActSlot::Body);
        if (locked_now<ActLock>(reg, e, tick)) {
            (void)break_action(act, ActSlot::Body, kBreakLock, tick);
            continue;
        }
        if (!aiming && acting_busy(act, ActSlot::Body, tick)) continue;

        // стрелок контроля бьёт эффектом снаряда (паутина при уроне 0): отсев по dmg == 0 его не трогает
        const bool control =
            static_cast<ProjType>(def.projType) != ProjType::Bullet &&
            def.shotRangeMm != 0;
        if (def.dmg == 0 && !control) continue;

        // поиск добычи внутри живого view законен: nearest_prey читает const Registry и хранилищ не создаёт
        Entity victim = player;
        vec3 victimPos = playerPos;
        if (mob_hunts_npcs(static_cast<std::uint32_t>(entt::to_integral(e)), tick)) {
            bool playerClose = false;
            if (player != entt::null) {
                const float px = wrap_delta_f(tr.pos.x, playerPos.x, kWorldExtent);
                const float py = wrap_delta_f(tr.pos.y, playerPos.y, kWorldExtent);
                const float pz = wrap_delta_f(tr.pos.z, playerPos.z, kWorldExtent);
                playerClose =
                    px * px + py * py + pz * pz <= kHuntRadius * kHuntRadius;
            }
            if (!playerClose) {
                if (!preyBinsBuilt) {
                    fill_npc_bins_8m(reg, layer, preyBins8m);
                    preyBinsBuilt = true;
                }
                const Prey pr = nearest_prey(reg, pool, layer, tr.pos,
                                             kHuntRadius, &preyBins8m);
                if (pr.e != entt::null) {
                    victim = pr.e;
                    victimPos = pr.pos;
                }
            }
        }
        if (victim == entt::null) continue;

        // Distances are toroidal.
        const float dx = wrap_delta_f(tr.pos.x, victimPos.x, kWorldExtent);
        const float dy = wrap_delta_f(tr.pos.y, victimPos.y, kWorldExtent);
        const float dz = wrap_delta_f(tr.pos.z, victimPos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;

        float dmg = def.dmg == 0
                        ? 0.0f
                        : static_cast<float>(mob_hp_at_level(def.dmg, mr.level));
        const auto beh = static_cast<MobBehaviour>(def.behaviour);
        const bool nearWall = wall_query_needed(def.aiFlags, beh)
                                  ? body_wall_adjacent(grid, tr.pos)
                                  : false;
        if (behaviour_claims_damage(beh)) {
            dmg *= behaviour_damage_mult(beh, nearWall);
        } else if (has_flag(def.aiFlags, AiFlag::WallBias)) {
            dmg *= wall_bias_damage(def.aiFlags, nearWall);
        }

        if (const Look* vl = reg.try_get<Look>(victim)) {
            if (const Transform* vt = reg.try_get<Transform>(victim)) {
                const float pdx = wrap_delta_f(vt->pos.x, tr.pos.x, kWorldExtent);
                const float pdy = wrap_delta_f(vt->pos.y, tr.pos.y, kWorldExtent);
                const float pdz = wrap_delta_f(vt->pos.z, tr.pos.z, kWorldExtent);
                dmg *= facing_damage_mult(beh, vl->dir, pdx, pdy, pdz);
            }
        }

        // Burst damage multiplier for FractureSprint (sprint phase)
        const float dist = std::sqrt(d2);
        const BurstPhase bp = burst_phase(
            beh, static_cast<std::uint32_t>(entt::to_integral(e)), tick, dist);
        dmg *= burst_damage_mult(bp);

        const std::int16_t raw = static_cast<std::int16_t>(dmg);

        // raw > 0 стережёт ветку: удар в 0 apply_damage отвергнет, темп не встанет — очередь каждый тик
        const float reach = behaviour_melee_reach(beh, def.meleeReachMm, nearWall);
        if (raw > 0 && d2 <= reach * reach) {
            if (aiming) break_action(act, ActSlot::Body, kBreakTarget, tick);
            queued.push_back(Swing{e, victim, raw, def.attackCdMs, false, tr.pos,
                                   victimPos, 0, def.projType});
            continue;
        }

        // Ranged. 13 of the 69 kinds; the rest have shotRangeMm == 0 and stop here.
        if (def.shotRangeMm == 0) continue;
        const float maxR = static_cast<float>(def.shotRangeMm) * 0.001f;  // мм → м
        const float minR = static_cast<float>(def.minRangeMm) * 0.001f;
        if (d2 > maxR * maxR || d2 < minR * minR) {
            if (aiming) break_action(act, ActSlot::Body, kBreakTarget, tick);
            continue;
        }

        if (aiming) {
            if (!acting_take_apply(act, ActSlot::Body, tick)) continue; // ещё замах
            queued.push_back(Swing{e, victim, raw, 0, true, tr.pos,
                                   victimPos, def.projSpeedCmps, def.projType});
            continue;
        }
        if (act_start(act, kActShot,
                      ActCarrier{.windupMs = def.windupMs,
                                 .lenMs = def.attackCdMs},
                      tick) &&
            acting_take_apply(act, ActSlot::Body, tick))
            queued.push_back(Swing{e, victim, raw, 0, true, tr.pos,
                                   victimPos, def.projSpeedCmps, def.projType});
    }

    std::uint32_t swings = 0;
    for (const Swing& s : queued) {
        if (s.ranged) {
            // `gravity` forwarded, the same pointer this pass already hands
            // apply_damage: the lob is solved in the layer's frame, not in Z.
            spawn_projectile(reg, layer, s.from, s.to, s.raw,
                             s.projSpeedCmps, s.mob, s.proj, gravity);
            ++swings;
            // Темпа здесь больше НЕ НАЗНАЧАЮТ: окно выстрела открылось на
            // замахе и держит виндап + кулдаун целиком (`s.cd` у выстрела 0).
            continue;   // a shot in flight is not a hit yet
        }
        // без break на смертельном: в очереди удары по разным целям, мёртвую цель apply_damage отвергнет сам
        DamageResult r = apply_damage(reg, pool, s.target, s.raw,
                                      DamageChannel::Kinetic, s.mob, &grid,
                                      particles, gravity, 0u, stain, tick);
        if (r.hit) {
            ++swings;
            // ТЕМП НАЗНАЧАЕТСЯ ТОЛЬКО ПОПАДАНИЕМ — как и прежде: промах
            // (мёртвая цель, отказ `apply_damage`) занятости не стоит.
            if (Acting* ma = reg.try_get<Acting>(s.mob))
                act_start(*ma, kActMaul, ActCarrier{.lenMs = s.cd}, tick);
        }
    }

    (void)bus;
    return swings;
}

ItemId equipped_melee(const Inventory& inv, const Equipped* eq) {
    if (eq) {
        ItemId best = kInvalidItem;
        std::uint16_t bestDmg = 0;
        for (int h = 0; h < 2; ++h) {
            const ItemId it = equipped_hand(inv, *eq, h == 1);
            const MeleeDef* m = melee_for_item(it);
            if (m != nullptr && (best == kInvalidItem || m->dmg > bestDmg)) {
                best = it;
                bestDmg = m->dmg;
            }
        }
        return best;
    }
    ItemId best = kInvalidItem;
    std::uint16_t bestDmg = 0;
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0) continue;
        const MeleeDef* m = melee_for_item(s.item);
        if (!m) continue;
        if (m->dmg > bestDmg) { bestDmg = m->dmg; best = s.item; }
    }
    return best;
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
        if (ai >= 0) cond = inv.slots[ai].condition;
    }
    const ItemDef& d = item_def(worn);
    Armour a{};
    for (std::size_t c = 0; c < kDamageChannels; ++c)
        a.resist[c] = wear_resist_scale(d.resist[c], cond);
    reg.emplace_or_replace<Armour>(e, a);
}

// вид стрелка едет в снаряде: эффекты его строки ложатся, даже если стрелок умер до попадания
static std::uint8_t shooter_mob_kind(const Registry& reg, Entity source) {
    if (source == entt::null || !reg.valid(source)) return 0xFF;
    if (const MobRef* m = reg.try_get<MobRef>(source)) return m->kind;
    return 0xFF;
}

void spawn_projectile(Registry& reg, LayerId layer, const vec3& from,
                      const vec3& to, std::int16_t dmg,
                      std::uint16_t projSpeedCmps, Entity source,
                      std::uint8_t projType, const GravityField* gravity) {
    // Table speed is cells/s in fixed point; a cell is kCellSize metres.
    float speed = static_cast<float>(projSpeedCmps) * 0.01f;  // см/с → м/с
    if (speed < 1.0f) speed = 12.0f;   // a ranged kind with no authored speed

    vec3 up{0.0f, 0.0f, 1.0f};
    float gMag = kProjGravity;
    if (gravity) {
        const vec3 g = gravity->at(from);
        const float gLen = length(g);
        if (gLen > 1e-6f) {
            up = g * (-1.0f / gLen);
        } else {
            gMag = 0.0f;
        }
    }

    const vec3 delta{wrap_delta_f(from.x, to.x, kWorldExtent),
                     wrap_delta_f(from.y, to.y, kWorldExtent),
                     wrap_delta_f(from.z, to.z, kWorldExtent)};
    // Δ split into the part along the local vertical and the part perpendicular to
    // it — the projection that `dz` and `sqrt(dx*dx + dy*dy)` were hardcoding.
    const float dUp = dot(delta, up);
    const vec3 across = delta - up * dUp;
    const float flat = length(across);

    const vec3 fwd = (flat >= 1e-3f) ? across * (1.0f / flat)
                                     : (dUp >= 0.0f ? up : up * -1.0f);
    // For steep shots (|dUp| > flat), derive flight time from 3D range and
    // scale horizontal velocity down so vertical speed cannot spike to >2 km/s.
    const bool steep = std::abs(dUp) > flat;
    const float dist3 = std::sqrt(flat * flat + dUp * dUp);
    const float travel = (steep ? dist3 : flat) - kMuzzleForward;
    const float tof = (travel > 0.1f ? travel : 0.1f) / speed;
    const float vHoriz = steep ? (flat / tof) : speed;
    // The compensation, now on the axis that actually has the acceleration.
    const float vUp = dUp / tof + 0.5f * gMag * tof;

    Entity e = reg.create();
    Transform tr;
    tr.pos = muzzle_point(from + up * 0.6f, fwd, from);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    // v0 = fwd*vHoriz + up*vUp — expressed in the layer's gravity frame.
    reg.emplace<Velocity>(e, Velocity{fwd * vHoriz + up * vUp});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    // projectile_step owns this entity's motion; keep physics_step off it.
    reg.emplace<SelfIntegrating>(e);
    const bool web = static_cast<ProjType>(projType) == ProjType::Web;
    reg.emplace<Renderable>(e, Renderable{web ? vec3{0.72f, 0.86f, 0.74f}
                                              : vec3{1.00f, 0.95f, 0.70f}});
    // gravityPct 100: a monster's lob is fully gravity-compensated. Nothing here
    // records whose shot it is beyond `source`, which is attribution only.
    reg.emplace<Projectile>(
        e, Projectile{source, dmg, kProjTtlMs, 100, projType});
    reg.get<Projectile>(e).hitKind = shooter_mob_kind(reg, source);
}

void spawn_projectile_dir(Registry& reg, LayerId layer, const vec3& from,
                          const vec3& dir, std::int16_t dmg,
                          std::uint16_t projSpeedCmps, Entity source,
                          std::uint8_t gravityPct, std::uint8_t channel) {
    float speed = static_cast<float>(projSpeedCmps) * 0.01f;  // см/с → м/с
    if (speed < 1.0f) speed = 12.0f;
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len < 1e-4f) return;
    const float inv = 1.0f / len;

    Entity e = reg.create();
    Transform tr;
    const vec3 u{dir.x * inv, dir.y * inv, dir.z * inv};
    const Transform* stf = reg.valid(source) ? reg.try_get<Transform>(source)
                                             : nullptr;
    tr.pos = stf ? muzzle_point(from, u, stf->pos)
                 : vec3{from.x + u.x * kMuzzleForward,
                        from.y + u.y * kMuzzleForward,
                        from.z + u.z * kMuzzleForward};
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{vec3{dir.x * inv * speed,
                                           dir.y * inv * speed,
                                           dir.z * inv * speed}});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    // projectile_step owns this entity's motion; keep physics_step off it.
    reg.emplace<SelfIntegrating>(e);
    reg.emplace<Renderable>(e, Renderable{vec3{1.00f, 0.95f, 0.70f}});
    reg.emplace<Projectile>(
        e, Projectile{source, dmg, kProjTtlMs, gravityPct,
                      static_cast<std::uint8_t>(ProjType::Bullet), channel});
    reg.get<Projectile>(e).hitKind = shooter_mob_kind(reg, source);
}

Entity spawn_grenade(Registry& reg, LayerId layer, const vec3& from,
                     const vec3& dir, PropId prop,
                     std::uint16_t projSpeedCmps, Entity source,
                     std::uint16_t fuseMs, std::uint64_t tick,
                     std::uint8_t channel) {
    if (!prop_valid(prop)) return entt::null;
    const PropDef& def = prop_def(prop);
    float speed = static_cast<float>(projSpeedCmps) * 0.01f;  // см/с → м/с
    if (speed < 1.0f) speed = 12.0f;
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len < 1e-4f) return entt::null;
    const float inv = 1.0f / len;

    Entity e = reg.create();
    Transform tr;
    const vec3 u{dir.x * inv, dir.y * inv, dir.z * inv};
    const Transform* stf = reg.valid(source) ? reg.try_get<Transform>(source)
                                             : nullptr;
    tr.pos = stf ? muzzle_point(from, u, stf->pos)
                 : vec3{from.x + u.x * kMuzzleForward,
                        from.y + u.y * kMuzzleForward,
                        from.z + u.z * kMuzzleForward};
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{vec3{dir.x * inv * speed,
                                           dir.y * inv * speed,
                                           dir.z * inv * speed}});

    const vec3 half{static_cast<float>(def.sizeXMm) * 0.0005f,
                    static_cast<float>(def.sizeYMm) * 0.0005f,
                    static_cast<float>(def.sizeZMm) * 0.0005f};
    const float hardness = static_cast<float>(
        def.matId < kMatCount ? kMatHardness[def.matId] : 64);
    rigid_attach_sphere(reg, e, std::min({half.x, half.y, half.z}),
                        static_cast<float>(def.massG) * 0.001f,
                        restitution_from_hardness(hardness),
                        friction_from_hardness(hardness));
    // Сборщику тел нужен AABB — без него заряд невидим (закон детача).
    reg.emplace<AABB>(e, AABB{half});
    reg.emplace<Renderable>(
        e, Renderable{prop_color(def), def.shape < kMeshCount
                                           ? static_cast<std::uint16_t>(def.shape)
                                           : kMeshNone});

    // Потенциал ВВ выведен из наполнения модели (проп); фитиль — абсолютный
    // сим-тик, взводит бросающий (мс → тики, вверх: фитиль не короче авторского).
    const std::uint64_t fuseTicks =
        (static_cast<std::uint64_t>(fuseMs) * kSimHz + 999u) / 1000u;
    reg.emplace<PropOf>(e, PropOf{prop});
    reg.emplace<ChargeArmed>(e, ChargeArmed{tick + fuseTicks, source, channel});
    return e;
}

CarveApplied apply_carve_proposal(World& w, const CarveProposal& pr,
                                  CarveScratch& scratch, CarveResult& res,
                                  std::vector<std::uint32_t>& matterDirty) {
    CarveOp op;
    op.x = pr.x;
    op.y = pr.y;
    op.z = pr.z;
    op.radius = pr.radius;
    op.power = pr.power;
    op.seed = pr.seed;
    CarveApplied out;
    out.removed = carve_sphere(w, op, scratch, res);
    if (pr.pourAtoms > 0u)
        out.poured = pour_matter(w, vec3{pr.x, pr.y, pr.z},
                                 static_cast<CellType>(pr.pourMat),
                                 static_cast<int>(pr.pourAtoms), matterDirty);
    return out;
}

// Фитили. Сбор — потом взрыв: detonate() зовёт apply_damage, а тот
// emplace'ит Dead и может переаллоцировать пулы под view.
std::uint32_t charge_step(Registry& reg, NpcPool& pool, LevelStack& stack,
                          LayerId layer, std::uint64_t tick,
                          CarveProposalQueue* carves,
                          ParticleBurstQueue* particles, NoiseField* noise,
                          EventBus* bus,
                          std::vector<std::uint32_t>* dirtyCells) {
    // Взрыв и наполнение — из строки модели носителя (PropOf): ChargeArmed
    // несёт только фитиль, атрибуцию и канал. Без строки — нечему взорваться.
    struct Boom {
        Entity e;
        vec3 at;
        std::uint16_t explosiveG;
        Entity src;
        std::uint8_t ch;
        std::uint8_t fillMatId;
        std::uint16_t fillAtoms;
    };
    static thread_local std::vector<Boom> due;
    due.clear();
    for (auto e : reg.view<const ChargeArmed, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const ChargeArmed& arm = reg.get<const ChargeArmed>(e);
        if (tick < arm.atTick) continue;
        std::uint16_t eqG = 0, atoms = 0;
        std::uint8_t fillMat = 0;
        if (const PropOf* po = reg.try_get<const PropOf>(e);
            po != nullptr && prop_valid(po->id)) {
            const PropDef& pd = prop_def(po->id);
            eqG = prop_blast_eq_g(pd);
            fillMat = pd.fillMatId;
            atoms = prop_fill_atoms(pd);
        }
        due.push_back(Boom{e, tr.pos, eqG, arm.source, arm.channel, fillMat,
                           atoms});
    }
    EventBus localBus;
    EventBus& outBus = bus ? *bus : localBus;
    for (const Boom& b : due) {
        const std::uint32_t seed =
            static_cast<std::uint32_t>(entt::to_integral(b.e));
        World* w = stack.valid(layer) ? &stack.layer(layer) : nullptr;
        if (b.explosiveG > 0u) {
            const std::uint8_t carvesBefore = carves ? carves->count : 0u;
            detonate(reg, pool, stack, layer, b.at, charge_dmg(b.explosiveG),
                     charge_radius_m(b.explosiveG), b.src,
                     static_cast<DamageChannel>(b.ch), tick, seed, carves,
                     particles, noise);
            const CellType prod =
                b.fillAtoms > 0 && b.fillMatId != 0
                    ? material_blast_product(b.fillMatId)
                    : kCellAir;
            if (prod != kCellAir) {
                if (carves != nullptr && carves->count > carvesBefore) {
                    CarveProposal& pr = carves->items[carves->count - 1u];
                    pr.pourMat = prod;
                    pr.pourAtoms = b.fillAtoms;
                } else if (dirtyCells != nullptr && w != nullptr) {
                    (void)pour_matter(*w, b.at, prod, b.fillAtoms, *dirtyCells);
                }
            }
        }
        if (reg.valid(b.e)) {
            if (reg.all_of<PropOf>(b.e)) {
                // Черепки — против гравитации слоя ([AGENTS.md]: never assume −Z).
                const vec3 up = w ? w->gravity().at(b.at) * -1.0f : vec3{};
                destroy_prop(reg, b.explosiveG == 0u ? w : nullptr, b.e,
                             up, outBus, particles,
                             b.explosiveG == 0u ? dirtyCells : nullptr, seed);
            } else {
                reg.destroy(b.e);
            }
        }
    }
    return static_cast<std::uint32_t>(due.size());
}


bool detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
              const vec3& at, std::int16_t dmg, float radiusM, Entity source,
              DamageChannel channel, std::uint64_t tick,
              std::uint32_t seedSalt, CarveProposalQueue* carves,
              ParticleBurstQueue* particles, NoiseField* noise) {
    if (!stack.valid(layer) || radiusM <= 0.0f) return false;
    const MacroGrid& grid = stack.layer(layer).grid();
    const float R = radiusM;
    bool landed = false;

    struct Caught { Entity e; float d; };
    std::vector<Caught> caught;
    auto sweep = [&](Entity cand, const vec3& cp) {
        const float dx = wrap_delta_f(at.x, cp.x, kWorldExtent);
        const float dy = wrap_delta_f(at.y, cp.y, kWorldExtent);
        const float dz = wrap_delta_f(at.z, cp.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > R * R) return;
        {
            const vec3 seg{dx, dy, dz};
            const float len = std::sqrt(dot(seg, seg));
            if (len > kVoxelSize * 1.05f) {
                const float skip = kVoxelSize * 1.05f / len;
                const vec3 from{at.x + seg.x * skip, at.y + seg.y * skip,
                                at.z + seg.z * skip};
                const vec3 wrappedTarget{at.x + dx, at.y + dy, at.z + dz};
                SubRayHit frag;
                if (sub_march(grid, from, wrappedTarget, frag)) return;
            }
        }
        caught.push_back(Caught{cand, std::sqrt(d2)});
    };
    for (auto m : reg.view<const MobRef, const Transform>()) {
        const Transform& mt = reg.get<const Transform>(m);
        if (mt.layer != layer) continue;
        sweep(m, mt.pos);
    }
    for (auto b : reg.view<const NpcRef, const Transform>()) {
        if (reg.all_of<MobRef>(b)) continue;
        const Transform& bt = reg.get<const Transform>(b);
        if (bt.layer != layer) continue;
        sweep(b, bt.pos);
    }

    static thread_local std::vector<Entity> caughtProps;
    caughtProps.clear();
    for (auto p : reg.view<const PropOf, const Transform>()) {
        if (reg.any_of<MobRef, NpcRef, ChargeArmed>(p)) continue;
        const Transform& pt = reg.get<const Transform>(p);
        if (pt.layer != layer) continue;
        const PropOf& po = reg.get<const PropOf>(p);
        if (!prop_valid(po.id)) continue;
        const PropDef& pd = prop_def(po.id);
        if (!prop_has_filling(pd) &&
            pd.fallMode != static_cast<std::uint8_t>(PropFallMode::GpuHandoff))
            continue;
        const float dx = wrap_delta_f(at.x, pt.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(at.y, pt.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(at.z, pt.pos.z, kWorldExtent);
        if (dx * dx + dy * dy + dz * dz > R * R) continue;
        const vec3 seg{dx, dy, dz};
        const float len = std::sqrt(dot(seg, seg));
        if (len > kVoxelSize * 1.05f) {
            const float skip = kVoxelSize * 1.05f / len;
            const vec3 from{at.x + seg.x * skip, at.y + seg.y * skip,
                            at.z + seg.z * skip};
            const vec3 wrappedTarget{at.x + dx, at.y + dy, at.z + dz};
            SubRayHit frag;
            if (sub_march(grid, from, wrappedTarget, frag)) continue;
        }
        caughtProps.push_back(p);
    }
    for (const Entity cp : caughtProps) {
        if (!reg.valid(cp) || reg.all_of<ChargeArmed>(cp)) continue;
        reg.emplace<ChargeArmed>(
            cp, ChargeArmed{tick + 1u, source,
                            static_cast<std::uint8_t>(DamageChannel::Kinetic)});
    }

    for (const Caught& c : caught) {
        if (!reg.valid(c.e)) continue;
        const float f = 1.0f - c.d / R;
        std::int16_t dmgHere =
            static_cast<std::int16_t>(static_cast<float>(dmg) * f + 0.5f);
        if (dmgHere < 1) dmgHere = 1;
        DamageResult r =
            apply_damage(reg, pool, c.e, dmgHere, channel, source, &grid,
                         particles, &stack.layer(layer).gravity(), 0u, nullptr, tick);
        if (!r.hit) continue;
        landed = true;
        if (reg.valid(source)) {
            if (auto* pr = reg.try_get<PlayerRanged>(source)) ++pr->hits;
            if (r.lethal)
                if (auto* pm = reg.try_get<PlayerMelee>(source)) ++pm->kills;
        }
    }

    if (carves) {
        const std::uint32_t seed =
            static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^ seedSalt;
        if (carves->push(at.x, at.y, at.z, R * kBlastCarveScale,
                         carve_power_from_dmg(dmg), seed)) {
            landed = true;
        }
    }
    if (noise)
        noise_publish(*noise, layer, at, blast_noise(R),
                      static_cast<std::uint32_t>(entt::to_integral(source)));
    if (particles) {
        const std::uint32_t pseed =
            static_cast<std::uint32_t>(tick) ^ seedSalt;
        const GravityRegime gr = resolve_regime(stack.layer(layer).gravity());
        const vec3 up = gr == GravityRegime::Zero ? vec3{0.0f, 0.0f, 0.0f}
                                                  : regime_up(gr);
        particles->push(at, up, ParticleKind::Spark, 24, 0, pseed);
        particles->push(at, up * 0.5f, ParticleKind::Debris, 18,
                        0, pseed ^ 0x5bf03635u);
    }
    return landed;
}

std::uint32_t projectile_step(Registry& reg, NpcPool& pool, EventBus& bus,
                              LevelStack& stack, LayerId layer, float dt,
                              std::uint64_t tick,
                              CarveProposalQueue* carves,
                              std::vector<std::uint32_t>* stainDirty,
                              ParticleBurstQueue* particles,
                              NoiseField* noise,
                              std::vector<std::uint32_t>* dirtyCells,
                              BoiTally* boi) {
    if (!stack.valid(layer)) return 0;
    const MacroGrid& grid = stack.layer(layer).grid();
    StainSink stainSink{&stack.layer(layer), stainDirty};
    const StainSink* stainOf = stainDirty != nullptr ? &stainSink : nullptr;
    auto boi_hit = [&](Entity src, Entity target) {
        if (boi == nullptr || !reg.valid(src) ||
            decider_of(reg, src) != Decider::Resident)
            return;
        ++boi->hits;
        if (reg.valid(target) && reg.all_of<MobRef>(target)) ++boi->hitsMob;
    };

    Entity victim = entt::null;
    vec3 victimPos{0, 0, 0};
    for (auto e : reg.view<const CameraTag, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        victim = e;
        victimPos = t.pos;
        break;
    }

    const std::uint16_t elapsedMs =
        static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);

    // Same two-phase discipline as the attack step, for the same reason:
    // apply_damage can create the Dead pool and dangle a live view.
    struct Hit {
        Entity proj;
        std::int16_t dmg;
        Entity source;
        bool onVictim;
        Entity other = entt::null;
        std::uint8_t projType = 0;
        std::uint8_t channel = static_cast<std::uint8_t>(DamageChannel::Kinetic);
        std::uint8_t hitKind = 0xFF;
        bool onWall = false;
        vec3 impactPos{0, 0, 0};
    };
    std::vector<Hit> resolved;

    static thread_local CellBins bodyBins;
    bool bodyBinsBuilt = false;
    auto build_body_bins = [&]() {
        bodyBins.clear();
        for (auto m : reg.view<const MobRef, const Transform>()) {
            const Transform& mt = reg.get<const Transform>(m);
            if (mt.layer != layer) continue;
            bodyBins.add(cell_bin_key(layer, cell_coord(mt.pos.x),
                                      cell_coord(mt.pos.y),
                                      cell_coord(mt.pos.z)),
                         m);
        }
        for (auto b : reg.view<const NpcRef, const Transform>()) {
            if (b == victim) continue; // проверен выше, в приоритете
            const Transform& bt = reg.get<const Transform>(b);
            if (bt.layer != layer) continue;
            bodyBins.add(cell_bin_key(layer, cell_coord(bt.pos.x),
                                      cell_coord(bt.pos.y),
                                      cell_coord(bt.pos.z)),
                         b);
        }
        for (auto b : reg.view<const PropOf, const RigidBody, const Transform>()) {
            const PropOf& po = reg.get<const PropOf>(b);
            if (!prop_valid(po.id)) continue;
            const PropDef& pd = prop_def(po.id);
            if (!prop_has_filling(pd) &&
                pd.fallMode != static_cast<std::uint8_t>(PropFallMode::GpuHandoff))
                continue;
            const Transform& bt = reg.get<const Transform>(b);
            if (bt.layer != layer) continue;
            bodyBins.add(cell_bin_key(layer, cell_coord(bt.pos.x),
                                      cell_coord(bt.pos.y),
                                      cell_coord(bt.pos.z)),
                         b);
        }
        bodyBins.build();
        bodyBinsBuilt = true;
    };

    for (auto e : reg.view<Projectile, Transform, Velocity>()) {
        Transform& tr = reg.get<Transform>(e);
        if (tr.layer != layer) continue;
        Projectile& p = reg.get<Projectile>(e);
        Velocity& v = reg.get<Velocity>(e);

        if (p.ttlMs > elapsedMs)
            p.ttlMs = static_cast<std::uint16_t>(p.ttlMs - elapsedMs);
        else
            p.ttlMs = 0;

        const vec3 projG = stack.layer(layer).gravity().at(tr.pos);
        const float projGLen = length(projG);
        if (projGLen > 1e-6f) {
            const float mag =
                kProjGravity * (static_cast<float>(p.gravityPct) * 0.01f) * dt;
            v.v = v.v + projG * (mag / projGLen);
        }
        {
            const Mass* pm = reg.try_get<Mass>(e);
            const AABB* bb = reg.try_get<AABB>(e);
            air_drag_step(v.v,
                          drag_q(bb ? bb->half : AABB{}.half,
                                 pm ? pm->kg : Mass{}.kg),
                          dt);
        }
        const vec3 prevPos = tr.pos;
        const vec3 to = prevPos + v.v * dt; // непрерывные координаты, обернёт финал
        tr.pos.x = wrapf(to.x, kWorldExtent);
        tr.pos.y = wrapf(to.y, kWorldExtent);
        tr.pos.z = wrapf(to.z, kWorldExtent);

        if (p.ttlMs == 0) {
            // TTL is a backstop: reaching it means the shot is spent — dmg 0,
            // nothing happens, the entity goes away.
            resolved.push_back(
                Hit{e, static_cast<std::int16_t>(0), p.source, false});
            continue;
        }

        SubRayHit sub;
        const bool hitWall = sub_march(grid, prevPos, to, sub);
        const float tWall = hitWall ? sub.t : 1.0f;
        const vec3 seg = to - prevPos;
        const float segLen2 = dot(seg, seg);
        const bool inSolidStart = hitWall && sub.axis < 0;

        auto body_hit_test = [&](const vec3& cp, vec3& hitPosOut,
                                 float& d2Out) -> bool {
            const vec3 rel{wrap_delta_f(prevPos.x, cp.x, kWorldExtent),
                           wrap_delta_f(prevPos.y, cp.y, kWorldExtent),
                           wrap_delta_f(prevPos.z, cp.z, kWorldExtent)};
            float tHit = 0.0f;
            if (segLen2 > 1e-12f) {
                tHit = dot(rel, seg) / segLen2;
                if (tHit < 0.0f) tHit = 0.0f;
                if (tHit > tWall) tHit = tWall;
            }
            const vec3 closest = seg * tHit;
            const vec3 diff = rel - closest;
            const float d2 = dot(diff, diff);
            if (d2 > kProjHitRadius * kProjHitRadius) return false;
            // Отжим на воздушную сторону грани стены при tHit == tWall.
            const float tProbe =
                (hitWall && tHit >= tWall) ? tWall * 0.999f : tHit;
            const vec3 rayProbe = prevPos + seg * tProbe;
            const vec3 bodyPos = prevPos + rel;
            SubRayHit wallBlock;
            if (sub_march(grid, rayProbe, bodyPos, wallBlock)) return false;
            hitPosOut = vec3{wrapf(prevPos.x + closest.x, kWorldExtent),
                             wrapf(prevPos.y + closest.y, kWorldExtent),
                             wrapf(prevPos.z + closest.z, kWorldExtent)};
            d2Out = d2;
            return true;
        };

        if (!inSolidStart && victim != entt::null) {
            vec3 hitPos{};
            float dummyD2 = 0.0f;
            if (body_hit_test(victimPos, hitPos, dummyD2)) {
                Hit h{e, p.dmg, p.source, true, entt::null, p.proj, p.channel};
                h.hitKind = p.hitKind;
                h.impactPos = hitPos;
                resolved.push_back(h);
                continue;
            }
        }

        // EVERYTHING ELSE IN THE AIR, with no memory of who fired it.
        if (!inSolidStart) {
            Entity best = entt::null;
            float bestD2 = kProjHitRadius * kProjHitRadius;
            vec3 bestImpactPos{};
            auto consider = [&](Entity cand) {
                const vec3& cp = reg.get<const Transform>(cand).pos;
                vec3 hitPos{};
                float d2 = 0.0f;
                if (!body_hit_test(cp, hitPos, d2)) return;
                if (d2 <= bestD2) {
                    bestD2 = d2;
                    best = cand;
                    bestImpactPos = hitPos;
                }
            };
            if (!bodyBinsBuilt) build_body_bins();
            const vec3 midPos{
                wrapf(prevPos.x + seg.x * (0.5f * tWall), kWorldExtent),
                wrapf(prevPos.y + seg.y * (0.5f * tWall), kWorldExtent),
                wrapf(prevPos.z + seg.z * (0.5f * tWall), kWorldExtent)};
            bodyBins.for_each_near(layer, cell_coord(midPos.x),
                                   cell_coord(midPos.y), cell_coord(midPos.z),
                                   consider);
            if (best != entt::null) {
                if (const PropOf* po = reg.try_get<PropOf>(best);
                    po && prop_valid(po->id)) {
                    const PropDef& pd = prop_def(po->id);
                    const std::uint16_t eqG = prop_blast_eq_g(pd);
                    if (eqG > 0u) {
                        if (ChargeArmed* arm = reg.try_get<ChargeArmed>(best)) {
                            arm->atTick = 0u;
                            if (arm->source == entt::null) arm->source = p.source;
                        } else {
                            reg.emplace<ChargeArmed>(
                                best,
                                ChargeArmed{0u, p.source,
                                            static_cast<std::uint8_t>(
                                                DamageChannel::Kinetic)});
                        }
                        resolved.push_back(
                            Hit{e, static_cast<std::int16_t>(0), p.source, false});
                        continue;
                    }
                }
                Hit h{e, p.dmg, p.source, false, best, p.proj, p.channel};
                h.hitKind = p.hitKind;
                h.impactPos = bestImpactPos;
                resolved.push_back(h);
                continue;
            }
        }

        if (hitWall) {
            // Материал — честный, у ПОПАВШЕГО субвокселя (sub_material_at
            // читает страницу смешанной клетки), не у клетки целиком.
            const CellType mat =
                sub_material_at(stack.layer(layer), sub.cx, sub.cy, sub.cz,
                                sub.sx, sub.sy, sub.sz);
            const float spd = length(v.v);
            const bool bullet =
                static_cast<ProjType>(p.proj) == ProjType::Bullet && p.dmg >= 4;
            if (bullet && spd > 1.0f && sub.axis >= 0) {
                const vec3 dir = v.v * (1.0f / spd);
                vec3 n{0.0f, 0.0f, 0.0f};
                axis(n, sub.axis) = sub.sign;
                const float cosInc = -dot(dir, n); // ~0 — касание вскользь
                const bool isSteel =
                    mat == kMatTread ||
                    mat == kMatPipeMetal || mat == kMatDoor ||
                    mat == kMatShopShutter;
                const bool isConcrete = mat == kMatConcrete ||
                                        mat == kMatFactoryWall ||
                                        mat == kMatSlabTan;
                const bool isHard = material_hardness(mat) >= 180 ||
                                    isSteel || isConcrete;
                const float maxCos = isSteel ? 0.55f : 0.40f;
                if (isHard && cosInc > 0.01f && cosInc < maxCos) {
                    const float eRest = isSteel ? 0.55f : 0.40f;
                    const float fFric = isSteel ? 0.85f : 0.70f;
                    const vec3 vn = n * dot(v.v, n);
                    const vec3 vt = v.v - vn;
                    v.v = vt * fFric - vn * eRest;
                    // Точка контакта + отжим от грани, чтобы следующий шаг
                    // спрашивал воздух, а не тот же субвоксель.
                    vec3 hitP = prevPos + (to - prevPos) * sub.t;
                    axis(hitP, sub.axis) += axis(n, sub.axis) * 0.02f;
                    tr.pos.x = wrapf(hitP.x, kWorldExtent);
                    tr.pos.y = wrapf(hitP.y, kWorldExtent);
                    tr.pos.z = wrapf(hitP.z, kWorldExtent);
                    p.dmg = static_cast<std::int16_t>(
                        (p.dmg * (isSteel ? 65 : 50) + 50) / 100);
                    const std::uint32_t rseed =
                        static_cast<std::uint32_t>(tick) ^
                        static_cast<std::uint32_t>(entt::to_integral(e));
                    if (carves)
                        carves->push(tr.pos.x, tr.pos.y, tr.pos.z,
                                     kBulletCarveRadius * 0.6f,
                                     carve_power_from_dmg(p.dmg), rseed);
                    if (particles)
                        particles->push(tr.pos, n * 0.5f - dir * 0.5f,
                                        ParticleKind::Spark,
                                        isSteel ? 12 : 6, mat, rseed);
                    continue; // пуля жива и летит дальше
                }
            }
            // Пуля гибнет о материю — В ТОЧКЕ КОНТАКТА, не в конце шага: и
            // трассер, и труп сущности остаются у стены, а не внутри неё.
            const vec3 stopP = prevPos + (to - prevPos) * sub.t;
            tr.pos.x = wrapf(stopP.x, kWorldExtent);
            tr.pos.y = wrapf(stopP.y, kWorldExtent);
            tr.pos.z = wrapf(stopP.z, kWorldExtent);
            Hit h{e, p.dmg, p.source, false};
            h.onWall = true;
            h.impactPos = vec3{
                (static_cast<float>(sub.cx * kSubDim + sub.sx) + 0.5f) *
                    kVoxelSize,
                (static_cast<float>(sub.cy * kSubDim + sub.sy) + 0.5f) *
                    kVoxelSize,
                (static_cast<float>(sub.cz * kSubDim + sub.sz) + 0.5f) *
                    kVoxelSize};
            h.projType = p.proj;
            h.channel = p.channel;
            resolved.push_back(h);
        }
    }


    std::uint32_t hits = 0;
    for (const Hit& h : resolved) {
        bool landed = false;
        const bool web = static_cast<ProjType>(h.projType) == ProjType::Web;
        const Entity body = h.onVictim ? victim : h.other;
        if (body != entt::null && reg.valid(body) && reg.any_of<NpcRef, MobRef>(body) &&
            !reg.any_of<Dead, Corpse>(body))
            for (const EffectId id : mob_hit_effects(h.hitKind))
                landed = effect_apply(reg, body, id, tick) || landed;

        const DamageChannel ch = static_cast<DamageChannel>(h.channel);

        if (h.onVictim && victim != entt::null) {
            DamageResult r = apply_damage(reg, pool, victim, h.dmg, ch, h.source,
                                          &grid, particles,
                                          &stack.layer(layer).gravity(), 0u, stainOf, tick);
            if (r.hit) {
                landed = true;
                boi_hit(h.source, victim);
                if (!r.lethal && reg.valid(h.source))
                    if (const auto* vref = reg.try_get<NpcRef>(victim);
                        vref != nullptr && pool.valid(vref->id))
                        deed_publish(bus, kVerbStrike, h.source,
                                     npc_handle(vref->id, vref->gen),
                                     h.impactPos, tick);
            }
        } else if (h.other != entt::null && reg.valid(h.other)) {
            if (const PropOf* po = reg.try_get<PropOf>(h.other);
                po && prop_valid(po->id) && !reg.any_of<MobRef, NpcRef>(h.other)) {
                // Черепки — против гравитации слоя, не по своей оси ([AGENTS.md]:
                // never assume −Z); сосуд не тело — крови нет.
                destroy_prop(reg, &stack.layer(layer), h.other,
                             stack.layer(layer).gravity().at(h.impactPos) * -1.0f,
                             bus, particles, dirtyCells,
                             static_cast<std::uint32_t>(tick) ^
                                 static_cast<std::uint32_t>(
                                     entt::to_integral(h.proj)));
                landed = true;
            } else {
                DamageResult r = apply_damage(reg, pool, h.other, h.dmg, ch, h.source,
                                              &grid, particles,
                                              &stack.layer(layer).gravity(), 0u, stainOf, tick);
            if (r.hit) {
                landed = true;
                boi_hit(h.source, h.other);
                if (reg.valid(h.source)) {
                    if (auto* pr = reg.try_get<PlayerRanged>(h.source)) ++pr->hits;
                    if (r.lethal)
                        if (auto* pm = reg.try_get<PlayerMelee>(h.source)) ++pm->kills;
                    if (!r.lethal)
                        if (const auto* vref = reg.try_get<NpcRef>(h.other);
                            vref != nullptr && pool.valid(vref->id))
                            deed_publish(bus, kVerbStrike, h.source,
                                     npc_handle(vref->id, vref->gen),
                                         h.impactPos, tick);
                }
            }
            }
        }
        // Wall chip: combat proposes, app disposes via carve_sphere ([destruct.h]).
        // WEB is control, not demolition — skip. Power from weapon dmg (not 0).
        if (h.onWall && carves && !web && h.dmg > 0) {
            const std::uint16_t pow = carve_power_from_dmg(h.dmg);
            if (carves->push(h.impactPos.x, h.impactPos.y, h.impactPos.z,
                             kBulletCarveRadius, pow,
                             static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^
                                 static_cast<std::uint32_t>(
                                     entt::to_integral(h.proj)))) {
                landed = true;
            }
            if (particles) {
                const int n = 4 + h.dmg / 4;
                const vec3 gg = stack.layer(layer).gravity().at(h.impactPos);
                const float ggLen = length(gg);
                const vec3 sparkUp = ggLen > 1e-6f ? gg * (-0.6f / ggLen)
                                                   : vec3{0.0f, 0.0f, 0.6f};
                particles->push(h.impactPos, sparkUp,
                                ParticleKind::Spark,
                                static_cast<std::uint8_t>(n > 12 ? 12 : n), 0,
                                static_cast<std::uint32_t>(tick) ^
                                    static_cast<std::uint32_t>(
                                        entt::to_integral(h.proj)));
            }
        }
        if (landed) ++hits;
        if (reg.valid(h.proj)) reg.destroy(h.proj);
    }

    {
        struct PropShot { Entity e; vec3 pos; vec3 vel; Entity src; };
        std::vector<PropShot> flying;
        for (auto e : reg.view<Projectile, Transform, Velocity>()) {
            const Transform& tr = reg.get<Transform>(e);
            if (tr.layer != layer) continue;
            flying.push_back(PropShot{e, tr.pos, reg.get<Velocity>(e).v,
                                      reg.get<Projectile>(e).source});
        }
        for (const PropShot& s : flying) {
            static_assert(kProjHitRadius <= kCellSize,
                          "27-соседство брод-фейза покрывает радиус ≤ клетки");
            Entity burstProp = entt::null;
            if (!check_projectile_prop_hits(
                    reg, layer, s.pos, s.vel, kProjHitRadius, bus, particles,
                    static_cast<std::uint32_t>(tick) ^
                        static_cast<std::uint32_t>(entt::to_integral(s.e)),
                    s.src, &stack.layer(layer), dirtyCells, &burstProp))
                continue;
            // Тот же закон, что у динамического пропа выше: пуля взводит, а
            // уже взведённый торопит (atTick = 0), исход один — charge_step.
            if (burstProp != entt::null) {
                if (ChargeArmed* arm = reg.try_get<ChargeArmed>(burstProp)) {
                    arm->atTick = 0u;
                    if (arm->source == entt::null) arm->source = s.src;
                } else {
                    reg.emplace<ChargeArmed>(
                        burstProp,
                        ChargeArmed{0u, s.src,
                                    static_cast<std::uint8_t>(
                                        DamageChannel::Kinetic)});
                }
            }
            // Снаряд гибнет как при h.onWall: проп его остановил. Попадание
            // считается — счётчик hits и так меряет «во что-то попал».
            ++hits;
            if (reg.valid(s.e)) reg.destroy(s.e);
        }
    }
    (void)bus;
    return hits;
}


std::uint32_t hand_switch_step(Registry& reg, const NpcPool& pool,
                               std::uint64_t tick) {
    std::uint32_t clicks = 0;
    auto view = reg.view<const HandTrigger, Equipped, const NpcRef>();
    for (auto e : view) {
        const HandTrigger& ht = view.get<const HandTrigger>(e);
        if (ht.tick != static_cast<std::uint32_t>(tick)) continue;
        const std::uint8_t edge = static_cast<std::uint8_t>(ht.sockets & ~ht.held);
        if (edge == 0) continue;
        const NpcRef& nr = view.get<const NpcRef>(e);
        if (!pool.valid(nr.id)) continue;
        Equipped& eq = view.get<Equipped>(e);
        for (int h = 0; h < 2; ++h) {
            if ((edge & (1u << h)) == 0) continue;
            if (hand_verb(equipped_hand(pool.inventory(nr.id), eq, h == 1)) !=
                HandVerb::Switch)
                continue;
            eq.off ^= hand_bit(h == 1);
            ++clicks;
        }
    }
    return clicks;
}

std::uint32_t equip_forget_step(Registry& reg, const NpcPool& pool) {
    std::uint32_t bodies = 0;
    auto view = reg.view<Equipped, const NpcRef>();
    for (auto e : view) {
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id)) continue;
        if (equip_forget_stale(pool.inventory(id), view.get<Equipped>(e)))
            ++bodies;
    }
    return bodies;
}

bool gun_loaded(const Registry& reg, const Inventory& inv, Entity e, ItemId gun) {
    const RangedDef* def = ranged_for_item(gun);
    if (def == nullptr || ranged_is_thrown(gun)) return false;
    if (const PlayerRanged* pr = reg.try_get<PlayerRanged>(e))
        for (const GunHand& gh : pr->hand)
            if (gh.weapon == gun && gh.magCount > 0) return true;
    return item_valid(def->ammo) && inventory_count(inv, def->ammo) > 0;
}

ItemId loaded_gun(const Registry& reg, const Inventory& inv, Entity e,
                  const Equipped* eq) {
    if (eq == nullptr) {
        const ItemId gun = equipped_ranged(inv, nullptr);
        return gun_loaded(reg, inv, e, gun) ? gun : kInvalidItem;
    }
    for (int h = 0; h < 2; ++h) {
        const ItemId gun = equipped_hand(inv, *eq, h == 1);
        if (gun_loaded(reg, inv, e, gun)) return gun;
    }
    return kInvalidItem;
}

std::uint32_t ranged_step(Registry& reg, NpcPool& pool, LayerId layer,
                          float dt, std::uint64_t tick, NoiseField* noise,
                          const GravityField* gravity, BoiTally* boi) {
    // Фрейм — для глаза тела без камеры: «вверх» берётся у гравитации, не у Z.
    const GravityFrame gf = steer_frame_of(gravity);
    struct Shot {
        Entity shooter;
        vec3 eye;
        vec3 dir;
        std::int16_t dmg;
        std::uint16_t speedCmps;
        std::uint8_t channel;  // DamageChannel, как в строке `RangedDef`
    };
    static thread_local std::vector<Shot> shots;
    shots.clear();
    (void)reg.storage<PlayerRanged>();
    (void)reg.storage<Acting>();

    std::uint32_t fired = 0;
    auto view = reg.view<const Transform, const NpcRef>();
    for (auto shooter : view) {
        const Transform& tr = view.get<const Transform>(shooter);
        if (tr.layer != layer) continue;
        const Decider dec = decider_of(reg, shooter);
        if (dec == Decider::None || reg.all_of<Dead>(shooter)) continue;
        const NpcRef& nr = view.get<const NpcRef>(shooter);
        if (!pool.valid(nr.id)) continue;
        Inventory& inv = pool.inventory(nr.id);

        const Equipped* eqp = reg.try_get<Equipped>(shooter);
        if (eqp == nullptr && !hand_triggered(reg, shooter, tick, 0)) continue;
        ItemId guns[2] = {kInvalidItem, kInvalidItem};
        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            if (eqp) {
                const ItemId hi = equipped_hand(inv, *eqp, hIdx == 1);
                if (ranged_for_item(hi) && !ranged_is_thrown(hi)) guns[hIdx] = hi;
            } else if (hIdx == 0) {
                guns[0] = equipped_ranged(inv, nullptr);
            }
        }
        // Судить стоит только тело, у которого есть ЧТО судить: ствол в руке
        // или ствольное состояние, которое надо разрядить при смене ствола.
        PlayerRanged* prp = reg.try_get<PlayerRanged>(shooter);
        if (guns[0] == kInvalidItem && guns[1] == kInvalidItem &&
            (prp == nullptr || (prp->hand[0].weapon == kInvalidItem &&
                                prp->hand[1].weapon == kInvalidItem)))
            continue;
        // Lazily attached: possessing a new body after death must not have to
        // remember to add it.
        PlayerRanged& pr = prp != nullptr ? *prp : reg.emplace<PlayerRanged>(shooter);

        Acting& act = reg.get_or_emplace<Acting>(shooter);

        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            GunHand& gh = pr.hand[hIdx];
            const ActSlot hs = hIdx == 1 ? ActSlot::HandR : ActSlot::HandL;
            const ItemId gun = guns[hIdx];
            if (gh.weapon != gun) {
                if (gh.weapon != kInvalidItem && gh.magCount > 0) {
                    if (const RangedDef* prev = ranged_for_item(gh.weapon);
                        prev && item_valid(prev->ammo)) {
                        (void)inventory_give(inv, prev->ammo, gh.magCount, 255);
                    }
                }
                gh.weapon = gun;
                gh.magCount = 0;
                break_action(act, hs, kBreakHand, tick);
            }
            const RangedDef* def = ranged_for_item(gun);
            if (!def || gun == kInvalidItem) continue;
            // Рука занята (перезаряжает, стреляла, бросала) — дальше нечего.
            if (acting_busy(act, hs, tick)) continue;

            if (gh.magCount == 0) {
                std::uint16_t want = def->magazine;
                std::uint16_t got = 0;
                for (ItemSlot& sl : inv.slots) {
                    if (got >= want) break;
                    if (sl.item != def->ammo || sl.count == 0) continue;
                    const std::uint16_t take = static_cast<std::uint16_t>(
                        sl.count < (want - got) ? sl.count : (want - got));
                    sl.count = static_cast<std::uint16_t>(sl.count - take);
                    if (sl.count == 0) sl.item = kInvalidItem;
                    got = static_cast<std::uint16_t>(got + take);
                }
                if (got == 0) continue; // out of ammo entirely
                gh.magCount = got;
                act_start(act, kActReload,
                          ActCarrier{.lenMs = def->reloadMs, .right = hIdx == 1},
                          tick);
                continue;
            }

            if (!hand_triggered(reg, shooter, tick, hIdx)) continue;

            const Look* look = reg.try_get<Look>(shooter);
            if (look == nullptr) continue;
            vec3 eye = tr.pos;
            if (const CameraTag* cam = reg.try_get<CameraTag>(shooter)) {
                eye = eye + cam->eyeOffset;
            } else {
                const float lift = body_eye_height(pool.height_mm(nr.id));
                if (gf.axis == 0) eye.x += gf.upSign * lift;
                else if (gf.axis == 1) eye.y += gf.upSign * lift;
                else eye.z += gf.upSign * lift;
            }
            const vec3 fwd = look->dir;

            float spread = static_cast<float>(def->spreadE4) * 1e-4f;
            if (const RpgStats* rs = reg.try_get<RpgStats>(shooter))
                spread *= static_cast<float>(agi_ranged_spread_mult_e3(*rs)) / 1000.0f;
            spread *= body_quantity(reg, shooter, Quantity::Spread, tick);
            vec3 up = (fwd.z > 0.9f || fwd.z < -0.9f) ? vec3{1, 0, 0}
                                                      : vec3{0, 0, 1};
            vec3 rt{fwd.y * up.z - fwd.z * up.y, fwd.z * up.x - fwd.x * up.z,
                    fwd.x * up.y - fwd.y * up.x};
            float rl = std::sqrt(rt.x * rt.x + rt.y * rt.y + rt.z * rt.z);
            if (rl < 1e-4f) continue;
            rt = vec3{rt.x / rl, rt.y / rl, rt.z / rl};
            vec3 ud{rt.y * fwd.z - rt.z * fwd.y, rt.z * fwd.x - rt.x * fwd.z,
                    rt.x * fwd.y - rt.y * fwd.x};

            std::uint32_t seed = static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^
                                 static_cast<std::uint32_t>(
                                     entt::to_integral(shooter)) ^
                                 (hIdx != 0 ? 0xB16B00B5u : 0u); // руки — разные роллы
            for (std::uint8_t i = 0; i < def->pellets; ++i) {
                seed += 0x9e3779b9u;
                std::uint32_t h = seed;
                h ^= h >> 16; h *= 0x7feb352du;
                h ^= h >> 15; h *= 0x846ca68bu;
                h ^= h >> 16;
                const float a =
                    static_cast<float>(h & 0xFFFFu) / 65535.0f * 6.2831853f;
                const float r = static_cast<float>((h >> 16) & 0xFFFFu) / 65535.0f;
                const float m = std::sqrt(r) * spread * 0.5f;
                const float ox = std::cos(a) * m, oy = std::sin(a) * m;
                const vec3 dir{fwd.x + rt.x * ox + ud.x * oy,
                               fwd.y + rt.y * ox + ud.y * oy,
                               fwd.z + rt.z * ox + ud.z * oy};
                shots.push_back(Shot{shooter, eye, dir,
                                     static_cast<std::int16_t>(def->dmg),
                                     def->projSpeedCmps, def->channel});
            }

            // ONE noise per trigger pull, not per pellet. [noise.h]
            if (noise)
                noise_publish(*noise, layer, tr.pos, weapon_fire_noise(*def),
                              static_cast<std::uint32_t>(
                                  entt::to_integral(shooter)));

            // ONE round per shot regardless of pellet count.
            --gh.magCount;
            // WEAR: адрес руки — Weapon (ЛКМ) или Tool (ПКМ) [equip.h].
            if (eqp)
                wear_equipped(inv, *eqp,
                              hIdx == 1 ? EquipSlot::Tool : EquipSlot::Weapon,
                              hash3(static_cast<std::uint32_t>(tick), nr.id,
                                    0x57EA9u + static_cast<std::uint32_t>(hIdx)));
            std::uint16_t rcd = def->cooldownMs;
            if (const RpgStats* rs = reg.try_get<RpgStats>(shooter)) {
                const std::uint32_t cd =
                    (static_cast<std::uint32_t>(def->cooldownMs) *
                     agi_attack_speed_mult_e3(*rs)) / 1000u;
                rcd = static_cast<std::uint16_t>(
                    cd > 65535u ? 65535u : (cd < 1u ? 1u : cd));
            }
            act_start(act, kActShoot,
                      ActCarrier{.lenMs = rcd, .right = hIdx == 1}, tick);
            ++pr.shots;
            ++fired;
            if (boi != nullptr && dec == Decider::Resident) ++boi->shots;
        }
    }
    // Фаза 2 — вид закрыт, рождать можно.
    for (const Shot& sh : shots)
        spawn_projectile_dir(reg, layer, sh.eye, sh.dir, sh.dmg, sh.speedCmps,
                             sh.shooter, kGunGravityPct, sh.channel);
    return fired;
}

std::uint32_t player_throw_step(Registry& reg, NpcPool& pool, LayerId layer,
                                bool wantL, bool wantR, bool wantBag,
                                std::uint64_t tick) {
    Entity thrower = entt::null;
    for (auto e : reg.view<const CameraTag, const Transform>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        thrower = e;
        break;
    }
    if (thrower == entt::null) return 0;
    if (!wantL && !wantR && !wantBag) return 0;

    PlayerRanged& pr = reg.get_or_emplace<PlayerRanged>(thrower);
    Acting& act = reg.get_or_emplace<Acting>(thrower);
    const NpcRef* nr = reg.try_get<NpcRef>(thrower);
    if (!nr || !pool.valid(nr->id)) return 0;
    Inventory& inv = pool.inventory(nr->id);
    const Equipped* eqp = reg.try_get<Equipped>(thrower);

    auto equipped_thrown = [&](bool right) -> ItemId {
        if (!eqp) return kInvalidItem;
        const ItemId hi = equipped_hand(inv, *eqp, right);
        return (ranged_for_item(hi) && ranged_is_thrown(hi)) ? hi : kInvalidItem;
    };
    const ItemId eqThrownL = equipped_thrown(false);
    const ItemId eqThrownR = equipped_thrown(true);

    std::uint32_t thrown = 0;
    for (int hIdx = 0; hIdx < 2; ++hIdx) {
        const bool isR = hIdx == 1;
        const bool want =
            isR ? (wantR || (wantBag && thrown == 0 && eqThrownR != kInvalidItem))
                : (wantL || wantBag);
        if (!want) continue;
        const ActSlot hs = isR ? ActSlot::HandR : ActSlot::HandL;
        if (acting_busy(act, hs, tick)) continue; // рука занята действием
        ItemId item = isR ? eqThrownR : eqThrownL;
        if (item == kInvalidItem && !isR && wantBag && eqThrownR == kInvalidItem)
            item = equipped_throwable(inv);
        const RangedDef* def = ranged_for_item(item);
        if (!def || !ranged_is_explosive(*def)) continue;

        // SPEND THE WEAPON, and spend it BEFORE the throw: the thing in the
        // hand is the round, one throw is one item out of the bag.
        bool paid = false;
        for (ItemSlot& sl : inv.slots) {
            if (sl.item != item || sl.count == 0) continue;
            --sl.count;
            if (sl.count == 0) sl.item = kInvalidItem;
            paid = true;
            break;
        }
        if (!paid) continue;

        const CameraTag& cam = reg.get<const CameraTag>(thrower);
        const Transform& tr = reg.get<const Transform>(thrower);
        const vec3 eye{tr.pos.x + cam.eyeOffset.x, tr.pos.y + cam.eyeOffset.y,
                       tr.pos.z + cam.eyeOffset.z};
        const vec3 dir = camera_forward(cam.yaw, cam.pitch);
        // Заряд-проп рагдолл-ядра, авторский фитиль; атрибуция броска.
        // Тихо: этаж слышит детонацию (charge_step), не бросок.
        spawn_grenade(reg, layer, eye, dir,
                      static_cast<PropId>(def->thrownPropId),
                      def->projSpeedCmps, thrower,
                      static_cast<std::uint16_t>(def->fuseDs) * 100u, tick,
                      def->channel);
        // Темп СВОЕЙ руки — окно `throw`; заряд ушёл в начале окна.
        act_start(act, kActHurl,
                  ActCarrier{.lenMs = def->cooldownMs, .right = isR}, tick);
        ++pr.shots;
        ++thrown;
    }
    return thrown;
}

float melee_reach(const MeleeDef& w) {
    return static_cast<float>(w.reachMm) * 0.001f + kMeleeReachSlack;
}

const MeleeDef& hand_melee(const Inventory* inv, const Equipped* eq, bool right) {
    if (inv != nullptr && eq != nullptr)
        if (const MeleeDef* m = melee_for_item(equipped_hand(*inv, *eq, right))) return *m;
    return unarmed_melee();
}

static bool hand_carries(const Registry& reg, Entity self, int hand) {
    for (auto ce : reg.view<const CarriedBy>()) {
        const CarriedBy& cb = reg.get<const CarriedBy>(ce);
        if (cb.carrier == self && (cb.hand != 0) == (hand != 0)) return true;
    }
    return false;
}

std::uint32_t swing_step(Registry& reg, NpcPool& pool, EventBus* bus,
                         LayerId layer, std::uint64_t tick, const MacroGrid* grid,
                         CarveProposalQueue* carves,
                         ParticleBurstQueue* particles,
                         const GravityField* gravity, BoiTally* boi,
                         const StainSink* stain, SwingLog* log) {
    const GravityFrame gf = steer_frame_of(gravity);
    (void)reg.storage<Acting>();
    (void)reg.storage<Dead>();
    std::uint32_t landed = 0;
    auto view = reg.view<const HandTrigger, const Transform, const Look>();
    for (auto self : view) {
        if (view.get<const HandTrigger>(self).tick != static_cast<std::uint32_t>(tick))
            continue;
        const Transform& me = view.get<const Transform>(self);
        if (me.layer != layer || reg.all_of<Dead>(self)) continue;

        NpcId selfId = kInvalidNpc;
        if (const NpcRef* n = reg.try_get<NpcRef>(self); n && pool.valid(n->id))
            selfId = n->id;
        Inventory* inv = selfId != kInvalidNpc ? &pool.inventory(selfId) : nullptr;
        const Equipped* selfEq = reg.try_get<Equipped>(self);
        Acting& act = reg.get_or_emplace<Acting>(self);

        std::uint8_t hands = 0;
        for (int h = 0; h < 2; ++h) {
            if (!hand_triggered(reg, self, tick, h)) continue;
            const ItemId hi = (inv && selfEq) ? equipped_hand(*inv, *selfEq, h == 1)
                                              : kInvalidItem;
            if (hand_verb(hi) != HandVerb::Swing) continue;
            if (acting_busy(act, h == 1 ? ActSlot::HandR : ActSlot::HandL, tick)) continue;
            if (hand_carries(reg, self, h)) continue;
            hands = static_cast<std::uint8_t>(hands | (1u << h));
        }
        if (hands == 0) continue;

        if (act_is_flow(act_slot(act, ActSlot::Body)))
            (void)break_action(act, ActSlot::Body, kBreakLeave, tick);
        if (acting_busy(act, ActSlot::Body, tick)) continue;

        const RpgStats* rs = reg.try_get<RpgStats>(self);
        const AABB* box = reg.try_get<const AABB>(self);
        const vec3 eye = box != nullptr ? body_eye(me.pos, box->half, gf) : me.pos;
        const vec3 fwd = view.get<const Look>(self).dir;
        for (int h = 0; h < 2; ++h) {
            if ((hands & (1u << h)) == 0) continue;
            const bool right = h == 1;
            const MeleeDef* wp = &hand_melee(inv, selfEq, right);
            const ItemId heldWeapon =
                (inv && selfEq && melee_for_item(equipped_hand(*inv, *selfEq, right)) != nullptr)
                    ? equipped_hand(*inv, *selfEq, right)
                    : kInvalidItem;
            std::uint8_t weaponCond = 255;  // fists: mint by definition
            if (inv && selfEq && heldWeapon != kInvalidItem) {
                const int wi = equipped_index(*inv, *selfEq, hand_slot(right));
                if (wi >= 0) weaponCond = inv->slots[wi].condition;
            }
            std::int16_t swingDmg = static_cast<std::int16_t>(wp->dmg);
            std::uint16_t swingCd = wp->cooldownMs;
            if (rs != nullptr) {
                swingDmg = melee_damage(*rs, heldWeapon, static_cast<std::int16_t>(wp->dmg));
                const std::uint32_t agiE3 = agi_attack_speed_mult_e3(*rs);
                const std::uint32_t strE3 = str_heavy_weapon_speed_mult_e3(*rs, wp->cooldownMs);
                const std::uint32_t cd =
                    (static_cast<std::uint32_t>(wp->cooldownMs) * agiE3 * strE3) / 1000000u;
                swingCd = static_cast<std::uint16_t>(cd > 65535u ? 65535u : (cd < 1u ? 1u : cd));
            }
            swingDmg = wear_damage_scale(swingDmg, weaponCond);
            const float reach = melee_reach(*wp);
            const std::uint32_t wearSeed =
                hash3(static_cast<std::uint32_t>(tick), selfId, 0x57EA9u + static_cast<std::uint32_t>(h));

            Entity best = entt::null;
            vec3 bestPos{0.0f, 0.0f, 0.0f};
            float bestD2 = reach * reach;
            std::uint16_t blocked = 0;
            auto consider = [&](Entity e, const Transform& tr) {
                if (e == self || tr.layer != layer) return;
                const float dx = wrap_delta_f(me.pos.x, tr.pos.x, kWorldExtent);
                const float dy = wrap_delta_f(me.pos.y, tr.pos.y, kWorldExtent);
                const float dz = wrap_delta_f(me.pos.z, tr.pos.z, kWorldExtent);
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > bestD2) return;
                if (reg.any_of<Dead, Corpse>(e)) return;
                if (const NpcRef* n = reg.try_get<NpcRef>(e);
                    n != nullptr && (!pool.valid(n->id) || !pool.alive(n->id)))
                    return;
                const float len = std::sqrt(d2);
                if (len > 1e-3f) {
                    const float dot = (dx * fwd.x + dy * fwd.y + dz * fwd.z) / len;
                    if (dot < kMeleeFacingDot) return;
                }
                if (grid != nullptr) {
                    const vec3 to{eye.x + wrap_delta_f(eye.x, tr.pos.x, kWorldExtent),
                                  eye.y + wrap_delta_f(eye.y, tr.pos.y, kWorldExtent),
                                  eye.z + wrap_delta_f(eye.z, tr.pos.z, kWorldExtent)};
                    SubRayHit block;
                    if (sub_march(*grid, eye, to, block)) {
                        ++blocked;
                        return;
                    }
                }
                bestD2 = d2;
                best = e;
                bestPos = tr.pos;
            };
            for (auto e : reg.view<const MobRef, const Transform>())
                consider(e, reg.get<const Transform>(e));
            for (auto e : reg.view<const NpcRef, const Transform>(entt::exclude<MobRef>))
                consider(e, reg.get<const Transform>(e));

            SubRayHit wall;
            if (best == entt::null) {
                if (grid == nullptr || carves == nullptr) continue;
                const vec3 to{eye.x + fwd.x * reach, eye.y + fwd.y * reach,
                              eye.z + fwd.z * reach};
                if (!sub_march(*grid, eye, to, wall)) continue;
            }

            if (rs != nullptr) {
                static int rpgcmbtLog = 0;
                if ((rpgcmbtLog++ % 30) == 0)
                    std::fprintf(stderr,
                                 "[rpgcmbt] melee dmg=%d cd=%u str=%u agi=%u "
                                 "lvl=%u weapon=%u hand=%c\n",
                                 static_cast<int>(swingDmg), swingCd,
                                 static_cast<unsigned>(rs->attr[0]),
                                 static_cast<unsigned>(rs->attr[1]),
                                 static_cast<unsigned>(rs->level),
                                 static_cast<unsigned>(item_bits(heldWeapon)), right ? 'R' : 'L');
            }
            act_start(act, kActSwing, ActCarrier{.lenMs = swingCd, .right = right}, tick);
            SwingRecord* note = nullptr;
            if (log != nullptr) {
                if (log->count < std::size(log->rec)) {
                    note = &log->rec[log->count++];
                    *note = SwingRecord{self, best, heldWeapon, swingDmg, right, false, blocked};
                } else {
                    ++log->dropped;
                }
            }

            if (best == entt::null) {
                carves->push(
                    (static_cast<float>(wall.cx * kSubDim + wall.sx) + 0.5f) * kVoxelSize,
                    (static_cast<float>(wall.cy * kSubDim + wall.sy) + 0.5f) * kVoxelSize,
                    (static_cast<float>(wall.cz * kSubDim + wall.sz) + 0.5f) * kVoxelSize,
                    kMeleeCarveRadius, carve_power_from_dmg(swingDmg),
                    static_cast<std::uint32_t>(tick));
                if (inv && selfEq) wear_equipped(*inv, *selfEq, hand_slot(right), wearSeed);
                continue;
            }

            const DamageResult r = apply_damage(reg, pool, best, swingDmg,
                                                DamageChannel::Kinetic, self, grid,
                                                particles, gravity, 0u, stain, tick);
            if (r.lethal)
                if (PlayerMelee* pm = reg.try_get<PlayerMelee>(self)) ++pm->kills;
            if (note != nullptr) {
                note->dmg = r.applied;
                note->lethal = r.lethal;
            }
            if (!r.hit) continue;
            ++landed;
            if (boi != nullptr && decider_of(reg, self) == Decider::Resident) ++boi->swings;
            if (!r.lethal && bus != nullptr)
                if (const NpcRef* vref = reg.try_get<NpcRef>(best);
                    vref != nullptr && pool.valid(vref->id))
                    deed_publish(*bus, kVerbStrike, self, npc_handle(vref->id, vref->gen),
                                 bestPos, tick);
            if (inv && selfEq) wear_equipped(*inv, *selfEq, hand_slot(right), wearSeed);
        }
    }
    return landed;
}



void transfer_player_progression(Registry& reg, Entity from, Entity to) {
    if (from == to) return;
    if (!reg.valid(from) || !reg.valid(to)) return;

    std::uint32_t kills = 0;
    if (PlayerMelee* pm = reg.try_get<PlayerMelee>(from)) {
        kills = pm->kills;
        pm->kills = 0;
    }
    if (kills != 0 || reg.all_of<PlayerMelee>(from)) {
        reg.emplace_or_replace<PlayerMelee>(to, PlayerMelee{kills});
    }

    if (PlayerRanged* pr = reg.try_get<PlayerRanged>(from)) {
        const std::uint32_t shots = pr->shots;
        const std::uint32_t hits = pr->hits;
        pr->shots = 0;
        pr->hits = 0;
        if (shots == 0 && hits == 0 && !reg.all_of<PlayerRanged>(to))
            return; // kills already handled above
        PlayerRanged dst{};
        if (PlayerRanged* existing = reg.try_get<PlayerRanged>(to))
            dst = *existing;
        dst.shots = shots;
        dst.hits = hits;
        reg.emplace_or_replace<PlayerRanged>(to, dst);
    }
}

namespace {

void body_cells_harm(const std::uint32_t* harm, const vec3& pos,
                     const vec3& half, float& outDose, std::uint8_t& outCh) {
    outDose = 0.0f;
    outCh = kNoMatDamageChannel;
    const int cx0 = cell_coord(pos.x - half.x), cx1 = cell_coord(pos.x + half.x);
    const int cy0 = cell_coord(pos.y - half.y), cy1 = cell_coord(pos.y + half.y);
    const int cz0 = cell_coord(pos.z - half.z), cz1 = cell_coord(pos.z + half.z);
    for (int cz = cz0; cz <= cz1 && cz <= cz0 + 1; ++cz)
        for (int cy = cy0; cy <= cy1 && cy <= cy0 + 1; ++cy)
            for (int cx = cx0; cx <= cx1 && cx <= cx0 + 1; ++cx) {
                const std::uint32_t h = harm[macro_index(
                    wrap_macro(cx), wrap_macro(cy), wrap_macro(cz))];
                const float dose = medium_harm_dose(h);
                if (dose > outDose) {
                    outDose = dose;
                    outCh = medium_harm_channel(h);
                }
            }
}

} // namespace

std::uint32_t material_damage_step(Registry& reg, NpcPool& pool,
                                   const LevelStack& stack, LayerId layer,
                                   float dt, ParticleBurstQueue* particles) {
    if (dt <= 0.0f || layer >= stack.size()) return 0;

    const World& w = stack.layer(layer);
    // Поле рождает подъём этажа и обратный шов ([world/medium.h]); нет поля —
    // нет и материи, ни одна клетка не жжёт.
    const std::uint32_t* harm = medium_harm_data(w);

    struct BodyHit {
        Entity e;
        float dose;
        std::uint8_t ch;
    };
    static thread_local std::vector<BodyHit> hits;
    static thread_local std::vector<Entity> clearList;
    hits.clear();
    clearList.clear();

    // Только живые тела: view по двум видам, а не по всем Transform (пропов
    // на этаже ~10 тыс.).
    auto consider = [&](Entity e) {
        if (reg.any_of<Dead, GodMode, Corpse>(e)) return;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) return;
        const AABB* box = reg.try_get<AABB>(e);
        const vec3 half = box ? box->half : vec3{0.4f, 0.4f, 0.9f};
        float dose = 0.0f;
        std::uint8_t ch = kNoMatDamageChannel;
        if (harm != nullptr) body_cells_harm(harm, tr.pos, half, dose, ch);
        if (dose > 0.0f && ch < kDamageChannels)
            hits.push_back(BodyHit{e, dose, ch});
        else if (reg.all_of<MatterExposure>(e))
            clearList.push_back(e);
    };
    for (auto e : reg.view<const NpcRef, const Transform>()) consider(e);
    for (auto e : reg.view<const MobRef, const Transform>(entt::exclude<NpcRef>))
        consider(e);

    for (Entity e : clearList) reg.remove<MatterExposure>(e);

    // броня — в дробном долге до округления: целый mitigate на импульсе 2 HP резист < 50% не режет вовсе
    constexpr float kPulseDt = 0.25f;
    std::uint32_t hurt = 0;
    for (const BodyHit& h : hits) {
        if (!reg.valid(h.e) || reg.all_of<Dead>(h.e)) continue;
        MatterExposure& exp = reg.get_or_emplace<MatterExposure>(h.e);
        const DamageChannel ch = static_cast<DamageChannel>(h.ch);
        exp.debt += h.dose * dt * armour_keep(reg, h.e, ch);
        exp.elapsed += dt;
        if (exp.debt < 1.0f || (exp.elapsed < kPulseDt && dt < kPulseDt))
            continue;

        float whole = std::floor(exp.debt);
        exp.debt -= whole;
        exp.elapsed = 0.0f;
        if (whole > 32767.0f) whole = 32767.0f;
        const std::int16_t dmg = static_cast<std::int16_t>(whole);
        if (dmg <= 0) continue;

        std::uint8_t flags = kDmgPremitigated;
        if (exp.floored) flags |= kDmgNoFloor;
        exp.floored = true;
        const DamageResult r = apply_damage(
            reg, pool, h.e, dmg, ch, kWorldActor, &w.grid(), particles,
            &w.gravity(), flags);
        if (r.applied > 0) ++hurt;
    }
    return hurt;
}

} // namespace giga::game
