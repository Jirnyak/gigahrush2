#include "game/combat.h"
#include <cstdio>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/container.h"
#include "game/room_supply.h"
#include "game/embody.h"
#include "game/inventory.h"
#include "game/item_charge.h"
#include "game/look.h"
#include "game/perceive.h"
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
#include "game/place.h"
#include "game/patrol.h"
#include "game/wander.h"
#include "game/mob_table.h"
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
#include "world/subfield.h"
#include "world/world.h"
#include "world/types.h"


namespace giga::game {

namespace {

constexpr std::uint16_t kRicochetMinHardness = 128;
constexpr float kRicochetStoneDensity = 2400.0f;
constexpr float kRicochetSteelDensity = 7800.0f;

float ricochet_steel(CellType mat) {
    return clamp01((kMatDensity[mat] - kRicochetStoneDensity) /
                   (kRicochetSteelDensity - kRicochetStoneDensity));
}

inline bool vec3_finite(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

vec3 gravity_up_at(const GravityField* gravity, const vec3& at) {
    vec3 up{0.0f, 0.0f, 1.0f};
    if (gravity != nullptr) {
        const vec3 gg = gravity->at(at);
        const float ggLen = length(gg);
        if (std::isfinite(ggLen) && ggLen > 1e-6f) up = gg * (-1.0f / ggLen);
    }
    return up;
}

vec3 muzzle_point(const vec3& from, const vec3& unitDir, const vec3& sourcePos) {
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

inline GravityRegime resolve_regime(const GravityField& gf) {
    return gf.regime == GravityRegime::Custom ? regime_from_vector(gf.global)
                                              : gf.regime;
}

SoundRow surface_strike_sound(CellType mat) {
    const SoundRow step =
        mat < kMaterialStepCount ? kMaterialStep[mat] : SoundRow::Count;
    if (step == SoundRow::StepTread ||
        (mat < kMatCount && kMatDensity[mat] >= 2800.0f))
        return SoundRow::MeleeMetal;
    if (step == SoundRow::StepGlass) return SoundRow::GlassShatter;
    if (step == SoundRow::StepWood || step == SoundRow::StepParquet)
        return SoundRow::WoodBreak;
    if (step == SoundRow::StepFlesh) return SoundRow::Strike;
    return SoundRow::MeleeConcrete;
}

void emit_wall_impact_particles(ParticleBurstQueue& particles, const vec3& pos,
                                const vec3& normal, const vec3& inVel,
                                CellType mat, std::int16_t dmg,
                                const vec3& fallbackUp, std::uint32_t seed) {
    const vec3 n = dot(normal, normal) > 0.25f ? normal : fallbackUp;
    const float spd = length(inVel);
    const vec3 inDir = spd > 1e-3f ? inVel * (1.0f / spd) : n * -1.0f;
    const vec3 reflectDir = n * 0.72f - inDir * 0.45f;
    const int scale = dmg > 0 ? (dmg / 12) : 0;
    if (mat >= kMatCount) {
        particles.push(pos, reflectDir, particle_row("spark"),
                       static_cast<std::uint8_t>(std::min(12, 5 + scale)), 0u, seed);
        return;
    }
    const std::uint8_t phase = kMatPhase[mat];
    const float density = kMatDensity[mat];
    const std::uint16_t hard = kMatHardness[mat];
    if (phase == static_cast<std::uint8_t>(MatPhase::Liquid)) {
        particles.push(pos, n * 0.55f + fallbackUp * 0.65f, particle_row("dust"),
                       static_cast<std::uint8_t>(std::min(14, 6 + scale)), mat, seed);
        particles.push(pos, n * 0.45f + fallbackUp * 0.55f, particle_row("debris"),
                       static_cast<std::uint8_t>(std::min(10, 4 + scale)), mat, seed ^ 0x41C64E6Du);
        return;
    }
    const bool isMetal = density >= 2800.0f && hard >= 100u;
    const bool isBrittle = kMatLightPass[mat] != 0u ||
                           (kMatSoundMps[mat] >= 4200.0f &&
                            kMatLossFactor[mat] <= 0.02f && density < 3000.0f);
    if (isMetal) {
        particles.push(pos, reflectDir, particle_row("spark"),
                       static_cast<std::uint8_t>(std::min(18, 8 + scale * 2)), mat, seed);
        if (dmg >= 18 || spd >= 25.0f)
            particles.push(pos, n * 0.85f + fallbackUp * 0.20f, particle_row("spark"),
                           static_cast<std::uint8_t>(std::min(8, 3 + scale)), mat,
                           seed ^ 0xB5297A4Du);
        particles.push(pos, n * 0.45f, particle_row("dust"),
                       static_cast<std::uint8_t>(std::min(6, 2 + scale)), mat, seed ^ 0x9E3779B9u);
        return;
    }
    if (isBrittle) {
        particles.push(pos, n * 0.90f - inDir * 0.25f + fallbackUp * 0.15f, particle_row("shard"),
                       static_cast<std::uint8_t>(std::min(14, 6 + scale * 2)), mat, seed);
        particles.push(pos, n * 0.60f + fallbackUp * 0.15f, particle_row("dust"),
                       static_cast<std::uint8_t>(std::min(10, 5 + scale)), mat, seed ^ 0x5BF03635u);
        particles.push(pos, n * 0.75f - inDir * 0.15f, particle_row("debris"),
                       static_cast<std::uint8_t>(std::min(6, 3 + scale)), mat, seed ^ 0x1B56C4E9u);
        return;
    }
    if (density >= 800.0f) {
        particles.push(pos, n * 0.65f + fallbackUp * 0.28f, particle_row("dust"),
                       static_cast<std::uint8_t>(std::min(18, 8 + scale * 2)), mat, seed);
        particles.push(pos, n * 0.75f + fallbackUp * 0.22f, particle_row("debris"),
                       static_cast<std::uint8_t>(std::min(11, 4 + scale)), mat, seed ^ 0x85EBCA6Bu);
        if (hard >= 180u && dmg >= 14)
            particles.push(pos, reflectDir, particle_row("spark"),
                           static_cast<std::uint8_t>(std::min(7, 3 + scale)), mat,
                           seed ^ 0xC2B2AE35u);
        return;
    }
    const bool isWood = kMatSoundMps[mat] >= 3000.0f;
    if (isWood) {
        particles.push(pos, n * 0.80f - inDir * 0.15f + fallbackUp * 0.18f, particle_row("shard"),
                       static_cast<std::uint8_t>(std::min(9, 4 + scale)), mat, seed ^ 0x68E31DA4u);
        particles.push(pos, n * 0.65f + fallbackUp * 0.20f, particle_row("debris"),
                       static_cast<std::uint8_t>(std::min(9, 4 + scale)), mat, seed);
        particles.push(pos, n * 0.45f + fallbackUp * 0.20f, particle_row("dust"),
                       static_cast<std::uint8_t>(std::min(8, 4 + scale)), mat, seed ^ 0x27D4EB2Fu);
        return;
    }
    particles.push(pos, n * 0.50f + fallbackUp * 0.18f, particle_row("dust"),
                   static_cast<std::uint8_t>(std::min(9, 4 + scale)), mat, seed ^ 0x27D4EB2Fu);
    particles.push(pos, n * 0.60f + fallbackUp * 0.15f, particle_row("debris"),
                   static_cast<std::uint8_t>(std::min(6, 2 + scale)), mat, seed);
}

vec3 atom_centre(const SubRayHit& h) {
    return vec3{(static_cast<float>(h.cx * kSubDim + h.sx) + 0.5f) * kVoxelSize,
                (static_cast<float>(h.cy * kSubDim + h.sy) + 0.5f) * kVoxelSize,
                (static_cast<float>(h.cz * kSubDim + h.sz) + 0.5f) * kVoxelSize};
}

vec3 hit_normal(const SubRayHit& h) {
    vec3 n{0.0f, 0.0f, 0.0f};
    if (h.axis >= 0) vec_axis(n, h.axis) = h.sign;
    return n;
}

template <class F>
void for_each_struck_prop(const Registry& reg, LayerId layer, F&& f) {
    for (auto b : reg.view<const PropOf, const Transform>()) {
        if (!reg.any_of<RigidBody, StaticPropTag>(b)) continue;
        const PropOf& po = reg.get<const PropOf>(b);
        if (!prop_valid(po.id)) continue;
        const PropDef& pd = prop_def(po.id);
        if (!prop_has_filling(pd) &&
            pd.fallMode != static_cast<std::uint8_t>(PropFallMode::GpuHandoff))
            continue;
        const Transform& bt = reg.get<const Transform>(b);
        if (bt.layer != layer) continue;
        f(b, bt.pos);
    }
}

bool segment_touches(const Registry& reg, const MacroGrid& grid, LayerId layer,
                     Entity cand, const vec3& from, const vec3& seg, float tWall,
                     bool hitWall, const vec3& at, vec3& hitPos, float& d2Out) {
    const float segLen2 = dot(seg, seg);
    const vec3 rel{wrap_delta_f(from.x, at.x, kWorldExtent),
                   wrap_delta_f(from.y, at.y, kWorldExtent),
                   wrap_delta_f(from.z, at.z, kWorldExtent)};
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
    const float tProbe = (hitWall && tHit >= tWall) ? tWall * 0.999f : tHit;
    SubRayHit wallBlock;
    Entity blocker = entt::null;
    if (solid_march(reg, grid, layer, from + seg * tProbe, from + rel, wallBlock, blocker) &&
        !(wallBlock.pinned && blocker == cand))
        return false;
    hitPos = vec3{wrapf(from.x + closest.x, kWorldExtent),
                  wrapf(from.y + closest.y, kWorldExtent),
                  wrapf(from.z + closest.z, kWorldExtent)};
    d2Out = d2;
    return true;
}

void arm_now(Registry& reg, Entity prop, Entity source) {
    if (ChargeArmed* arm = reg.try_get<ChargeArmed>(prop)) {
        arm->atTick = 0u;
        if (arm->source == entt::null) arm->source = source;
        return;
    }
    reg.emplace<ChargeArmed>(
        prop, ChargeArmed{0u, source, static_cast<std::uint8_t>(DamageChannel::Kinetic)});
}

struct HitSinks {
    EventBus* bus = nullptr;
    World* world = nullptr;
    std::vector<std::uint32_t>* dirtyCells = nullptr;
    CarveProposalQueue* carves = nullptr;
    ParticleBurstQueue* particles = nullptr;
    NoiseField* noise = nullptr;
    const GravityField* gravity = nullptr;
    BoiTally* boi = nullptr;
    LayerId layer = kInvalidLayer;
};

using StrikeVoice = bool (*)(CellType mat, std::int16_t dmg, NoiseProfile& out);

bool bullet_voice(CellType mat, std::int16_t dmg, NoiseProfile& out) {
    if (mat >= kMaterialStepCount || kMaterialImpact[mat] == SoundRow::Count) return false;
    out = sound_noise_energy(kMaterialImpact[mat],
                             std::fmin(static_cast<float>(dmg) * 8.0f, 1200.0f));
    return out.levelDb > 25.0f;
}

bool hand_voice(CellType mat, std::int16_t dmg, NoiseProfile& out) {
    const SoundRow row = surface_strike_sound(mat);
    const float joules = std::max(5.0f, static_cast<float>(dmg) * 2.5f);
    out = sound_def(row).refJ > 0.0f ? sound_noise_energy(row, joules) : sound_noise(row);
    return true;
}

struct StrikeForm {
    float carveRadius;
    StrikeVoice voice;
};
constexpr StrikeForm kBulletStrike{kBulletCarveRadius, bullet_voice};
constexpr StrikeForm kHandStrike{kMeleeCarveRadius, hand_voice};

void emit_prop_impact_particles(const HitSinks& s, const vec3& at, const vec3& vel,
                                CellType mat, std::int16_t dmg, std::uint32_t seed) {
    if (s.particles == nullptr || !vec3_finite(at)) return;
    const vec3 up = gravity_up_at(s.gravity, at);
    const float spd = vec3_finite(vel) ? length(vel) : 0.0f;
    const vec3 n = spd > 1e-3f ? vel * (-1.0f / spd) : up;
    const vec3 safeVel = spd > 1e-3f ? vel : up * -6.0f;
    emit_wall_impact_particles(*s.particles, at, n, safeVel, mat, dmg, up, seed ^ 0xA5A55A5Au);
}

bool prop_withstands(Registry& reg, const HitSinks& s, Entity prop, const vec3& at,
                     const vec3& vel, std::int16_t dmg, const StrikeForm& form, Entity source,
                     std::uint32_t seed) {
    const PropOf* po = reg.try_get<const PropOf>(prop);
    if (po == nullptr || !prop_valid(po->id)) return false;
    const CellType mat = static_cast<CellType>(prop_def(po->id).matId);
    if (carve_roll(carve_hash(seed, static_cast<std::uint32_t>(entt::to_integral(prop)), 0u),
                   carve_power_from_dmg(dmg), material_hardness(mat)))
        return false;
    emit_prop_impact_particles(s, at, vel, mat, dmg, seed);
    NoiseProfile np;
    if (s.noise != nullptr && form.voice(mat, dmg, np))
        noise_publish(*s.noise, s.layer, at, np,
                      noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(source))));
    return true;
}

bool land_pinned_prop(Registry& reg, const HitSinks& s, Entity prop, const vec3& vel,
                      std::int16_t dmg, const StrikeForm& form, Entity source,
                      std::uint32_t seed) {
    if (s.bus == nullptr) return false;
    vec3 hitAt{0.0f, 0.0f, 0.0f};
    bool hasAt = false;
    CellType hitMat = kCellAir;
    if (reg.valid(prop)) {
        if (const Transform* tr = reg.try_get<const Transform>(prop)) {
            hitAt = tr->pos;
            hasAt = true;
        }
        if (const PropOf* po = reg.try_get<const PropOf>(prop); po != nullptr && prop_valid(po->id))
            hitMat = static_cast<CellType>(prop_def(po->id).matId);
        if (hasAt && prop_withstands(reg, s, prop, hitAt, vel, dmg, form, source, seed))
            return true;
    }
    Entity burst = entt::null;
    const bool hit = prop_shot(reg, prop, vel, *s.bus, s.particles, seed, s.world,
                               s.dirtyCells, &burst);
    if (hit && hasAt && reg.valid(prop) && hitMat != kCellAir)
        emit_prop_impact_particles(s, hitAt, vel, hitMat, dmg, seed ^ 0x3C6EF372u);
    if (hit && s.boi != nullptr) ++s.boi->hitsProp;
    if (burst != entt::null) arm_now(reg, burst, source);
    return hit;
}

bool land_struck_prop(Registry& reg, const HitSinks& s, Entity prop, const vec3& at,
                      const vec3& vel, std::int16_t dmg, const StrikeForm& form, Entity source,
                      std::uint32_t seed) {
    if (prop_withstands(reg, s, prop, at, vel, dmg, form, source, seed)) return true;
    const PropDef& pd = prop_def(reg.get<const PropOf>(prop).id);
    if (prop_blast_eq_g(pd) > 0u) {
        emit_prop_impact_particles(s, at, vel, static_cast<CellType>(pd.matId), dmg,
                                   seed ^ 0x1B873593u);
        arm_now(reg, prop, source);
        return false;
    }
    if (s.bus == nullptr) return false;
    const vec3 up = s.world != nullptr ? s.world->gravity().at(at) * -1.0f : vec3{};
    if (s.particles != nullptr && pd.matId < kMatCount && kMatLightPass[pd.matId] != 0u &&
        vec3_finite(at)) {
        const float spd = vec3_finite(vel) ? length(vel) : 0.0f;
        const vec3 dir = spd > 1e-3f ? vel * (0.70f / spd) + gravity_up_at(s.gravity, at) * 0.25f
                                     : gravity_up_at(s.gravity, at) * 0.55f;
        s.particles->push(at, dir, particle_row("shard"), 5u, pd.matId, seed ^ 0x61C88647u);
    }
    destroy_prop(reg, s.world, prop, up, *s.bus, s.particles, s.dirtyCells, seed);
    if (s.noise != nullptr && pd.matId < kMaterialStepCount) {
        const SoundRow st = kMaterialStep[pd.matId];
        const SoundRow row =
            (st == SoundRow::StepWood || st == SoundRow::StepParquet) ? SoundRow::WoodBreak
            : st == SoundRow::StepGlass                                ? SoundRow::GlassShatter
                                                                       : SoundRow::Count;
        if (row != SoundRow::Count)
            noise_publish(*s.noise, s.layer, at, sound_noise(row),
                          noise_actor_token(
                              static_cast<std::uint32_t>(entt::to_integral(source))));
    }
    return true;
}

struct MatterHit {
    vec3 at;
    vec3 normal;
    vec3 vel;
    CellType mat;
    std::int16_t dmg;
};

bool land_matter(const HitSinks& s, const MatterHit& h, const StrikeForm& form,
                 std::uint32_t carveSeed, std::uint32_t fxSeed, Entity source) {
    if (s.carves == nullptr) return false;
    const bool carved = s.carves->push(h.at.x, h.at.y, h.at.z, form.carveRadius,
                                       carve_power_from_dmg(h.dmg), carveSeed);
    if (s.particles != nullptr) {
        const vec3 up = gravity_up_at(s.gravity, h.at);
        emit_wall_impact_particles(*s.particles, h.at, h.normal, h.vel, h.mat, h.dmg, up,
                                   fxSeed);
    }
    NoiseProfile np;
    if (s.noise != nullptr && form.voice(h.mat, h.dmg, np))
        noise_publish(*s.noise, s.layer, h.at, np,
                      noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(source))));
    return carved;
}

}

static Landing act_land(Registry& reg, NpcPool& pool, ActionId action, Entity target,
                 std::int16_t raw, Entity source, const LandCtx& c) {
    Landing out;
    if (action >= kActionCount) return out;
    if (target != entt::null && reg.valid(target) &&
        !reg.any_of<Dead, Corpse, GodMode>(target)) {
        const bool liveMob = reg.all_of<MobRef>(target);
        const NpcRef* tn = reg.try_get<const NpcRef>(target);
        const bool liveNpc =
            tn != nullptr && npc_ref_current(pool, *tn) && pool.alive(tn->id);
        if (liveMob || liveNpc)
            for (const EffectId id : act_effects(action))
                if (effect_apply(reg, target, id, c.tick)) {
                    out.effects = true;
                    if (c.boi != nullptr) ++c.boi->effects;
                }
    }
    const DamageChannel ch = kActionChannel[action];
    if (ch >= DamageChannel::Count) return out;
    out.dmg = apply_damage(reg, pool, target, raw, ch, source, c.grid, c.particles, c.gravity,
                           0u, c.stain, c.tick, c.noise);
    if (!out.dmg.hit) return out;
    const bool flight = kActionDelivery[action] != ActDelivery::Contact;
    if (c.particles != nullptr && ch == DamageChannel::Kinetic && target != entt::null &&
        reg.valid(target)) {
        if (const Transform* tt = reg.try_get<const Transform>(target);
            tt != nullptr && vec3_finite(tt->pos)) {
            const vec3 up = gravity_up_at(c.gravity, tt->pos);
            const vec3 hitPos =
                (flight && vec3_finite(c.at) && dot(c.at, c.at) > 1e-6f)
                    ? c.at
                    : tt->pos + up * 0.85f;
            vec3 away = up * 0.35f;
            vec3 toSrc = up * 0.35f;
            if (source != entt::null && reg.valid(source)) {
                if (const Transform* st = reg.try_get<const Transform>(source);
                    st != nullptr && vec3_finite(st->pos)) {
                    vec3 delta{wrap_delta_f(st->pos.x, tt->pos.x, kWorldExtent),
                               wrap_delta_f(st->pos.y, tt->pos.y, kWorldExtent),
                               wrap_delta_f(st->pos.z, tt->pos.z, kWorldExtent)};
                    delta = delta - up * dot(delta, up);
                    const float len = length(delta);
                    if (std::isfinite(len) && len > 1e-3f) {
                        const vec3 dir = delta * (1.0f / len);
                        away = dir * 0.85f + up * 0.35f;
                        toSrc = dir * -0.75f + up * 0.35f;
                    }
                }
            }
            const std::uint32_t hseed =
                static_cast<std::uint32_t>(entt::to_integral(target)) ^
                static_cast<std::uint32_t>(c.tick * 0x9E3779B9u) ^
                (static_cast<std::uint32_t>(out.dmg.blocked) << 8) ^
                static_cast<std::uint32_t>(out.dmg.applied);
            if (out.dmg.blocked > 0) {
                const bool heavyDeflect = out.dmg.blocked >= out.dmg.applied;
                const int sparkN = heavyDeflect
                                       ? std::min(12, 5 + out.dmg.blocked / 4)
                                       : std::min(7, 3 + out.dmg.blocked / 6);
                c.particles->push(hitPos, toSrc, particle_row("spark"),
                                  static_cast<std::uint8_t>(sparkN),
                                  material_row("pipe_metal"), hseed);
                if (heavyDeflect)
                    c.particles->push(hitPos, toSrc * 0.55f + up * 0.20f, particle_row("dust"),
                                      3u, material_row("pipe_metal"), hseed ^ 0x517CC1B7u);
            }
            if (out.dmg.lethal && out.dmg.applied > 0) {
                const int killDrops = std::min(14, 6 + out.dmg.applied / 5);
                c.particles->push(hitPos, away, particle_row("blood"),
                                  static_cast<std::uint8_t>(killDrops), material_row("blood"),
                                  hseed ^ 0x94D049BBu);
            } else if (flight && out.dmg.applied > 0 && out.dmg.blocked == 0) {
                const int localDrops = std::min(8, 3 + out.dmg.applied / 8);
                c.particles->push(hitPos, away * 0.78f, particle_row("blood"),
                                  static_cast<std::uint8_t>(localDrops), material_row("blood"),
                                  hseed ^ 0x7F4A7C15u);
            }
        }
    }
    if (c.boi != nullptr) {
        const std::size_t i = static_cast<std::size_t>(ch);
        c.boi->dmg[i] += out.dmg.applied;
        c.boi->blocked[i] += out.dmg.blocked;
    }
    if (source == entt::null || !reg.valid(source)) return out;
    if (c.boi != nullptr && decider_of(reg, source) == Decider::Resident) {
        if (!flight) {
            ++c.boi->swings;
        } else {
            ++c.boi->hits;
            if (reg.all_of<MobRef>(target)) ++c.boi->hitsMob;
        }
    }
    if (flight)
        if (PlayerRanged* pr = reg.try_get<PlayerRanged>(source)) ++pr->hits;
    if (out.dmg.lethal) {
        if (PlayerMelee* pm = reg.try_get<PlayerMelee>(source)) ++pm->kills;
    } else if (c.bus != nullptr) {
        if (const NpcRef* v = reg.try_get<const NpcRef>(target);
            v != nullptr && npc_ref_current(pool, *v) && pool.alive(v->id))
            deed_publish(*c.bus, kVerbStrike, source, npc_handle(v->id, v->gen), c.at, c.tick);
    }
    return out;
}

DeathCause death_cause(const Registry& reg, Entity victim, const Dead& d) {
    if (d.killer == kWorldActor)
        return d.channel == static_cast<std::uint8_t>(kDamageChannels)
                   ? DeathCause::Attrition
                   : DeathCause::World;
    if (!reg.valid(d.killer)) return DeathCause::Unknown;
    if (reg.all_of<MobRef>(d.killer)) return DeathCause::Monster;
    if (reg.all_of<Controller>(d.killer)) return DeathCause::Human;
    if (reg.all_of<NpcRef>(d.killer)) return DeathCause::Resident;
    return DeathCause::Unknown;
}

std::uint32_t finalize_deaths(Registry& reg, const LevelStack& stack,
                              NpcPool& pool, EventBus& bus,
                              std::uint64_t tick) {
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    for (auto e : reg.view<const Dead>()) doomed.push_back(e);

    for (Entity e : doomed) {
        const Dead& d = reg.get<const Dead>(e);

        std::uint32_t victim = kInvalidNpc;
        NpcHandle victimHandle = kDeedNotPerson;
        std::uint32_t kind = 0xFFu;
        Inventory spilledInv{};
        if (const NpcRef* n = reg.try_get<NpcRef>(e)) {
            if (npc_ref_current(pool, *n) && pool.alive(n->id)) {
                victim = n->id;
                victimHandle = npc_handle(n->id, n->gen);
                Inventory& live = pool.inventory(n->id);
                spilledInv = live;
                for (ItemSlot& s : live.slots) s = ItemSlot{};
                pool.kill(n->id);
            }
        }

        std::uint8_t victimLevel = 1;
        if (const MobRef* m = reg.try_get<MobRef>(e)) {
            kind = m->kind;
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
                    ? xp_for_monster_kill(static_cast<MobKind>(kind))
                    : xp_for_npc_kill(victimLevel);
            deed_publish(bus, kVerbKill, d.killer, victimHandle, vt->pos, tick, price);
        }

        if (reg.all_of<Controller>(e)) {
            reg.remove<Controller>(e);
            if (reg.all_of<GodMode>(e)) reg.remove<GodMode>(e);
            if (reg.all_of<NoClip>(e)) reg.remove<NoClip>(e);
        }

        if (reg.valid(e)) {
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
                const int bx = wrap_macro(cell_coord(bodyPos.x));
                const int by = wrap_macro(cell_coord(bodyPos.y));
                const int bz = wrap_macro(cell_coord(bodyPos.z));

                auto push_corpse = [&](ItemId id, std::uint16_t count,
                                       std::uint16_t cond) -> std::uint16_t {
                    if (id == kInvalidItem || count == 0) return 0;
                    const std::uint16_t left =
                        inventory_give(lootBox.inv, id, count, cond);
                    if (bodyTr != nullptr && left < count)
                        publish_item_supply(reg, e, id,
                                            static_cast<int>(count - left));
                    return left;
                };
                auto push_cell_containers = [&](ItemId id, std::uint16_t count,
                                                std::uint16_t cond) -> std::uint16_t {
                    if (id == kInvalidItem || count == 0 || !bodyTr) return count;
                    std::uint16_t left = count;
                    for (auto ce : reg.view<Container, const Transform>()) {
                        if (left == 0) break;
                        const Transform& ct = reg.get<const Transform>(ce);
                        if (ct.layer != bodyLayer || container_lock(reg, ce) != kNoCond)
                            continue;
                        const int cx = wrap_macro(cell_coord(ct.pos.x));
                        const int cy = wrap_macro(cell_coord(ct.pos.y));
                        const int cz = wrap_macro(cell_coord(ct.pos.z));
                        if (cx != bx || cy != by || cz != bz) continue;
                        Container& c = reg.get<Container>(ce);
                        const std::uint16_t before = left;
                        left = inventory_give(c.inv, id, left, cond);
                        if (left < before)
                            publish_item_supply(reg, ce, id,
                                                static_cast<int>(before - left));
                    }
                    return left;
                };

                for (const ItemSlot& s : spilledInv.slots) {
                    if (s.item == kInvalidItem || s.count == 0) continue;
                    std::uint16_t left = push_corpse(s.item, s.count, s.charge);
                    if (left > 0)
                        (void)push_cell_containers(s.item, left, s.charge);
                }
            }


            reg.emplace_or_replace<Corpse>(e, corpse);
            reg.emplace_or_replace<Interactable>(
                e, Interactable{Interactable::Kind::Corpse, true});

        }


    }
    return static_cast<std::uint32_t>(doomed.size());
}



static void spawn_projectile(Registry& reg, LayerId layer, const vec3& from,
                             const vec3& to, std::int16_t dmg,
                             float speedMps, Entity source, ActionId action,
                             std::uint8_t projType, const GravityField* gravity) {
    if (action >= kActionCount || !vec3_finite(from) || !vec3_finite(to)) return;
    float speed = (std::isfinite(speedMps) && speedMps >= 1.0f) ? speedMps : 12.0f;

    vec3 up{0.0f, 0.0f, 1.0f};
    float gMag = 9.81f;
    if (gravity) {
        const vec3 g = gravity->at(from);
        const float gLen = length(g);
        if (std::isfinite(gLen) && gLen > 1e-6f) {
            up = g * (-1.0f / gLen);
            gMag = gLen;
        } else {
            gMag = 0.0f;
        }
    }

    const vec3 delta{wrap_delta_f(from.x, to.x, kWorldExtent),
                     wrap_delta_f(from.y, to.y, kWorldExtent),
                     wrap_delta_f(from.z, to.z, kWorldExtent)};
    const float dUp = dot(delta, up);
    const vec3 across = delta - up * dUp;
    const float flat = length(across);

    const vec3 fwd = (flat >= 1e-3f) ? across * (1.0f / flat)
                                     : (dUp >= 0.0f ? up : up * -1.0f);
    const bool steep = std::abs(dUp) > flat;
    const float dist3 = std::sqrt(flat * flat + dUp * dUp);
    const float travel = (steep ? dist3 : flat) - kMuzzleForward;
    const float tof = (travel > 0.1f ? travel : 0.1f) / speed;
    const float vHoriz = steep ? (flat / tof) : speed;
    const float vUp = dUp / tof + 0.5f * gMag * tof;
    const vec3 v0 = fwd * vHoriz + up * vUp;
    if (!vec3_finite(v0)) return;

    Entity e = reg.create();
    Transform tr;
    tr.pos = muzzle_point(from + up * 0.6f, fwd, from);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{v0});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    reg.emplace<SelfIntegrating>(e);
    const bool web = static_cast<ProjType>(projType) == ProjType::Web;
    reg.emplace<Renderable>(e, Renderable{web ? vec3{0.72f, 0.86f, 0.74f}
                                              : vec3{1.00f, 0.95f, 0.70f}});
    reg.emplace<Projectile>(e, Projectile{source, dmg, kProjTtlMs, projType, action});
}

std::uint32_t mob_attack_step(Registry& reg, const MacroGrid& grid,
                             NpcPool& pool, EventBus& bus,
                             LayerId layer, std::uint64_t tick,
                             ParticleBurstQueue* particles,
                             const GravityField* gravity,
                             const StainSink* stain, BoiTally* boi,
                             NoiseField* noise) {
    struct Swing {
        Entity mob;
        Entity target;
        std::int16_t raw;
        std::uint16_t cd;
        ActionId act;
        bool ranged;
        vec3 from;
        vec3 to;
        float projSpeedMps;
        std::uint8_t proj;
    };
    static thread_local std::vector<Swing> queued;
    queued.clear();

    for (auto e : reg.view<const MobRef, const Transform, Acting>()) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        Acting& act = reg.get<Acting>(e);

        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const MobRef& mr = reg.get<const MobRef>(e);
        if (static_cast<std::size_t>(mr.kind) >= kMobKindCount) continue;
        const MobDef& def = kMobTable[mr.kind];

        const ActionId meleeAct = mob_act(def, ActDelivery::Contact);
        const ActionId shotAct = mob_act(def, ActDelivery::Projectile);
        const ActionId doing = acting_what(act, ActSlot::Body, tick);
        const bool aiming = doing < kActionCount &&
                            kActionDelivery[doing] == ActDelivery::Projectile &&
                            !acting_applied(act, ActSlot::Body);
        if (locked_now<ActLock>(reg, e, tick)) {
            (void)break_action(act, ActSlot::Body, kBreakLock, tick);
            continue;
        }
        if (!aiming && acting_busy(act, ActSlot::Body, tick)) continue;

        const bool control =
            static_cast<ProjType>(def.projType) != ProjType::Bullet &&
            def.shotRangeMm != 0;
        if (def.dmg == 0 && !control) continue;

        const Senses* sen = reg.try_get<const Senses>(e);
        if (sen == nullptr) continue;
        const Entity victim = sen->foe;
        if (victim == entt::null || !reg.valid(victim) || reg.any_of<Dead, Corpse>(victim))
            continue;
        if (const NpcRef* vn = reg.try_get<const NpcRef>(victim);
            vn != nullptr && !reg.all_of<MobRef>(victim) &&
            (!npc_ref_current(pool, *vn) || !pool.alive(vn->id)))
            continue;
        const Transform* vt = reg.try_get<const Transform>(victim);
        if (vt == nullptr || vt->layer != layer) continue;
        const vec3 victimPos = vt->pos;
        if (!vec3_finite(tr.pos) || !vec3_finite(victimPos)) continue;

        const float dx = wrap_delta_f(tr.pos.x, victimPos.x, kWorldExtent);
        const float dy = wrap_delta_f(tr.pos.y, victimPos.y, kWorldExtent);
        const float dz = wrap_delta_f(tr.pos.z, victimPos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (!std::isfinite(d2)) continue;

        const std::uint16_t scaledDmg = def.dmg;
        const std::int16_t raw =
            scaledDmg > static_cast<std::uint16_t>(std::numeric_limits<std::int16_t>::max())
                ? std::numeric_limits<std::int16_t>::max()
                : static_cast<std::int16_t>(scaledDmg);

        const float reach = static_cast<float>(def.meleeReachMm) * 0.001f;
        if (meleeAct != kNoMobAct && raw > 0 && d2 <= reach * reach) {
            if (aiming) break_action(act, ActSlot::Body, kBreakTarget, tick);
            queued.push_back(Swing{e, victim, raw, def.attackCdMs, meleeAct, false, tr.pos,
                                   victimPos, 0, def.projType});
            continue;
        }

        if (shotAct == kNoMobAct || def.shotRangeMm == 0) continue;
        const float maxR = static_cast<float>(def.shotRangeMm) * 0.001f;
        const float minR = static_cast<float>(def.minRangeMm) * 0.001f;
        if (d2 > maxR * maxR || d2 < minR * minR) {
            if (aiming) break_action(act, ActSlot::Body, kBreakTarget, tick);
            continue;
        }

        if (aiming) {
            if (!acting_take_apply(act, ActSlot::Body, tick)) continue;
            queued.push_back(Swing{e, victim, raw, 0, doing, true, tr.pos,
                                   victimPos,
                                   proj_speed_mps(def.projSpeedDmps),
                                   def.projType});
            continue;
        }
        if (act_start(act, shotAct,
                      ActCarrier{.windupMs = def.windupMs,
                                 .lenMs = def.attackCdMs},
                      tick) &&
            acting_take_apply(act, ActSlot::Body, tick))
            queued.push_back(Swing{e, victim, raw, 0, shotAct, true, tr.pos,
                                   victimPos,
                                   proj_speed_mps(def.projSpeedDmps),
                                   def.projType});
    }

    std::uint32_t swings = 0;
    for (const Swing& s : queued) {
        if (!reg.valid(s.mob) || reg.any_of<Dead, Corpse>(s.mob)) continue;
        if (s.ranged) {
            spawn_projectile(reg, layer, s.from, s.to, s.raw,
                             s.projSpeedMps, s.mob, s.act, s.proj, gravity);
            ++swings;
            continue;
        }
        const DamageResult r =
            act_land(reg, pool, s.act, s.target, s.raw, s.mob,
                     LandCtx{&grid, particles, gravity, stain, tick, boi, &bus, s.to, noise})
                .dmg;
        if (r.hit) {
            ++swings;
            if (const MobRef* smr = reg.try_get<const MobRef>(s.mob)) {
                const NpcRef* tnr = reg.try_get<const NpcRef>(s.target);
                std::fprintf(stderr, "[mob] t=%llu %s #%u → %s #%u, урон %d, %.1f м\n",
                             static_cast<unsigned long long>(tick),
                             mob_name(static_cast<MobKind>(smr->kind)),
                             static_cast<unsigned>(entt::to_integral(s.mob)),
                             tnr != nullptr ? "житель" : "тело",
                             tnr != nullptr ? static_cast<unsigned>(tnr->id)
                                            : static_cast<unsigned>(entt::to_integral(s.target)),
                             static_cast<int>(s.raw),
                             std::sqrt(wrap_dist2(s.from, s.to, kWorldExtent)));
            }
            if (Acting* ma = reg.try_get<Acting>(s.mob))
                act_start(*ma, s.act, ActCarrier{.lenMs = s.cd}, tick);
        }
    }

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

static void spawn_projectile_dir(Registry& reg, LayerId layer, const vec3& from,
                                 const vec3& dir, std::int16_t dmg,
                                 float speedMps, Entity source, ActionId action,
                                 LightId light) {
    if (action >= kActionCount || !vec3_finite(from) || !vec3_finite(dir)) return;
    float speed = (std::isfinite(speedMps) && speedMps >= 1.0f) ? speedMps : 12.0f;
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (!std::isfinite(len) || len < 1e-4f) return;
    const float inv = 1.0f / len;

    Entity e = reg.create();
    Transform tr;
    const vec3 u{dir.x * inv, dir.y * inv, dir.z * inv};
    const Transform* stf = reg.valid(source) ? reg.try_get<Transform>(source)
                                             : nullptr;
    tr.pos = (stf != nullptr && vec3_finite(stf->pos))
                 ? muzzle_point(from, u, stf->pos)
                 : wrap_pos(vec3{from.x + u.x * kMuzzleForward,
                                 from.y + u.y * kMuzzleForward,
                                 from.z + u.z * kMuzzleForward},
                            kWorldExtent);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{vec3{dir.x * inv * speed,
                                           dir.y * inv * speed,
                                           dir.z * inv * speed}});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    reg.emplace<SelfIntegrating>(e);
    reg.emplace<Renderable>(e, Renderable{vec3{1.00f, 0.95f, 0.70f}});
    reg.emplace<Projectile>(
        e, Projectile{source, dmg, kProjTtlMs,
                      static_cast<std::uint8_t>(ProjType::Bullet), action, light});
}

static Entity spawn_grenade(Registry& reg, LayerId layer, const vec3& from,
                            const vec3& dir, PropId prop,
                            float speedMps, Entity source,
                            std::uint16_t fuseMs, std::uint64_t tick,
                            std::uint8_t channel) {
    if (!prop_valid(prop) || !vec3_finite(from) || !vec3_finite(dir)) return entt::null;
    const PropDef& def = prop_def(prop);
    float speed = (std::isfinite(speedMps) && speedMps >= 1.0f) ? speedMps : 12.0f;
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (!std::isfinite(len) || len < 1e-4f) return entt::null;
    const float inv = 1.0f / len;

    Entity e = reg.create();
    Transform tr;
    const vec3 u{dir.x * inv, dir.y * inv, dir.z * inv};
    const Transform* stf = reg.valid(source) ? reg.try_get<Transform>(source)
                                             : nullptr;
    tr.pos = (stf != nullptr && vec3_finite(stf->pos))
                 ? muzzle_point(from, u, stf->pos)
                 : wrap_pos(vec3{from.x + u.x * kMuzzleForward,
                                 from.y + u.y * kMuzzleForward,
                                 from.z + u.z * kMuzzleForward},
                            kWorldExtent);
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
    reg.emplace<AABB>(e, AABB{half});
    reg.emplace<Renderable>(e, prop_renderable(def));

    reg.emplace<PropOf>(e, PropOf{prop});
    if (fuseMs > 0) {
        const std::uint64_t fuseTicks =
            (static_cast<std::uint64_t>(fuseMs) * kSimHz + 999u) / 1000u;
        const std::uint64_t maxTick = std::numeric_limits<std::uint64_t>::max();
        const std::uint64_t atTick =
            fuseTicks > maxTick - tick ? maxTick : tick + fuseTicks;
        reg.emplace<ChargeArmed>(e, ChargeArmed{atTick, source, channel});
    }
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

static bool detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
                     const vec3& at, std::int16_t dmg, float radiusM, Entity source,
                     DamageChannel channel, std::uint64_t tick,
                     std::uint32_t seedSalt, CellType shellMat, CellType blastProd,
                     CarveProposalQueue* carves, ParticleBurstQueue* particles);

std::uint32_t charge_step(Registry& reg, NpcPool& pool, LevelStack& stack,
                          LayerId layer, std::uint64_t tick,
                          CarveProposalQueue* carves,
                          ParticleBurstQueue* particles, NoiseField* noise,
                          EventBus* bus,
                          std::vector<std::uint32_t>* dirtyCells) {
    struct Boom {
        Entity e;
        vec3 at;
        std::uint16_t explosiveG;
        Entity src;
        std::uint8_t ch;
        std::uint8_t shellMatId;
        std::uint8_t fillMatId;
        std::uint16_t fillAtoms;
    };
    static thread_local std::vector<Boom> due;
    static thread_local std::vector<Entity> spared;
    due.clear();
    spared.clear();
    const World* const law = stack.valid(layer) ? &stack.layer(layer) : nullptr;
    for (auto e : reg.view<const ChargeArmed, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const ChargeArmed& arm = reg.get<const ChargeArmed>(e);
        if (tick < arm.atTick) continue;
        if (law != nullptr && law->masks().shielded_at(tr.pos)) {
            spared.push_back(e);
            continue;
        }
        std::uint16_t eqG = 0, atoms = 0;
        std::uint8_t shellMat = 0, fillMat = 0;
        if (const PropOf* po = reg.try_get<const PropOf>(e);
            po != nullptr && prop_valid(po->id)) {
            const PropDef& pd = prop_def(po->id);
            eqG = prop_blast_eq_g(pd);
            shellMat = pd.matId;
            fillMat = pd.fillMatId;
            atoms = prop_fill_atoms(pd);
        }
        due.push_back(Boom{e, tr.pos, eqG, arm.source, arm.channel, shellMat, fillMat,
                           atoms});
    }
    for (const Entity e : spared) reg.remove<ChargeArmed>(e);
    EventBus localBus;
    EventBus& outBus = bus ? *bus : localBus;
    for (const Boom& b : due) {
        const std::uint32_t seed =
            static_cast<std::uint32_t>(entt::to_integral(b.e));
        World* w = stack.valid(layer) ? &stack.layer(layer) : nullptr;
        if (b.explosiveG > 0u) {
            const std::uint8_t carvesBefore = carves ? carves->count : 0u;
            const CellType prod =
                b.fillAtoms > 0 && b.fillMatId != 0
                    ? material_blast_product(b.fillMatId)
                    : kCellAir;
            detonate(reg, pool, stack, layer, b.at, charge_dmg(b.explosiveG),
                     charge_radius_m(b.explosiveG), b.src,
                     static_cast<DamageChannel>(b.ch), tick, seed,
                     static_cast<CellType>(b.shellMatId), prod, carves,
                     particles);
            const std::uint32_t actorTok = noise_actor_token(
                static_cast<std::uint32_t>(entt::to_integral(b.src)));
            if (noise != nullptr && b.fillMatId < kMaterialStepCount)
                noise_publish(*noise, layer, b.at,
                              sound_noise_energy(kMaterialBlast[b.fillMatId],
                                                 static_cast<float>(b.explosiveG) *
                                                     kTntJoulePerGram),
                              actorTok);
            if (noise != nullptr && carves != nullptr && carves->count > carvesBefore)
                noise_publish(*noise, layer, b.at,
                              sound_noise(SoundRow::BlastDebris), actorTok);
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


static bool detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
              const vec3& at, std::int16_t dmg, float radiusM, Entity source,
              DamageChannel channel, std::uint64_t tick,
              std::uint32_t seedSalt, CellType shellMat, CellType blastProd,
              CarveProposalQueue* carves, ParticleBurstQueue* particles) {
    if (!stack.valid(layer) || radiusM <= 0.0f) return false;
    const MacroGrid& grid = stack.layer(layer).grid();
    const float R = radiusM;
    bool landed = false;

    struct Caught { Entity e; float d; };
    static thread_local std::vector<Caught> caught;
    caught.clear();
    const Entity blastProp = pinned_prop_at(reg, grid, layer, at);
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
                Entity shield = entt::null;
                if (solid_march(reg, grid, layer, from, wrappedTarget, frag,
                                shield, blastProp))
                    return;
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
            Entity owner = entt::null;
            if (solid_march(reg, grid, layer, from, wrappedTarget, frag, owner,
                            blastProp) &&
                !(frag.pinned && owner == p))
                continue;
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
    if (particles) {
        const std::uint32_t pseed =
            static_cast<std::uint32_t>(tick) ^ seedSalt;
        const GravityRegime gr = resolve_regime(stack.layer(layer).gravity());
        const vec3 up = gr == GravityRegime::Zero ? vec3{0.0f, 0.0f, 0.0f}
                                                  : regime_up(gr);
        const vec3 ref = std::fabs(up.x) < 0.8f ? vec3{1.0f, 0.0f, 0.0f}
                                                : vec3{0.0f, 1.0f, 0.0f};
        const vec3 tanRaw = dot(up, up) > 0.25f ? cross(up, ref) : vec3{1.0f, 0.0f, 0.0f};
        const float tanLen = length(tanRaw);
        const vec3 tan1 = tanLen > 1e-4f ? tanRaw * (1.0f / tanLen) : vec3{1.0f, 0.0f, 0.0f};
        const float blastScale = clamp01((R - 2.0f) / 6.0f);
        const CellType debrisMat =
            (shellMat != kCellAir && shellMat < kMatCount) ? shellMat : material_row("concrete");
        const auto mainSparks = static_cast<std::uint8_t>(28 + static_cast<int>(16.0f * blastScale));
        const auto sideSparks = static_cast<std::uint8_t>(10 + static_cast<int>(6.0f * blastScale));
        const auto shardCount = static_cast<std::uint8_t>(10 + static_cast<int>(8.0f * blastScale));
        const auto debrisCount = static_cast<std::uint8_t>(18 + static_cast<int>(10.0f * blastScale));
        const auto smokeCount = static_cast<std::uint8_t>(18 + static_cast<int>(14.0f * blastScale));
        particles->push(at, up * 0.90f, particle_row("spark"), mainSparks, debrisMat, pseed);
        particles->push(at, tan1 * 0.90f + up * 0.25f, particle_row("spark"), sideSparks,
                        debrisMat, pseed ^ 0x9E3779B9u);
        particles->push(at, tan1 * -0.90f + up * 0.25f, particle_row("spark"), sideSparks,
                        debrisMat, pseed ^ 0x85EBCA6Bu);
        particles->push(at, up * 0.65f, particle_row("shard"), shardCount, debrisMat,
                        pseed ^ 0xC2B2AE35u);
        particles->push(at, up * 0.50f, particle_row("debris"), debrisCount, debrisMat,
                        pseed ^ 0x5BF03635u);
        particles->push(at, up * 0.55f, particle_row("dust"), smokeCount, material_row("smoke"),
                        pseed ^ 0x27D4EB2Fu);
        if (blastProd == material_row("fire")) {
            const auto fireDust =
                static_cast<std::uint8_t>(14 + static_cast<int>(12.0f * blastScale));
            const auto fireSparks =
                static_cast<std::uint8_t>(12 + static_cast<int>(8.0f * blastScale));
            particles->push(at, up * 0.72f, particle_row("dust"), fireDust, material_row("fire"),
                            pseed ^ 0x165667B1u);
            particles->push(at, up * 1.10f, particle_row("spark"), fireSparks,
                            material_row("fire"), pseed ^ 0xD3A2646Cu);
        }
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

    const std::uint16_t elapsedMs =
        static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);

    struct Hit {
        Entity proj;
        std::int16_t dmg;
        Entity source;
        Entity other = entt::null;
        std::uint8_t projType = 0;
        ActionId action = static_cast<ActionId>(kActionCount);
        bool onWall = false;
        bool onPin = false;
        CellType hitMat = kCellAir;
        vec3 hitNormal{0, 0, 0};
        vec3 impactPos{0, 0, 0};
        vec3 vel{0, 0, 0};
    };
    static thread_local std::vector<Hit> resolved;
    resolved.clear();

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
            const Transform& bt = reg.get<const Transform>(b);
            if (bt.layer != layer) continue;
            bodyBins.add(cell_bin_key(layer, cell_coord(bt.pos.x),
                                      cell_coord(bt.pos.y),
                                      cell_coord(bt.pos.z)),
                         b);
        }
        for_each_struck_prop(reg, layer, [&](Entity b, const vec3& at) {
            bodyBins.add(cell_bin_key(layer, cell_coord(at.x), cell_coord(at.y),
                                      cell_coord(at.z)),
                         b);
        });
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

        v.v = v.v + stack.layer(layer).gravity().at(tr.pos) * dt;
        {
            const Mass* pm = reg.try_get<Mass>(e);
            const AABB* bb = reg.try_get<AABB>(e);
            air_drag_step(v.v,
                          drag_q(bb ? bb->half : AABB{}.half,
                                 pm ? pm->kg : Mass{}.kg),
                          dt);
        }
        const vec3 prevPos = tr.pos;
        const vec3 to = prevPos + v.v * dt;
        tr.pos.x = wrapf(to.x, kWorldExtent);
        tr.pos.y = wrapf(to.y, kWorldExtent);
        tr.pos.z = wrapf(to.z, kWorldExtent);

        if (p.ttlMs == 0) {
            resolved.push_back(
                Hit{e, static_cast<std::int16_t>(0), p.source});
            continue;
        }

        SubRayHit sub;
        Entity pinProp = entt::null;
        const bool hitWall =
            solid_march(reg, grid, layer, prevPos, to, sub, pinProp);
        const float tWall = hitWall ? sub.t : 1.0f;
        const vec3 seg = to - prevPos;
        const bool inSolidStart = hitWall && sub.axis < 0;

        if (!inSolidStart) {
            Entity best = entt::null;
            float bestD2 = kProjHitRadius * kProjHitRadius;
            vec3 bestImpactPos{};
            auto consider = [&](Entity cand) {
                const vec3& cp = reg.get<const Transform>(cand).pos;
                vec3 hitPos{};
                float d2 = 0.0f;
                if (!segment_touches(reg, grid, layer, cand, prevPos, seg, tWall, hitWall, cp,
                                     hitPos, d2))
                    return;
                if (d2 <= bestD2) {
                    bestD2 = d2;
                    best = cand;
                    bestImpactPos = hitPos;
                }
            };
            if (!bodyBinsBuilt) build_body_bins();
            const vec3 endPos = prevPos + seg * tWall;
            const int cx0 = cell_coord(std::min(prevPos.x, endPos.x) - kProjHitRadius);
            const int cx1 = cell_coord(std::max(prevPos.x, endPos.x) + kProjHitRadius);
            const int cy0 = cell_coord(std::min(prevPos.y, endPos.y) - kProjHitRadius);
            const int cy1 = cell_coord(std::max(prevPos.y, endPos.y) + kProjHitRadius);
            const int cz0 = cell_coord(std::min(prevPos.z, endPos.z) - kProjHitRadius);
            const int cz1 = cell_coord(std::max(prevPos.z, endPos.z) + kProjHitRadius);
            const int xEnd = (cx1 - cx0 >= kMacroDim) ? cx0 + kMacroDim - 1 : cx1;
            const int yEnd = (cy1 - cy0 >= kMacroDim) ? cy0 + kMacroDim - 1 : cy1;
            const int zEnd = (cz1 - cz0 >= kMacroDim) ? cz0 + kMacroDim - 1 : cz1;
            for (int cz = cz0; cz <= zEnd; ++cz)
                for (int cy = cy0; cy <= yEnd; ++cy)
                    for (int cx = cx0; cx <= xEnd; ++cx)
                        bodyBins.for_each_in(cell_bin_key(layer, cx, cy, cz),
                                             consider);
            if (best != entt::null) {
                Hit h{e, p.dmg, p.source, best, p.proj, p.action};
                h.impactPos = bestImpactPos;
                h.vel = v.v;
                resolved.push_back(h);
                continue;
            }
        }

        if (hitWall && sub.pinned) {
            const vec3 stopP = prevPos + (to - prevPos) * sub.t;
            tr.pos.x = wrapf(stopP.x, kWorldExtent);
            tr.pos.y = wrapf(stopP.y, kWorldExtent);
            tr.pos.z = wrapf(stopP.z, kWorldExtent);
            Hit h{e, p.dmg, p.source, pinProp, p.proj, p.action};
            h.onPin = true;
            h.impactPos = tr.pos;
            h.vel = v.v;
            resolved.push_back(h);
            continue;
        }
        if (hitWall) {
            const CellType mat =
                sub_material_at(stack.layer(layer), sub.cx, sub.cy, sub.cz,
                                sub.sx, sub.sy, sub.sz);
            const float spd = length(v.v);
            const bool bullet =
                static_cast<ProjType>(p.proj) == ProjType::Bullet && p.dmg >= 4;
            if (bullet && spd > 1.0f && sub.axis >= 0) {
                const vec3 dir = v.v * (1.0f / spd);
                vec3 n{0.0f, 0.0f, 0.0f};
                vec_axis(n, sub.axis) = sub.sign;
                const float cosInc = -dot(dir, n);
                const bool isHard =
                    mat < kMatCount && material_hardness(mat) >= kRicochetMinHardness;
                const float steel = isHard ? ricochet_steel(mat) : 0.0f;
                const float maxCos = lerp(0.40f, 0.55f, steel);
                if (isHard && cosInc > 0.01f && cosInc < maxCos) {
                    const float eRest = lerp(0.40f, 0.55f, steel);
                    const float fFric = lerp(0.70f, 0.85f, steel);
                    const vec3 vn = n * dot(v.v, n);
                    const vec3 vt = v.v - vn;
                    v.v = vt * fFric - vn * eRest;
                    vec3 hitP = prevPos + (to - prevPos) * sub.t;
                    vec_axis(hitP, sub.axis) += vec_axis(n, sub.axis) * 0.02f;
                    tr.pos.x = wrapf(hitP.x, kWorldExtent);
                    tr.pos.y = wrapf(hitP.y, kWorldExtent);
                    tr.pos.z = wrapf(hitP.z, kWorldExtent);
                    const int keepPct = 50 + static_cast<int>(std::lround(15.0f * steel));
                    p.dmg = static_cast<std::int16_t>((p.dmg * keepPct + 50) / 100);
                    const std::uint32_t rseed =
                        static_cast<std::uint32_t>(tick) ^
                        static_cast<std::uint32_t>(entt::to_integral(e));
                    if (carves)
                        carves->push(tr.pos.x, tr.pos.y, tr.pos.z,
                                     kBulletCarveRadius * 0.6f,
                                     carve_power_from_dmg(p.dmg), rseed);
                    if (particles) {
                        const float outSpd = length(v.v);
                        const vec3 outDir = outSpd > 1e-3f ? v.v * (1.0f / outSpd) : n * 0.5f - dir * 0.5f;
                        particles->push(tr.pos, outDir * 0.75f + n * 0.35f,
                                        particle_row("spark"),
                                        static_cast<std::uint8_t>(8 + std::lround(8.0f * steel)),
                                        mat, rseed);
                        particles->push(tr.pos, n * 0.45f, particle_row("dust"), 3u, mat,
                                        rseed ^ 0x9E3779B9u);
                    }
                    if (noise != nullptr) {
                        NoiseProfile np;
                        if (bullet_voice(mat, p.dmg, np))
                            noise_publish(*noise, layer, tr.pos, np,
                                          noise_actor_token(static_cast<std::uint32_t>(
                                              entt::to_integral(p.source))));
                    }
                    continue;
                }
            }
            const vec3 stopP = prevPos + (to - prevPos) * sub.t;
            tr.pos.x = wrapf(stopP.x, kWorldExtent);
            tr.pos.y = wrapf(stopP.y, kWorldExtent);
            tr.pos.z = wrapf(stopP.z, kWorldExtent);
            Hit h{e, p.dmg, p.source};
            h.onWall = true;
            h.hitMat = mat;
            h.hitNormal = hit_normal(sub);
            h.vel = v.v;
            h.impactPos = atom_centre(sub);
            h.projType = p.proj;
            h.action = p.action;
            resolved.push_back(h);
            continue;
        }
    }


    const HitSinks sinks{&bus, &stack.layer(layer), dirtyCells, carves, particles, noise,
                         &stack.layer(layer).gravity(), boi, layer};
    std::uint32_t hits = 0;
    for (const Hit& h : resolved) {
        const std::uint32_t seed = static_cast<std::uint32_t>(tick) ^
                                   static_cast<std::uint32_t>(entt::to_integral(h.proj));
        bool landed = false;
        if (h.onPin) {
            landed = land_pinned_prop(reg, sinks, h.other, h.vel, h.dmg, kBulletStrike,
                                      h.source, seed);
        } else if (h.other != entt::null && reg.valid(h.other)) {
            if (const PropOf* po = reg.try_get<PropOf>(h.other);
                po && prop_valid(po->id) && !reg.any_of<MobRef, NpcRef>(h.other)) {
                landed = land_struck_prop(reg, sinks, h.other, h.impactPos, h.vel, h.dmg,
                                          kBulletStrike, h.source, seed);
            } else {
                const LandCtx land{&grid, particles, &stack.layer(layer).gravity(), stainOf,
                                   tick, boi, &bus, h.impactPos, noise};
                const Landing l = act_land(reg, pool, h.action, h.other, h.dmg, h.source, land);
                landed = l.effects || l.dmg.hit;
            }
        } else if (h.onWall && static_cast<ProjType>(h.projType) != ProjType::Web &&
                   h.dmg > 0) {
            landed = land_matter(sinks, MatterHit{h.impactPos, h.hitNormal, h.vel, h.hitMat, h.dmg},
                                 kBulletStrike,
                                 static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^
                                     static_cast<std::uint32_t>(entt::to_integral(h.proj)),
                                 seed, h.source);
        }
        if (landed) ++hits;
        if (reg.valid(h.proj)) reg.destroy(h.proj);
    }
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

static bool ammo_for(const Inventory& inv, const RangedDef& def) {
    return item_valid(def.ammo) && inventory_count(inv, def.ammo) > 0;
}

static int gun_slot_of(const Inventory& inv, ItemId gun) {
    if (gun == kInvalidItem) return -1;
    int any = -1;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.item != gun || s.count == 0) continue;
        if (charge_of(s) > 0) return i;
        if (any < 0) any = i;
    }
    return any;
}

bool gun_loaded(const Inventory& inv, ItemId gun) {
    const RangedDef* def = ranged_for_item(gun);
    if (def == nullptr || ranged_is_thrown(gun)) return false;
    const int at = gun_slot_of(inv, gun);
    return (at >= 0 && charge_of(inv.slots[at]) > 0) || ammo_for(inv, *def);
}

ItemId loaded_gun(const Inventory& inv, const Equipped* eq) {
    if (eq == nullptr) {
        const ItemId gun = equipped_ranged(inv, nullptr);
        return gun_loaded(inv, gun) ? gun : kInvalidItem;
    }
    for (int h = 0; h < 2; ++h) {
        const int at = equipped_index(inv, *eq, hand_slot(h == 1));
        if (at < 0) continue;
        const ItemId gun = inv.slots[at].item;
        const RangedDef* def = ranged_for_item(gun);
        if (def == nullptr || ranged_is_thrown(gun)) continue;
        if (charge_of(inv.slots[at]) > 0 || ammo_for(inv, *def)) return gun;
    }
    return kInvalidItem;
}

std::uint32_t ranged_step(Registry& reg, NpcPool& pool, LayerId layer,
                          float dt, std::uint64_t tick,
                          const GravityField* gravity, BoiTally* boi,
                          NoiseField* noise) {
    const GravityFrame gf = steer_frame_of(gravity);
    struct Shot {
        Entity shooter;
        vec3 eye;
        vec3 dir;
        std::int16_t dmg;
        float speedMps;
        ActionId action;
        LightId light;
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
        int gunAt[2] = {-1, -1};
        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            if (eqp) {
                const ItemId hi = equipped_hand(inv, *eqp, hIdx == 1);
                if (ranged_for_item(hi) && !ranged_is_thrown(hi)) {
                    guns[hIdx] = hi;
                    gunAt[hIdx] = equipped_index(inv, *eqp, hand_slot(hIdx == 1));
                }
            } else if (hIdx == 0) {
                guns[0] = equipped_ranged(inv, nullptr);
                gunAt[0] = gun_slot_of(inv, guns[0]);
            }
        }
        PlayerRanged* prp = reg.try_get<PlayerRanged>(shooter);
        if (guns[0] == kInvalidItem && guns[1] == kInvalidItem &&
            (prp == nullptr || (prp->hand[0].weapon == kInvalidItem &&
                                prp->hand[1].weapon == kInvalidItem)))
            continue;
        PlayerRanged& pr = prp != nullptr ? *prp : reg.emplace<PlayerRanged>(shooter);

        Acting& act = reg.get_or_emplace<Acting>(shooter);

        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            GunHand& gh = pr.hand[hIdx];
            const ActSlot hs = hIdx == 1 ? ActSlot::HandR : ActSlot::HandL;
            const ItemId gun = guns[hIdx];
            if (gh.weapon != gun) {
                gh.weapon = gun;
                break_action(act, hs, kBreakHand, tick);
            }
            const RangedDef* def = ranged_for_item(gun);
            if (!def || gun == kInvalidItem || gunAt[hIdx] < 0) continue;
            ItemSlot& gs = inv.slots[gunAt[hIdx]];
            const ActPurse purse{.carrier = &gs, .bag = &inv};
            if (act_slot(act, hs).action == kActReload)
                (void)acting_take_apply(act, hs, tick, purse);
            if (acting_busy(act, hs, tick)) continue;

            if (charge_of(gs) == 0) {
                if (!act_start(act, kActReload,
                               ActCarrier{.windupMs = def->reloadMs, .item = gun,
                                          .right = hIdx == 1},
                               tick, purse) &&
                    noise != nullptr) {
                    const HandTrigger* ht = reg.try_get<const HandTrigger>(shooter);
                    const std::uint8_t bit = static_cast<std::uint8_t>(1u << hIdx);
                    if (ht != nullptr &&
                        ht->tick == static_cast<std::uint32_t>(tick) &&
                        (ht->sockets & bit) != 0u && (ht->held & bit) == 0u) {
                        noise_publish(*noise, layer, tr.pos,
                                      sound_noise(SoundRow::DryFire),
                                      noise_actor_token(static_cast<std::uint32_t>(
                                          entt::to_integral(shooter))));
                    }
                }
                continue;
            }

            if (!hand_triggered(reg, shooter, tick, hIdx)) continue;

            const Look* look = reg.try_get<Look>(shooter);
            if (look == nullptr) continue;
            const AABB* box = reg.try_get<const AABB>(shooter);
            const vec3 eye = box != nullptr ? body_eye(tr.pos, box->half, gf) : tr.pos;
            const vec3 fwd = look->dir;

            float spread = static_cast<float>(def->spreadE4) * 1e-4f;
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

            const std::uint32_t cd =
                (static_cast<std::uint32_t>(def->cooldownMs) *
                 body_e3(reg, shooter, Quantity::Cooldown, tick)) / 1000u;
            const std::uint16_t rcd =
                static_cast<std::uint16_t>(cd > 65535u ? 65535u : (cd < 1u ? 1u : cd));
            if (!act_start(act, def->action,
                           ActCarrier{.lenMs = rcd, .item = gun, .right = hIdx == 1},
                           tick, purse))
                continue;

            std::uint32_t seed = static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^
                                 static_cast<std::uint32_t>(
                                     entt::to_integral(shooter)) ^
                                 (hIdx != 0 ? 0xB16B00B5u : 0u);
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
                                     proj_speed_mps(def->projSpeedDmps), def->action,
                                     static_cast<LightId>(item_flight_light(def->ammo))});
            }

            ++pr.shots;
            ++fired;
            if (boi != nullptr && dec == Decider::Resident) ++boi->shots;
        }
    }
    for (const Shot& sh : shots)
        spawn_projectile_dir(reg, layer, sh.eye, sh.dir, sh.dmg, sh.speedMps,
                             sh.shooter, sh.action, sh.light);
    return fired;
}

std::uint32_t player_throw_step(Registry& reg, NpcPool& pool, LayerId layer,
                                bool wantL, bool wantR, bool wantBag,
                                std::uint64_t tick, const GravityField* gravity) {
    const GravityFrame gf = steer_frame_of(gravity);
    Entity thrower = entt::null;
    for (auto e : reg.view<const Controller, const Transform>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        thrower = e;
        break;
    }
    if (thrower == entt::null) return 0;
    if (!wantL && !wantR && !wantBag) return 0;
    const Look* look = reg.try_get<const Look>(thrower);
    if (look == nullptr) return 0;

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
        if (acting_busy(act, hs, tick)) continue;
        ItemId item = isR ? eqThrownR : eqThrownL;
        if (item == kInvalidItem && !isR && wantBag && eqThrownR == kInvalidItem)
            item = equipped_throwable(inv);
        const RangedDef* def = ranged_for_item(item);
        if (!def || !ranged_is_thrown_prop(*def)) continue;

        ItemSlot* from = nullptr;
        for (ItemSlot& sl : inv.slots)
            if (sl.item == item && sl.count > 0) {
                from = &sl;
                break;
            }
        if (!act_start(act, def->action,
                       ActCarrier{.lenMs = def->cooldownMs, .item = item, .right = isR},
                       tick, ActPurse{.carrier = from, .bag = &inv}))
            continue;

        const Transform& tr = reg.get<const Transform>(thrower);
        const AABB* box = reg.try_get<const AABB>(thrower);
        const vec3 eye = box != nullptr ? body_eye(tr.pos, box->half, gf) : tr.pos;
        const vec3 dir = look->dir;
        spawn_grenade(reg, layer, eye, dir,
                      static_cast<PropId>(def->thrownPropId),
                      proj_speed_mps(def->projSpeedDmps), thrower,
                      static_cast<std::uint16_t>(def->fuseDs) * 100u, tick,
                      static_cast<std::uint8_t>(kActionChannel[def->action]));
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
    return anchor_loaded(reg, self, body_hand_node(reg, self, hand != 0 ? 1 : 0));
}

std::uint32_t swing_step(Registry& reg, NpcPool& pool, EventBus* bus,
                         LayerId layer, std::uint64_t tick, const MacroGrid* grid,
                         CarveProposalQueue* carves,
                         ParticleBurstQueue* particles,
                         const GravityField* gravity, BoiTally* boi,
                         const StainSink* stain, SwingLog* log,
                         NoiseField* noise,
                         std::vector<std::uint32_t>* dirtyCells) {
    const GravityFrame gf = steer_frame_of(gravity);
    (void)reg.storage<Acting>();
    (void)reg.storage<Dead>();
    const HitSinks sinks{bus, stain != nullptr ? stain->world : nullptr, dirtyCells, carves,
                         particles, noise, gravity, boi, layer};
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
            std::uint8_t weaponCond = 255;
            if (inv && selfEq && heldWeapon != kInvalidItem) {
                const int wi = equipped_index(*inv, *selfEq, hand_slot(right));
                if (wi >= 0) weaponCond = wear255(heldWeapon, inv->slots[wi].charge);
            }
            std::int16_t swingDmg = static_cast<std::int16_t>(wp->dmg);
            std::uint16_t swingCd = wp->cooldownMs;
            if (rs != nullptr) {
                swingDmg = melee_damage(*rs, heldWeapon, static_cast<std::int16_t>(wp->dmg),
                                        body_e3(reg, self, Quantity::Melee, tick));
                const std::uint32_t allE3 = body_e3(reg, self, Quantity::Cooldown, tick);
                const std::uint32_t heavyE3 = heavy_cooldown_e3(
                    body_e3(reg, self, Quantity::Heavycooldown, tick), wp->cooldownMs);
                const std::uint32_t cd =
                    (static_cast<std::uint32_t>(wp->cooldownMs) * allE3 * heavyE3) / 1000000u;
                swingCd = static_cast<std::uint16_t>(cd > 65535u ? 65535u : (cd < 1u ? 1u : cd));
            }
            swingDmg = wear_damage_scale(swingDmg, weaponCond);
            const float reach = melee_reach(*wp);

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
            Entity pinProp = entt::null;
            Entity struckProp = entt::null;
            vec3 struckAt{0.0f, 0.0f, 0.0f};
            if (best == entt::null) {
                if (grid == nullptr || sinks.world == nullptr) continue;
                const vec3 to{eye.x + fwd.x * reach, eye.y + fwd.y * reach,
                              eye.z + fwd.z * reach};
                const vec3 seg = to - eye;
                const bool hitSolid = solid_march(reg, *grid, layer, eye, to, wall, pinProp);
                if (!(hitSolid && wall.axis < 0)) {
                    float propD2 = kProjHitRadius * kProjHitRadius;
                    for_each_struck_prop(reg, layer, [&](Entity p, const vec3& at) {
                        vec3 hitPos{};
                        float d2 = 0.0f;
                        if (!segment_touches(reg, *grid, layer, p, eye, seg,
                                             hitSolid ? wall.t : 1.0f, hitSolid, at, hitPos,
                                             d2) ||
                            d2 > propD2)
                            return;
                        propD2 = d2;
                        struckProp = p;
                        struckAt = hitPos;
                    });
                }
                if (struckProp == entt::null && !hitSolid) continue;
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
            const ItemId held = (inv && selfEq) ? equipped_hand(*inv, *selfEq, right)
                                                : kInvalidItem;
            const int heldAt =
                held != kInvalidItem ? equipped_index(*inv, *selfEq, hand_slot(right)) : -1;
            if (!act_start(act, wp->action,
                           ActCarrier{.lenMs = swingCd, .item = held, .right = right}, tick,
                           ActPurse{.carrier = heldAt >= 0 ? &inv->slots[heldAt] : nullptr,
                                    .bag = inv}))
                continue;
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
                const std::uint32_t seed =
                    static_cast<std::uint32_t>(tick) ^
                    static_cast<std::uint32_t>(entt::to_integral(self));
                const vec3 swingVel = fwd * 8.0f;
                bool struck = false;
                if (struckProp != entt::null) {
                    struck = land_struck_prop(reg, sinks, struckProp, struckAt, swingVel, swingDmg,
                                              kHandStrike, self, seed);
                } else if (wall.pinned) {
                    struck = land_pinned_prop(reg, sinks, pinProp, swingVel, swingDmg,
                                              kHandStrike, self, seed);
                } else {
                    const CellType mat = sub_material_at(*sinks.world, wall.cx, wall.cy,
                                                         wall.cz, wall.sx, wall.sy, wall.sz);
                    struck = land_matter(
                        sinks, MatterHit{atom_centre(wall), hit_normal(wall), swingVel, mat, swingDmg},
                        kHandStrike, static_cast<std::uint32_t>(tick), seed, self);
                }
                if (struck) ++landed;
                continue;
            }

            const DamageResult r =
                act_land(reg, pool, wp->action, best, swingDmg, self,
                         LandCtx{grid, particles, gravity, stain, tick, boi, bus, bestPos, noise})
                    .dmg;
            if (note != nullptr) {
                note->dmg = r.applied;
                note->lethal = r.lethal;
            }
            if (r.hit) ++landed;
        }
    }
    return landed;
}




namespace {

void body_cells_harm(const std::uint32_t* harm, const std::uint32_t* level,
                     const vec3& pos, const vec3& half, float& outDose,
                     std::uint8_t& outCh, bool& outGas) {
    outDose = 0.0f;
    outCh = kNoMatDamageChannel;
    outGas = false;
    const int cx0 = cell_coord(pos.x - half.x), cx1 = cell_coord(pos.x + half.x);
    const int cy0 = cell_coord(pos.y - half.y), cy1 = cell_coord(pos.y + half.y);
    const int cz0 = cell_coord(pos.z - half.z), cz1 = cell_coord(pos.z + half.z);
    for (int cz = cz0; cz <= cz1 && cz <= cz0 + 1; ++cz)
        for (int cy = cy0; cy <= cy1 && cy <= cy0 + 1; ++cy)
            for (int cx = cx0; cx <= cx1 && cx <= cx0 + 1; ++cx) {
                const std::size_t ci =
                    macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
                const std::uint32_t h = harm[ci];
                const float dose = medium_harm_dose(h);
                if (dose > outDose) {
                    outDose = dose;
                    outCh = medium_harm_channel(h);
                    outGas = level != nullptr &&
                             (level[ci] >> 16) > (level[ci] & 0xFFFFu);
                }
            }
}

}

std::uint32_t material_damage_step(Registry& reg, NpcPool& pool,
                                   const LevelStack& stack, LayerId layer,
                                   float dt, ParticleBurstQueue* particles,
                                   NoiseField* noise) {
    if (dt <= 0.0f || layer >= stack.size()) return 0;

    const World& w = stack.layer(layer);
    const std::uint32_t* harm = medium_harm_data(w);
    const std::uint32_t* level = medium_level_data(w);

    struct BodyHit {
        Entity e;
        vec3 pos;
        float dose;
        std::uint8_t ch;
        bool gas;
    };
    static thread_local std::vector<BodyHit> hits;
    static thread_local std::vector<Entity> clearList;
    hits.clear();
    clearList.clear();

    auto consider = [&](Entity e) {
        if (reg.any_of<Dead, GodMode, Corpse>(e)) return;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) return;
        const AABB* box = reg.try_get<const AABB>(e);
        const vec3 half = box ? box->half : vec3{0.4f, 0.4f, 0.9f};
        float dose = 0.0f;
        std::uint8_t ch = kNoMatDamageChannel;
        bool gas = false;
        if (harm != nullptr) body_cells_harm(harm, level, tr.pos, half, dose, ch, gas);
        if (dose > 0.0f && ch < kDamageChannels)
            hits.push_back(BodyHit{e, tr.pos, dose, ch, gas});
        else if (reg.all_of<MatterExposure>(e))
            clearList.push_back(e);
    };
    for (auto e : reg.view<const NpcRef, const Transform>()) consider(e);
    for (auto e : reg.view<const MobRef, const Transform>(entt::exclude<NpcRef>))
        consider(e);

    for (Entity e : clearList) reg.remove<MatterExposure>(e);

    constexpr float kPulseDt = 0.25f;
    constexpr float kGasCoughCdS = 2.5f;
    constexpr std::uint32_t kMaxCoughsPerTick = 2u;
    std::uint32_t hurt = 0;
    std::uint32_t coughsThisTick = 0;
    for (const BodyHit& h : hits) {
        if (!reg.valid(h.e) || reg.all_of<Dead>(h.e)) continue;
        MatterExposure& exp = reg.get_or_emplace<MatterExposure>(h.e);
        exp.channel = h.ch;
        exp.gas = h.gas;
        const DamageChannel ch = static_cast<DamageChannel>(h.ch);
        if (exp.coughCd > 0.0f) exp.coughCd = std::max(0.0f, exp.coughCd - dt);
        exp.debt += h.dose * dt *
                    armour_keep(reg, h.e, ch, &pool,
                                h.gas ? FormRole::Sense : FormRole::Count);
        exp.elapsed += dt;
        if (exp.debt < 1.0f || (exp.elapsed < kPulseDt && dt < kPulseDt))
            continue;

        float whole = std::floor(exp.debt);
        exp.debt -= whole;
        exp.elapsed = 0.0f;
        if (whole > 32767.0f) whole = 32767.0f;
        const std::int16_t dmg = static_cast<std::int16_t>(whole);
        if (dmg <= 0) continue;

        const DamageResult r = apply_damage(
            reg, pool, h.e, dmg, ch, kWorldActor, &w.grid(), particles,
            &w.gravity(), kDmgPremitigated, nullptr, kNoTick, noise);
        if (r.applied > 0) {
            ++hurt;
            if (!r.lethal && noise != nullptr &&
                ch == DamageChannel::Chemistry && h.gas &&
                exp.coughCd <= 0.0f && reg.all_of<NpcRef>(h.e)) {
                const std::uint32_t tok = static_cast<std::uint32_t>(
                    entt::to_integral(h.e));
                if (coughsThisTick < kMaxCoughsPerTick) {
                    noise_publish(*noise, layer, h.pos,
                                  sound_noise(SoundRow::GasCough),
                                  noise_actor_token(tok));
                    exp.coughCd = kGasCoughCdS;
                    ++coughsThisTick;
                } else {
                    exp.coughCd = 0.35f + 0.15f * static_cast<float>(
                                                      hash_u32(tok) % 7u);
                }
            }
        }
    }
    return hurt;
}

}
