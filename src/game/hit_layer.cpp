#include "game/hit_layer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/wrap.h"
#include "game/body_pose.h"
#include "game/prop_system.h"
#include "world/atom_box.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr int kStaleSkips = 16;
constexpr float kNudgeM = 1e-3f;

struct StampDebt {
    Entity e;
    LayerId layer;
    std::uint32_t head;
};

struct StrikeQueue {
    std::vector<StampDebt> unstamp;
};

void strike_queue_unstamp(Registry& reg, Entity e) {
    const HitStamp& s = reg.get<const HitStamp>(e);
    reg.ctx().get<StrikeQueue>().unstamp.push_back({e, s.layer, s.head});
}

bool range_of(const vec3& pos, const quat& q, const vec3& half, AtomRange& r) {
    const float c[3] = {pos.x, pos.y, pos.z};
    const AtomAxes a = atom_axes(q);
    const float e[3] = {
        std::fabs(a.x.x) * half.x + std::fabs(a.y.x) * half.y + std::fabs(a.z.x) * half.z,
        std::fabs(a.x.y) * half.x + std::fabs(a.y.y) * half.y + std::fabs(a.z.y) * half.z,
        std::fabs(a.x.z) * half.x + std::fabs(a.y.z) * half.y + std::fabs(a.z.z) * half.z};
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(c[i]) || !std::isfinite(e[i]) || !(e[i] >= 0.0f)) return false;
        r.g0[i] = static_cast<std::int32_t>(std::floor((c[i] - e[i]) / kVoxelSize));
        r.g1[i] = static_cast<std::int32_t>(std::floor((c[i] + e[i]) / kVoxelSize));
    }
    return true;
}

bool same(const AtomRange& a, const AtomRange& b) {
    return std::memcmp(&a, &b, sizeof(AtomRange)) == 0;
}

vec3 range_centre(const AtomRange& r) {
    return vec3{0.5f * static_cast<float>(r.g0[0] + r.g1[0] + 1) * kVoxelSize,
                0.5f * static_cast<float>(r.g0[1] + r.g1[1] + 1) * kVoxelSize,
                0.5f * static_cast<float>(r.g0[2] + r.g1[2] + 1) * kVoxelSize};
}

const HitStamp* stamp_of(const Registry& reg, Entity e) {
    return reg.valid(e) ? reg.try_get<const HitStamp>(e) : nullptr;
}

template <class F>
void for_each_struck(const MacroGrid& grid, const SubRayHit& h, F&& f) {
    grid.owners().for_each_owner(macro_index(h.cx, h.cy, h.cz), sub_bit(h.sx, h.sy, h.sz),
                                 0u, f);
}

float box_gap2(const vec3& pos, const quat& q, const vec3& half, const vec3& at) {
    const vec3 r = quat_rotate(quat_conj(q), wrap_delta3(pos, at, kWorldExtent));
    const vec3 out{std::fmax(std::fabs(r.x) - half.x, 0.0f), std::fmax(std::fabs(r.y) - half.y, 0.0f),
                   std::fmax(std::fabs(r.z) - half.z, 0.0f)};
    return dot(out, out);
}

float part_gap2(const Registry& reg, Entity e, std::uint8_t part, const vec3& at) {
    if (const BodyParts* bp = reg.try_get<const BodyParts>(e); bp != nullptr && part < bp->count)
        return box_gap2(bp->part[part].pos, bp->part[part].q, bp->part[part].half, at);
    const Transform* tr = reg.try_get<const Transform>(e);
    const AABB* box = reg.try_get<const AABB>(e);
    return tr != nullptr && box != nullptr ? box_gap2(tr->pos, tr->q, box->half, at) : kWorldExtent;
}

// Атом 0,25 м делят соседние части; по номеру части голова доставалась бы торсу — берётся ближняя к лучу
StrikeHit strike_owner(const Registry& reg, const MacroGrid& grid, LayerId layer,
                       const SubRayHit& h, const vec3& at) {
    StrikeHit out;
    float best = 0.0f;
    for_each_struck(grid, h, [&](const AtomOwner& o) {
        const Entity e{o.id};
        const HitStamp* s = stamp_of(reg, e);
        if (s == nullptr || s->layer != layer) return;
        const float gap = part_gap2(reg, e, o.part, at);
        if (out.body != entt::null &&
            (gap > best || (gap == best && (out.body < e || (out.body == e && out.part <= o.part)))))
            return;
        best = gap;
        out.body = e;
        out.part = o.part;
    });
    if (out.body == entt::null) return out;
    const RigidBody* rb = reg.try_get<const RigidBody>(out.body);
    const Entity top = rb != nullptr ? chain_top(out.body, *rb) : out.body;
    out.owner = reg.valid(top) ? top : out.body;
    return out;
}

}

void hit_layer_step(Registry& reg, LevelStack& stack, LayerId layer,
                    std::uint64_t tick) {
    if (!stack.valid(layer)) return;
    StrikeQueue* q = reg.ctx().find<StrikeQueue>();
    if (q == nullptr) {
        q = &reg.ctx().emplace<StrikeQueue>();
        reg.on_destroy<HitStamp>().connect<&strike_queue_unstamp>();
    }
    auto drain = [&]() {
        for (const StampDebt& d : q->unstamp)
            if (stack.valid(d.layer))
                stack.layer(d.layer).grid().owners().drop(d.head, entt::to_integral(d.e));
        q->unstamp.clear();
    };
    drain();

    AtomOwners& owners = stack.layer(layer).grid().owners();
    const std::uint32_t seen = static_cast<std::uint32_t>(tick) + 1u;
    AtomRange now[kMaxBodyParts];
    auto visit = [&](Entity e, std::uint8_t n) {
        HitStamp* s = reg.try_get<HitStamp>(e);
        if (s == nullptr) s = &reg.emplace<HitStamp>(e);
        s->seen = seen;
        if (s->layer == layer && s->count == n && std::equal(now, now + n, s->part, same))
            return;
        const std::uint32_t id = entt::to_integral(e);
        if (stack.valid(s->layer)) stack.layer(s->layer).grid().owners().drop(s->head, id);
        s->layer = layer;
        s->head = AtomOwners::kNone;
        s->count = n;
        for (std::uint8_t i = 0; i < n; ++i) {
            s->part[i] = now[i];
            for_each_range_cell(now[i].g0, now[i].g1,
                                [&](std::size_t ci, const int*, const SubMask& bits) {
                                    s->head = owners.put(ci, bits, id, i, 0u, s->head);
                                });
        }
    };

    for (auto [e, bp, tr] : reg.view<const BodyParts, const Transform>().each()) {
        if (tr.layer != layer) continue;
        std::uint8_t n = 0;
        const std::uint8_t count = std::min(bp.count, kMaxBodyParts);
        for (std::uint8_t i = 0; i < count; ++i)
            if (range_of(bp.part[i].pos, bp.part[i].q, bp.part[i].half, now[n])) ++n;
        visit(e, n);
    }
    for (auto [e, rb, tr, box] :
         reg.view<const RigidBody, const Transform, const AABB>(entt::exclude<BodyParts>).each()) {
        if (tr.layer != layer) continue;
        visit(e, static_cast<std::uint8_t>(range_of(tr.pos, tr.q, box.half, now[0]) ? 1 : 0));
    }

    for (auto [e, s] : reg.view<const HitStamp>().each())
        if (s.layer == layer && s.seen != seen) reg.remove<HitStamp>(e);
    drain();
}

bool strike_march(const Registry& reg, const MacroGrid& grid, LayerId layer,
                  const vec3& a, const vec3& b, SubRayHit& out, Entity& pin,
                  StrikeHit& hit, Entity ignore) {
    hit = StrikeHit{};
    const vec3 d = b - a;
    const float len = length(d);
    float t0 = 0.0f;
    for (int pass = 0; pass < kStaleSkips; ++pass) {
        if (!solid_march(reg, grid, layer, a + d * t0, b, out, pin, ignore, RaySees::Strike))
            return false;
        out.t = t0 + out.t * (1.0f - t0);
        if (!out.struck) return true;
        hit = strike_owner(reg, grid, layer, out, a + d * out.t);
        if (hit.owner != entt::null) return true;
        if (!(len > kNudgeM)) return false;
        t0 = atom_exit(out, a, d).t + kNudgeM / len;
        if (!(t0 < 1.0f)) return false;
    }
    return false;
}

float shot_birth(const Registry& reg, const MacroGrid& grid, Entity shooter,
                 const vec3& eye, const vec3& dir) {
    if (!reg.valid(shooter)) return 0.0f;
    const float dl = length(dir);
    if (!(dl > 1e-6f)) return 0.0f;

    float reach = 0.0f;
    auto extend = [&](const HitStamp& s) {
        for (std::uint8_t i = 0; i < s.count; ++i) {
            const AtomRange& r = s.part[i];
            const vec3 span{static_cast<float>(r.g1[0] - r.g0[0] + 1) * kVoxelSize,
                            static_cast<float>(r.g1[1] - r.g0[1] + 1) * kVoxelSize,
                            static_cast<float>(r.g1[2] - r.g0[2] + 1) * kVoxelSize};
            reach = std::max(reach, length(wrap_delta3(eye, range_centre(r), kWorldExtent)) +
                                        length(span) + kVoxelSize);
        }
    };
    if (const HitStamp* s = stamp_of(reg, shooter)) extend(*s);
    for (auto [e, an, s] : reg.view<const Anchor, const HitStamp>().each())
        if (an.to == shooter) extend(s);
    if (!(reach > 0.0f)) return 0.0f;

    const vec3 d = dir * (reach / dl);
    float t0 = 0.0f;
    float foreign = 1.0f;
    while (t0 < 1.0f) {
        SubRayHit out;
        if (!sub_march(grid, eye + d * t0, eye + d, out, RaySees::Strike)) break;
        out.t = t0 + out.t * (1.0f - t0);
        bool own = false;
        if (out.struck)
            for_each_struck(grid, out, [&](const AtomOwner& o) {
                const Entity e{o.id};
                if (stamp_of(reg, e) == nullptr) return;
                const Anchor* an = reg.try_get<const Anchor>(e);
                own = own || e == shooter || (an != nullptr && an->to == shooter);
            });
        if (!own) {
            foreign = out.t;
            break;
        }
        // Луч вдоль грани выходит из кубика там же, где вошёл: счёт от одной грани стоял бы на месте
        t0 = std::max(t0, atom_exit(out, eye, d).t) + kNudgeM / reach;
    }
    // плюс атом: штамп тела прыгает за тик на целый атом и догнал бы медленный снаряд у себя;
    // но не за первый чужой кубик: дальше по лучу снова лежат свои
    return t0 > 0.0f ? std::min(t0 * reach + kVoxelSize, foreign * reach) : 0.0f;
}

}
