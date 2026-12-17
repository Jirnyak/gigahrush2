#include "sim/anchor.h"

#include <cmath>
#include <vector>

#include "core/wrap.h"
#include "world/types.h"

namespace giga {

namespace {

static_assert(kMaxBodyParts <= 32, "AnchorLoad::nodes — бит на узел: частей больше 32 в u32 не лягут");

bool finite_frame(const Frame& f) {
    return std::isfinite(f.pos.x) && std::isfinite(f.pos.y) && std::isfinite(f.pos.z) &&
           std::isfinite(f.q.x) && std::isfinite(f.q.y) && std::isfinite(f.q.z) &&
           std::isfinite(f.q.w);
}

Frame anchor_node_frame(const Registry& reg, Entity to, std::uint8_t node) {
    if (node != 0u)
        if (const BodyParts* bp = reg.try_get<const BodyParts>(to);
            bp != nullptr && node < bp->count)
            return Frame{bp->part[node].pos, bp->part[node].q};
    const Transform& tr = reg.get<const Transform>(to);
    return Frame{tr.pos, tr.q};
}

}

void anchor_attach(Registry& reg, Entity e, Entity to, std::uint8_t node, const Frame& local,
                   float force) {
    Anchor a;
    a.to = to;
    a.node = node;
    a.local = local;
    a.at = frame_mul(anchor_node_frame(reg, to, node), local);
    a.force = force;
    if (const Transform* tr = reg.try_get<const Transform>(e))
        a.miss = length(wrap_delta3(tr->pos, a.at.pos, kWorldExtent));
    reg.emplace_or_replace<Anchor>(e, a);
    reg.get_or_emplace<AnchorLoad>(to).nodes |= 1u << node;
}

void anchor_release(Registry& reg, Entity e) {
    const Anchor* a = reg.try_get<const Anchor>(e);
    if (a == nullptr) return;
    const Entity to = a->to;
    reg.remove<Anchor>(e);
    if (to == entt::null || !reg.valid(to)) return;
    AnchorLoad* load = reg.try_get<AnchorLoad>(to);
    if (load == nullptr) return;
    load->nodes = 0u;
    for (auto [other, oa] : reg.view<const Anchor>().each())
        if (oa.to == to) load->nodes |= 1u << oa.node;
}

AnchorTick anchor_step(Registry& reg) {
    AnchorTick out;
    for (auto [to, load] : reg.view<AnchorLoad>().each()) load.nodes = 0u;
    static thread_local std::vector<Entity> orphaned;
    orphaned.clear();
    auto view = reg.view<Anchor>();
    for (auto e : view) {
        Anchor& a = view.get<Anchor>(e);
        if (a.to == entt::null || !reg.valid(a.to) || !reg.all_of<Transform>(a.to) ||
            a.node >= kMaxBodyParts) {
            orphaned.push_back(e);
            continue;
        }
        const Frame at = frame_mul(anchor_node_frame(reg, a.to, a.node), a.local);
        if (finite_frame(at)) a.at = Frame{wrap_pos(at.pos, kWorldExtent), at.q};
        if (Transform* tr = reg.try_get<Transform>(e)) {
            if (!(a.force > 0.0f)) {
                tr->pos = a.at.pos;
                tr->q = a.at.q;
            }
            tr->layer = reg.get<const Transform>(a.to).layer;
        }
        reg.get_or_emplace<AnchorLoad>(a.to).nodes |= 1u << a.node;
        ++out.held;
    }
    for (Entity e : orphaned) reg.remove<Anchor>(e);
    out.released = static_cast<std::uint32_t>(orphaned.size());
    return out;
}

}
