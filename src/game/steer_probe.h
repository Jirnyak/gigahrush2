#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/ai.h"
#include "game/embody.h"
#include "game/guide.h"
#include "game/wander.h"
#include "world/level_stack.h"

namespace giga::game {

struct SteerCensus {
    std::uint32_t led[kSteerRankCount] = {};
    std::uint32_t peleng[kSteerRankCount] = {};
    std::uint32_t stalled[kSteerRankCount] = {};
    std::uint32_t stalledPeleng[kSteerRankCount] = {};
};

inline SteerCensus steer_census(const Registry& reg, LayerId layer,
                                std::uint64_t tick) {
    SteerCensus out;
    auto view = reg.view<const Steer, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const Steer& s = view.get<const Steer>(e);
        if (s.rank == SteerRank::None || s.rank >= SteerRank::Count) continue;
        if (static_cast<std::uint32_t>(tick) - s.tick >= kWanderPeriod) continue;
        const Decider dec = decider_of(reg, e);
        if (dec == Decider::Human || dec == Decider::None) continue;
        const std::size_t r = static_cast<std::size_t>(s.rank);
        const bool dir = s.target.kind == TargetKind::Dir;
        ++out.led[r];
        if (dir) ++out.peleng[r];
        const SteerProgress* p = reg.try_get<const SteerProgress>(e);
        if (p == nullptr || !p->stalled) continue;
        ++out.stalled[r];
        if (dir) ++out.stalledPeleng[r];
    }
    return out;
}

} // namespace giga::game
