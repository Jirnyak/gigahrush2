#include "game/projectile.h"

#include <cmath>
#include <limits>

#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/charge.h"
#include "game/hit_layer.h"
#include "game/land.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/material_props.h"

namespace giga::game {

namespace {

// лист ставня: мягче пуля входит, а не скользит
constexpr std::uint16_t kRicochetMinHardness = 128;
// бетон, кг/м³: край «камень»
constexpr float kRicochetStoneDensity = 2400.0f;
// сталь, кг/м³: край «металл»
constexpr float kRicochetSteelDensity = 7800.0f;

float ricochet_steel(CellType mat) {
    return clamp01((kMatDensity[mat] - kRicochetStoneDensity) /
                   (kRicochetSteelDensity - kRicochetStoneDensity));
}

}

void spawn_projectile(Registry& reg, const MacroGrid& grid, LayerId layer,
                      const vec3& from, const vec3& to, float kg,
                      float speedMps, Entity source, ActionId action,
                      std::uint8_t projType, const GravityField* gravity) {
    if (action >= kActionCount || !vec3_finite(from) || !vec3_finite(to)) return;
    float speed = (std::isfinite(speedMps) && speedMps >= 1.0f) ? speedMps : 12.0f;

    vec3 up{0.0f, 0.0f, 1.0f};
    float gMag = 0.0f;
    const vec3 g = gravity->at(from);
    const float gLen = length(g);
    if (std::isfinite(gLen) && gLen > 1e-6f) {
        up = g * (-1.0f / gLen);
        gMag = gLen;
    }

    const vec3 delta{wrap_delta_f(from.x, to.x, kWorldExtent),
                     wrap_delta_f(from.y, to.y, kWorldExtent),
                     wrap_delta_f(from.z, to.z, kWorldExtent)};
    const float dUp = dot(delta, up);
    const vec3 across = delta - up * dUp;
    const float flat = length(across);

    const vec3 fwd = (flat >= 1e-3f) ? across * (1.0f / flat)
                                     : (dUp >= 0.0f ? up : up * -1.0f);
    // For steep shots (|dUp| > flat), derive flight time from 3D range and
    // scale horizontal velocity down so vertical speed cannot spike to >2 km/s.
    const vec3 muzzle = from;
    const float out = shot_birth(reg, grid, layer, source, muzzle, fwd);
    const bool steep = std::abs(dUp) > flat;
    const float dist3 = std::sqrt(flat * flat + dUp * dUp);
    const float travel = (steep ? dist3 : flat) - out;
    const float tof = (travel > 0.1f ? travel : 0.1f) / speed;
    const float vHoriz = steep ? (flat / tof) : speed;
    const float vUp = dUp / tof + 0.5f * gMag * tof;
    const vec3 v0 = fwd * vHoriz + up * vUp;
    if (!vec3_finite(v0)) return;

    Entity e = reg.create();
    Transform tr;
    const vec3 launch = v0 * (1.0f / length(v0));
    tr.pos = wrap_pos(muzzle + launch * shot_birth(reg, grid, layer, source, muzzle, launch),
                      kWorldExtent);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{v0});
    reg.emplace<Mass>(e, Mass{kg});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    // projectile_step owns this entity's motion; keep physics_step off it.
    reg.emplace<SelfIntegrating>(e);
    const bool web = static_cast<ProjType>(projType) == ProjType::Web;
    reg.emplace<Renderable>(e, Renderable{web ? vec3{0.72f, 0.86f, 0.74f}
                                              : vec3{1.00f, 0.95f, 0.70f}});
    reg.emplace<Projectile>(e, Projectile{source, kProjTtlMs, projType, action, kNoLight});
}

void spawn_projectile_dir(Registry& reg, const MacroGrid& grid, LayerId layer,
                          const vec3& from, const vec3& dir, float kg,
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
    tr.pos = wrap_pos(from + u * shot_birth(reg, grid, layer, source, from, u), kWorldExtent);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e, Velocity{vec3{dir.x * inv * speed,
                                           dir.y * inv * speed,
                                           dir.z * inv * speed}});
    reg.emplace<Mass>(e, Mass{kg});
    reg.emplace<AABB>(e, AABB{vec3{0.10f, 0.10f, 0.10f}});
    // projectile_step owns this entity's motion; keep physics_step off it.
    reg.emplace<SelfIntegrating>(e);
    reg.emplace<Renderable>(e, Renderable{vec3{1.00f, 0.95f, 0.70f}});
    reg.emplace<Projectile>(
        e, Projectile{source, kProjTtlMs,
                      static_cast<std::uint8_t>(ProjType::Bullet), action, light});
}

Entity spawn_grenade(Registry& reg, LayerId layer, const Frame& at, PropId prop,
                     const vec3& vel, Entity source, std::uint16_t fuseMs,
                     std::uint64_t tick, std::uint8_t channel) {
    // wrapf делает из NaN ноль: после заворота испорченное место уже не отличить от угла мира
    if (!prop_valid(prop) || !vec3_finite(at.pos)) return entt::null;
    const vec3 pos =
        wrap_pos(at.pos + quat_rotate(at.q, prop_grip_centre(prop_def(prop))), kWorldExtent);
    const Entity e =
        spawn_prop_body(reg, layer, BodyState{.pos = pos, .q = at.q, .v = vel}, prop, 0.0f);
    if (e != entt::null && fuseMs > 0) {
        const std::uint64_t fuseTicks =
            (static_cast<std::uint64_t>(fuseMs) * kSimHz + 999u) / 1000u;
        const std::uint64_t maxTick = std::numeric_limits<std::uint64_t>::max();
        const std::uint64_t atTick =
            fuseTicks > maxTick - tick ? maxTick : tick + fuseTicks;
        reg.emplace<ChargeArmed>(e, ChargeArmed{atTick, source, channel});
    }
    return e;
}

void projectile_step(Registry& reg, NpcPool& pool, EventBus& bus, LevelStack& stack,
                     LayerId layer, float dt, std::uint64_t tick, CarveProposalQueue* carves,
                     ParticleBurstQueue* particles, NoiseField* noise,
                     std::vector<std::uint32_t>* dirtyCells) {
    if (!stack.valid(layer)) return;
    const MacroGrid& grid = stack.layer(layer).grid();

    const std::uint16_t elapsedMs =
        static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);

    // Same two-phase discipline as the attack step, for the same reason:
    // apply_damage can create the Dead pool and dangle a live view.
    struct Hit {
        Entity proj;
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
        float kg = 0.0f;
        Entity seg = entt::null;
        std::uint8_t part = 0;
    };
    static thread_local std::vector<Hit> resolved;
    resolved.clear();

    const HitSinks sinks{&bus, &stack.layer(layer), dirtyCells, carves, particles, noise,
                         &stack.layer(layer).gravity(), layer};
    for (auto e : reg.view<Projectile, Transform, Velocity>()) {
        Transform& tr = reg.get<Transform>(e);
        if (tr.layer != layer) continue;
        Projectile& p = reg.get<Projectile>(e);
        Velocity& v = reg.get<Velocity>(e);
        const Mass* pm = reg.try_get<const Mass>(e);
        const float kg = pm != nullptr ? pm->kg : 0.0f;

        if (p.ttlMs > elapsedMs)
            p.ttlMs = static_cast<std::uint16_t>(p.ttlMs - elapsedMs);
        else
            p.ttlMs = 0;

        v.v = v.v + stack.layer(layer).gravity().at(tr.pos) * dt;
        const vec3 prevPos = tr.pos;
        // непрерывные координаты, обернёт финал
        const vec3 to = prevPos + v.v * dt;
        tr.pos.x = wrapf(to.x, kWorldExtent);
        tr.pos.y = wrapf(to.y, kWorldExtent);
        tr.pos.z = wrapf(to.z, kWorldExtent);

        if (p.ttlMs == 0) {
            resolved.push_back(
                Hit{e, p.source});
            continue;
        }

        SubRayHit sub;
        Entity pinProp = entt::null;
        const bool hitWall =
            solid_march(reg, grid, layer, prevPos, to, sub, pinProp, RaySees::Strike);

        if (hitWall && sub.struck) {
            const vec3 stopP = prevPos + (to - prevPos) * sub.t;
            const StrikeHit body = strike_owner(reg, grid, sub, stopP);
            tr.pos = wrap_pos(stopP, kWorldExtent);
            Hit h{e, p.source, body.owner, p.proj, p.action};
            h.kg = kg;
            h.impactPos = tr.pos;
            h.hitNormal = hit_normal(sub);
            h.seg = body.body;
            h.part = body.part;
            h.vel = v.v;
            resolved.push_back(h);
            continue;
        }

        if (hitWall && sub.pinned) {
            const vec3 stopP = prevPos + (to - prevPos) * sub.t;
            tr.pos.x = wrapf(stopP.x, kWorldExtent);
            tr.pos.y = wrapf(stopP.y, kWorldExtent);
            tr.pos.z = wrapf(stopP.z, kWorldExtent);
            Hit h{e, p.source, pinProp, p.proj, p.action};
            h.kg = kg;
            h.onPin = true;
            h.impactPos = tr.pos;
            h.hitNormal = hit_normal(sub);
            h.vel = v.v;
            resolved.push_back(h);
            continue;
        }
        if (hitWall) {
            // Материал — честный, у ПОПАВШЕГО субвокселя (sub_material_at
            // читает страницу смешанной клетки), не у клетки целиком.
            const CellType mat =
                sub_material_at(stack.layer(layer), sub.cx, sub.cy, sub.cz,
                                sub.sx, sub.sy, sub.sz);
            const float spd = length(v.v);
            const bool bullet =
                static_cast<ProjType>(p.proj) == ProjType::Bullet && kg > 0.0f;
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
                    const float spent = 0.5f * kg * (spd * spd - dot(v.v, v.v));
                    // Точка контакта + отжим от грани, чтобы следующий шаг
                    // спрашивал воздух, а не тот же субвоксель.
                    vec3 hitP = prevPos + (to - prevPos) * sub.t;
                    vec_axis(hitP, sub.axis) += vec_axis(n, sub.axis) * 0.02f;
                    tr.pos.x = wrapf(hitP.x, kWorldExtent);
                    tr.pos.y = wrapf(hitP.y, kWorldExtent);
                    tr.pos.z = wrapf(hitP.z, kWorldExtent);
                    const std::uint32_t rseed =
                        static_cast<std::uint32_t>(tick) ^
                        static_cast<std::uint32_t>(entt::to_integral(e));
                    carves->push(tr.pos.x, tr.pos.y, tr.pos.z, spent, rseed);
                    strike_noise(sinks, tr.pos, mat, spent, p.source);
                    continue;
                }
            }
            // Пуля гибнет о материю — В ТОЧКЕ КОНТАКТА, не в конце шага: и
            // трассер, и труп сущности остаются у стены, а не внутри неё.
            const vec3 stopP = prevPos + (to - prevPos) * sub.t;
            tr.pos.x = wrapf(stopP.x, kWorldExtent);
            tr.pos.y = wrapf(stopP.y, kWorldExtent);
            tr.pos.z = wrapf(stopP.z, kWorldExtent);
            Hit h{e, p.source};
            h.kg = kg;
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

    for (const Hit& h : resolved) {
        const std::uint32_t seed = static_cast<std::uint32_t>(tick) ^
                                   static_cast<std::uint32_t>(entt::to_integral(h.proj));
        const bool alive = h.other != entt::null && reg.valid(h.other);
        const Entity struck = h.onPin ? h.other
                              : (alive && !living(reg, h.other)) ? h.seg
                                                                 : h.other;
        const Contact c = contact(reg, h.kg, h.vel, struck);
        const MatterHit thing{h.impactPos, h.hitNormal, h.vel, kCellAir, c.energy};
        if (h.onPin) {
            land_thing(reg, sinks, h.other, h.other, thing, c.push, h.source, seed);
        } else if (alive && !living(reg, h.other)) {
            land_thing(reg, sinks, h.seg, h.other, thing, c.push, h.source, seed);
        } else if (alive) {
            const LandCtx land{particles, &stack.layer(layer).gravity(), tick, &bus,
                               h.impactPos, noise, h.part};
            (void)act_land(reg, pool, h.action, h.other, hp_of_energy(c.energy), h.source, land);
            impulse_at(reg, h.other, c.push, h.impactPos, h.part);
        } else if (h.onWall && static_cast<ProjType>(h.projType) != ProjType::Web &&
                   h.kg > 0.0f) {
            land_matter(sinks,
                        MatterHit{h.impactPos, h.hitNormal, h.vel, h.hitMat, c.energy},
                        static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^
                            static_cast<std::uint32_t>(entt::to_integral(h.proj)),
                        h.source);
        }
        if (reg.valid(h.proj)) reg.destroy(h.proj);
    }
}

}
