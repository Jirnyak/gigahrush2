#include "game/interactor.h"

#include <cstring>

#include "ecs/components.h"
#include "game/item_need.h"
#include "game/prop_system.h"

namespace giga::game {

namespace {

inline void fnv_bytes(std::uint64_t& h, const void* p, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (std::size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 0x100000001b3ull;
    }
}
inline void fnv_f(std::uint64_t& h, float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, sizeof u);
    fnv_bytes(h, &u, sizeof u);
}

inline void census_add(InteractorCensus& c, const Transform& tr,
                       const Interactable& ia) {
    ++c.hangs;
    if (ia.kind == Interactable::Kind::Serve) ++c.serve;
    std::uint64_t h = 0xcbf29ce484222325ull;
    fnv_f(h, tr.pos.x);
    fnv_f(h, tr.pos.y);
    fnv_f(h, tr.pos.z);
    const std::uint8_t kind = static_cast<std::uint8_t>(ia.kind);
    const std::uint8_t active = ia.active ? 1u : 0u;
    fnv_bytes(h, &kind, 1);
    fnv_bytes(h, &active, 1);
    c.print += h;
}

} // namespace

CondId interact_lock(const Registry& reg, Entity e) {
    if (!reg.valid(e)) return kNoCond;
    if (const InteractLock* lk = reg.try_get<InteractLock>(e);
        lk != nullptr && lk->cond != kNoCond)
        return lk->cond;
    const Interactable* ia = reg.try_get<Interactable>(e);
    return ia != nullptr && interact_valid(ia->row) ? interact_def(ia->row).need
                                                    : kNoCond;
}

void attach_interact_lock(Registry& reg, Entity e, CondId cond,
                          ItemId needItem) {
    if (!reg.valid(e)) return;
    if (cond == kNoCond) {
        reg.remove<InteractLock>(e);
        if (needItem == kInvalidItem) reg.remove<NeedItem>(e);
        else reg.emplace_or_replace<NeedItem>(e, NeedItem{needItem});
        return;
    }
    reg.emplace_or_replace<InteractLock>(e, InteractLock{cond});
    if (needItem != kInvalidItem)
        reg.emplace_or_replace<NeedItem>(e, NeedItem{needItem});
}

bool interact_can_access(const Registry& reg, Entity e, Entity actor,
                         const LockGate& gate) {
    if (!reg.valid(e)) return false;
    return gate.allows(actor, interact_lock(reg, e), need_item_of(reg, e));
}

InteractorCensus interactor_census(const Registry& reg, LayerId layer) {
    InteractorCensus c{};
    auto view = reg.view<const Transform, const Interactable, const PropOf>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        census_add(c, tr, view.get<const Interactable>(e));
    }
    auto bare = reg.view<const Transform, const Interactable,
                         const AnchorCarrierTag>();
    for (auto e : bare) {
        const Transform& tr = bare.get<const Transform>(e);
        if (tr.layer != layer) continue;
        census_add(c, tr, bare.get<const Interactable>(e));
    }
    return c;
}

} // namespace giga::game
