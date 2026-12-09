#include "game/prop_system.h"
#include "ecs/components.h"
#include "game/room.h"
#include "game/verb_table.h"
#include "sim/cell_bins.h"
#include "sim/rigid.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/material_props.h"
#include "world/surface.h"
#include "sim/physics.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "core/wrap.h"
#include "core/rng.h"

namespace giga::game {


static PropFallMode fall_mode_from_u8(std::uint8_t v) {
    switch (v) {
    case 1:  return PropFallMode::RagdollRoll;
    case 2:  return PropFallMode::GpuHandoff;
    default: return PropFallMode::SimpleFall;
    }
}

static bool vec3_finite(vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

static vec3 gravity_up_or_z(const World* world) {
    if (world == nullptr) return vec3{0.0f, 0.0f, 1.0f};
    const GravityFrame gf = steer_frame_of(&world->gravity());
    const float s = static_cast<float>(gf.upSign);
    return vec3{gf.axis == 0 ? s : 0.0f,
                gf.axis == 1 ? s : 0.0f,
                gf.axis == 2 ? s : 0.0f};
}

static void publish_prop_detached(const Registry& reg, Entity prop,
                                  const vec3& pos, EventBus& bus) {
    Event ev;
    ev.type = EventType::PropDetached;
    ev.d = kNoInteractId;
    if (reg.any_of<StaticPropTag, AnchorCarrierTag>(prop)) {
        if (const auto* ia = reg.try_get<Interactable>(prop))
            if (interact_valid(ia->row))
                ev.d = static_cast<std::uint16_t>(ia->row);
    }
    ev.a = static_cast<std::uint32_t>(wrapf(pos.x, kWorldExtent));
    ev.b = static_cast<std::uint32_t>(wrapf(pos.y, kWorldExtent));
    ev.c = static_cast<std::uint32_t>(wrapf(pos.z, kWorldExtent));
    bus.publish(ev);
}

static void mark_dynamic(Registry& reg, Entity prop) {
    reg.remove<PropPin>(prop);
    reg.remove<StaticPropTag>(prop);
    reg.emplace_or_replace<DynamicBodyTag>(prop);
}

static void destroy_prop_at(Registry& reg, World* world, Entity prop,
                            const vec3& impulse, const vec3& pos,
                            EventBus& bus, ParticleBurstQueue* bursts,
                            std::vector<std::uint32_t>* dirtyCells,
                            std::uint32_t seed) {
    publish_prop_detached(reg, prop, pos, bus);
    if (bursts != nullptr) {
        std::uint16_t matId = 0;
        if (reg.all_of<PropMesh>(prop))
            matId = reg.get<PropMesh>(prop).matId;
        else if (const PropOf* po = reg.try_get<PropOf>(prop);
                 po && prop_valid(po->id))
            matId = prop_def(po->id).matId;
        const float iLen = length(impulse);
        const vec3 dir = (std::isfinite(iLen) && iLen > 1e-6f)
                             ? impulse * (0.35f / iLen)
                             : gravity_up_or_z(world) * 0.35f;
        bursts->push(pos, dir, ParticleKind::Shard, 5,
                     matId, seed ^ 0xD3B15u);
        bursts->push(pos, dir, ParticleKind::Dust, 3,
                     matId, seed ^ 0xD157u);
    }
    if (world != nullptr && dirtyCells != nullptr) {
        if (const PropOf* po = reg.try_get<PropOf>(prop);
            po && prop_valid(po->id)) {
            const PropDef& d = prop_def(po->id);
            if (prop_has_filling(d) &&
                !(material_blast_g_per_kg(d.fillMatId) > 0.0f)) {
                (void)pour_matter(*world, pos, d.fillMatId, prop_fill_atoms(d),
                                  *dirtyCells);
            }
        }
    }
    reg.destroy(prop);
}

void destroy_prop(Registry& reg, World* world, Entity prop,
                  const vec3& impulse, EventBus& bus,
                  ParticleBurstQueue* bursts,
                  std::vector<std::uint32_t>* dirtyCells,
                  std::uint32_t seed) {
    if (!reg.valid(prop)) return;
    const vec3 pos = reg.all_of<Transform>(prop)
                         ? reg.get<Transform>(prop).pos
                         : vec3{};
    destroy_prop_at(reg, world, prop, impulse, pos, bus, bursts, dirtyCells,
                    seed);
}

static void attach_prop_form(Registry& reg, Entity e, const vec3& half,
                             std::uint8_t matId, bool roll, float massKg)
{
    // Пол 200 кг/м³: бытовой предмет полый, а воздух (matId 0, 1.2 кг/м³) дал бы огромную обратную массу
    const float density =
        std::max(200.0f, matId < kMatCount ? kMatDensity[matId] : 200.0f);
    const float hardness = static_cast<float>(
        matId < kMatCount ? kMatHardness[matId] : 64);
    const float e_ = restitution_from_hardness(hardness);
    const float mu = friction_from_hardness(hardness);
    // Аспект ≤ 1.25 — сфера, вытянутое — бокс: иначе стул катился бы вместо кувырка
    const float hMin = std::min({half.x, half.y, half.z});
    const float hMax = std::max({half.x, half.y, half.z});
    if (roll && hMax <= hMin * 1.25f) {
        const float mass = massKg > 0.0f
            ? massKg
            : density * (4.0f / 3.0f) * 3.14159265f * hMin * hMin * hMin;
        rigid_attach_sphere(reg, e, hMin, mass, e_, mu);
    } else {
        const float mass =
            massKg > 0.0f ? massKg : density * 8.0f * half.x * half.y * half.z;
        rigid_attach_box(reg, e, half, mass, e_, mu);
    }
}

static void detach_single_prop(Registry& reg, Entity prop, PropFallMode mode,
                               const vec3& impulse, const vec3& pos,
                               EventBus& bus, ParticleBurstQueue* bursts,
                               std::uint32_t seed, World* world,
                               std::vector<std::uint32_t>* matterDirty)
{
    constexpr float kSimpleFallPush = 0.5f;

    if (mode == PropFallMode::GpuHandoff) {
        destroy_prop_at(reg, world, prop, impulse, pos, bus, bursts,
                        matterDirty, seed);
        return;
    }

    publish_prop_detached(reg, prop, pos, bus);

    vec3 detachArm{};
    if (const auto* an = reg.try_get<SubVoxelAnchor>(prop);
        an != nullptr && vec3_finite(pos)) {
        const vec3 ap{
            (static_cast<float>(an->cx) * 8.0f + an->subX + 0.5f) * 0.25f,
            (static_cast<float>(an->cy) * 8.0f + an->subY + 0.5f) * 0.25f,
            (static_cast<float>(an->cz) * 8.0f + an->subZ + 0.5f) * 0.25f};
        detachArm = wrap_delta3(pos, ap, kWorldExtent);
    }

    if (reg.all_of<SubVoxelAnchor>(prop))
        reg.remove<SubVoxelAnchor>(prop);
    mark_dynamic(reg, prop);

    vec3 half{0.2f, 0.2f, 0.2f};
    std::uint8_t matId = 0;
    quat meshQ{};
    if (const auto* pm = reg.try_get<PropMesh>(prop)) {
        half = vec3_finite(pm->scale) ? pm->scale * 0.5f : half;
        matId = pm->matId;
        meshQ = pm->q;
    } else if (const auto* box = reg.try_get<AABB>(prop)) {
        half = vec3_finite(box->half) ? box->half : half;
    }

    const vec3 safeImpulse = vec3_finite(impulse) ? impulse : vec3{};
    if (mode == PropFallMode::RagdollRoll) {
        reg.emplace_or_replace<Velocity>(prop, Velocity{safeImpulse});
    } else {
        const float iLen = length(safeImpulse);
        const vec3 down =
            (std::isfinite(iLen) && iLen > 1e-6f)
                ? safeImpulse * (kSimpleFallPush / iLen)
                : gravity_up_or_z(world) * (-kSimpleFallPush);
        reg.emplace_or_replace<Velocity>(prop, Velocity{down});
    }
    attach_prop_form(reg, prop, half, matId,
                     mode == PropFallMode::RagdollRoll, 0.0f);

    {
        RigidBody& rb = reg.get<RigidBody>(prop);
        rb.q = meshQ;
        const float rg2 = std::max(
            (half.x * half.x + half.y * half.y + half.z * half.z) / 3.0f,
            1e-4f);
        rb.w = cross(detachArm, safeImpulse) * (1.0f / rg2);
    }

    // Без AABB сборщик тел не увидит сорванный проп.
    reg.emplace_or_replace<AABB>(prop, AABB{half});
}

void prop_detach(Registry& reg, Entity prop, EventBus& bus,
                 ParticleBurstQueue* bursts, std::uint32_t seed) {
    if (!reg.valid(prop)) return;
    const PropFallMode mode = reg.all_of<PropFallMode>(prop)
                                  ? reg.get<PropFallMode>(prop)
                                  : PropFallMode::SimpleFall;
    const vec3 pos = reg.all_of<Transform>(prop)
                         ? reg.get<Transform>(prop).pos
                         : vec3{};
    // Нулевой импульс: детач без удара (restore, закон 3) — тело просто
    // ложится физикой; ветки внутри честно берут свой запасной вектор.
    detach_single_prop(reg, prop, mode, vec3{}, pos, bus, bursts,
                       seed, nullptr, nullptr);
}

namespace {

struct PendingDetachedProp {
    Entity entity;
    PropFallMode mode;
    vec3 pos;
    vec3 impulse;
};

struct AnchorBins {
    CellBins bins;
    bool dirty = true;
};

void mark_anchor_bins_dirty(Registry& reg, Entity) {
    if (AnchorBins* b = reg.ctx().find<AnchorBins>()) b->dirty = true;
}

AnchorBins& anchor_bins(Registry& reg) {
    if (AnchorBins* b = reg.ctx().find<AnchorBins>()) return *b;
    AnchorBins& b = reg.ctx().emplace<AnchorBins>();
    reg.on_construct<SubVoxelAnchor>().connect<&mark_anchor_bins_dirty>();
    reg.on_update<SubVoxelAnchor>().connect<&mark_anchor_bins_dirty>();
    reg.on_destroy<SubVoxelAnchor>().connect<&mark_anchor_bins_dirty>();
    return b;
}

void rebuild_anchor_bins(Registry& reg, AnchorBins& ab) {
    ab.bins.clear();
    auto view = reg.view<Transform, SubVoxelAnchor, PropFallMode>();
    for (auto entity : view) {
        const auto& a = view.get<SubVoxelAnchor>(entity);
        const auto& tr = view.get<Transform>(entity);
        ab.bins.add(cell_bin_key(tr.layer, a.cx, a.cy, a.cz), entity);
    }
    auto bare = reg.view<Transform, SubVoxelAnchor, AnchorCarrierTag>();
    for (auto entity : bare) {
        const auto& a = bare.get<SubVoxelAnchor>(entity);
        const auto& tr = bare.get<Transform>(entity);
        ab.bins.add(cell_bin_key(tr.layer, a.cx, a.cy, a.cz), entity);
    }
    ab.bins.build();
    ab.dirty = false;
}

} // namespace

std::uint16_t prop_max_hp(std::uint8_t matId, float shellMassKg) {
    const std::uint16_t h = material_hardness(matId);
    if (h == kHardnessUnbreakable) return kPropHpUnbreakable;
    const float rho = matId < kMatCount ? kMatDensity[matId] : 0.0f;
    if (h == 0u || !(rho > 0.0f) || !(shellMassKg > 0.0f) || !std::isfinite(shellMassKg))
        return 1u;
    // 1 субвоксель = (0.25 м)³; 4 power/dmg из carve_power_from_dmg, сечение ∝ N^(2/3)
    constexpr float kSubVolM3 = kVoxelSize * kVoxelSize * kVoxelSize;
    constexpr float kPowerPerDmg = 4.0f;
    const float nSub = shellMassKg / (rho * kSubVolM3);
    const float areaScale = std::cbrt(nSub * nSub);
    const float raw = std::round((static_cast<float>(h) / kPowerPerDmg) * areaScale);
    if (!(raw > 1.0f)) return 1u;
    constexpr float kCap = static_cast<float>(kPropHpUnbreakable - 1u);
    return static_cast<std::uint16_t>(raw >= kCap ? kCap : raw);
}

std::uint16_t prop_max_hp(PropId id) {
    if (!prop_valid(id)) return 1u;
    const PropDef& d = prop_def(id);
    const std::uint32_t shellG = d.massG > d.fillG ? d.massG - d.fillG : d.massG;
    return prop_max_hp(d.matId, static_cast<float>(shellG) * 0.001f);
}

std::uint16_t prop_entity_max_hp(const Registry& reg, Entity prop) {
    if (!reg.valid(prop)) return 1u;
    if (const PropHP* ph = reg.try_get<PropHP>(prop); ph != nullptr && ph->maxHp > 0u)
        return ph->maxHp;
    if (const PropOf* po = reg.try_get<PropOf>(prop); po != nullptr && prop_valid(po->id))
        return prop_max_hp(po->id);
    std::uint8_t matId = 1u;
    float massKg = 0.0f;
    if (const PropMesh* pm = reg.try_get<PropMesh>(prop)) {
        matId = pm->matId;
        if (vec3_finite(pm->scale)) {
            const float rho = matId < kMatCount ? kMatDensity[matId] : 200.0f;
            massKg = rho * pm->scale.x * pm->scale.y * pm->scale.z;
        }
    }
    if (const Mass* m = reg.try_get<Mass>(prop); m != nullptr && m->kg > 0.0f)
        massKg = m->kg;
    return prop_max_hp(matId, massKg);
}

PropDamageResult prop_damage(Registry& reg, World* world, Entity prop,
                             std::int16_t dmg, const vec3& impulse,
                             EventBus& bus, ParticleBurstQueue* bursts,
                             std::vector<std::uint32_t>* dirtyCells,
                             std::uint32_t seed, Entity* outBurstProp,
                             bool destroyOnZero) {
    PropDamageResult res{};
    if (!reg.valid(prop) || dmg <= 0) return res;

    PropHP* ph = reg.try_get<PropHP>(prop);
    if (ph == nullptr || ph->maxHp == 0u) {
        const std::uint16_t mhp = prop_entity_max_hp(reg, prop);
        ph = &reg.emplace_or_replace<PropHP>(prop, PropHP{mhp, mhp});
    }
    res.hit = true;
    res.maxHp = ph->maxHp;
    if (ph->maxHp == kPropHpUnbreakable) {
        res.hpAfter = kPropHpUnbreakable;
        return res;
    }

    const std::uint16_t take = static_cast<std::uint16_t>(dmg);
    ph->hp = take >= ph->hp ? 0u : static_cast<std::uint16_t>(ph->hp - take);
    res.hpAfter = ph->hp;

    const vec3 pos = reg.all_of<Transform>(prop)
                         ? reg.get<Transform>(prop).pos
                         : vec3{};

    if (ph->hp == 0u) {
        res.broken = true;
        if (const PropOf* po = reg.try_get<PropOf>(prop);
            po != nullptr && prop_valid(po->id) &&
            prop_blast_eq_g(prop_def(po->id)) > 0u) {
            if (outBurstProp != nullptr) {
                *outBurstProp = prop;
                res.armedBlast = true;
                return res;
            }
        }
        if (destroyOnZero)
            destroy_prop_at(reg, world, prop, impulse, pos, bus, bursts,
                            dirtyCells, seed);
        return res;
    }

    if (bursts != nullptr) {
        std::uint16_t matId = 0;
        if (const PropMesh* pm = reg.try_get<PropMesh>(prop))
            matId = pm->matId;
        else if (const PropOf* po = reg.try_get<PropOf>(prop);
                 po != nullptr && prop_valid(po->id))
            matId = prop_def(po->id).matId;
        const float iLen = length(impulse);
        const vec3 dir = (std::isfinite(iLen) && iLen > 1e-6f)
                             ? impulse * (0.25f / iLen)
                             : gravity_up_or_z(world) * 0.25f;
        bursts->push(pos, dir, ParticleKind::Shard, 2, matId, seed ^ 0xC11Du);
    }

    if (reg.all_of<StaticPropTag>(prop) && ph->hp <= ph->maxHp / 2u) {
        const PropFallMode mode = reg.all_of<PropFallMode>(prop)
                                      ? reg.get<PropFallMode>(prop)
                                      : PropFallMode::SimpleFall;
        if (mode != PropFallMode::GpuHandoff) {
            detach_single_prop(reg, prop, mode, impulse, pos, bus, bursts, seed,
                               world, dirtyCells);
            res.detached = true;
        }
    }
    return res;
}

std::uint16_t prop_repair(Registry& reg, Entity prop, std::uint16_t amount) {
    if (!reg.valid(prop) || amount == 0u) return 0u;
    PropHP* ph = reg.try_get<PropHP>(prop);
    if (ph == nullptr || ph->maxHp == 0u || ph->maxHp == kPropHpUnbreakable ||
        ph->hp >= ph->maxHp)
        return 0u;
    const std::uint16_t gap = static_cast<std::uint16_t>(ph->maxHp - ph->hp);
    const std::uint16_t add = amount < gap ? amount : gap;
    ph->hp = static_cast<std::uint16_t>(ph->hp + add);
    return add;
}

bool prop_shot(Registry& reg, Entity prop, const vec3& projVel, EventBus& bus,
               ParticleBurstQueue* bursts, std::uint32_t seed, World* world,
               std::vector<std::uint32_t>* dirtyCells, Entity* outBurstProp,
               std::int16_t dmg) {
    if (!reg.valid(prop) || !reg.all_of<StaticPropTag, Transform>(prop))
        return false;
    const vec3 hitPos = reg.get<Transform>(prop).pos;
    const vec3 velDir =
        (vec3_finite(projVel) && std::isfinite(length(projVel)))
            ? normalize(projVel)
            : vec3{};
    vec3 impulse = velDir * 3.0f + gravity_up_or_z(world);
    if (dmg > 0) {
        return prop_damage(reg, world, prop, dmg, impulse, bus, bursts,
                           dirtyCells, seed, outBurstProp)
            .hit;
    }
    const PropFallMode hitMode = reg.all_of<PropFallMode>(prop)
                                     ? reg.get<PropFallMode>(prop)
                                     : PropFallMode::SimpleFall;
    if (const PropOf* po = reg.try_get<PropOf>(prop);
        po && prop_valid(po->id)) {
        const PropDef& d = prop_def(po->id);
        if (prop_blast_eq_g(d) > 0u) {
            if (outBurstProp != nullptr) {
                *outBurstProp = prop;
                return true;
            }
        } else if (prop_has_filling(d)) {
            destroy_prop_at(reg, world, prop, impulse, hitPos, bus, bursts,
                            dirtyCells, seed);
            return true;
        }
    }
    detach_single_prop(reg, prop, hitMode, impulse, hitPos, bus, bursts, seed,
                       world, dirtyCells);
    return true;
}

Entity link_attach_world(Registry& reg, Entity body, const vec3& anchorA,
                         const SubVoxelAnchor& a, float restLen, bool rope) {
    if (!reg.valid(body) || a.face >= 6 || a.subX >= kSubDim ||
        a.subY >= kSubDim || a.subZ >= kSubDim || !vec3_finite(anchorA) ||
        !std::isfinite(restLen))
        return entt::null;
    Entity link = reg.create();
    JointLink jl;
    jl.a = body;
    jl.b = entt::null; // мировой якорь
    jl.anchorA = anchorA;
    {
        const float sub = kCellSize / static_cast<float>(kSubDim); // 0.25 м
        vec3 p{(static_cast<float>(wrap_macro(a.cx)) * kSubDim +
                static_cast<float>(a.subX) + 0.5f) *
                   sub,
               (static_cast<float>(wrap_macro(a.cy)) * kSubDim +
                static_cast<float>(a.subY) + 0.5f) *
                   sub,
               (static_cast<float>(wrap_macro(a.cz)) * kSubDim +
                static_cast<float>(a.subZ) + 0.5f) *
                   sub};
        const int axis = anchor_face_axis(a.face);
        const float dir = static_cast<float>(anchor_face_dir(a.face));
        if (axis == 0) p.x += dir * 0.5f * sub;
        else if (axis == 1) p.y += dir * 0.5f * sub;
        else p.z += dir * 0.5f * sub;
        jl.anchorB = p;
    }
    jl.restLen = restLen;
    jl.rope = rope;
    reg.emplace<JointLink>(link, jl);
    reg.emplace<SubVoxelAnchor>(link, a); // карв рвёт подвес той же пробой
    return link;
}

Entity link_attach(Registry& reg, Entity a, Entity b, const vec3& anchorA,
                   const vec3& anchorB, float restLen, bool rope) {
    if (!reg.valid(a) || !reg.valid(b) || !vec3_finite(anchorA) ||
        !vec3_finite(anchorB) || !std::isfinite(restLen))
        return entt::null;
    Entity link = reg.create();
    JointLink jl;
    jl.a = a;
    jl.b = b;
    jl.anchorA = anchorA;
    jl.anchorB = anchorB;
    jl.restLen = restLen;
    jl.rope = rope;
    reg.emplace<JointLink>(link, jl);
    return link;
}

void link_detach(Registry& reg, Entity link) {
    if (!reg.valid(link) || !reg.all_of<JointLink>(link)) return;
    const JointLink jl = reg.get<JointLink>(link);
    rigid_wake_body(reg, jl.a);
    rigid_wake_body(reg, jl.b);
    reg.destroy(link);
}

void prop_make_dynamic(Registry& reg, Entity prop, EventBus& bus) {
    if (!reg.valid(prop) || !reg.all_of<Transform, PropFallMode>(prop)) return;
    const vec3 pos = reg.get<Transform>(prop).pos;
    detach_single_prop(reg, prop, reg.get<PropFallMode>(prop),
                       vec3{}, pos, bus, nullptr, 1u,
                       nullptr, nullptr);
}

std::uint32_t anchor_validate_step(Registry& reg, World& world,
                                   LayerId layer, EventBus& bus,
                                   const std::vector<std::uint32_t>& dirtyCells,
                                   ParticleBurstQueue* bursts, std::uint32_t seed,
                                   std::vector<std::uint32_t>* matterDirty,
                                   std::vector<Entity>* outDeadCarriers)
{
    if (dirtyCells.empty()) return 0;

    static thread_local std::vector<std::uint32_t> dirtyKeys;
    dirtyKeys.assign(dirtyCells.begin(), dirtyCells.end());
    std::sort(dirtyKeys.begin(), dirtyKeys.end());
    dirtyKeys.erase(std::unique(dirtyKeys.begin(), dirtyKeys.end()),
                    dirtyKeys.end());

    static thread_local std::vector<PendingDetachedProp> detached;
    detached.clear();
    static thread_local std::vector<Entity> deadCarriers;
    deadCarriers.clear();

    AnchorBins& ab = anchor_bins(reg);
    if (ab.dirty) rebuild_anchor_bins(reg, ab);
    auto view = reg.view<Transform, SubVoxelAnchor, PropFallMode>();
    auto bareView = reg.view<Transform, SubVoxelAnchor, AnchorCarrierTag>();
    for (const std::uint32_t key : dirtyKeys) {
        if (key >= kMacroCells) continue;
        const int cx = static_cast<int>(key & 127u);
        const int cy = static_cast<int>((key >> 7) & 127u);
        const int cz = static_cast<int>(key >> 14);
        ab.bins.for_each_in(
            cell_bin_key(layer, cx, cy, cz), [&](Entity entity) {
                if (view.contains(entity)) {
                    const auto& anchor = view.get<SubVoxelAnchor>(entity);
                    const AnchorUV uv = anchor_face_uv(anchor.face, anchor.subX,
                                                       anchor.subY, anchor.subZ);
                    if (anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v))
                        return;
                    const auto& tr = view.get<Transform>(entity);
                    const int fAxis = anchor_face_axis(anchor.face);
                    const float fDir =
                        static_cast<float>(anchor_face_dir(anchor.face));
                    const vec3 n{fAxis == 0 ? fDir : 0.0f,
                                 fAxis == 1 ? fDir : 0.0f,
                                 fAxis == 2 ? fDir : 0.0f};
                    detached.push_back({entity, view.get<PropFallMode>(entity),
                                        tr.pos, n});
                    return;
                }
                if (bareView.contains(entity)) {
                    const auto& anchor = bareView.get<SubVoxelAnchor>(entity);
                    const AnchorUV uv = anchor_face_uv(anchor.face, anchor.subX,
                                                       anchor.subY, anchor.subZ);
                    if (anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v))
                        return;
                    deadCarriers.push_back(entity);
                }
            });
    }

    for (std::size_t i = 0; i < detached.size(); ++i) {
        const auto& item = detached[i];
        detach_single_prop(reg, item.entity, item.mode, item.impulse, item.pos,
                           bus, bursts,
                           seed ^ static_cast<std::uint32_t>(i) * 0x9E3779B9u,
                           &world, matterDirty);
    }

    for (std::size_t i = 0; i < deadCarriers.size(); ++i) {
        const Entity ce = deadCarriers[i];
        if (!reg.valid(ce)) continue;
        if (outDeadCarriers != nullptr) {
            outDeadCarriers->push_back(ce);
        } else {
            const vec3 pos = reg.all_of<Transform>(ce)
                                 ? reg.get<Transform>(ce).pos
                                 : vec3{};
            destroy_prop_at(reg, &world, ce, vec3{}, pos, bus, bursts,
                            matterDirty,
                            seed ^ static_cast<std::uint32_t>(i) * 0x9E3779B9u);
        }
    }

    static thread_local std::vector<Entity> severedLinks;
    severedLinks.clear();
    auto linkView = reg.view<JointLink, SubVoxelAnchor>();
    for (auto le : linkView) {
        const auto& anchor = linkView.get<SubVoxelAnchor>(le);
        const int cx = wrap_macro(anchor.cx);
        const int cy = wrap_macro(anchor.cy);
        const int cz = wrap_macro(anchor.cz);
        const std::uint32_t key =
            static_cast<std::uint32_t>(macro_index(cx, cy, cz));
        if (!std::binary_search(dirtyKeys.begin(), dirtyKeys.end(), key))
            continue;
        {
            const auto& jl0 = linkView.get<JointLink>(le);
            LayerId linkLayer = layer;
            for (Entity side : {jl0.a, jl0.b})
                if (side != entt::null && reg.valid(side) &&
                    reg.all_of<Transform>(side)) {
                    linkLayer = reg.get<Transform>(side).layer;
                    break;
                }
            if (linkLayer != layer) continue;
        }
        const AnchorUV uv =
            anchor_face_uv(anchor.face, anchor.subX, anchor.subY, anchor.subZ);
        if (anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v))
            continue;
        const auto& jl = linkView.get<JointLink>(le);
        rigid_wake_body(reg, jl.a);
        rigid_wake_body(reg, jl.b);
        severedLinks.push_back(le);
    }
    for (Entity le : severedLinks) reg.destroy(le);

    return static_cast<std::uint32_t>(detached.size() + deadCarriers.size());
}

namespace {

struct PinQueue {
    std::vector<Entity> stamp;
    std::vector<PropPin> unstamp;
    std::uint32_t props = 0;
    std::uint64_t atoms = 0;
    CellBins owners;
};

void pin_queue_stamp(Registry& reg, Entity e) {
    reg.ctx().get<PinQueue>().stamp.push_back(e);
}

void pin_queue_unstamp(Registry& reg, Entity e) {
    reg.ctx().get<PinQueue>().unstamp.push_back(reg.get<PropPin>(e));
}

int atom_cell(int g) {
    return g >= 0 ? g / kSubDim : (g - (kSubDim - 1)) / kSubDim;
}

struct PinAxes {
    vec3 x, y, z;
};

PinAxes pin_axes(const PropPin& p) {
    return PinAxes{quat_rotate(p.q, vec3{1.0f, 0.0f, 0.0f}),
                   quat_rotate(p.q, vec3{0.0f, 1.0f, 0.0f}),
                   quat_rotate(p.q, vec3{0.0f, 0.0f, 1.0f})};
}

bool pin_holds(const PropPin& p, const PinAxes& a, int gx, int gy, int gz) {
    if (gx == static_cast<int>(std::floor(p.pos.x / kVoxelSize)) &&
        gy == static_cast<int>(std::floor(p.pos.y / kVoxelSize)) &&
        gz == static_cast<int>(std::floor(p.pos.z / kVoxelSize)))
        return true;
    const vec3 d{(static_cast<float>(gx) + 0.5f) * kVoxelSize - p.pos.x,
                 (static_cast<float>(gy) + 0.5f) * kVoxelSize - p.pos.y,
                 (static_cast<float>(gz) + 0.5f) * kVoxelSize - p.pos.z};
    return std::fabs(dot(d, a.x)) <= p.half.x &&
           std::fabs(dot(d, a.y)) <= p.half.y &&
           std::fabs(dot(d, a.z)) <= p.half.z;
}

int atom_near(int wrappedAtom, float centre) {
    constexpr int kRing = kMacroDim * kSubDim;
    const int c = static_cast<int>(std::floor(centre / kVoxelSize));
    int d = (wrappedAtom - c) % kRing;
    if (d >= kRing / 2) d -= kRing;
    else if (d < -kRing / 2) d += kRing;
    return c + d;
}

template <class F>
std::uint32_t for_each_pin_atom(const PropPin& p, F&& f) {
    const PinAxes pa = pin_axes(p);
    const vec3 ax = pa.x, ay = pa.y, az = pa.z;
    const float c[3] = {p.pos.x, p.pos.y, p.pos.z};
    const float e[3] = {
        std::fabs(ax.x) * p.half.x + std::fabs(ay.x) * p.half.y +
            std::fabs(az.x) * p.half.z,
        std::fabs(ax.y) * p.half.x + std::fabs(ay.y) * p.half.y +
            std::fabs(az.y) * p.half.z,
        std::fabs(ax.z) * p.half.x + std::fabs(ay.z) * p.half.y +
            std::fabs(az.z) * p.half.z};
    int g0[3], g1[3];
    for (int a = 0; a < 3; ++a) {
        g0[a] = static_cast<int>(std::floor((c[a] - e[a]) / kVoxelSize));
        g1[a] = static_cast<int>(std::floor((c[a] + e[a]) / kVoxelSize));
    }
    std::uint32_t n = 0;
    for (int gz = g0[2]; gz <= g1[2]; ++gz)
        for (int gy = g0[1]; gy <= g1[1]; ++gy)
            for (int gx = g0[0]; gx <= g1[0]; ++gx) {
                if (!pin_holds(p, pa, gx, gy, gz)) continue;
                const int cx = atom_cell(gx), cy = atom_cell(gy),
                          cz = atom_cell(gz);
                f(macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)),
                  sub_bit(gx - cx * kSubDim, gy - cy * kSubDim,
                          gz - cz * kSubDim));
                ++n;
            }
    return n;
}

} // namespace

PinTally prop_pins_sync(Registry& reg, LevelStack& stack) {
    PinQueue* q = reg.ctx().find<PinQueue>();
    if (q == nullptr) {
        q = &reg.ctx().emplace<PinQueue>();
        reg.on_construct<StaticPropTag>().connect<&pin_queue_stamp>();
        reg.on_destroy<PropPin>().connect<&pin_queue_unstamp>();
        for (const Entity e : reg.view<StaticPropTag>()) q->stamp.push_back(e);
    }
    PinTally t;
    for (const PropPin& p : q->unstamp) {
        std::uint32_t n = 0;
        if (stack.valid(p.layer)) {
            MacroGrid& g = stack.layer(p.layer).grid();
            n = for_each_pin_atom(
                p, [&](std::size_t ci, int bit) { g.pin_remove(ci, bit); });
        }
        ++t.removed;
        if (q->props > 0) --q->props;
        q->atoms -= std::min<std::uint64_t>(q->atoms, n);
    }
    q->unstamp.clear();
    for (const Entity e : q->stamp) {
        if (!reg.valid(e) || reg.all_of<PropPin>(e) ||
            !reg.all_of<StaticPropTag, PropMesh, Transform>(e))
            continue;
        const PropMesh& pm = reg.get<PropMesh>(e);
        const Transform& tr = reg.get<Transform>(e);
        const PropPin p{tr.pos, pm.q, pm.scale * 0.5f, tr.layer};
        if (!stack.valid(p.layer) || !vec3_finite(p.pos) ||
            !vec3_finite(p.half) || !(p.half.x > 0.0f) ||
            !(p.half.y > 0.0f) || !(p.half.z > 0.0f))
            continue;
        MacroGrid& g = stack.layer(p.layer).grid();
        const std::uint32_t n = for_each_pin_atom(
            p, [&](std::size_t ci, int bit) { g.pin_add(ci, bit); });
        reg.emplace<PropPin>(e, p);
        ++t.added;
        ++q->props;
        q->atoms += n;
    }
    q->stamp.clear();
    if (t.added != 0 || t.removed != 0) {
        q->owners.clear();
        for (const auto [e, p] : reg.view<const PropPin>().each())
            q->owners.add(cell_bin_8m_key(p.layer, cell_bin_8m_coord(p.pos.x),
                                          cell_bin_8m_coord(p.pos.y),
                                          cell_bin_8m_coord(p.pos.z)),
                          e);
        q->owners.build();
    }
    t.props = q->props;
    t.atoms = q->atoms;
    return t;
}

Entity pin_owner(const Registry& reg, LayerId layer, const SubRayHit& hit) {
    const PinQueue* q = reg.ctx().find<PinQueue>();
    if (q == nullptr) return entt::null;
    const int A[3] = {hit.cx * kSubDim + hit.sx, hit.cy * kSubDim + hit.sy,
                      hit.cz * kSubDim + hit.sz};
    const vec3 at{(static_cast<float>(A[0]) + 0.5f) * kVoxelSize,
                  (static_cast<float>(A[1]) + 0.5f) * kVoxelSize,
                  (static_cast<float>(A[2]) + 0.5f) * kVoxelSize};
    Entity owner = entt::null;
    q->owners.for_each_near_8m(layer, at, [&](Entity e) {
        if (owner != entt::null || !reg.valid(e)) return;
        const PropPin* p = reg.try_get<const PropPin>(e);
        if (p == nullptr || p->layer != layer) return;
        if (pin_holds(*p, pin_axes(*p), atom_near(A[0], p->pos.x),
                      atom_near(A[1], p->pos.y), atom_near(A[2], p->pos.z)))
            owner = e;
    });
    return owner;
}

Entity pinned_prop_at(const Registry& reg, const MacroGrid& grid,
                      LayerId layer, const vec3& p) {
    SubRayHit at;
    const int g[3] = {static_cast<int>(std::floor(p.x / kVoxelSize)),
                      static_cast<int>(std::floor(p.y / kVoxelSize)),
                      static_cast<int>(std::floor(p.z / kVoxelSize))};
    at.cx = wrap_macro(atom_cell(g[0]));
    at.cy = wrap_macro(atom_cell(g[1]));
    at.cz = wrap_macro(atom_cell(g[2]));
    at.sx = g[0] - atom_cell(g[0]) * kSubDim;
    at.sy = g[1] - atom_cell(g[1]) * kSubDim;
    at.sz = g[2] - atom_cell(g[2]) * kSubDim;
    const SubMask* pin =
        grid.pinned(macro_index(at.cx, at.cy, at.cz));
    if (pin == nullptr || !pin->test(sub_bit(at.sx, at.sy, at.sz)))
        return entt::null;
    return pin_owner(reg, layer, at);
}

bool solid_march(const Registry& reg, const MacroGrid& grid, LayerId layer,
                 const vec3& a, const vec3& b, SubRayHit& out, Entity& prop,
                 Entity seeThrough) {
    constexpr int kStaleSkips = 16; // граней на пути сквозь кровать 1.9×0.85×0.5: 3.25 / 0.25 = 13
    constexpr float kNudgeM = 1e-3f; // ≫ ulp 3e-5 м у 256 м: floor за гранью выхода — уже следующий атом
    prop = entt::null;
    const vec3 d = b - a;
    const float len = length(d);
    float t0 = 0.0f;
    int enterAxis = -1;
    float enterSign = 0.0f;
    for (int pass = 0; pass < kStaleSkips; ++pass) {
        if (!sub_march(grid, a + d * t0, b, out)) return false;
        out.t = t0 + out.t * (1.0f - t0);
        if (out.axis < 0 && pass > 0) {
            out.axis = enterAxis;
            out.sign = enterSign;
        }
        if (!out.pinned) return true;
        prop = pin_owner(reg, layer, out);
        if (prop != entt::null && prop != seeThrough) return true;
        prop = entt::null;
        if (!(len > kNudgeM)) return true;
        const vec3 in = a + d * out.t;
        const int A[3] = {out.cx * kSubDim + out.sx, out.cy * kSubDim + out.sy,
                          out.cz * kSubDim + out.sz};
        const float av[3] = {a.x, a.y, a.z}, dv[3] = {d.x, d.y, d.z},
                    iv[3] = {in.x, in.y, in.z};
        float tExit = 2.0f;
        for (int i = 0; i < 3; ++i) {
            if (std::fabs(dv[i]) < 1e-9f) continue;
            const int g = atom_near(A[i], iv[i]);
            const float bound =
                static_cast<float>(dv[i] > 0.0f ? g + 1 : g) * kVoxelSize;
            const float te = (bound - av[i]) / dv[i];
            if (te < tExit) {
                tExit = te;
                enterAxis = i;
                enterSign = dv[i] > 0.0f ? -1.0f : 1.0f;
            }
        }
        t0 = tExit + kNudgeM / len;
        if (!(t0 < 1.0f)) return false;
    }
    return true;
}


Entity spawn_prop(Registry& reg, const World& world, const vec3& worldPos,
                  const SubVoxelAnchor& anchor, Interactable::Kind kind,
                  PropFallMode fallMode, std::uint32_t meshKind,
                  LayerId layer, float yaw,
                  std::uint8_t matId, std::uint8_t flags,
                  bool gateAnchor)
{
    if (!vec3_finite(worldPos) || !std::isfinite(yaw) || anchor.face >= 6 ||
        anchor.subX >= kSubDim || anchor.subY >= kSubDim ||
        anchor.subZ >= kSubDim)
        return entt::null;
    int cx = wrap_macro(anchor.cx);
    int cy = wrap_macro(anchor.cy);
    int cz = wrap_macro(anchor.cz);

    // Гейт спавна спрашивает то же, что проба живости: иначе вещь отвалится первым же карвом соседа
    const AnchorUV uv =
        anchor_face_uv(anchor.face, anchor.subX, anchor.subY, anchor.subZ);
    if (gateAnchor &&
        !anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v)) {
        return entt::null;
    }

    Entity prop = reg.create();
    reg.emplace<Transform>(prop, worldPos, layer);
    reg.emplace<SubVoxelAnchor>(prop, SubVoxelAnchor{cx, cy, cz, anchor.subX,
                                                     anchor.subY, anchor.subZ,
                                                     anchor.face});
    if (kind != Interactable::Kind::Count)
        attach_prop_interact(reg, prop, interact_id_by_kind(kind));
    reg.emplace<PropFallMode>(prop, fallMode);
    // Номер меша строки (И5б-3): сорванный проп рисуется своей формой, а не
    // формой физики (бочка — цилиндром, не кубом). Статику рисует PropMesh.
    reg.emplace<Renderable>(
        prop, Renderable{prop_material_color(matId), meshKind < kMeshCount
                                    ? static_cast<std::uint16_t>(meshKind)
                                    : kMeshNone});
    reg.emplace<StaticPropTag>(prop);
    reg.emplace<PropMeshTag>(prop);
    // PropMesh carries PropShape ordinal + instance payload for PropPass skin.
    PropMesh mesh{};
    mesh.shape     = meshKind < 256u ? static_cast<std::uint8_t>(meshKind)
                                     : std::uint8_t{0};
    mesh.q         = quat_about_z(yaw);
    mesh.matId     = matId;
    mesh.flags     = flags;
    reg.emplace<PropMesh>(prop, mesh);

    return prop;
}

Entity spawn_prop_from_id(Registry& reg, const World& world, const vec3& worldPos,
                          const SubVoxelAnchor& anchor, PropId id,
                          LayerId layer, float yaw, std::uint8_t flags,
                          bool gateAnchor)
{
    if (!prop_valid(id)) return entt::null;
    const PropDef& d = prop_def(id);
    Entity e = spawn_prop(reg, world, worldPos, anchor,
                          Interactable::Kind::Count,
                          fall_mode_from_u8(d.fallMode),
                          d.shape,
                          layer, yaw, d.matId, flags,
                          gateAnchor);
    if (e == entt::null) return entt::null;
    reg.emplace<PropOf>(e, PropOf{id});
    reg.emplace_or_replace<Mass>(e, Mass{static_cast<float>(d.massG) * 0.001f});
    const std::uint16_t maxHp = prop_max_hp(id);
    reg.emplace_or_replace<PropHP>(e, PropHP{maxHp, maxHp});
    if (auto* pm = reg.try_get<PropMesh>(e))
        pm->scale = vec3{static_cast<float>(d.sizeXMm) * 0.001f,
                         static_cast<float>(d.sizeYMm) * 0.001f,
                         static_cast<float>(d.sizeZMm) * 0.001f};
    return e;
}

Entity spawn_prop_body(Registry& reg, LayerId layer, const vec3& pos,
                       const vec3& vel, const quat& q, PropId id, float massKg)
{
    if (!prop_valid(id) || !vec3_finite(pos)) return entt::null;
    const PropDef& d = prop_def(id);
    const vec3 half{static_cast<float>(d.sizeXMm) * 0.0005f,
                    static_cast<float>(d.sizeYMm) * 0.0005f,
                    static_cast<float>(d.sizeZMm) * 0.0005f};
    Entity e = reg.create();
    reg.emplace<Transform>(e, pos, layer);
    reg.emplace<Velocity>(e, Velocity{vec3_finite(vel) ? vel : vec3{}});
    attach_prop_form(reg, e, half, d.matId, true,
                     massKg > 0.0f ? massKg : static_cast<float>(d.massG) * 0.001f);
    reg.get<RigidBody>(e).q = q;
    reg.emplace<AABB>(e, AABB{half});
    reg.emplace<Renderable>(e, Renderable{prop_color(d), prop_mesh(d), prop_layer(d)});
    PropMesh mesh{};
    mesh.shape = d.shape;
    mesh.q     = q;
    mesh.scale = vec3{static_cast<float>(d.sizeXMm) * 0.001f,
                      static_cast<float>(d.sizeYMm) * 0.001f,
                      static_cast<float>(d.sizeZMm) * 0.001f};
    mesh.matId = d.matId;
    mesh.flags = 0;
    reg.emplace<PropMesh>(e, mesh);
    return e;
}

Entity spawn_anchor_carrier(Registry& reg, const World& world,
                            const vec3& worldPos, const SubVoxelAnchor& anchor,
                            LayerId layer, bool gateAnchor)
{
    if (!vec3_finite(worldPos) || anchor.face >= 6 ||
        anchor.subX >= kSubDim || anchor.subY >= kSubDim ||
        anchor.subZ >= kSubDim)
        return entt::null;
    const int cx = wrap_macro(anchor.cx);
    const int cy = wrap_macro(anchor.cy);
    const int cz = wrap_macro(anchor.cz);
    const AnchorUV uv =
        anchor_face_uv(anchor.face, anchor.subX, anchor.subY, anchor.subZ);
    if (gateAnchor &&
        !anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v)) {
        return entt::null;
    }
    Entity carrier = reg.create();
    reg.emplace<Transform>(carrier, worldPos, layer);
    reg.emplace<SubVoxelAnchor>(
        carrier, SubVoxelAnchor{cx, cy, cz, anchor.subX, anchor.subY,
                                anchor.subZ, anchor.face});
    reg.emplace<AnchorCarrierTag>(carrier);
    return carrier;
}

static void publish_interact_supply(EventBus* bus, const Transform* tr,
                                    InteractId id, std::int32_t sign) {
    if (bus == nullptr || tr == nullptr || !interact_valid(id)) return;
    Event ev;
    ev.type = EventType::InteractSupply;
    ev.a = pack_event_cell(cell_of_metres(tr->pos.x), cell_of_metres(tr->pos.y),
                           cell_of_metres(tr->pos.z));
    ev.b = static_cast<std::uint32_t>(sign);
    ev.d = static_cast<std::uint16_t>(id);
    bus->publish(ev);
}

Entity attach_prop_interact(Registry& reg, Entity prop, InteractId id)
{
    if (prop == entt::null || !reg.valid(prop)) return entt::null;
    const Transform* tr = reg.try_get<Transform>(prop);
    EventBus* bus = (reg.all_of<DynamicBodyTag>(prop) && !reg.all_of<StaticPropTag>(prop)) ||
                            !supply_open(reg.ctx().find<FloorRooms>())
                        ? nullptr
                        : reg.ctx().find<EventBus>();
    if (const auto* prev = reg.try_get<Interactable>(prop))
        publish_interact_supply(bus, tr, prev->row, -1);
    if (!interact_valid(id)) {
        reg.remove<Interactable>(prop);
        return prop;
    }
    const InteractDef& d = interact_def(id);
    reg.emplace_or_replace<Interactable>(prop, Interactable{d.kind, true, id});
    publish_interact_supply(bus, tr, id, +1);
    return prop;
}


std::uint32_t clear_layer_props(Registry& reg, LayerId layer) {
    static thread_local std::vector<Entity> old_;
    old_.clear();
    auto view = reg.view<const StaticPropTag, const SubVoxelAnchor, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer == layer)
            old_.push_back(e);
    }
    auto bare = reg.view<const AnchorCarrierTag, const SubVoxelAnchor, const Transform>();
    for (auto e : bare) {
        if (bare.get<const Transform>(e).layer == layer)
            old_.push_back(e);
    }
    for (Entity e : old_) reg.destroy(e);
    return static_cast<std::uint32_t>(old_.size());
}

static inline GravityFrame seed_axis_frame(int axis) {
    return axis_frame(axis, 1, /*pull*/false);
}

// Осевые помощники фрейма постановки (шаг `seed_step` и `SeedCell` — в
// [prop_system.h], их делят сеялки сборщика).
static inline int seed_cell_axis(const SeedCell& c, int axis) {
    return axis == 0 ? c.x : axis == 1 ? c.y : c.z;
}
static inline void seed_vec_set(vec3& v, int axis, float s) {
    if (axis == 0) v.x = s;
    else if (axis == 1) v.y = s;
    else v.z = s;
}
static inline void seed_vec_add(vec3& v, int axis, float s) {
    seed_vec_set(v, axis, axis == 0 ? v.x + s : axis == 1 ? v.y + s : v.z + s);
}
// Центр клетки в метрах — ось-агностично (все три равноправны).
static inline vec3 seed_cell_centre(int x, int y, int z) {
    return vec3{(static_cast<float>(x) + 0.5f) * kCellSize,
                (static_cast<float>(y) + 0.5f) * kCellSize,
                (static_cast<float>(z) + 0.5f) * kCellSize};
}

static inline float surface_recess_m(const SurfaceFace& sf) {
    return static_cast<float>(anchor_face_dir(sf.face) > 0
                                  ? kSubDim - 1 - sf.layer
                                  : sf.layer) *
           kVoxelSize;
}

static inline float surface_plane_m(const SurfaceFace& sf, int cellAxisCoord) {
    const int edge = anchor_face_dir(sf.face) > 0 ? sf.layer + 1 : sf.layer;
    return static_cast<float>(cellAxisCoord) * kCellSize +
           static_cast<float>(edge) * kVoxelSize;
}

SubVoxelAnchor anchor_from_surface(const SurfaceFace& sf) {
    if (sf.face >= 6) return SubVoxelAnchor{};
    const GravityFrame t = seed_axis_frame(anchor_face_axis(sf.face));
    std::uint8_t sub[3] = {0, 0, 0};
    sub[t.axis] = sf.layer;
    sub[t.tanA] = sf.su;
    sub[t.tanB] = sf.sv;
    SubVoxelAnchor a;
    a.cx = sf.cx;
    a.cy = sf.cy;
    a.cz = sf.cz;
    a.subX = sub[0];
    a.subY = sub[1];
    a.subZ = sub[2];
    a.face = sf.face;
    return a;
}

// Шаг ОТ опоры К вещи: нормаль грани. Клетка вещи = клетка опоры + этот шаг.
static inline SeedCell face_step_from(int cx, int cy, int cz,
                                      std::uint8_t face) {
    return seed_step(cx, cy, cz, anchor_face_axis(face), anchor_face_dir(face));
}

static quat orient_wall_basis(const World& world, int wallAxis) {
    const GravityFrame gf = steer_frame_of(&world.gravity());
    const int upAx = gf.axis != wallAxis ? gf.axis : (wallAxis == 2 ? 1 : 2);
    const float upSg = gf.axis != wallAxis ? static_cast<float>(gf.upSign) : 1.0f;
    vec3 bz{};
    seed_vec_set(bz, upAx, upSg);
    vec3 by{};
    seed_vec_set(by, wallAxis, wallAxis == 0 ? -1.0f : 1.0f);
    return quat_from_basis(cross(by, bz), by, bz);
}

Entity place_prop_on_wall(Registry& reg, const World& world, LayerId layer,
                          int wallCx, int wallCy, int wallCz,
                          std::uint8_t wallFace, PropId id) {
    if (!prop_valid(id) || wallFace >= 6) return entt::null;
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf =
        surface_face_at(grid, wallCx, wallCy, wallCz, wallFace);
    if (sf.columns == 0) return entt::null; // грань не экспонирована — отказ
    const int axis = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    // Клетка вещи — соседняя по нормали; её центр и есть база позиции.
    const SeedCell at = face_step_from(wallCx, wallCy, wallCz, wallFace);
    const PropDef& d = prop_def(id);
    const float thick = static_cast<float>(d.sizeYMm) * 0.001f;
    // Заподлицо: от центра клетки НАЗАД к реальной поверхности стены
    // (утопленность — `surface_recess_m`), на полтолщины корпуса + волос.
    const float slide = 0.5f * kCellSize - (0.5f * thick + 0.02f);
    vec3 pos = seed_cell_centre(at.x, at.y, at.z);
    seed_vec_add(pos, axis,
                 static_cast<float>(-dir) * (slide + surface_recess_m(sf)));
    const Entity e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf),
                                        id, layer, prop_wall_yaw(wallFace));
    if (e != entt::null) {
        const GravityFrame gf = steer_frame_of(&world.gravity());
        if (axis == 2 || gf.axis != 2 || gf.upSign != 1)
            if (PropMesh* pm = reg.try_get<PropMesh>(e))
                pm->q = orient_wall_basis(world, axis);
    }
    return e;
}

Entity place_prop_standing(Registry& reg, const World& world, LayerId layer,
                           int floorCx, int floorCy, int floorCz,
                           std::uint8_t floorFace, std::uint8_t backFace,
                           PropId id) {
    if (!prop_valid(id) || floorFace >= 6 || backFace >= 6) return entt::null;
    const int upAxis = anchor_face_axis(floorFace);
    const int upSign = anchor_face_dir(floorFace);
    const int backAxis = anchor_face_axis(backFace);
    const int backDir = anchor_face_dir(backFace);
    if (upAxis == backAxis) return entt::null;
    const MacroGrid& grid = world.grid();
    // ПОЛ: реальная грань опоры, смотрящая «вверх» фрейма.
    const SurfaceFace sff =
        surface_face_at(grid, floorCx, floorCy, floorCz, floorFace);
    if (sff.columns == 0) return entt::null;
    const SeedCell at = face_step_from(floorCx, floorCy, floorCz, floorFace);

    // СТЕНА ЗА СПИНОЙ: её клетка — шаг ПРОТИВ нормали `backFace` из клетки
    // вещи (нормаль смотрит на вещь, значит стена с другой стороны).
    const SeedCell wc = seed_step(at.x, at.y, at.z, backAxis, -backDir);
    const SurfaceFace sfw = surface_face_at(grid, wc.x, wc.y, wc.z, backFace);
    if (sfw.columns == 0) return entt::null;

    const PropDef& d = prop_def(id);
    const float depth = static_cast<float>(d.sizeYMm) * 0.001f;
    const float slide = 0.5f * kCellSize - (0.5f * depth + 0.02f);
    const float standM = surface_plane_m(sff, seed_cell_axis(
                                                  SeedCell{floorCx, floorCy,
                                                           floorCz},
                                                  upAxis));
    vec3 pos = seed_cell_centre(at.x, at.y, at.z);
    seed_vec_add(pos, backAxis,
                 static_cast<float>(-backDir) * (slide + surface_recess_m(sfw)));
    seed_vec_set(pos, upAxis,
                 standM + static_cast<float>(upSign) *
                              (0.5f * static_cast<float>(d.sizeZMm) * 0.001f +
                               0.01f));
    // Якорь — В ПОЛ, не в стену (вырезали пол — вещь падает).
    const Entity e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sff),
                                        id, layer, prop_wall_yaw(backFace));
    if (e != entt::null && floorFace != anchor_face_pack(2, +1)) {
        if (PropMesh* pm = reg.try_get<PropMesh>(e)) {
            vec3 bz{};
            seed_vec_set(bz, upAxis, static_cast<float>(upSign));
            vec3 by{};
            seed_vec_set(by, backAxis, backAxis == 0 ? -1.0f : 1.0f);
            pm->q = quat_from_basis(cross(by, bz), by, bz);
        }
    }
    return e;
}

Entity place_prop_hanging(Registry& reg, const World& world, LayerId layer,
                          int supCx, int supCy, int supCz,
                          std::uint8_t hangFace, PropId id, float dropM,
                          float yaw) {
    if (!prop_valid(id) || hangFace >= 6 || !std::isfinite(dropM) ||
        !std::isfinite(yaw))
        return entt::null;
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf = surface_face_at(grid, supCx, supCy, supCz, hangFace);
    if (sf.columns == 0) return entt::null; // нет честной опоры — не вешаем
    const int axis = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const float faceM =
        surface_plane_m(sf, seed_cell_axis(SeedCell{supCx, supCy, supCz}, axis));
    // Центр клетки ОПОРЫ по касательным осям (клетка вещи совпала бы с ней по
    // тангенсам — подвес смещён только по оси грани, поэтому разницы нет).
    vec3 pos = seed_cell_centre(supCx, supCy, supCz);
    seed_vec_set(pos, axis, faceM + static_cast<float>(dir) * dropM);
    const Entity e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf),
                                        id, layer, 0.0f);
    if (e != entt::null)
        if (PropMesh* pm = reg.try_get<PropMesh>(e))
            pm->q = prop_orient_on_face(anchor_face_pack(axis, -dir), yaw);
    return e;
}

Entity place_prop_at(Registry& reg, const World& world, LayerId layer,
                     const PropPlace& at, PropId id) {
    if (!prop_valid(id) || at.face >= 6 || !std::isfinite(at.q.x) ||
        !std::isfinite(at.q.y) || !std::isfinite(at.q.z) ||
        !std::isfinite(at.q.w))
        return entt::null;
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf =
        surface_column_at(grid, at.cx, at.cy, at.cz, at.face, at.su, at.sv);
    if (sf.columns == 0) return entt::null; // колонка не экспонирована — отказ
    const int axis = anchor_face_axis(at.face);
    const int dir = anchor_face_dir(at.face);

    const PropDef& d = prop_def(id);
    const float hx0 = 0.5f * static_cast<float>(d.sizeXMm) * 0.001f;
    const float hy0 = 0.5f * static_cast<float>(d.sizeYMm) * 0.001f;
    const float hz0 = 0.5f * static_cast<float>(d.sizeZMm) * 0.001f;
    const quat q = quat_normalize(at.q);
    // Габарит ПОВЁРНУТОЙ коробки по осям мира: |R| · h.
    const vec3 ex = quat_rotate(q, vec3{1.0f, 0.0f, 0.0f});
    const vec3 ey = quat_rotate(q, vec3{0.0f, 1.0f, 0.0f});
    const vec3 ez = quat_rotate(q, vec3{0.0f, 0.0f, 1.0f});
    const vec3 half{std::fabs(ex.x) * hx0 + std::fabs(ey.x) * hy0 + std::fabs(ez.x) * hz0,
                    std::fabs(ex.y) * hx0 + std::fabs(ey.y) * hy0 + std::fabs(ez.y) * hz0,
                    std::fabs(ex.z) * hx0 + std::fabs(ey.z) * hy0 + std::fabs(ez.z) * hz0};
    const float alongN = axis == 0 ? half.x : axis == 1 ? half.y : half.z;

    const SeedCell sup{at.cx, at.cy, at.cz};
    const GravityFrame t = seed_axis_frame(axis);
    vec3 pos = seed_cell_centre(at.cx, at.cy, at.cz);
    // Центр вещи — над центром НАЗВАННОГО атома по тангенсам грани.
    seed_vec_set(pos, t.tanA,
                 static_cast<float>(seed_cell_axis(sup, t.tanA)) * kCellSize +
                     (static_cast<float>(at.su) + 0.5f) * kVoxelSize);
    seed_vec_set(pos, t.tanB,
                 static_cast<float>(seed_cell_axis(sup, t.tanB)) * kCellSize +
                     (static_cast<float>(at.sv) + 0.5f) * kVoxelSize);
    // По нормали — от реальной поверхности этой колонки, зазор тот же, что у
    // стоячего глагола (1 см).
    constexpr float kPlaceGapM = 0.01f;
    seed_vec_set(pos, axis,
                 surface_plane_m(sf, seed_cell_axis(sup, axis)) +
                     static_cast<float>(dir) * (alongN + kPlaceGapM));
    // ГАБАРИТ ПО АТОМАМ — тем же предикатом, которым судит физика. Кожа в два
    // зазора: вещь заподлицо со стеной — законна, вещь В стене — отказ.
    constexpr float kFootSkinM = 2.0f * kPlaceGapM;
    const vec3 probe{half.x > kFootSkinM ? half.x - kFootSkinM : half.x,
                     half.y > kFootSkinM ? half.y - kFootSkinM : half.y,
                     half.z > kFootSkinM ? half.z - kFootSkinM : half.z};
    if (aabb_overlaps_solid(world, pos, probe)) return entt::null;
    const Entity e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf),
                                        id, layer, 0.0f);
    if (e != entt::null)
        if (PropMesh* pm = reg.try_get<PropMesh>(e)) pm->q = q;
    return e;
}

quat prop_orient_on_face(std::uint8_t face, float spin) {
    if (face >= 6 || !std::isfinite(spin)) return quat{};
    const int axis = anchor_face_axis(face);
    const float dir = static_cast<float>(anchor_face_dir(face));
    // Наклон, переводящий +Z модели в нормаль грани, затем поворот вокруг неё.
    quat tilt{};
    constexpr float kHalfPi = 1.5707963267948966f;
    if (axis == 2) {
        if (dir < 0.0f) tilt = quat{1.0f, 0.0f, 0.0f, 0.0f};  // 180° вокруг X
    } else {
        // +Z → ±X: поворот вокруг Y на ±90°; +Z → ±Y: вокруг X на ∓90°.
        const float a = (axis == 0 ? dir : -dir) * kHalfPi * 0.5f;
        tilt = axis == 0 ? quat{0.0f, std::sin(a), 0.0f, std::cos(a)}
                         : quat{std::sin(a), 0.0f, 0.0f, std::cos(a)};
    }
    // Поворот вокруг нормали в мире = поворот вокруг +Z модели до наклона.
    return quat_mul(tilt, quat_about_z(spin));
}

bool interact_fits_room(InteractId id,
                        std::span<const std::int16_t, kVerbCount> declared) {
    if (!interact_valid(id)) return false;
    const std::array<std::int16_t, kVerbCount>& pv =
        kInteractVerbs[static_cast<std::size_t>(id)];
    for (std::size_t v = 0; v < kVerbCount; ++v)
        if (pv[v] > 0 && declared[v] >= pv[v]) return true;
    return false;
}

bool interact_fits_room(InteractId id, const Room& r) {
    return interact_fits_room(id, r.declared);
}

int room_stand_spots(const World& world, const FloorRooms& rooms,
                     std::uint16_t id, std::uint32_t salt, StandSpot* out,
                     int max) {
    if (out == nullptr || max <= 0) return 0;
    const auto boxes = rooms.room_boxes(id);
    if (boxes.empty()) return 0;
    const MacroGrid& grid = world.grid();
    const SeedFaces faces = seed_faces(world.gravity());

    // Кандидаты с лучшим (наименьшим) хешем — вставка в отсортированный хвост
    // длины max; комнат на этаже тысячи, аллокатору тут делать нечего.
    std::uint32_t score[kMaxStandSpots];
    const int cap = max > kMaxStandSpots ? kMaxStandSpots : max;
    int n = 0;

    for (const RoomBox& b : boxes) {
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    // НЕврапнутые координаты уходят наружу (метры обязаны
                    // остаться смежными); врап — только для вопросов к сетке.
                    const int x = b.x + dx, y = b.y + dy, z = b.z + dz;
                    if (room_at(rooms, x, y, z) != id) continue; // чужая клетка
                    if (grid.mask(x, y, z).full()) continue;

                    const std::uint32_t sc = giga::spatial_hash(
                        wrap_macro(x), wrap_macro(y), wrap_macro(z), salt);
                    int at = n;
                    while (at > 0 && score[at - 1] > sc) --at;
                    if (at >= cap) continue; // хуже всех, кого уже держим

                    int di = -1;
                    for (int i = 0; i < faces.nDown && di < 0; ++i) {
                        const SeedCell s = seed_step(x, y, z, faces.down[i].axis,
                                                     faces.down[i].sign);
                        if (grid.cell(s.x, s.y, s.z) == kCellAir) continue;
                        const SurfaceFace f = surface_face_at(
                            grid, s.x, s.y, s.z,
                            anchor_face_pack(faces.down[i].axis,
                                             -faces.down[i].sign));
                        if (f.columns > 0 &&
                            anchor_alive(world, anchor_from_surface(f)))
                            di = i;
                    }
                    if (di < 0) continue;
                    const int upAxis = faces.down[di].axis;
                    const int upSign = -faces.down[di].sign;

                    // ...и стена сбоку — касательная плоскость ЭТОЙ опоры,
                    // тем же вопросом к атомам.
                    SeedFace walls[6];
                    std::uint32_t nWalls = 0;
                    for (int a = 0; a < 3; ++a) {
                        if (a == upAxis || !faces.tangent[a]) continue;
                        for (int sg = -1; sg <= 1; sg += 2) {
                            const SeedCell nb = seed_step(x, y, z, a, sg);
                            if (grid.cell(nb.x, nb.y, nb.z) == kCellAir)
                                continue;
                            if (surface_face_at(grid, nb.x, nb.y, nb.z,
                                                anchor_face_pack(a, -sg))
                                    .columns == 0)
                                continue;
                            walls[nWalls++] = SeedFace{a, sg};
                        }
                    }
                    if (nWalls == 0) continue;
                    const SeedFace wall = walls[(sc >> 16) % nWalls];

                    for (int k = (n < cap ? n : cap - 1); k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    // Наружу уходит клетка ОПОРЫ (её и берёт глагол
                    // постановки), а не воздушная клетка вещи.
                    const SeedCell sup = seed_step(x, y, z, upAxis, -upSign);
                    out[at] = StandSpot{
                        static_cast<std::int16_t>(sup.x),
                        static_cast<std::int16_t>(sup.y),
                        static_cast<std::int16_t>(sup.z),
                        anchor_face_pack(upAxis, upSign),
                        anchor_face_pack(wall.axis, -wall.sign)};
                    if (n < cap) ++n;
                }
    }
    return n;
}

} // namespace giga::game
