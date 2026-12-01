#include "game/combat.h"
#include <cstdio>

#include <cmath>
#include <vector>

#include "core/math.h"
#include "core/rng.h"  // hash3 — deterministic wear-roll seeds
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h" // BodyPlan — труп собирается формой плана тела
#include "game/container.h" // Container — inventory overflow on death
#include "game/room_supply.h" // supply_item_at — лёгшее в труп становится местом (S12.5)
#include "game/embody.h"   // NpcRef
#include "game/hunt.h"
#include "game/inventory.h" // Inventory — spill NPC bag into Corpse / cell containers
#include "game/look.h"  // Look — взгляд жертвы для удара в спину (S25.7)
#include "game/loot.h"      // Pickup — floor overflow when corpse + cell containers full
#include "game/mob_spawn.h"
#include "game/prop_system.h" // Interactable::Kind::Corpse — §18 interaction tag
#include "game/prop_table.h"  // PropId/PropDef — метательный заряд = проп
#include "game/deed.h"        // deed_publish — убийство = деяние (S19), факт в шину
#include "sim/cell_bins.h"    // общий примитив клеточных бинов (§59.3)
#include "world/medium.h"       // medium_harm — урон клетки, агрегат S16.4
#include "sim/rigid.h"        // rigid_attach_sphere — граната = тело ядра
#include "world/material_props.h" // kMatHardness — упругость/трение заряда
#include "core/tick.h"        // kSimHz — фитиль мс → сим-тики


#include "game/ai.h"       // AiBrain — смерть отбирает мозг (передача владения)
#include "game/prey.h"   // mob_hostile_to — монстр судит тело
#include "game/mob_behaviour.h"
#include "game/place.h"    // ErrandPlan — смерть отбирает наряд
#include "game/patrol.h"   // PatrolPlan — смерть отбирает маршрут
#include "game/wander.h"   // WanderTarget — смерть отбирает ноги
#include "game/mob_table.h"
#include "game/monster_traits.h"
#include "game/ranged_pick.h"   // equipped_ranged/throwable — ствол тела
#include "game/ranged_table.h"
#include "game/rpg.h"      // RpgStats, xp_for_monster_kill, award_xp
#include "game/status.h"   // StatusSet, status_melee/aim mults
#include "game/weapon_table.h"
#include "sim/camera.h"   // camera_forward
#include "sim/drag.h"    // air_drag_step/drag_q — тот же закон трения, что у тел
#include "world/macro_grid.h"
#include "world/material_props.h" // material_hardness — окно угла рикошета
#include "world/destruct.h" // sub_material_at — материал попавшего субвокселя
#include "world/los.h"   // los_clear — a wall stops a fragment; sub_march — пуля до материи
#include "world/stain.h" // blood — the universal stain layer
#include "world/world.h"
#include "world/types.h"


namespace giga::game {

namespace {

// Component `a` of a vec3 by index, 0/1/2.
//
// The bullet RICOCHET below is written entirely over this accessor rather than
// over `.x` / `.y` / `.z`, and that is [problems.md] §34's isotropy law in code
// form: the axis of the reflected face is a RESULT of the sub-voxel march,
// never an input letter. (Гранатный отскок здесь больше не живёт: граната —
// RagdollRoll-проп рагдолл-ядра, 2026-08-22.)
inline float& axis(vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }

// WHERE THE BARREL IS — the one function that decides it, for every spawner.
//
// Returns the point along `from + unitDir * t` at which the shot is provably OUTSIDE
// the sphere the hit test uses, starting from `kMuzzleForward` and pushing further
// only if it has to. `sourcePos` is the shooter's `Transform::pos`, which is what the
// hit test measures distances against — not the eye, and that gap is the whole bug
// this closes.
//
// **This reads the shooter and is NOT an exclusion, and the difference is the entire
// argument.** Placing a barrel is something a BODY does, once, at the moment it
// fires: the body has a size and the muzzle is outside it. What the manifesto
// forbids is a projectile IN FLIGHT that remembers whose it was and refuses to touch
// him. Nothing here is written onto the shot; it comes out at a position, and from
// that instant it is a physical object with no memory.
//
// Until 2026-08-13 this arithmetic was not done at all, and `projectile_step` carried
// `p.source != victim` instead — the LAST owner test in the tree, and the thing §33
// was supposed to have finished. It survived because it looked necessary: fire
// straight down and the muzzle lands `eyeOffset - kMuzzleForward` below the body
// origin, which for the default 1.75 m stature is 0.92 m — outside the 0.75 m sphere
// by 0.17 m. The rule was not paying for that case.
//
// It was paying for a case nobody had computed. `body_eye_height` is `h * 0.43`
// ([embody.cpp]) and `height_for_age` clamps stature at 2200 mm
// ([population.cpp]), so the tallest legal body has an eye at 0.946 m and its own
// straight-down shot is born 0.754 m away — **4 mm outside a 0.75 m sphere**. That
// margin is not geometry, it is a coincidence between three constants in three files
// that no comment connected, and one retune of any of them turns the tallest bodies
// in the game into suicides. Solving the ray/sphere exit makes it a guarantee at
// every stature and deletes the rule.
vec3 muzzle_point(const vec3& from, const vec3& unitDir, const vec3& sourcePos) {
    // Clearance, not just contact: the hit test is `<=`, and the shot's own first
    // integration step must not walk it back in.
    const float r = kProjHitRadius + 0.05f;
    const vec3 d{wrap_delta_f(sourcePos.x, from.x, kWorldExtent),
                 wrap_delta_f(sourcePos.y, from.y, kWorldExtent),
                 wrap_delta_f(sourcePos.z, from.z, kWorldExtent)};
    const float b = dot(unitDir, d);
    const float c = dot(d, d) - r * r;
    // Ray/sphere: with |unitDir| = 1 the exit parameter is -b + sqrt(b^2 - c). A
    // negative discriminant means the ray misses the sphere entirely, which is the
    // common case (a level shot from an eye 1.7 m ahead of a 0.8 m body).
    const float disc = b * b - c;
    float t = kMuzzleForward;
    if (disc > 0.0f) {
        const float exit = -b + std::sqrt(disc);
        if (exit > t) t = exit;
    }
    // Завёрнутая точка: дельта выше уже считана через wrap, а сырой from+dir*t
    // один кадр жил вне [0, kWorldExtent) и в таком виде попадал в Transform
    // и хит-тесты (аудит c5eaaa50). wrapf — тот же, что у интегратора.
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
                          const GravityField* gravity, std::uint8_t flags) {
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

    // WEAR: blocked damage is the armour's USE ([equip.h]) — a vest that
    // stopped something is a vest that frayed. Only decided armour wears (the
    // Equipped strict read), and a changed condition must re-sync the Armour
    // component now, because its resists scale with wear (sync_armour).
    // Seed caveat, recorded: apply_damage has no tick, so the roll is seeded
    // off (id, hp, blocked) — pathological identical full-block loops repeat
    // the roll, but full blocks are the rare case (resists cap below 100%),
    // and rows with durability <= 255 progress every hit regardless.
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

    // Directional knockback impulse on hit (DOD DOD-compliant pure math).
    // LATERAL means "perpendicular to gravity", never "XZ": the plane is derived
    // from the layer's own gravity vector ([AGENTS.md] — gravity is a vector, and
    // "down" is never assumed to be -Z). A hit shoves the target away along the
    // ground, not up the slope of whichever axis happens to be vertical today.
    // Without a field the raw attacker→target line is used: still isotropic, just
    // uncorrected for slope — no axis is privileged in either branch.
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
                // KNOCKBACK IS AN IMPULSE, so it divides by mass — p = m*v, the same
                // law `impact.cpp` charges energy with. It used to add a flat 2.5 m/s
                // to every body, which meant a loaded liquidator and an empty child
                // flew equally and the `Mass` component was decoration on this path.
                // Normalised at kKnockbackRefMassKg so the shipped feel is unchanged
                // for a body of average stature carrying nothing, and a full pack now
                // genuinely plants you.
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

    // Blood — the unified particle pool's one writer for every hurt body
    // ([particles.h]). Psi is mental and bleeds nothing; everything physical
    // sprays away from the attacker, scaled by what actually landed.
    //
    // The 0.45 upward bias and the 0.9 chest offset ride the layer's gravity
    // vector rather than +Z, and the away-from-attacker component is taken in the
    // plane perpendicular to gravity — the same derivation the knockback block
    // above makes, from the same `gravity` parameter, which was already in scope
    // and simply went unread here. Magnitudes are untouched: only the frame they
    // are expressed in changes. With no field the old +Z / XY frame stands, and
    // it does so bit-for-bit — with up = {0,0,1} the stripped vector is exactly
    // (dx, dy, 0), so `len` is the old sqrt(dx*dx + dy*dy) and the spawn point is
    // the old pos.z + 0.9.
    if (particles && out.applied > 0 && ch != DamageChannel::Psi) {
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
            particles->push(
                tt->pos + up * 0.9f, dir,
                ParticleKind::Blood,
                static_cast<std::uint8_t>(n > 18 ? 18 : n), 0,
                static_cast<std::uint32_t>(entt::to_integral(target)) ^
                    (static_cast<std::uint32_t>(before) << 16) ^
                    static_cast<std::uint32_t>(out.applied));
        }
    }

    // УРОН РВЁТ ДЕЯНИЕ (решение владельца 2026-11-14: деяние рвут «ход, урон
    // и действие руками — у любого тела»). Здесь, в ОДНОЙ двери урона, — значит
    // у любого тела и от любого источника: удар, пуля, падение, газ.
    // ИСТОЩЕНИЕ — НЕ УРОН ИЗВНЕ: голод и жажда платят HP этим же входом, и
    // рви их деяние — голодный не доел бы никогда; цена сомнительной еды
    // платится в начале её же окна. Канал истощения — индекс за последним
    // реальным ([needs.h] kAttritionChannel). Часов у двери нет — рвёт
    // `break_flow`: открытость потока от тика не зависит.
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
        // Убил МИР. Истощение — его канал «на единицу дальше последнего
        // настоящего» (`kAttritionChannel@game/needs.h`) и считается отдельно:
        // смерть от нужд — главный прибор толпы.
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

        // A body hitting the floor is audible. Published BEFORE the destroy, for the
        // same reason the NpcDied event is: afterwards there is no Transform to read.
        // The victim is credited as the noise's actor, not the killer — a monster must
        // not skip investigating a corpse just because it did not make it.
        if (noise)
            if (const Transform* tr = reg.try_get<Transform>(e))
                noise_publish(*noise, tr->layer, tr->pos, body_fall_noise(),
                              static_cast<std::uint32_t>(entt::to_integral(e)));

        std::uint32_t victim = kInvalidNpc;
        std::uint32_t kind = 0xFFu;
        // jirnyak §19: snapshot the living 8×8 bag BEFORE pool.kill. kill() only
        // clears the live bit; inventory memory lingers until the slot is reused,
        // but we empty it here so a recycled row cannot resurrect loot. Spill
        // into Corpse / same-cell Containers happens when the Corpse is built.
        Inventory spilledInv{};
        if (const NpcRef* n = reg.try_get<NpcRef>(e)) {
            victim = n->id;
            // A dead record KEEPS its slot ([npcs.md]) — the id stays valid
            // forever, so anything holding it (a quest, a relation) does not
            // dangle. This is the whole reason the pool never reclaims.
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
            // Живой лист тела старше строки: опыт, нажитый воплощённым, в
            // строку ляжет только свёрткой (шаг 3 анкеты).
            victimLevel = vs->level;
        } else if (victim != kInvalidNpc && pool.valid(victim)) {
            victimLevel = pool.level(victim);
        }

        // Published BEFORE the entity goes away, so a listener can still read it.
        // Everything that must react to a death reacts to this, never to noticing
        // an entity has vanished.
        bus.publish(EventType::NpcDied, victim, kind,
                    static_cast<std::uint32_t>(entt::to_integral(d.killer)), tick);
        // ДЕЯНИЕ «убить» — у КАЖДОЙ смерти, с местом (S19 + verbs-xp О2).
        // Актор — убийца-тело или мир (`kWorldActor`); жертва — номер человека
        // или `kDeedNotPerson` (моб: свидетель такое не судит — смерть монстра
        // не дипломатия, S19). Деяние везёт ЦЕНУ ОПЫТА: вид и уровень жертвы
        // есть только сейчас (ниже с трупа снимут MobRef), поэтому цену
        // считает производитель, а начисляет один читатель `deed_xp_step`
        // ([game/xp.h]) — до 2026-11-30 опыт начислялся здесь, отдельной
        // веткой мимо деяний. Опыта не стоит убийство себя (своя граната):
        // прежний гейт `killer != e` переехал в цену. NpcDied остаётся
        // бухгалтерией для остальных читателей и публикуется ПЕРВЫМ.
        if (const Transform* vt = reg.try_get<Transform>(e)) {
            const std::uint32_t price =
                d.killer == e ? 0u
                : kind != 0xFFu
                    ? xp_for_monster_kill(static_cast<MobKind>(kind), victimLevel)
                    : xp_for_npc_kill(victimLevel);
            deed_publish(bus, kVerbKill, d.killer,
                         pool.valid(victim) ? victim : kDeedNotPerson, vt->pos,
                         tick, price);
        }

        // Носитель камеры становится обычным лутаемым трупом (инвентарь
        // высыпается тем же путём, что у NPC/моба), а смена тела в `main.cpp`
        // определяется по отсутствию живого `CameraTag` на `player`.
        if (reg.all_of<CameraTag>(e)) {
            reg.remove<CameraTag, Controller>(e);
            if (reg.all_of<GodMode>(e)) reg.remove<GodMode>(e);
            if (reg.all_of<NoClip>(e)) reg.remove<NoClip>(e);
        }

        // Convert NPC/mob entity to a persistent fallen Corpse on the floor
        if (reg.valid(e)) {
            // Pure NPC deaths carry NpcRef only — MobRef is optional.
            if (reg.all_of<MobRef>(e)) reg.remove<MobRef>(e);
            // S22: занятость снимается вместе с боевыми компонентами — труп
            // ничем не занят, а `Acting` на нём пережил бы смерть и мешал бы
            // ровно так же, как мешал мозг (каток 2026-11-07).
            if (reg.all_of<Acting>(e)) reg.remove<Acting>(e);
            reg.remove<Dead>(e);
            // СМЕРТЬ = ПЕРЕДАЧА ВЛАДЕНИЯ ДВИЖЕНИЕМ (2026-11-07). Ведение —
            // мозг и цели — снимается ЗДЕСЬ ЖЕ, где боевые компоненты. До
            // этого труп сохранял их, decider_of без MobRef отвечал
            // «Resident», и ходоки возили рагдолл по маршруту до конца
            // времён (корень живого «катка»: ~1200 тел на скоростях ходьбы,
            // суставы растянуты тягой за корень). Первую линию держат гейты
            // Decider::None в точках выдачи и ведения ([ai.h] decider_of,
            // wander.cpp); снятие здесь — чтобы ни сейв, ни приборы не
            // возили мёртвое ведение как живое.
            if (reg.all_of<AiBrain>(e)) reg.remove<AiBrain>(e);
            if (reg.all_of<WanderTarget>(e)) reg.remove<WanderTarget>(e);
            if (reg.all_of<ErrandPlan>(e)) reg.remove<ErrandPlan>(e);
            if (reg.all_of<PatrolPlan>(e)) reg.remove<PatrolPlan>(e);

            // C (S3/S14.1, 2026-08-21): труп — RagdollRoll-ПРОП с контейнером.
            // Ручная косметика умерла: плющение AABB и сдвиг pos.y −0.45
            // (Y-привилегия при Z-мире!) изображали позу — теперь тело честно
            // валится и катается физикой пропов (тот же путь, что мяч и
            // ведро). Затемнение тинта остаётся: это состояние материи, не
            // поза. Velocity НЕ снимается — рагдоллу нужна скорость смерти.
            if (!reg.all_of<Velocity>(e)) reg.emplace<Velocity>(e);
            reg.emplace_or_replace<PropFallMode>(e, PropFallMode::RagdollRoll);
            reg.emplace_or_replace<DynamicBodyTag>(e);
            // Инкременты 6+8 рагдолл-эпика: труп — ГУМАНОИД из тел ЯДРА
            // (части формы `prop_forms.csv` шарнирами в точках суставов,
            // CANON S28; корень = таз, на нём лут и
            // сейв-идентичность). Габариты и массы выведены из тела; масса
            // честная (Mass, 70 кг дефолт — тот же фолбэк, что у драга).
            // SelfIntegrating выводит мёртвого из свепт-AABB пути агентов.
            // Силуэт живого берётся ДО сборки: она переписывает AABB корня
            // габаритом таза, а запись трупа обязана нести рост тела.
            const vec3 bodyHalf = reg.all_of<AABB>(e)
                                      ? reg.get<AABB>(e).half
                                      : vec3{0.4f, 0.4f, 0.9f};
            {
                const float kg =
                    reg.all_of<Mass>(e) ? reg.get<Mass>(e).kg : Mass{}.kg;
                // КАДР ТЕЛА (CANON S28.3): верх — фрейм гравитации слоя, тот
                // же, что у ходьбы; перёд — последний взгляд тела. Слоя нет в
                // стеке — фрейм «без гравитации» ([world/gravity.h] сам
                // называет его ответом на «оси нет»).
                const Transform* btr = reg.try_get<const Transform>(e);
                const GravityFrame gf =
                    (btr && stack.valid(btr->layer))
                        ? steer_frame_of(&stack.layer(btr->layer).gravity())
                        : regime_frame(GravityRegime::Zero);
                const Look* lk = reg.try_get<const Look>(e);
                // ФОРМА — ИЗ ПЛАНА ТЕЛА (CANON S28.2): чем жил, тем и умер.
                // Тело без плана (рождённое в обход дверей) — гуманоид, как до
                // плана.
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

            // Лут уже лежит в Container-компоненте (Dead-окно, loot.cpp) —
            // канонический держатель один, перекладка pending→corpse умерла.
            Corpse corpse;
            corpse.mobKind = static_cast<std::uint8_t>(kind);
            corpse.deathTick = static_cast<std::uint32_t>(tick);
            corpse.bodyHalf = bodyHalf;
            if (!reg.all_of<Container>(e)) reg.emplace<Container>(e);
            Container& lootBox = reg.get<Container>(e);

            // jirnyak §19: dump the snapshotted 8×8 bag into Corpse (8 slots),
            // then same-cell Containers (128³). CORP1 forbids a floor Pickup path
            // for death loot — overflow past corpse+containers is left in the
            // nearest cell container when possible; otherwise dropped only if a
            // container had room. spilledInv was taken before pool.kill.
            {
                const Transform* bodyTr = reg.try_get<const Transform>(e);
                const LayerId bodyLayer = bodyTr ? bodyTr->layer : LayerId{0};
                const vec3 bodyPos = bodyTr ? bodyTr->pos : vec3{0.0f, 0.0f, 0.0f};
                const float cs = static_cast<float>(kCellSize);
                const int bx = wrap_macro(static_cast<int>(std::floor(bodyPos.x / cs)));
                const int by = wrap_macro(static_cast<int>(std::floor(bodyPos.y / cs)));
                const int bz = wrap_macro(static_cast<int>(std::floor(bodyPos.z / cs)));

                // Спилл сумки — ЕДИНСТВЕННЫМ примитивом (ещё одна ручная
                // реализация «добавить» умерла с B3/C).
                //
                // ЛЁГШЕЕ В ТРУП И В ЯЩИК КЛЕТКИ СТАНОВИТСЯ МЕСТОМ — хуком запаса
                // (S12.4/S12.5), как у любого другого переноса. До 2026-11-14
                // хука здесь не было: предложение комнаты не росло, а съеденное
                // из трупа одной дверью утоления вычиталось — запас уходил ниже
                // правды, до ложного «ЗДЕСЬ НЕЧЕМ» (ревью готового кода).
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
                        if (ct.layer != bodyLayer) continue;
                        const int cx = wrap_macro(static_cast<int>(std::floor(ct.pos.x / cs)));
                        const int cy = wrap_macro(static_cast<int>(std::floor(ct.pos.y / cs)));
                        const int cz = wrap_macro(static_cast<int>(std::floor(ct.pos.z / cs)));
                        if (cx != bx || cy != by || cz != bz) continue;
                        Container& c = reg.get<Container>(ce);
                        // B3: держатель канонический — ручная двухфазная
                        // раскладка (одна из «восьми реализаций добавить
                        // предмет», one-container.md) умерла в пользу
                        // ЕДИНСТВЕННОГО примитива inventory_give.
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
            // [jirnyak.md] §18: corpses are Interactable::Kind::Corpse so the
            // unified focus path ([game/focus.h]) can see them. Backend loot
            // remains loot_corpse_interact (specialized Corpse view).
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
                             bool samosborFrenzy) {
    // The camera holder, resolved ONCE per pass. It is a single entity that every
    // monster may want, so hoisting it out of the loop is free; crowd prey is
    // per-monster and cannot be hoisted the same way ([hunt.h]).
    Entity player = entt::null;
    vec3 playerPos{0, 0, 0};
    // ВЗГЛЯД НОСИТЕЛЯ КАМЕРЫ ЗДЕСЬ БОЛЬШЕ НЕ СЧИТАЕТСЯ (S25.7): он есть
    // компонента `Look` ЛЮБОГО тела, и удар в спину спрашивает взгляд ТОЙ
    // ЖЕРТВЫ, которую бьют. Копия `cos/sin(cam.yaw)` была одной из двух в
    // дереве и держала множитель только против игрока.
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

    // Two phases, and the split is a CRASH FIX rather than a style choice.
    //
    // apply_damage can `emplace<Dead>`, and the first time it does, EnTT creates a
    // new component storage — which can reallocate the registry's pool container
    // and dangle the pointers the view being iterated is holding. Damaging a target
    // from inside a view loop therefore segfaults *sometimes*: only when the pool
    // vector happens to be at capacity. Exactly the bug that survives several clean
    // runs and then bites. Observed as a hard crash immediately after the first
    // mob-killed-the-player death.
    //
    // Phase 1 touches only components already in the view (safe) and records
    // intent. Phase 2 applies damage after the view is gone. This is the same
    // discipline finalize_deaths, despawn_layer_mobs, loot_dead_mobs and
    // pickup_take already follow — this was the one place it was missed.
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

        // Проверка хазарда клетки стояла ЗДЕСЬ и снесена 2026-09-23 вместе со
        // всей системой (приговор — в [combat.h], у места `get_cell_hazard`).
        // Это был единственный канонический применитель; второй, худший, жил в
        // `wander.cpp` и снят тем же днём.

        // ЗДЕСЬ СТОЯЛ ЕДИНСТВЕННЫЙ ДЕКРЕМЕНТ КУЛДАУНА И ВИНДАПА — и шапка над
        // ним честно объясняла, почему он обязан быть единственным (у донора
        // кулдауны вычитались в ~60 местах, и монстры стреляли вдвое быстрее
        // авторского темпа). Прохода больше нет: занятость стала ВОПРОСОМ
        // (`tick - startTick < durTicks`), а вопрос нельзя задать дважды
        // неправильно (CANON S22, [game/action.h]).
        //
        // Вместе с ним умер флаг `windupDone`: он существовал потому, что ноль
        // одного u16 не различал «замаха не было» и «замах только что кончился»,
        // и без него моб заводил телеграф вечно, ни разу не выстрелив. У окна
        // есть РОД (`kActShot`) и контактный кадр, различать нечего.
        // Моб, занятый НЕ выстрелом (темп после удара), в этом проходе не делает
        // ничего. Занятый ВЫСТРЕЛОМ доходит до проверок полосы, и это не
        // послабление, а два живых закона сразу: уход цели рвёт замах (причина
        // `target` в строке `shot`), а наступивший контактный кадр выпускает
        // снаряд — то есть именно то, чем прежде были `windupMs` и его флаг.
        const ActionId doing = acting_what(act, ActSlot::Body, tick);
        // Окно `kActShot` включает и виндап, и пост-выстрельный откат: после
        // контактного кадра (`w.applied != 0`) замах уже позади — уход цели или
        // вход в ближний бой не должен рвать кулдаун через `break_action`.
        const bool aiming =
            doing == kActShot && !acting_applied(act, ActSlot::Body);
        // ЗАМОК ДЕЙСТВИЙ (`ActLock` — взгляд на «замирающего», капкан): новое
        // действие не начинается, начатое срывается одной дверью обрыва по
        // данным (причина `lock` — в маске каждой строки actions.csv).
        if (locked_now<ActLock>(reg, e, tick)) {
            (void)break_action(act, ActSlot::Body, kBreakLock, tick);
            continue;
        }
        if (!aiming && acting_busy(act, ActSlot::Body, tick)) continue;

        // A CONTROL shooter is a monster whose whole attack is its projectile's
        // effect, so it has to get past a damage gate that was written as if damage
        // were the only thing an attack could deliver.
        //
        // "PAUPSINA and friends" had no friends: measured on data/mobs.csv, PAUPSINA
        // is the ONLY row of 69 with dmg == 0, and it is exactly the one row carrying
        // proj_type WEB. So this early-out was not filtering harmless monsters — it
        // was the single reason the web-spitter never attacked at all. Its entire
        // ranged kit (11.5-cell range, 3.4-cell dead zone, 0.48 s telegraph,
        // 9.5 cells/s shot) was unreachable code, and the CSV's own role text says
        // what it was for: control, not health.
        const bool control =
            static_cast<ProjType>(def.projType) != ProjType::Bullet &&
            def.shotRangeMm != 0;
        if (def.dmg == 0 && !control) continue;

        // Who this one is swinging at. The camera holder wins whenever it is inside
        // kHuntRadius, so a monster with the player in the room never turns on the
        // locals and the player's side of combat is bit-for-bit what it was. Only a
        // monster holding this epoch's hunting licence looks any further ([hunt.h]).
        //
        // The prey scan runs INSIDE this view's iteration, which is safe for exactly
        // one reason: `nearest_prey` takes a const Registry and reads only components
        // that already exist, so it cannot create a storage and cannot reallocate the
        // pool container the live view is holding. That is the same crash this
        // function's two-phase split exists to prevent — the read-only half of the
        // rule, not an exception to it.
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

        // Damage scales with the mob's level on the same curve as its HP, so a
        // deep-floor elite hits as hard as it is tough.
        //
        // ZERO STAYS ZERO, and that guard is load-bearing rather than defensive.
        // `mob_hp_at_level` clamps its result to a minimum of 1 ([mob_table.cpp]),
        // which is right for HP — a monster spawning with 0 HP is dead on arrival —
        // and wrong for damage, because a kind authored at 0 damage is authored that
        // way ON PURPOSE. PAUPSINA is the one: a web-spitter whose shot is control,
        // not damage. Routed through the HP curve it came out at 1, so the only
        // projectile in the game meant to leave you unharmed was quietly chewing a
        // point of health per hit. Reusing a curve named for one stat on another
        // carries that stat's floor along with it.
        float dmg = def.dmg == 0
                        ? 0.0f
                        : static_cast<float>(mob_hp_at_level(def.dmg, mr.level));
        // Wall-adjacency bias: the four carriers hit harder with a wall at their
        // back. Combined with the matching speed bonus in wander.cpp, this makes a
        // corridor a genuinely worse place to be caught than an open room — level
        // design out of geometry that already exists. [mob_behaviour.h]
        // Wall-adjacency bias and precedence logic
        const auto beh = static_cast<MobBehaviour>(def.behaviour);
        const bool nearWall = wall_query_needed(def.aiFlags, beh)
                                  ? body_wall_adjacent(grid, tr.pos)
                                  : false;
        if (behaviour_claims_damage(beh)) {
            dmg *= behaviour_damage_mult(beh, nearWall);
        } else if (has_flag(def.aiFlags, AiFlag::WallBias)) {
            dmg *= wall_bias_damage(def.aiFlags, nearWall);
        }

        // Directional damage multiplier for DeadEcho (viewer facing)
        // УДАР В СПИНУ — МЕЖДУ ЛЮБЫМИ ДВУМЯ ТЕЛАМИ (CANON S25.7). Прежде
        // стоял гейт `victim == player`, то есть множитель существовал только
        // против носителя камеры, а Безэхий, бьющий жителя, всегда получал 1.0.
        // Взгляд есть у каждого тела ([game/look.h]), поэтому гейт снят, и
        // спрашивается взгляд ТОЙ ЖЕРТВЫ, которую бьют.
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

        // Melee first: if it can touch you, it touches you. Reach is in cells.
        //
        // `raw > 0` guards the branch rather than the function, so every one of the 68
        // damaging kinds behaves bit-for-bit as before while a control shooter does not
        // queue a swing that `apply_damage` would refuse anyway. Without the guard it
        // would queue a 0-damage swing every tick forever: apply_damage returns
        // hit == false for raw <= 0, so the cooldown is never set and the swing is
        // re-queued on the next pass.
        const float reach = behaviour_melee_reach(beh, def.meleeReachMm, nearWall);
        if (raw > 0 && d2 <= reach * reach) {
            // Контакт отменяет выстрел, который моб выцеливал, — и отменяет
            // ровно так же, как прежнее `mc.windupMs = 0`, но через ОДНУ дверь
            // обрыва и по причине, законной СТРОКОЙ. Замах срывается до
            // контактного кадра, то есть снаряда не было: возврат.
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
            // Вышла из полосы — замах рвётся той же одной дверью. Моб сможет
            // начать новый, как только цель вернётся: обрыв ДО контакта
            // освобождает слот целиком, темпом не наказывая (прежнее
            // `mc.windupMs = 0` вело себя так же).
            if (aiming) break_action(act, ActSlot::Body, kBreakTarget, tick);
            continue;
        }

        // The telegraph. A shot is not fired on the tick it is decided: the kind's
        // authored windup runs first, and leaving the band during it aborts (above).
        // This is the entire difference between a fair ranged monster and an unfair
        // one, so it is not optional and not tunable away.
        //
        // S22: ТЕЛЕГРАФ И ТЕМП — ОДНО ОКНО. Окно = виндап + кулдаун, контактный
        // кадр = виндап. Поэтому «замах идёт» больше не отдельное состояние, а
        // просто «слот занят выстрелом», и ждать нечего, кроме контакта.
        if (aiming) {
            if (!acting_take_apply(act, ActSlot::Body, tick)) continue; // ещё замах
            // `cd` в заявке НОЛЬ: темп уже внутри окна, и второй раз его
            // назначать нечем — ровно это и было двумя величинами раньше.
            queued.push_back(Swing{e, victim, raw, 0, true, tr.pos,
                                   victimPos, def.projSpeedCmps, def.projType});
            continue;
        }
        // Слот свободен — НАЧАТЬ выстрел. У строки без авторского виндапа
        // контактный кадр наступает в тот же тик, поэтому снаряд уходит сразу:
        // `take_apply` сразу после `begin` и есть это «сразу», а не особый
        // случай в ветке.
        // ДВА ПЕРЕВОДА, А НЕ ОДИН ПО СУММЕ, и это бит-в-бит: прежде виндап
        // отсчитывался до нуля, а ПОТОМ начинал отсчёт кулдаун — то есть
        // ceil(w/8) + ceil(cd/8) тиков. Перевод суммы дал бы на тик меньше там,
        // где оба остатка не делятся на шаг.
        if (acting_begin(act, ActSlot::Body, kActShot,
                         ms_to_ticks(def.windupMs) +
                             ms_to_ticks(def.attackCdMs),
                         ms_to_ticks(def.windupMs), tick) &&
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
        // No early `break` on a lethal hit any more, and its removal is required
        // rather than tidying: the queue now holds swings at DIFFERENT targets, so
        // one body going down must not cancel the monster mauling somebody else in
        // another room. Nothing is lost by dropping it — apply_damage already refuses
        // a target that is `Dead`, returns hit == false, and so leaves that mob's
        // cooldown unset exactly as the break did.
        DamageResult r = apply_damage(reg, pool, s.target, s.raw,
                                      DamageChannel::Kinetic, s.mob, &grid,
                                      particles, gravity);
        if (r.hit) {
            ++swings;
            // ТЕМП НАЗНАЧАЕТСЯ ТОЛЬКО ПОПАДАНИЕМ — как и прежде: промах
            // (мёртвая цель, отказ `apply_damage`) занятости не стоит.
            if (Acting* ma = reg.try_get<Acting>(s.mob))
                acting_begin_ms(*ma, ActSlot::Body, kActMaul, s.cd, 0, tick);
        }
    }

    (void)bus;
    return swings;
}

// `hazard_step` СНЕСЁН 2026-09-23 вместе со всей системой хазарда клеток —
// приговор и вывод в [combat.h], у места, где стоял `get_cell_hazard`. Он
// закрывал настоящую асимметрию (problems.md §41), но закрывал её для
// фальшивки: три назначенных числа мимо таблицы материалов, две трети
// которых в мир никогда не попадали, и электричество, не знавшее про щиток.

std::uint64_t held_slots_mask(const Inventory& inv, const Equipped* eq) {
    std::uint64_t keep = 0;
    if (eq) {
        for (const std::uint8_t i : {eq->handL, eq->armor, eq->handR})
            if (i < kInvSlots) keep |= 1ull << i;
    }
    const ItemId held[3] = {equipped_melee(inv), equipped_armour(inv),
                            equipped_ranged(inv)};
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemId it = inv.slots[i].item;
        if (!item_valid(it)) continue;
        for (const ItemId h : held)
            if (it == h) keep |= 1ull << i;
    }
    return keep;
}

ItemId equipped_melee(const Inventory& inv, const Equipped* eq) {
    // A decider owns this body: only its recorded choice counts, and only if
    // that slot still holds a MELEE weapon — a decided firearm is not a club.
    // No choice / rotted index = bare hands, never a silent best-scan. [equip.h]
    if (eq) {
        const ItemId chosen = equipped_item(inv, *eq, EquipSlot::Weapon);
        return melee_for_item(chosen) ? chosen : kInvalidItem;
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

// What is worn is decided by the item's declared equip slot, NOT by "it happens to
// have resistances". Today the two agree exactly — measured on data/items.csv, the five
// rows with a nonzero resist are precisely the five with equip_slot=Armor — so this
// changes no current behaviour. It closes a trap that was one CSV row from firing:
// author a Misc trinket with resist_psi > 0 (a lead-lined charm is entirely in genre)
// and the resist-sum rule would silently wear it as body armour. `bankable_slot` would
// then refuse to ever bank it, because you cannot bank what you are holding, so
// high-value loot would become permanently unsellable and nothing would object.
//
// There is no ItemCategory::Armour to test instead: all five armour rows carry category
// MISC. `equipSlot` is the only field that actually encodes the intent.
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

    // A body with an Equipped component is owned by a decider — worn armour is
    // its recorded choice, strictly. Without one (monsters, cold paths) the
    // legacy best-scan stands. [equip.h]
    const Equipped* eq = reg.try_get<Equipped>(e);
    const Inventory& inv = pool.inventory(n->id);
    const ItemId worn = equipped_armour(inv, eq);
    if (worn == kInvalidItem) {
        if (reg.all_of<Armour>(e)) reg.remove<Armour>(e);
        return;
    }
    // WEAR: a decided vest protects at 20%..100% of its authored resists,
    // linearly in its condition ([equip.h] wear_resist_scale). Identity at 255
    // and on the legacy no-decider path (condition is a per-cell byte the
    // best-scan cannot see, so it wears nothing and scales nothing).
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

// Launch a shot from `from` toward `to`.
//
// Aimed with a gravity-compensated lob, which is the most important asymmetry in
// the whole model: fired level from chest height a projectile reaches the floor in
// well under a second, so a flat shot is short whatever its muzzle speed. Distance
// has to be bought with arc. The vertical rate below is the one that lands the shot
// at the target's height after dist/speed seconds.
static_assert(kNoHitStatus == 0xFF,
              "Projectile::hitStatus по умолчанию 0xFF — это kNoHitStatus");

// Статус, который кладёт снаряд стрелка: строка моба (`kMobHitStatus`), у тела
// без строки моба — ничего.
static std::uint8_t shooter_hit_status(const Registry& reg, Entity source) {
    if (source == entt::null || !reg.valid(source)) return kNoHitStatus;
    if (const MobRef* m = reg.try_get<MobRef>(source))
        return m->kind < kMobKindCount ? kMobHitStatus[m->kind] : kNoHitStatus;
    return kNoHitStatus;
}

void spawn_projectile(Registry& reg, LayerId layer, const vec3& from,
                      const vec3& to, std::int16_t dmg,
                      std::uint16_t projSpeedCmps, Entity source,
                      std::uint8_t projType, const GravityField* gravity) {
    // Table speed is cells/s in fixed point; a cell is kCellSize metres.
    float speed = static_cast<float>(projSpeedCmps) * 0.01f;  // см/с → м/с
    if (speed < 1.0f) speed = 12.0f;   // a ranged kind with no authored speed

    // THE LOB IS SOLVED IN THE LAYER'S OWN FRAME, not in Z.
    //
    // The ballistic problem is one vector equation. Under a constant acceleration
    // `a`, a shot launched at `v0` is at `r0 + v0*T + 0.5*a*T^2`, so the launch that
    // arrives at the target after T is
    //
    //     v0 = Δ/T − 0.5*a*T
    //
    // and there is no axis in it. What stood here was exactly that solution written
    // out in a basis where `a = (0, 0, −kProjGravity)`: the two "horizontal"
    // components got Δ/T (no acceleration along them) and the "vertical" one got
    // Δz/T + 0.5*g*T. Correct — and only while `a` really is along −Z.
    //
    // Under any other GravityRegime it puts the WHOLE compensation on an axis with
    // no acceleration and none on the axis that has it, so the miss is of order
    // 0.5*g*T² — a quarter of a metre at 12 m, one and a half at 30, and wrong along
    // two axes at once. `projectile_step` has integrated along the real gravity
    // vector since 2026-08-12; only the launch was still aiming at −Z, so the shot
    // FLEW honestly and was AIMED in the wrong frame. Discipline applied unevenly
    // inside one file is the sign of a law kept by hand rather than by a gate.
    //
    // Latent, not live, and worth saying plainly: `kPadicGravity` is NegZ and padic
    // is the only geometric module, so no shipping floor exercises this today. It is
    // fixed because "x/y/z are equal citizens" is a law about what the engine may be
    // asked to do, not about what one floor happens to ask.
    //
    // `up` is the local vertical; with no field it is +Z and every line below is
    // bit-for-bit what it replaced (dot with (0,0,1) IS dz, and Δ − up*dz IS
    // (dx, dy, 0) exactly).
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
    // Point-blank: the target is already inside the barrel length. Floor the distance
    // rather than refusing the shot — a monster with its face against you must still
    // be able to fire, and the arc over 0.1 m is nil anyway.
    const float tof = (travel > 0.1f ? travel : 0.1f) / speed;
    const float vHoriz = steep ? (flat / tof) : speed;
    // The compensation, now on the axis that actually has the acceleration.
    const float vUp = dUp / tof + 0.5f * gMag * tof;

    Entity e = reg.create();
    Transform tr;
    // Through `muzzle_point` like every other spawner, and it changes NOTHING here —
    // this path offsets by the full kMuzzleForward in the FLAT plane whatever the
    // pitch, so its clearance is sqrt(1.7^2 + 0.6^2) = 1.80 m with no stature term to
    // go wrong. Routed through anyway so there is exactly one function in the tree
    // that answers "where is the barrel", instead of one that answers it and one that
    // happens to agree.
    // `up * 0.6` and not `+0.6 z`: chest height is measured against the floor the
    // body is standing on, and which way that is comes from the field.
    tr.pos = muzzle_point(from + up * 0.6f, fwd, from);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    // v0 = fwd*vHoriz + up*vUp — expressed in the layer's gravity frame.
    reg.emplace<Velocity>(e, Velocity{fwd * vHoriz + up * vUp});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    // projectile_step owns this entity's motion; keep physics_step off it.
    reg.emplace<SelfIntegrating>(e);
    // Hot white-yellow for a bullet; a web is a pale grey-green so the one shot in
    // the game that does not hurt you does not look like the ones that do. The render
    // layer is a pure skin ([AGENTS.md]) so this changes pixels and nothing else —
    // but a control projectile that is visually indistinguishable from a lethal one
    // teaches the player the wrong thing about what just hit them.
    const bool web = static_cast<ProjType>(projType) == ProjType::Web;
    reg.emplace<Renderable>(e, Renderable{web ? vec3{0.72f, 0.86f, 0.74f}
                                              : vec3{1.00f, 0.95f, 0.70f}});
    // gravityPct 100: a monster's lob is fully gravity-compensated. Nothing here
    // records whose shot it is beyond `source`, which is attribution only.
    reg.emplace<Projectile>(
        e, Projectile{source, dmg, kProjTtlMs, 100, projType});
    reg.get<Projectile>(e).hitStatus = shooter_hit_status(reg, source);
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
    // Born in front of the EYE, but cleared against the BODY — the two are not the
    // same point, and the gap between them is what `p.source != victim` used to
    // paper over. `muzzle_point` pushes past kMuzzleForward only when the ray still
    // ends inside the shooter's hit sphere, which is the straight-down shot from a
    // tall body and nothing else. A source with no Transform (a test, a console
    // shot) has no body to be inside, so the plain offset stands.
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
    // ProjType::Bullet, and passed rather than defaulted: no ranged WEAPON in
    // data/weapons_ranged.csv fires anything but a bullet, and spelling it means the
    // day one does, the compiler asks about this call site instead of silently
    // handing the player a bullet.
    reg.emplace<Projectile>(
        e, Projectile{source, dmg, kProjTtlMs, gravityPct,
                      static_cast<std::uint8_t>(ProjType::Bullet), channel});
    reg.get<Projectile>(e).hitStatus = shooter_hit_status(reg, source);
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
    // The same `muzzle_point` as every other spawner: "where the barrel is"
    // has one answer, and a rigid-body grenade DOES do things on contact now
    // (честный отскок от тел, решение владельца 2026-08-22) — being born
    // outside the thrower is load-bearing, not cosmetic.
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

    // Тело РАГДОЛЛ-ЯДРА, не снаряд: габарит и масса — авторские, из строки
    // props.csv; упругость и трение — из материала строки, тем же законом,
    // каким детач отдаёт сорванный проп ([prop_system] detach_single_prop).
    // Сфера по тонкой стороне — граната катается, а не кувыркается.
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
    // Olive-drab, and darker than either tracer: the one thing you are
    // supposed to be able to spot lying on the floor and run away from.
    // Форма строки пропа (И5б-3): граната рисуется цилиндром своей строки, а
    // не эллипсоидом по AABB. Нюанс назван: тело — сфера r = min(half), меш —
    // цилиндр по AABB, лёжа он утоплен в пол на разность полуосей.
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
            // ПРОДУКТ ВЗРЫВА — всё наполнение, превращённое строкой blast
            // data/transitions.csv (топливо → огонь, тротил → дым; владелец
            // 2026-12-01). Едет в предложении карва и льётся ПОСЛЕ него
            // (apply_carve_proposal): карв рассеивает текучее касанием и стёр бы
            // пролив тем же тиком. Предложение не принято (нет очереди, полна) —
            // карва не будет, лить сразу.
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

namespace {
// ВЕРХНЯЯ СКОРОСТЬ ТЕЛА — одна дверь для капа замедления и для доли, которую
// печатает HUD (прежде два дома одного вопроса: `apply_slow` и `slow_scale`).
// Моб — колонка своей строки; тело с `Controller` — БЕГ закона походки
// ([game/guide.h], владелец 2026-12-01), а не живой `moveSpeed`: тот зависит от
// того, шло тело или бежало в миг попадания, и кап у идущего запер бы бег на всё
// время эффекта. Житель без обоих — 0: статус ему пока не кладётся (S29.4).
float top_speed_of(const Registry& reg, Entity e) {
    if (const MobRef* m = reg.try_get<MobRef>(e)) {
        if (static_cast<std::size_t>(m->kind) < kMobKindCount)
            return static_cast<float>(kMobTable[m->kind].speedMmps) * 0.001f;
        return 0.0f;
    }
    if (reg.all_of<Controller>(e)) return kRunSpeedMps;
    return 0.0f;
}
} // namespace

// **Never call this from inside a live view.** The first web in a session runs
// `reg.emplace<Slowed>`, which creates a component storage and can reallocate the
// registry's pool container — dangling any view still being iterated. That is the
// documented crash `mob_attack_step` was split in two to avoid, and it is why the
// one caller (`projectile_step`) applies it in its resolution phase, over a
// std::vector, after every view is closed.
bool apply_slow(Registry& reg, Entity target, float scale, std::uint16_t ms) {
    if (!reg.valid(target) || ms == 0) return false;
    if (scale < 0.0f) scale = 0.0f;
    if (scale >= 1.0f) return false;   // not a slow

    // The cap comes from the victim's own top speed, resolved once here. See the
    // header for why a resident (neither component) is refused instead of guessed.
    // Жажда, ноша и статус режут живую скорость ниже капа сами — кламп есть
    // верхняя граница.
    const float base = top_speed_of(reg, target);
    if (base <= 0.0f) return false;    // immobile, or nothing to slow

    const float cap = base * scale;
    if (Slowed* s = reg.try_get<Slowed>(target)) {
        // Refresh, never compound: the stronger cap and the longer remainder. An
        // expired-but-still-attached component (ttlMs == 0, see slow_step) has no
        // claim on either, so it is overwritten outright.
        if (s->ttlMs == 0) {
            s->maxSpeed = cap;
            s->ttlMs = ms;
        } else {
            if (cap < s->maxSpeed) s->maxSpeed = cap;
            if (ms > s->ttlMs) s->ttlMs = ms;
        }
        return true;
    }
    reg.emplace<Slowed>(target, Slowed{cap, ms});
    return true;
}

float slow_scale(const Registry& reg, Entity e) {
    if (!reg.valid(e)) return 1.0f;
    const Slowed* s = reg.try_get<Slowed>(e);
    if (!s || s->ttlMs == 0 || s->maxSpeed <= 0.0f) return 1.0f;
    // Reported against the same authority the cap was derived from, so the number the
    // HUD prints is the fraction of the body's OWN speed and not of some global.
    const float base = top_speed_of(reg, e);
    if (base <= 0.0f) return 1.0f;
    const float f = s->maxSpeed / base;
    return f < 1.0f ? f : 1.0f;
}

std::uint32_t slow_step(Registry& reg, LayerId layer, float dt) {
    const std::uint16_t elapsedMs =
        static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);

    std::uint32_t live = 0;
    for (auto e : reg.view<Slowed, Transform, Velocity>()) {
        Slowed& s = reg.get<Slowed>(e);
        if (s.ttlMs == 0) continue;   // expired and inert ([combat.h] Slowed)

        // THE single decrement, at the top and BEFORE the layer test — the same rule
        // and the same reason as the mob cooldown above: a timer that only runs on the
        // live layer is a timer that stops when you leave the room. Two seconds of web
        // has to be two seconds of wall clock.
        if (s.ttlMs > elapsedMs) s.ttlMs =
            static_cast<std::uint16_t>(s.ttlMs - elapsedMs);
        else s.ttlMs = 0;
        if (s.ttlMs == 0) continue;   // last tick of the effect; let it go

        if (reg.get<Transform>(e).layer != layer) continue;
        ++live;

        // Clamp, do not scale. Idempotent, so a crowd body whose velocity is only
        // rewritten every kWanderPeriod ticks is not multiplied down to zero in
        // between ([combat.h] Slowed).
        Velocity& v = reg.get<Velocity>(e);
        const float sp2 = v.v.x * v.v.x + v.v.y * v.v.y;
        if (sp2 <= s.maxSpeed * s.maxSpeed) continue;
        const float k = s.maxSpeed / std::sqrt(sp2);
        v.v.x *= k;
        v.v.y *= k;
        // z untouched: a slow is not reduced gravity.
    }
    return live;
}

// ДЕТОНАЦИЯ — один примитив взрыва (решение владельца 2026-08-21: «пропы в
// целом могут взрываться, расширяемо»). Вынесена дословно из гранатной
// ветки projectile_step, чтобы взрыв перестал принадлежать снаряду: её
// зовут гранатный фитиль и любой проп-заряд (charge_step). Внутри — сбор
// тел в радиусе с гейтом los_clear (стена останавливает осколок), линейный
// спад с честной кромкой (пол урона 1), carve-предложение (combat proposes,
// app disposes), шум severity-5 и две вспышки частиц. `source` — только
// атрибуция килла, никогда не исключение (правило владельца 2026-08-12).
// `seedSalt` — соль детерминизма (энтити-виновник); выражения сидов
// сохранены дословно, взрыв бит-в-бит воспроизводим.
// Возвращает true, если взрыв кого-то задел или карв принят.
bool detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
              const vec3& at, std::int16_t dmg, float radiusM, Entity source,
              DamageChannel channel, std::uint64_t tick,
              std::uint32_t seedSalt, CarveProposalQueue* carves,
              ParticleBurstQueue* particles, NoiseField* noise) {
    if (!stack.valid(layer) || radiusM <= 0.0f) return false;
    const MacroGrid& grid = stack.layer(layer).grid();
    const float R = radiusM;
    bool landed = false;

    // Gather first, damage second — the same two-phase discipline as
    // projectile_step, one level down and for the same reason:
    // `apply_damage` emplaces `Dead`, which can reallocate the component pool
    // that the sweep is walking.
    struct Caught { Entity e; float d; };
    std::vector<Caught> caught;
    auto sweep = [&](Entity cand, const vec3& cp) {
        const float dx = wrap_delta_f(at.x, cp.x, kWorldExtent);
        const float dy = wrap_delta_f(at.y, cp.y, kWorldExtent);
        const float dz = wrap_delta_f(at.z, cp.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > R * R) return;
        // A WALL STOPS A FRAGMENT, and this is the only thing in the blast
        // that may refuse a target. It is not an exclusion: it does not ask
        // WHO the body is, it asks whether anything solid stands between the
        // blast and it — the same question, at the same cell granularity,
        // that already stops a bullet. Distance alone was a grenade that
        // killed through a load-bearing wall.
        //
        // `los_clear` is the first LOS primitive in the tree ([world/los.h]);
        // it lives in the core because it is a fact about geometry, and
        // [mob_behaviour.h] has a dropped sight test waiting for it.
        //
        // NOT counted here, and the reason is the layer rather than
        // indifference: every other refusal in this file is counted
        // (`droppedFull` and friends) because there is a queue to hang the
        // counter on and an app-side `GIGA_*_DBG` line to print it. There is
        // neither here, and `giga_game` holds no `getenv` anywhere on
        // purpose — it stays headless and pure ([AGENTS.md]). So the number
        // is asserted where it is measured: `test_grenade` block 7 prints
        // how many bodies the wall shielded, on every ctest run.
        // Гейт осколка СУБВОКСЕЛЬНО (аудит 2026-08-25, К1-9): клеточный
        // los_clear на лепленом этаже пропускал осколки сквозь тонкие стены
        // (полных клеток 0.4%). Правило концов los_clear («свой карман не
        // экранирует») сохраняется сдвигом старта на одну субъячейку вдоль
        // луча: граната, лежащая НА полу, не глушится собственной опорой.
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
        // Anything already swept as a monster is not swept again as a body.
        // Nothing in the tree carries both today; a blast that charged such an
        // entity twice would be a silent double-damage and is cheaper to make
        // impossible than to notice. The camera holder is an ordinary NpcRef
        // and IS in this loop — that is how the thrower gets hit.
        if (reg.all_of<MobRef>(b)) continue;
        const Transform& bt = reg.get<const Transform>(b);
        if (bt.layer != layer) continue;
        sweep(b, bt.pos);
    }

    // Цепная реакция сосудов и хрупких пропов в радиусе взрыва (за стеной
    // заслоняются тем же `sub_march`, что тела; тик+1 разводит цепь по кадрам).
    // Собрать, потом взвести: строку модели взрыв прочтёт сам (PropOf), здесь
    // нужен только носитель. Буфер переиспользуется — без аллокации на взрыв.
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
        // LINEAR falloff, full damage at the centre and 1 at the rim. Linear
        // and not inverse-square because inverse-square is the law for a
        // point source radiating into free space, and a fragmentation blast
        // in a 2 m corridor is not that — it is fragments that spread and
        // slow. Linear is also the one shape a player can read off two
        // explosions: half as far, twice the damage.
        //
        // The floor of 1 keeps the rim honest: inside the radius you were
        // caught in the blast, and "caught in the blast for zero" would make
        // the radius a lie at its own edge.
        const float f = 1.0f - c.d / R;
        std::int16_t dmgHere =
            static_cast<std::int16_t>(static_cast<float>(dmg) * f + 0.5f);
        if (dmgHere < 1) dmgHere = 1;
        DamageResult r =
            apply_damage(reg, pool, c.e, dmgHere, channel, source, &grid,
                         particles, &stack.layer(layer).gravity());
        if (!r.hit) continue;
        landed = true;
        // Credited exactly as the bullet path credits a shot, so a grenade
        // kill counts on the same counter the HUD already prints and, through
        // `Dead::killer` -> the NpcDied event, on the same contract/quest
        // ledger ([problems.md] §40). A monster's grenade credits a monster
        // and therefore closes nobody's contract.
        if (reg.valid(source)) {
            if (auto* pr = reg.try_get<PlayerRanged>(source)) ++pr->hits;
            if (r.lethal)
                if (auto* pm = reg.try_get<PlayerMelee>(source)) ++pm->kills;
        }
    }

    // Geometry, through the ONE carve path ([destruct.h]): combat proposes,
    // the app disposes. A refusal here is COUNTED, never silent —
    // `droppedFull` is why a grenade that opened no hole can be told from a
    // grenade whose proposal never got in ([combat.h] CarveProposalQueue).
    if (carves) {
        const std::uint32_t seed =
            static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^ seedSalt;
        if (carves->push(at.x, at.y, at.z, R * kBlastCarveScale,
                         carve_power_from_dmg(dmg), seed)) {
            landed = true;
        }
    }
    // Heard, at severity 5 — the loudest thing in the game, and published at
    // the BLAST rather than at whoever threw it, because the place a monster
    // should walk toward is where the bang was.
    if (noise)
        noise_publish(*noise, layer, at, blast_noise(R),
                      static_cast<std::uint32_t>(entt::to_integral(source)));
    // Flash and debris, through the unified pool ([particles.h]). Two bursts
    // and not one: the spark is the detonation, the debris is the wall it
    // took with it, and they are separate rows of data/particles.csv with
    // separate lifetimes.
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
                              std::uint64_t tick, StatusSet* playerStatus,
                              Entity playerEntity,
                              CarveProposalQueue* carves,
                              std::vector<std::uint32_t>* stainDirty,
                              ParticleBurstQueue* particles,
                              NoiseField* noise,
                              std::vector<std::uint32_t>* dirtyCells) {
    if (!stack.valid(layer)) return 0;
    const MacroGrid& grid = stack.layer(layer).grid();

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
        // Set instead of onVictim when the shot struck a specific body that is not
        // the camera holder: a monster for a player shot, a resident for a monster
        // shot. One field rather than two, because phase 2 does the same thing with
        // either — apply_damage does not care what it is pointed at.
        Entity other = entt::null;
        // ProjType, carried through phase 2 because that is where the effect lands.
        // Read off the Projectile in phase 1 rather than looked up again later: the
        // entity is destroyed at the end of the resolution loop. Named `projType`
        // and not `proj` because `proj` above is the projectile ENTITY.
        std::uint8_t projType = 0;
        // DamageChannel, carried for exactly the reason projType above is: phase 2 is
        // where apply_damage runs, and the Projectile entity is destroyed at the end
        // of the resolution loop, so the channel has to be read off it in phase 1.
        std::uint8_t channel = static_cast<std::uint8_t>(DamageChannel::Kinetic);
        // Статус строки стрелка (`Projectile::hitStatus`), тем же переносом в фазу 2.
        std::uint8_t hitStatus = kNoHitStatus;
        // Wall impact: solid geometry stopped the shot. impactPos is the contact
        // point (projectile position at the stop). onWall is mutually exclusive
        // with onVictim/other — a body hit never also carves the wall behind it.
        // (Детонации здесь больше нет: граната — проп-заряд, фитиль решает
        // charge_step, 2026-08-22.)
        bool onWall = false;
        vec3 impactPos{0, 0, 0};
    };
    std::vector<Hit> resolved;

    // §59.3: свип «пуля × вся толпа» платил полный проход по MobRef и NpcRef
    // на каждый снаряд каждый тик (~500 тел × пули × 125 Гц). Бины тел —
    // общий примитив [sim/cell_bins.h]; политика этого потребителя —
    // пере-сборка ЛЕНИВО раз на вызов (тела за вызов не движутся, снаряды
    // читают один снимок), и только когда есть кому стрелять. Членство то
    // же, что у старых двух view: мобы слоя + толпа слоя без victim
    // (приоритет камеры разобран до свипа). thread_local — переиспользуем
    // ёмкость, ноль аллокаций на горячем пути (правило AGENTS.md).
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
        // Динамические сосуды/ломкие пропы (живая бочка, S3) — тоже мишени.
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

        // Per-projectile gravity. A monster's lob is compensated for full gravity;
        // a camera-aimed player shot cannot be, so it flies flatter instead. One
        // integrator, two trajectories. [combat.h Projectile::gravityPct]
        //
        // The pull follows the layer's gravity VECTOR, never -Z ([AGENTS.md]:
        // read it via world.gravity().at(pos)). kProjGravity stays the ballistic
        // tuning knob it always was — it is a MAGNITUDE (m/s^2), so it scales the
        // unit gravity direction rather than being bolted onto one axis. This is
        // the game's only projectile integrator: shots carry SelfIntegrating, so
        // physics_step never touches them and there is no second chance to be right.
        const vec3 projG = stack.layer(layer).gravity().at(tr.pos);
        const float projGLen = length(projG);
        if (projGLen > 1e-6f) {
            const float mag =
                kProjGravity * (static_cast<float>(p.gravityPct) * 0.01f) * dt;
            v.v = v.v + projG * (mag / projGLen);
        }
        // ТРЕНИЕ ВОЗДУХА — тот же закон, что physics_step применяет ко всем
        // телам ([sim/drag.h]); снаряды несут SelfIntegrating, так что этот
        // вызов — их единственный шанс его получить. На пуле (AABB 0.1,
        // Mass-фолбэк) q ~ 1e-4/м — на дистанции выстрела потеря ~1%, пином
        // выше это не двигает; но снаряд, разогнанный сверх терминала чужим
        // взрывом, закон осадит так же, как осадил бы тело.
        {
            const Mass* pm = reg.try_get<Mass>(e);
            const AABB* bb = reg.try_get<AABB>(e);
            air_drag_step(v.v,
                          drag_q(bb ? bb->half : AABB{}.half,
                                 pm ? pm->kg : Mass{}.kg),
                          dt);
        }
        // Точка ДО интеграции — из неё восстанавливается пересечённая грань,
        // если шаг закончился в твёрдом (рикошет ниже). Без обёртки: тест
        // плоскостей работает в непрерывных координатах, обернёт финал.
        // (Гранатной развилки интегратора больше нет: снаряд — только
        // быстрое, летящее и решаемое маршем; медленное катает rigid.)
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

        // ГЕОМЕТРИЯ ДО ТЕЛ: сперва субвоксельный марш `[prevPos, to]`, чтобы
        // дальность проверки тел не заходила за 1–2 субвокселя стены (`t <= tWall`)
        // и луч до центра тела не проходил сквозь перегородку.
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

        // The camera holder, tested like anything else — INCLUDING against his own
        // bullet, since 2026-08-13.
        if (!inSolidStart && victim != entt::null) {
            vec3 hitPos{};
            float dummyD2 = 0.0f;
            if (body_hit_test(victimPos, hitPos, dummyD2)) {
                Hit h{e, p.dmg, p.source, true, entt::null, p.proj, p.channel};
                h.hitStatus = p.hitStatus;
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
            // §59.3: 27 соседних бакетов вместо двух полных view — покрытие
            // радиуса заявлено static_assert(kProjHitRadius <= kCellSize)
            // ниже, у вызова пропов; узкая фаза (NEAREST по точной
            // wrap-дистанции) не менялась.
            if (!bodyBinsBuilt) build_body_bins();
            const vec3 midPos{
                wrapf(prevPos.x + seg.x * (0.5f * tWall), kWorldExtent),
                wrapf(prevPos.y + seg.y * (0.5f * tWall), kWorldExtent),
                wrapf(prevPos.z + seg.z * (0.5f * tWall), kWorldExtent)};
            bodyBins.for_each_near(layer, cell_coord(midPos.x),
                                   cell_coord(midPos.y), cell_coord(midPos.z),
                                   consider);
            if (best != entt::null) {
                // Динамический взрывчатый проп (бочка горючего): пуля ВЗВОДИТ
                // (atTick=0 — «уже пора»), charge_step рвёт этим же тиком;
                // атрибуция — стрелявшему. Не-взрывной сосуд лопнет в фазе 2.
                // Уже взведённый (граната в полёте, звено цепи на tick+1,
                // вторая дробина того же залпа) — пуля лишь торопит фитиль:
                // урон — причина, исход один — взрыв через charge_step. Без
                // этой ветки попадание уходило в фазу 2 и destroy_prop гасил
                // заряд без взрыва (сведение d46af32e).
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
                h.hitStatus = p.hitStatus;
                h.impactPos = bestImpactPos;
                resolved.push_back(h);
                continue;
            }
        }

        // ГЕОМЕТРИЯ — субвоксельный вопрос ([CANON.md] S2: этаж состоит из
        // субвокселей): попадание есть первый ТВЁРДЫЙ СУБВОКСЕЛЬ на отрезке
        // шага (sub_march — единственный субвоксельный марш, [world/los.h]).
        if (hitWall) {
            // Материал — честный, у ПОПАВШЕГО субвокселя (sub_material_at
            // читает страницу смешанной клетки), не у клетки целиком.
            const CellType mat =
                sub_material_at(stack.layer(layer), sub.cx, sub.cy, sub.cz,
                                sub.sx, sub.sy, sub.sz);
            const float spd = length(v.v);
            const bool bullet =
                static_cast<ProjType>(p.proj) == ProjType::Bullet && p.dmg >= 4;
            // РИКОШЕТ по касательной от твёрдой поверхности (формула форка
            // 16004b86, нормаль — НАША). У форка нормаль бралась из argmax
            // скорости — у такой «нормали» cos падения ≥ 1/√3 ≈ 0.577, что
            // выше обоих порогов (0.55/0.40): его рикошет был мёртвым кодом.
            // Честная нормаль — грань, через которую луч ВОШЁЛ в терминальный
            // субвоксель; марш отдаёт её сам (axis/sign), плоскостная
            // арифметика с конца схлопнулась в DDA. axis < 0 — старт уже в
            // материи, грани входа нет: отражать не от чего, пуля гаснет.
            if (bullet && spd > 1.0f && sub.axis >= 0) {
                const vec3 dir = v.v * (1.0f / spd);
                vec3 n{0.0f, 0.0f, 0.0f};
                axis(n, sub.axis) = sub.sign;
                const float cosInc = -dot(dir, n); // ~0 — касание вскользь
                // Сталь звонче бетона: шире окно угла, выше упругость,
                // меньше съеденного урона. Мягкое (hardness < 180 и не из
                // списков) не отражает вовсе — пуля вязнет, как раньше.
                // `kMatElectricGrate` стоял здесь вторым и снят вместе со всей
                // системой хазарда (2026-09-23). Поведение решёток НЕ
                // изменилось ни на градус: решётчатый пол padic теперь пишется
                // строкой `tread`, а она в этом списке первая.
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
                    // Скол мельче прямого попадания, искры — от материала,
                    // который высекли, не от выдуманного. Карв у грани входа:
                    // материя терминального субвокселя — в четверти метра за ней.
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
            // Скол-карв центруется В ЦЕНТРЕ попавшего субвокселя ([CANON.md]
            // S2): kBulletCarveRadius = 0.35 от него гарантированно накрывает
            // материю, тогда как центр у грани клетки накрывал воздух.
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
        // What a WEB shot delivers, and the ONLY reader of `MobDef::projType` in the
        // tree. A web carries dmg 0 (its one authored row is the only zero-damage row
        // in data/mobs.csv), so `apply_damage` would refuse it and the shot would
        // land as nothing at all — the slow IS the hit, and it is counted as one so
        // the HUD's hit tally does not report a web-spitter as permanently missing.
        //
        // Applied before apply_damage rather than after, because apply_damage may tag
        // `Dead`, and slowing a corpse is a wasted 8 bytes on an entity that is about
        // to be destroyed. A web cannot itself be lethal, so ordering costs nothing.
        //
        // `landed` and not `++hits` in two places: a shot must count once whatever it
        // delivered, or a future WEB row with nonzero damage would report two hits for
        // one projectile and quietly inflate the tally the HUD prints.
        bool landed = false;
        bool propBroken = false;  // попала в сосуд/хрупкий проп — не тело, крови нет
        const bool web = static_cast<ProjType>(h.projType) == ProjType::Web;
        const Entity body = h.onVictim ? victim : h.other;
        if (web && body != entt::null && reg.valid(body))
            landed = apply_slow(reg, body, kWebSlowScale, kWebSlowMs);
        // СТАТУС УДАРА — строка стрелка (колонка `hit_status`), не имя в коде:
        // паутина паучихи — её строка `web` (корень + ход 540/220) поверх
        // скоростного потолка `Slowed`. Статусы живут пока только у носителя
        // камеры (РАСХОЖДЕНИЕ S29.4).
        if (h.hitStatus != kNoHitStatus && playerStatus && body == playerEntity &&
            body != entt::null) {
            status_apply(*playerStatus, static_cast<StatusId>(h.hitStatus),
                         /*useAlt=*/false);
            landed = true;
        }

        // `h.channel` and not `DamageChannel::Kinetic`: this is the line that makes
        // armour's resist[5] mean anything on a shot. Both branches take it, because
        // a channel is a property of the SHOT and not of what it happened to strike.
        const DamageChannel ch = static_cast<DamageChannel>(h.channel);

        // DETONATION — the reason `Projectile::team` was deleted, arriving 24 hours
        // after the deletion.
        //
        // ONE sweep over every body and every monster on the layer, and **not one
        // exclusion in it**. Not by team, not by faction, not by owner — and there is
        // now none anywhere else either: the contact path above lost the last one,
        // `p.source != victim`, on 2026-08-13 once `muzzle_point` made the clearance
        // it was insuring a guarantee instead of a 4 mm coincidence. A blast never had
        // even that excuse. It goes off in a PLACE, and everyone in that place pays,
        // starting with whoever was holding it. ARCHITECTURE.md §Манифест п.5:
        // "осколки бьют и владельца".
        //
        // `h.source` is read exactly twice below, both times to CREDIT a kill, never
        // to skip a target. That is the whole of the attribution/exclusion
        // distinction the 2026-08-12 ruling turns on.
        if (h.onVictim && victim != entt::null) {
            DamageResult r = apply_damage(reg, pool, victim, h.dmg, ch, h.source,
                                          &grid, particles,
                                          &stack.layer(layer).gravity());
            if (r.hit) {
                landed = true;
                // ДЕЯНИЕ «удар» (S19): пуля в ЧЕЛОВЕКА на глазах у свидетелей
                // — то же деяние, что и кулак (летальную двоит kill — гейт).
                if (!r.lethal && reg.valid(h.source))
                    if (const auto* vref = reg.try_get<NpcRef>(victim);
                        vref != nullptr && pool.valid(vref->id))
                        deed_publish(bus, kVerbStrike, h.source, vref->id,
                                     h.impactPos, tick);
            }
        } else if (h.other != entt::null && reg.valid(h.other)) {
            if (const PropOf* po = reg.try_get<PropOf>(h.other);
                po && prop_valid(po->id) && !reg.any_of<MobRef, NpcRef>(h.other)) {
                // Черепки — против гравитации слоя, не по своей оси ([AGENTS.md]:
                // never assume −Z); сосуд не тело — крови нет (propBroken).
                destroy_prop(reg, &stack.layer(layer), h.other,
                             stack.layer(layer).gravity().at(h.impactPos) * -1.0f,
                             bus, particles, dirtyCells,
                             static_cast<std::uint32_t>(tick) ^
                                 static_cast<std::uint32_t>(
                                     entt::to_integral(h.proj)));
                landed = true;
                propBroken = true;
            } else {
                DamageResult r = apply_damage(reg, pool, h.other, h.dmg, ch, h.source,
                                              &grid, particles,
                                              &stack.layer(layer).gravity());
            if (r.hit) {
                landed = true;
                // Credit the shooter, the same way the melee path credits a swing.
                // Only a player carries PlayerRanged, so this quietly does nothing for
                // the monster-shot-hit-a-resident case and needs no team test.
                if (reg.valid(h.source)) {
                    if (auto* pr = reg.try_get<PlayerRanged>(h.source)) ++pr->hits;
                    // And a KILL is a kill however it was made. `PlayerMelee::kills` is
                    // the game's only kill counter and the HUD prints it as "kills", so
                    // leaving shot monsters out of it meant a player with a rifle watched
                    // the number stay at zero while the corridor emptied. The field's
                    // NAME is now wrong; the behaviour was worse.
                    if (r.lethal)
                        if (auto* pm = reg.try_get<PlayerMelee>(h.source)) ++pm->kills;
                    // ДЕЯНИЕ «удар» (S19) — как в victim-ветке выше.
                    if (!r.lethal)
                        if (const auto* vref = reg.try_get<NpcRef>(h.other);
                            vref != nullptr && pool.valid(vref->id))
                            deed_publish(bus, kVerbStrike, h.source, vref->id,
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
            // Sparks — the projectile-on-wall writer of the unified pool
            // ([particles.h]). The chip carve above is the scar; this is the
            // flash. The sim's voxel bounce scatters them off the surface, so
            // no impact normal is needed here.
            if (particles) {
                const int n = 4 + h.dmg / 4;
                // The 0.6 bias rides the layer's UP, not +Z — the same frame
                // correction apply_damage's blood spray already makes, and the
                // last hardcoded vertical in this file. Magnitude untouched.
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
        // Blood: a shot that landed on a BODY splatters the world through the
        // universal stain layer ([world/stain.h]) — same op for every channel,
        // colour from the substance table, dirty cells owed to the mirror by
        // the caller. Wall hits bleed nothing; the carve chip is their mark.
        if (landed && stainDirty && !h.onWall && !web && !propBroken &&
            h.dmg > 0) {
            const CellStep down =
                regime_down(resolve_regime(stack.layer(layer).gravity()));
            const vec3 stainBias{static_cast<float>(down.x) * 0.35f,
                                 static_cast<float>(down.y) * 0.35f,
                                 static_cast<float>(down.z) * 0.35f};
            stain_splat(stack.layer(layer), h.impactPos, stainBias, 1.6f,
                        /*rays=*/10, kStainBlood,
                        static_cast<std::uint32_t>(tick) ^
                            entt::to_integral(h.proj),
                        *stainDirty);
        }
        if (reg.valid(h.proj)) reg.destroy(h.proj);
    }

    // ВЫСТРЕЛ В ПРОП — вторая фаза, ПОСЛЕ разбора resolved, по двум причинам
    // сразу. Во-первых, check_projectile_prop_hits делает reg.destroy(проп)
    // внутри — в живой итерации view фазы 1 это запрещено (тот же закон, что
    // выгнал apply_damage во вторую фазу). Во-вторых, снаряды, погибшие об
    // стену или тело, к этому месту уже уничтожены — пуля, остановленная
    // стеной, не разбивает заодно лампу за ней. Снимок (entity, pos, vel)
    // перед вызовами: destroy пропа перетряхивает пулы Transform/Velocity,
    // по которым идёт view.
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
            // kProjHitRadius — тот же радиус, каким снаряд трогает тела:
            // проп не особеннее туловища. Внутри — detach по fall_mode строки:
            // GpuHandoff-лампа рвётся в burst и гаснет (reg.destroy уносит
            // PropLight вместе с сущностью), терминал падает целым.
            // Контракт брод-фейза бинов ([sim/cell_bins.h]): соседство ±1
            // клетки покрывает радиус, лишь пока он не перерос клетку.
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

std::uint32_t ranged_step(Registry& reg, NpcPool& pool, LayerId layer,
                          float dt, std::uint64_t tick, NoiseField* noise,
                          const StatusSet* humanStatus,
                          const GravityField* gravity) {
    // Фрейм — для глаза тела без камеры: «вверх» берётся у гравитации, не у Z.
    const GravityFrame gf = steer_frame_of(gravity);
    // ДВЕ ФАЗЫ, И ЭТО СНЯТИЕ УБ, А НЕ СТИЛЬ (ревизор шутера 2026-11-30): прежде
    // пуля рождалась ВНУТРИ обхода, а рождение первого `Projectile` растит
    // контейнер пулов реестра и дангл'ит живой вид. Фаза 1 решает и копит
    // пули, фаза 2 рождает их. Пулы состояния, которые фаза 1 эмплейсит на
    // обходимых телах, прогреты до открытия вида тем же доводом.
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
        // Труп не стреляет — у него нет решателя (S13.7a).
        const Decider dec = decider_of(reg, shooter);
        if (dec == Decider::None) continue;
        const NpcRef& nr = view.get<const NpcRef>(shooter);
        if (!pool.valid(nr.id)) continue;
        Inventory& inv = pool.inventory(nr.id);

        // ДВЕ РУКИ (two-hands.md, закон владельца: руки агностичны — «один
        // слот не должен знать о втором»): каждая рука со СВОИМ стволом,
        // магазином, затвором и кулдауном; прицел общий (одна голова). Два
        // одинаковых ствола честно тянут патроны из одного рюкзака порознь.
        //
        // Ствол руки — валидированное чтение её ячейки `Equipped`. Решателя
        // НЕТ (стенды, холодные пути) — старый скан сумки, семантика [equip.h]
        // дословно, вторая рука без решателя пуста; и такое тело судится
        // ТОЛЬКО в тик нажатого спуска: иначе проход трогал бы сумку каждого
        // тела толпы каждый тик.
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

        // ЗДЕСЬ СТОЯЛ ДЕКРЕМЕНТ ОБЕИХ РУК («exactly once, at the top, before
        // any early-out» — против шрама донора, у которого кулдауны вычитались
        // в ~60 местах). Прохода нет: занятость руки — вопрос к её окну (S22),
        // и уменьшить то, чего нет, невозможно по построению.
        Acting& act = reg.get_or_emplace<Acting>(shooter);

        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            GunHand& gh = pr.hand[hIdx];
            const ActSlot hs = hIdx == 1 ? ActSlot::HandR : ActSlot::HandL;
            const ItemId gun = guns[hIdx];
            // Swapping guns unloads remaining chamber/magazine rounds back into
            // the bag instead of deleting them, and clears state for the new
            // weapon.
            if (gh.weapon != gun) {
                if (gh.weapon != kInvalidItem && gh.magCount > 0) {
                    if (const RangedDef* prev = ranged_for_item(gh.weapon);
                        prev && item_valid(prev->ammo)) {
                        (void)inventory_give(inv, prev->ammo, gh.magCount, 255);
                    }
                }
                gh.weapon = gun;
                gh.magCount = 0;
                // Перезарядка СНЯТОГО ствола незаконна — и это единственная
                // причина обрыва, которую строка `reload` признаёт
                // (`kBreakHand`). Обрыв один, и он спрашивает строку.
                break_action(act, hs, kBreakHand, tick);
            }
            const RangedDef* def = ranged_for_item(gun);
            if (!def || gun == kInvalidItem) continue;
            // Рука занята (перезаряжает, стреляла, бросала) — дальше нечего.
            if (acting_busy(act, hs, tick)) continue;

            if (gh.magCount == 0) {
                // ЧЕСТНЫЕ ПАТРОНЫ — у любого тела (владелец 2026-11-30): магазин
                // набивается только тем, что лежит в сумке. Counting first and
                // only starting the timer if something is actually there, so an
                // empty pack does not lock a permanent reload.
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
                // Магазин набит В НАЧАЛЕ окна, эффекта в конце нет — поэтому
                // контактный кадр ноль. Патроны ушли из сумки сразу, окно
                // держит руку занятой.
                acting_begin_ms(act, hs, kActReload, def->reloadMs, 0, tick);
                continue;
            }

            if (!hand_triggered(reg, shooter, tick, hIdx)) continue;

            // ПРИЦЕЛ — ГЛАЗ ТЕЛА И ЕГО ВЗГЛЯД. Взгляд пишет только `look_step`
            // (у носителя камеры это камера, `camera_forward`), и он стоит в
            // том же тике раньше этой двери. Глаз носителя камеры — крепление
            // камеры (`eyeOffset`, при вселении тот же `body_eye_height`); у
            // тела без камеры — рост по оси «вверх» своего фрейма. Тело без
            // взгляда не целится.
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

            // Spread is a CONE (see the 3D-vs-2.5D note in the git history of
            // this block); AGI and statuses scale it.
            float spread = static_cast<float>(def->spreadE4) * 1e-4f;
            if (const RpgStats* rs = reg.try_get<RpgStats>(shooter))
                spread *= static_cast<float>(agi_ranged_spread_mult_e3(*rs)) / 1000.0f;
            if (humanStatus != nullptr && dec == Decider::Human) {
                const std::uint16_t am = status_aim_mult_e3(*humanStatus);
                if (am != 1000u) spread *= static_cast<float>(am) / 1000.0f;
            }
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
            // Темп СВОЕЙ руки — окно `shoot`. Пуля ушла в начале окна, то есть
            // контактного кадра у выстрела нет (ноль): «эффект» выстрела — сам
            // снаряд, и он уже в воздухе.
            acting_begin_ms(act, hs, kActShoot, rcd, 0, tick);
            ++pr.shots;
            ++fired;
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

    // S22: стареть больше нечему — занятость руки это ВОПРОС к её окну, и
    // спрашивают его оба прохода одинаково (прежняя оговорка «таймеры стареют в
    // player_ranged_step, здесь только чтение» была признанием того, что
    // величина одна, а писателей два).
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
        // Рука несёт и делает то, чем экипирована (закон владельца):
        // спуск руки бросает предмет ЕЁ ячейки; wantBag бросает предмет
        // левой руки, либо правой, если в левой нет метательного, и лишь
        // при отсутствии метательного в обеих руках — скан сумки через ЛКМ.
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
        acting_begin_ms(act, hs, kActHurl, def->cooldownMs, 0, tick);
        ++pr.shots;
        ++thrown;
    }
    return thrown;
}

bool player_melee_step(Registry& reg, NpcPool& pool, EventBus& bus, LayerId layer,
                       float dt, bool wantsAttack, std::uint64_t tick,
                       const MacroGrid* grid, CarveProposalQueue* carves,
                       const StatusSet* status, ParticleBurstQueue* particles,
                       const GravityField* gravity) {
    Entity self = entt::null;
    for (auto e : reg.view<const CameraTag, const Transform>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        self = e;
        break;
    }
    if (self == entt::null) return false;

    // Attached lazily so possessing a new body after death does not have to
    // remember to add it — but the kill count is carried over by the caller.
    if (!reg.all_of<PlayerMelee>(self)) reg.emplace<PlayerMelee>(self);
    PlayerMelee& pm = reg.get<PlayerMelee>(self);

    // ЗДЕСЬ СТОЯЛ ТРЕТИЙ ДЕКРЕМЕНТНЫЙ ПРОХОД. Его нет: замах есть ЗАНЯТОСТЬ
    // ТЕЛА, то есть окно `swing` на слоте `Body` (S22). Тело — а не рука —
    // потому что ровно так эти две величины и жили: махнуть можно было, пока
    // ствол остывает, и наоборот.
    Acting& act = reg.get_or_emplace<Acting>(self);
    if (!wantsAttack) return false;
    // УДАР РВЁТ ДЕЯНИЕ (решение владельца 2026-11-14: «действие руками» рвёт
    // деяние у любого тела). Замах живёт на слоте ТЕЛА, как и деяние нужды,
    // поэтому дверь начала его бы просто отвергла — человек жал бы атаку
    // впустую, пока ест. Сперва обрыв законной причиной, потом замах.
    if (act_is_flow(act_slot(act, ActSlot::Body)))
        (void)break_action(act, ActSlot::Body, kBreakLeave, tick);
    if (acting_busy(act, ActSlot::Body, tick)) return false;

    // Whatever is in hand. A found rebar hits eight times as hard as a fist and
    // reaches four times as far — which is the entire point of picking loot up.
    // RPGCMBT: STR/level scale damage via melee_damage(); AGI shortens cooldown;
    // STR also speeds heavy weapons (cd >= kHeavyWeaponCooldownMs). Without a
    // RpgStats component the raw table values are used (identity mults).
    const MeleeDef* wp = &unarmed_melee();
    ItemId heldWeapon = 0;  // 0 = bare hands sentinel [item_table.h]
    NpcId selfId = kInvalidNpc;
    const Equipped* selfEq = reg.try_get<Equipped>(self);
    std::uint8_t weaponCond = 255;  // fists: mint by definition
    if (const NpcRef* n = reg.try_get<NpcRef>(self))
        if (pool.valid(n->id)) {
            selfId = n->id;
            heldWeapon = equipped_melee(pool.inventory(n->id), selfEq);
            if (const MeleeDef* m = melee_for_item(heldWeapon)) wp = m;
            if (selfEq && heldWeapon != kInvalidItem) {
                const int wi = equipped_index(pool.inventory(selfId), *selfEq,
                                              EquipSlot::Weapon);
                if (wi >= 0) weaponCond = pool.inventory(selfId).slots[wi].condition;
            }
        }
    std::int16_t swingDmg = static_cast<std::int16_t>(wp->dmg);
    std::uint16_t swingCd = wp->cooldownMs;
    if (const RpgStats* rs = reg.try_get<RpgStats>(self)) {
        swingDmg = melee_damage(*rs, heldWeapon, static_cast<std::int16_t>(wp->dmg));
        // Combine AGI attack-speed and STR heavy-weapon speed as e3 mults.
        const std::uint32_t agiE3 = agi_attack_speed_mult_e3(*rs);
        const std::uint32_t strE3 = str_heavy_weapon_speed_mult_e3(*rs, wp->cooldownMs);
        const std::uint32_t cd =
            (static_cast<std::uint32_t>(wp->cooldownMs) * agiE3 * strE3) / 1000000u;
        swingCd = static_cast<std::uint16_t>(cd > 65535u ? 65535u : (cd < 1u ? 1u : cd));
        static int rpgcmbtLog = 0;
        if ((rpgcmbtLog++ % 30) == 0) {
            std::fprintf(stderr,
                         "[rpgcmbt] melee dmg=%d cd=%u str=%u agi=%u "
                         "lvl=%u weapon=%u\n",
                         static_cast<int>(swingDmg), swingCd,
                         static_cast<unsigned>(rs->attr[0]),
                         static_cast<unsigned>(rs->attr[1]),
                         static_cast<unsigned>(rs->level),
                         static_cast<unsigned>(heldWeapon));
        }
    }
    // WEAR: a ruined blade hits at 60% ([equip.h] wear_damage_scale). After
    // RPGCMBT (skill scales the weapon you actually hold), before STATMELEE.
    // Identity at 255, so fists and mint weapons pay nothing.
    swingDmg = wear_damage_scale(swingDmg, weaponCond);
    // STATMELEE: authored status melee mult (Zhelemish 700/1000). Applied after
    // RPGCMBT so both bite; identity 1000 when status is null or clean.
    if (status) {
        const std::uint32_t m = status_melee_mult_e3(*status);
        if (m != 1000u) {
            int scaled = static_cast<int>(
                (static_cast<std::int32_t>(swingDmg) * static_cast<std::int32_t>(m))
                / 1000);
            if (scaled < 1 && swingDmg > 0) scaled = 1;
            if (scaled > 32767) scaled = 32767;
            swingDmg = static_cast<std::int16_t>(scaled);
        }
    }
    const float reach =
        static_cast<float>(wp->reachMm) * 0.001f + kMeleeReachSlack;

    const Transform& me = reg.get<const Transform>(self);
    const CameraTag& cam = reg.get<const CameraTag>(self);
    const vec3 fwd = camera_forward(cam.yaw, cam.pitch);

    // Nearest monster inside reach that is also roughly in front. Nearest rather
    // than first-found, so a swing in a crowd hits what you are actually up
    // against instead of whichever entity the view happened to yield first.
    Entity best = entt::null;
    float bestD2 = reach * reach;
    for (auto e : reg.view<const MobRef, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const float dx = wrap_delta_f(me.pos.x, tr.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(me.pos.y, tr.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(me.pos.z, tr.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > bestD2) continue;
        const float len = std::sqrt(d2);
        if (len > 1e-3f) {
            const float dot = (dx * fwd.x + dy * fwd.y + dz * fwd.z) / len;
            if (dot < kMeleeFacingDot) continue;  // behind or off to the side
        }
        bestD2 = d2;
        best = e;
    }
    if (best == entt::null) {
        // Wall chip: no monster in the cone — probe solid cells along the look
        // ray and propose a carve. Without grid+carves this is bit-for-bit the
        // pre-CARVE miss (return false, no cooldown burn on empty air).
        if (grid && carves) {
            const vec3 eye{me.pos.x + cam.eyeOffset.x,
                           me.pos.y + cam.eyeOffset.y,
                           me.pos.z + cam.eyeOffset.z};
            // СУБВОКСЕЛЬНЫЙ детект удара (аудит 2026-08-26, семья S2, баг
            // владельца «полы у стены не карвятся»): прежние 8 клеточных
            // сэмплов у стены срабатывали в ВОЗДУХЕ рядом с частичной
            // клеткой стены (клетка 2 м «не воздух» задолго до материи), и
            // сфера не доставала до пола. sub_march — тот же первый ТВЁРДЫЙ
            // АТОМ, каким бьёт пуля; центр карва — центр атома попадания,
            // чтобы сфера накрывала материю, а не полусферу воздуха.
            bool hitWall = false;
            vec3 hitAt{};
            {
                const vec3 to{eye.x + fwd.x * reach, eye.y + fwd.y * reach,
                              eye.z + fwd.z * reach};
                SubRayHit hit;
                if (sub_march(*grid, eye, to, hit)) {
                    hitWall = true;
                    hitAt = vec3{
                        (static_cast<float>(hit.cx * kSubDim + hit.sx) + 0.5f) *
                            kVoxelSize,
                        (static_cast<float>(hit.cy * kSubDim + hit.sy) + 0.5f) *
                            kVoxelSize,
                        (static_cast<float>(hit.cz * kSubDim + hit.sz) + 0.5f) *
                            kVoxelSize};
                }
            }
            if (hitWall) {
                carves->push(hitAt.x, hitAt.y, hitAt.z, kMeleeCarveRadius,
                             carve_power_from_dmg(swingDmg),
                             static_cast<std::uint32_t>(tick));
                acting_begin_ms(act, ActSlot::Body, kActSwing, swingCd, 0,
                                tick);
                // A swing into a wall is a USE — the same one wear counts on
                // flesh. Sleeps until the weapon's CSV row carries durability.
                if (selfEq && selfId != kInvalidNpc)
                    wear_equipped(pool.inventory(selfId), *selfEq,
                                  EquipSlot::Weapon,
                                  hash3(static_cast<std::uint32_t>(tick),
                                        selfId, 0x57EA9u));
                (void)bus;
                return true;
            }
        }
        return false;
    }

    // Same damage path, same Dead tag, same finalizer as a mob's swing. There is
    // deliberately no second way for something to die.
    // MELEEGRID: forward grid so WallBrace soaks player melee (mobs/projectiles already do).
    DamageResult r = apply_damage(reg, pool, best, swingDmg,
                                  DamageChannel::Kinetic, self, grid, particles,
                                  gravity);
    acting_begin_ms(act, ActSlot::Body, kActSwing, swingCd, 0, tick);
    if (r.lethal) ++pm.kills;
    // WEAR: one landed swing = one use of the decided weapon ([equip.h]).
    // Fists (no decision) and durability-0 rows are no-ops inside.
    if (r.hit && selfEq && selfId != kInvalidNpc)
        wear_equipped(pool.inventory(selfId), *selfEq, EquipSlot::Weapon,
                      hash3(static_cast<std::uint32_t>(tick), selfId, 0x57EA9u));
    // ДЕЯНИЕ «удар» по человеку отсюда НЕ публикуется — и это не пропуск:
    // отбор цели выше идёт ТОЛЬКО по MobRef (кулак не достаёт жителя по
    // построению), а свидетельство мобов — не дипломатия. Живой продюсер
    // strike — projectile_step (пуля бьёт оба вида тел). Когда melee
    // научится бить людей — публикация встаёт сюда тем же швом.
    (void)bus;
    return r.hit;
}



// See combat.h. Live-to-live hop — old body stays in the world. Лист не
// переносится: тело остаётся со СВОЕЙ анкетой (шаг 4 анкеты).
void transfer_player_progression(Registry& reg, Entity from, Entity to) {
    if (from == to) return;
    if (!reg.valid(from) || !reg.valid(to)) return;

    std::uint32_t kills = 0;
    if (PlayerMelee* pm = reg.try_get<PlayerMelee>(from)) {
        kills = pm->kills;
        pm->kills = 0;
    }
    // Always stamp melee when there was a tally OR the source carried the
    // component (so a zero-kill fighter still gets a clean PlayerMelee on the
    // new body rather than waiting for the first swing to lazy-attach).
    if (kills != 0 || reg.all_of<PlayerMelee>(from)) {
        reg.emplace_or_replace<PlayerMelee>(to, PlayerMelee{kills});
    }

    if (PlayerRanged* pr = reg.try_get<PlayerRanged>(from)) {
        const std::uint32_t shots = pr->shots;
        const std::uint32_t hits = pr->hits;
        pr->shots = 0;
        pr->hits = 0;
        // Mag/weapon/cooldowns remain on `from`. Move only the cumulative
        // counters; do not invent PlayerRanged on a body that never fired and
        // has nothing to carry (lazy attach stays lazy).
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

// Урон клеток, которых касается габарит тела (CANON S16.4: тело читает
// АГРЕГАТ клетки, не субвоксели среды; владелец 2026-12-01). Габарит не шире
// клетки (полугабарит ≤ 1 м при клетке 2 м), поэтому клеток по оси одна-две,
// всего 1..8 чтений поля — O(1) на тело, без прохода по атомам. Берётся
// сильнейшая доза: ноги в кислотной клетке, голова в чистой — жжёт.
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
        // Труп снимает Dead, но держит NpcRef: урон шёл бы в слот пула, который
        // переиспользование уже отдало живому наследнику (сведение 5aa7790a).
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

    // Импульс — не чаще раза в четверть секунды: удар целыми HP. Броня
    // учитывается ДО округления, в дробном долге (владелец 2026-12-01): при
    // целочисленном mitigate на импульсе в 2 HP резист 75% срезал половину, а
    // резист ниже 50% — ничего. Минимум уязвимости моба (контр-игра) — раз на
    // контакт, не на каждый импульс: иначе огонь бил борщевик вчетверо.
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
