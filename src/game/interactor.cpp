#include "game/interactor.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/prop_system.h"

namespace giga::game {

InteractorCensus interactor_census(const Registry& reg, LayerId layer) {
    InteractorCensus c{};
    auto view = reg.view<const Transform, const Interactable, const PropOf>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const Interactable& ia = view.get<const Interactable>(e);
        ++c.hangs;
        if (ia.kind == Interactable::Kind::Serve) ++c.serve;
        std::uint64_t h = fnv64_bytes(kFnv64Basis, &tr.pos, sizeof tr.pos);
        const std::uint8_t kind = static_cast<std::uint8_t>(ia.kind);
        const std::uint8_t active = ia.active ? 1u : 0u;
        h = fnv64_bytes(h, &kind, 1);
        h = fnv64_bytes(h, &active, 1);
        c.print += h;
    }
    return c;
}

} // namespace giga::game
