#include "game/blast.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/body_sheet.h"
#include "game/charge.h"
#include "game/hit_layer.h"
#include "game/land.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/world.h"

namespace giga::game {

static void detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
                     const vec3& at, float chargeKg, float blastMps,
                     Entity source, DamageChannel channel, std::uint64_t tick,
                     std::uint32_t seedSalt, CarveProposalQueue* carves,
                     ParticleBurstQueue* particles);

// Фитили. Сбор — потом взрыв: detonate() зовёт apply_damage, а тот
// emplace'ит Dead и может переаллоцировать пулы под view.
void charge_step(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
                 std::uint64_t tick, CarveProposalQueue* carves, ParticleBurstQueue* particles,
                 NoiseField* noise, EventBus* bus, std::vector<std::uint32_t>* dirtyCells) {
    struct Boom {
        Entity e;
        vec3 at;
        float fillKg;
        float blastMps;
        Entity src;
        std::uint8_t ch;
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
        std::uint16_t atoms = 0;
        std::uint8_t fillMat = 0;
        float fillKg = 0.0f, blastMps = 0.0f;
        if (const PropOf* po = reg.try_get<const PropOf>(e);
            po != nullptr && prop_valid(po->id)) {
            const PropDef& pd = prop_def(po->id);
            blastMps = prop_blast_mps(pd);
            fillKg = static_cast<float>(pd.fillG) * 0.001f;
            fillMat = pd.fillMatId;
            atoms = prop_fill_atoms(pd);
        }
        due.push_back(Boom{e, tr.pos, fillKg, blastMps, arm.source, arm.channel, fillMat,
                           atoms});
    }
    for (const Entity e : spared) reg.remove<ChargeArmed>(e);
    for (const Boom& b : due) {
        const std::uint32_t seed =
            static_cast<std::uint32_t>(entt::to_integral(b.e));
        World* w = stack.valid(layer) ? &stack.layer(layer) : nullptr;
        const bool explosive = b.blastMps > 0.0f && b.fillKg > 0.0f;
        if (explosive) {
            const std::uint8_t carvesBefore = carves->count;
            detonate(reg, pool, stack, layer, b.at, b.fillKg, b.blastMps, b.src,
                     static_cast<DamageChannel>(b.ch), tick, seed, carves, particles);
            const std::uint32_t actorTok = noise_actor_token(
                static_cast<std::uint32_t>(entt::to_integral(b.src)));
            if (b.fillMatId < kMaterialStepCount)
                noise_publish(*noise, layer, b.at,
                              sound_noise_energy(kMaterialBlast[b.fillMatId],
                                                 0.5f * b.fillKg * b.blastMps * b.blastMps),
                              actorTok);
            if (carves->count > carvesBefore)
                noise_publish(*noise, layer, b.at,
                              sound_noise(SoundRow::BlastDebris), actorTok);
            const CellType prod =
                b.fillAtoms > 0 && b.fillMatId != 0
                    ? material_blast_product(b.fillMatId)
                    : kCellAir;
            if (prod != kCellAir) {
                if (carves->count > carvesBefore) {
                    CarveProposal& pr = carves->items[carves->count - 1u];
                    pr.pourMat = prod;
                    pr.pourAtoms = b.fillAtoms;
                } else if (w != nullptr) {
                    (void)pour_matter(*w, b.at, prod, b.fillAtoms, *dirtyCells);
                }
            }
        }
        if (reg.valid(b.e)) {
            if (reg.all_of<PropOf>(b.e)) {
                forget_holdings(reg, b.e);
                // Черепки — против гравитации слоя ([AGENTS.md]: never assume −Z).
                const vec3 up = w ? w->gravity().at(b.at) * -1.0f : vec3{};
                destroy_prop(reg, explosive ? nullptr : w, b.e,
                             up, *bus, particles,
                             explosive ? nullptr : dirtyCells, seed);
            } else {
                reg.destroy(b.e);
            }
        }
    }
}

static void detonate(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
              const vec3& at, float chargeKg, float blastMps,
              Entity source, DamageChannel channel, std::uint64_t tick,
              std::uint32_t seedSalt, CarveProposalQueue* carves,
              ParticleBurstQueue* particles) {
    const float energy = 0.5f * chargeKg * blastMps * blastMps;
    if (!stack.valid(layer) || !(energy > 0.0f)) return;
    const MacroGrid& grid = stack.layer(layer).grid();

    struct Caught { Entity e; std::int16_t hp; vec3 pos; std::uint8_t part; };
    const float blastMomentum = chargeKg * blastMps;
    constexpr float kAtomArea = kVoxelSize * kVoxelSize;
    static thread_local std::vector<Caught> caught;
    static thread_local std::vector<std::uint32_t> touched;
    caught.clear();
    const Entity blastProp = pinned_prop_at(reg, grid, layer, at);
    auto sweep = [&](Entity cand, const vec3& cp) {
        const HitStamp* stamp = reg.try_get<const HitStamp>(cand);
        if (stamp == nullptr || stamp->layer != layer || stamp->count == 0) return;
        float reach = 0.0f;
        float area = 0.0f;
        for (std::uint8_t i = 0; i < stamp->count; ++i) {
            const AtomRange& r = stamp->part[i];
            const float nx = static_cast<float>(r.g1[0] - r.g0[0] + 1) * kVoxelSize;
            const float ny = static_cast<float>(r.g1[1] - r.g0[1] + 1) * kVoxelSize;
            const float nz = static_cast<float>(r.g1[2] - r.g0[2] + 1) * kVoxelSize;
            area += nx * ny + ny * nz + nx * nz;
            const vec3 mid{0.5f * static_cast<float>(r.g0[0] + r.g1[0] + 1) * kVoxelSize,
                           0.5f * static_cast<float>(r.g0[1] + r.g1[1] + 1) * kVoxelSize,
                           0.5f * static_cast<float>(r.g0[2] + r.g1[2] + 1) * kVoxelSize};
            reach = std::max(reach, length(wrap_delta3(cp, mid, kWorldExtent)) +
                                        0.5f * length(vec3{nx, ny, nz}));
        }
        const float near = std::max(length(wrap_delta3(at, cp, kWorldExtent)) - reach, kVoxelSize);
        if (hp_of_energy(energy * std::min(1.0f, area / (4.0f * std::numbers::pi_v<float> *
                                                         near * near))) < 1)
            return;
        bool seen = false;
        for (std::uint8_t i = 0; i < stamp->count && !seen; ++i) {
            const AtomRange& r = stamp->part[i];
            const vec3 mid{0.5f * static_cast<float>(r.g0[0] + r.g1[0] + 1) * kVoxelSize,
                           0.5f * static_cast<float>(r.g0[1] + r.g1[1] + 1) * kVoxelSize,
                           0.5f * static_cast<float>(r.g0[2] + r.g1[2] + 1) * kVoxelSize};
            const vec3 seg = wrap_delta3(at, mid, kWorldExtent);
            const float len = length(seg);
            const vec3 u = len > 1e-4f ? seg * (1.0f / len) : vec3{0.0f, 0.0f, 1.0f};
            const vec3 from = len > kVoxelSize * 1.05f ? at + u * (kVoxelSize * 1.05f) : at;
            const vec3 to = at + u * (len + kVoxelSize);
            SubRayHit ray;
            Entity pin = entt::null;
            seen = solid_march(reg, grid, layer, from, to, ray, pin, RaySees::Strike, blastProp) &&
                   ray.struck &&
                   strike_owner(reg, grid, ray, from + (to - from) * ray.t).owner == cand;
        }
        if (!seen) return;
        touched.clear();
        float share = 0.0f;
        float best = 0.0f;
        vec3 woundAt = cp;
        std::uint8_t woundPart = 0;
        for (std::uint8_t i = 0; i < stamp->count; ++i) {
            const AtomRange& r = stamp->part[i];
            for (int gz = r.g0[2]; gz <= r.g1[2]; ++gz)
                for (int gy = r.g0[1]; gy <= r.g1[1]; ++gy)
                    for (int gx = r.g0[0]; gx <= r.g1[0]; ++gx) {
                        const vec3 atomC{(static_cast<float>(gx) + 0.5f) * kVoxelSize,
                                         (static_cast<float>(gy) + 0.5f) * kVoxelSize,
                                         (static_cast<float>(gz) + 0.5f) * kVoxelSize};
                        const vec3 seg = wrap_delta3(at, atomC, kWorldExtent);
                        const float len = length(seg);
                        if (!(len > 1e-4f)) continue;
                        const vec3 u = seg * (1.0f / len);
                        const vec3 from =
                            len > kVoxelSize * 1.05f ? at + u * (kVoxelSize * 1.05f) : at;
                        const vec3 to = at + u * (len + 0.5f * kVoxelSize);
                        SubRayHit ray;
                        Entity pin = entt::null;
                        if (!solid_march(reg, grid, layer, from, to, ray, pin, RaySees::Strike,
                                         blastProp) ||
                            !ray.struck)
                            continue;
                        const vec3 hitAt = from + (to - from) * ray.t;
                        const StrikeHit hit = strike_owner(reg, grid, ray, hitAt);
                        if (hit.owner != cand) continue;
                        const std::uint32_t key =
                            (static_cast<std::uint32_t>(ray.cx * kSubDim + ray.sx) << 20) |
                            (static_cast<std::uint32_t>(ray.cy * kSubDim + ray.sy) << 10) |
                            static_cast<std::uint32_t>(ray.cz * kSubDim + ray.sz);
                        if (std::find(touched.begin(), touched.end(), key) != touched.end())
                            continue;
                        touched.push_back(key);
                        const float d = std::max(length(wrap_delta3(at, hitAt, kWorldExtent)),
                                                 0.5f * kVoxelSize);
                        const float s1 = kAtomArea / (4.0f * std::numbers::pi_v<float> * d * d);
                        share += s1;
                        impulse_at(reg, hit.body, u * (blastMomentum * s1), hitAt, hit.part);
                        if (s1 > best) {
                            best = s1;
                            woundAt = wrap_pos(hitAt, kWorldExtent);
                            woundPart = hit.part;
                        }
                    }
        }
        const std::int16_t hp = hp_of_energy(energy * std::min(share, 1.0f));
        if (hp < 1) return;
        caught.push_back(Caught{cand, hp, woundAt, woundPart});
    };

    const auto sweep_all = [&](auto bodies) {
        for (auto b : bodies)
            if (const Transform& bt = reg.get<const Transform>(b); bt.layer == layer)
                sweep(b, bt.pos);
    };
    sweep_all(reg.view<const BodyKind, const Transform>());
    sweep_all(reg.view<const Corpse, const Transform>());

    static thread_local std::vector<Entity> caughtProps;
    caughtProps.clear();
    const std::uint32_t propSeed =
        static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^ seedSalt;
    for (auto p : reg.view<const PropOf, const Transform>()) {
        if (reg.all_of<ChargeArmed>(p)) continue;
        const Transform& pt = reg.get<const Transform>(p);
        if (pt.layer != layer) continue;
        const PropOf& po = reg.get<const PropOf>(p);
        if (!prop_valid(po.id)) continue;
        const PropDef& pd = prop_def(po.id);
        const float dx = wrap_delta_f(at.x, pt.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(at.y, pt.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(at.z, pt.pos.z, kWorldExtent);
        const vec3 seg{dx, dy, dz};
        const float len = std::sqrt(dot(seg, seg));
        const float halfMin =
            0.0005f * static_cast<float>(std::min({pd.sizeXMm, pd.sizeYMm, pd.sizeZMm}));
        const float dAtom = std::max(len - halfMin, 0.0f) / kVoxelSize + 0.5f;
        const std::uint16_t hardness = material_hardness(static_cast<CellType>(pd.matId));
        const std::uint16_t power = strike_power(energy, dAtom * dAtom);
        if (!carve_roll(carve_hash(propSeed, static_cast<std::uint32_t>(entt::to_integral(p)), 1u),
                        power, hardness))
            continue;
        if (len > kVoxelSize * 1.05f) {
            const float skip = kVoxelSize * 1.05f / len;
            const vec3 from{at.x + seg.x * skip, at.y + seg.y * skip,
                            at.z + seg.z * skip};
            const vec3 wrappedTarget{at.x + dx, at.y + dy, at.z + dz};
            SubRayHit frag;
            Entity owner = entt::null;
            if (solid_march(reg, grid, layer, from, wrappedTarget, frag, owner, RaySees::Solid,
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
        const DamageResult r =
            apply_damage(reg, pool, c.e, c.hp, channel, source, particles,
                         &stack.layer(layer).gravity(), 0u, nullptr, &c.pos, c.part);
        harm_land(reg, c.e, source, r,
                  wound_price(reg, body_sheet(std::as_const(reg), pool, c.e), c.e, r.applied, tick),
                  tick);
        if (r.lethal && reg.valid(source))
            if (auto* pm = reg.try_get<PlayerMelee>(source)) ++pm->kills;
    }

    const std::uint32_t seed = static_cast<std::uint32_t>(tick) * 0x9e3779b9u ^ seedSalt;
    carves->push(at.x, at.y, at.z, energy, seed);
}

}
