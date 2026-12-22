#include "game/hit_layer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/wrap.h"
#include "game/body_pose.h"
#include "game/prop_system.h"
#include "sim/cell_bins.h"
#include "world/atom_box.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr int kStaleSkips = 16;
constexpr float kNudgeM = 1e-3f;
constexpr std::int32_t kAtomRing = kMacroDim * kSubDim;

struct StrikeQueue {
    std::vector<HitStamp> unstamp;
    CellBins owners;
    bool dirty = true;
};

void strike_queue_unstamp(Registry& reg, Entity e) {
    reg.ctx().get<StrikeQueue>().unstamp.push_back(reg.get<HitStamp>(e));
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

bool inside(const AtomRange& r, const std::int32_t g[3]) {
    for (int i = 0; i < 3; ++i)
        if (g[i] < r.g0[i] || g[i] > r.g1[i]) return false;
    return true;
}

bool holds_wrapped(const AtomRange& r, const int A[3]) {
    for (int i = 0; i < 3; ++i) {
        std::int32_t d = (A[i] - r.g0[i]) % kAtomRing;
        if (d < 0) d += kAtomRing;
        if (d > r.g1[i] - r.g0[i]) return false;
    }
    return true;
}

template <class F>
void for_each_atom(const AtomRange& r, F&& f) {
    std::int32_t g[3];
    for (g[2] = r.g0[2]; g[2] <= r.g1[2]; ++g[2])
        for (g[1] = r.g0[1]; g[1] <= r.g1[1]; ++g[1])
            for (g[0] = r.g0[0]; g[0] <= r.g1[0]; ++g[0]) f(g);
}

void put(MacroGrid& grid, const std::int32_t g[3], bool on) {
    const int cx = atom_cell(g[0]), cy = atom_cell(g[1]), cz = atom_cell(g[2]);
    const std::size_t ci = macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const int bit = sub_bit(g[0] - cx * kSubDim, g[1] - cy * kSubDim, g[2] - cz * kSubDim);
    if (on) grid.struck().add(ci, bit);
    else grid.struck().remove(ci, bit);
}

void paint(MacroGrid& grid, const AtomRange& r, bool on) {
    for_each_atom(r, [&](const std::int32_t g[3]) { put(grid, g, on); });
}

void repaint(MacroGrid& grid, const AtomRange& was, const AtomRange& now) {
    for_each_atom(was, [&](const std::int32_t g[3]) {
        if (!inside(now, g)) put(grid, g, false);
    });
    for_each_atom(now, [&](const std::int32_t g[3]) {
        if (!inside(was, g)) put(grid, g, true);
    });
}

void atom_of(const SubRayHit& h, int A[3]) {
    A[0] = h.cx * kSubDim + h.sx;
    A[1] = h.cy * kSubDim + h.sy;
    A[2] = h.cz * kSubDim + h.sz;
}

bool holds(const HitStamp& s, const int A[3], std::uint8_t& part) {
    for (std::uint8_t i = 0; i < s.count; ++i)
        if (holds_wrapped(s.part[i], A)) {
            part = i;
            return true;
        }
    return false;
}

vec3 range_centre(const AtomRange& r) {
    return vec3{0.5f * static_cast<float>(r.g0[0] + r.g1[0] + 1) * kVoxelSize,
                0.5f * static_cast<float>(r.g0[1] + r.g1[1] + 1) * kVoxelSize,
                0.5f * static_cast<float>(r.g0[2] + r.g1[2] + 1) * kVoxelSize};
}

StrikeHit strike_owner(const Registry& reg, LayerId layer, const SubRayHit& h) {
    StrikeHit out;
    const StrikeQueue* q = reg.ctx().find<StrikeQueue>();
    if (q == nullptr) return out;
    int A[3];
    atom_of(h, A);
    const vec3 at{(static_cast<float>(A[0]) + 0.5f) * kVoxelSize,
                  (static_cast<float>(A[1]) + 0.5f) * kVoxelSize,
                  (static_cast<float>(A[2]) + 0.5f) * kVoxelSize};
    q->owners.for_each_near_8m(layer, at, [&](Entity e) {
        if (out.owner != entt::null || !reg.valid(e)) return;
        const HitStamp* s = reg.try_get<const HitStamp>(e);
        if (s == nullptr || s->layer != layer) return;
        std::uint8_t part = 0;
        if (!holds(*s, A, part)) return;
        const RigidBody* rb = reg.try_get<const RigidBody>(e);
        const Entity top = rb != nullptr ? chain_top(e, *rb) : e;
        out.owner = reg.valid(top) ? top : e;
        out.body = e;
        out.part = part;
    });
    return out;
}

}

std::uint32_t hit_layer_step(Registry& reg, LevelStack& stack, LayerId layer,
                             std::uint64_t tick) {
    if (!stack.valid(layer)) return 0;
    StrikeQueue* q = reg.ctx().find<StrikeQueue>();
    if (q == nullptr) {
        q = &reg.ctx().emplace<StrikeQueue>();
        reg.on_destroy<HitStamp>().connect<&strike_queue_unstamp>();
    }
    auto drain = [&]() {
        for (const HitStamp& s : q->unstamp)
            if (stack.valid(s.layer))
                for (std::uint8_t i = 0; i < s.count; ++i)
                    paint(stack.layer(s.layer).grid(), s.part[i], false);
        if (!q->unstamp.empty()) q->dirty = true;
        q->unstamp.clear();
    };
    drain();

    MacroGrid& grid = stack.layer(layer).grid();
    const std::uint32_t seen = static_cast<std::uint32_t>(tick) + 1u;
    std::uint32_t restamped = 0;
    AtomRange now[kMaxBodyParts];
    auto visit = [&](Entity e, std::uint8_t n) {
        HitStamp* s = reg.try_get<HitStamp>(e);
        if (s != nullptr && s->layer == layer && s->count == n) {
            bool moved = false;
            for (std::uint8_t i = 0; i < n; ++i) {
                if (same(s->part[i], now[i])) continue;
                repaint(grid, s->part[i], now[i]);
                s->part[i] = now[i];
                moved = true;
            }
            s->seen = seen;
            if (moved) {
                ++restamped;
                q->dirty = true;
            }
            return;
        }
        if (s != nullptr) {
            if (stack.valid(s->layer))
                for (std::uint8_t i = 0; i < s->count; ++i)
                    paint(stack.layer(s->layer).grid(), s->part[i], false);
        } else {
            s = &reg.emplace<HitStamp>(e);
        }
        s->layer = layer;
        s->count = n;
        s->seen = seen;
        for (std::uint8_t i = 0; i < n; ++i) {
            s->part[i] = now[i];
            paint(grid, now[i], true);
        }
        ++restamped;
        q->dirty = true;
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

    static thread_local std::vector<Entity> gone;
    gone.clear();
    for (auto [e, s] : reg.view<const HitStamp>().each())
        if (s.layer == layer && s.seen != seen) gone.push_back(e);
    for (Entity e : gone) reg.remove<HitStamp>(e);
    drain();

    if (q->dirty) {
        q->owners.clear();
        for (auto [e, s] : reg.view<const HitStamp>().each()) {
            if (s.count == 0) continue;
            const vec3 c = wrap_pos(range_centre(s.part[0]), kWorldExtent);
            q->owners.add(cell_bin_8m_key(s.layer, cell_bin_8m_coord(c.x),
                                          cell_bin_8m_coord(c.y), cell_bin_8m_coord(c.z)),
                          e);
        }
        q->owners.build();
        q->dirty = false;
    }
    return restamped;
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
        hit = strike_owner(reg, layer, out);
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
    static thread_local std::vector<const HitStamp*> mine;
    mine.clear();
    if (const HitStamp* s = reg.try_get<const HitStamp>(shooter)) mine.push_back(s);
    for (auto [e, an, s] : reg.view<const Anchor, const HitStamp>().each())
        if (an.to == shooter) mine.push_back(&s);
    const float dl = length(dir);
    if (mine.empty() || !(dl > 1e-6f)) return 0.0f;

    float reach = 0.0f;
    for (const HitStamp* s : mine)
        for (std::uint8_t i = 0; i < s->count; ++i) {
            const AtomRange& r = s->part[i];
            const vec3 span{static_cast<float>(r.g1[0] - r.g0[0] + 1) * kVoxelSize,
                            static_cast<float>(r.g1[1] - r.g0[1] + 1) * kVoxelSize,
                            static_cast<float>(r.g1[2] - r.g0[2] + 1) * kVoxelSize};
            reach = std::max(reach, length(wrap_delta3(eye, range_centre(r), kWorldExtent)) +
                                        length(span) + kVoxelSize);
        }
    if (!(reach > 0.0f)) return 0.0f;

    const vec3 d = dir * (reach / dl);
    float t0 = 0.0f;
    float birth = 0.0f;
    for (int pass = 0; pass < kAtomRing; ++pass) {
        SubRayHit out;
        if (!sub_march(grid, eye + d * t0, eye + d, out, RaySees::Strike)) break;
        out.t = t0 + out.t * (1.0f - t0);
        if (!out.struck) break;
        int A[3];
        atom_of(out, A);
        bool own = false;
        for (const HitStamp* s : mine) {
            std::uint8_t part = 0;
            if (holds(*s, A, part)) {
                own = true;
                break;
            }
        }
        if (!own) break;
        birth = atom_exit(out, eye, d).t;
        t0 = birth + kNudgeM / reach;
        if (!(t0 < 1.0f)) break;
    }
    // плюс атом: штамп тела прыгает за тик на целый атом и догнал бы медленный снаряд у себя
    return birth > 0.0f ? birth * reach + kVoxelSize : 0.0f;
}

}
