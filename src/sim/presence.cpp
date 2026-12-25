#include "sim/presence.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/wrap.h"
#include "ecs/components.h"
#include "world/types.h"

namespace giga {
namespace {

vec3 g_centers[kMaxPresenceCenters];
std::uint32_t g_centerCount = 0;

}

void presence_set_centers(const vec3* centers, std::uint32_t n) {
    g_centerCount = 0;
    if (!centers) return;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (!std::isfinite(centers[i].x) || !std::isfinite(centers[i].y) ||
            !std::isfinite(centers[i].z))
            continue;
        if (g_centerCount >= kMaxPresenceCenters) continue;
        g_centers[g_centerCount++] = centers[i];
    }
}

std::uint32_t presence_center_count() { return g_centerCount; }

std::uint32_t presence_query(const Entity* items, std::uint32_t n, const Registry& reg,
                             PresenceNear* out, std::uint32_t cap) {
    if (items == nullptr || out == nullptr || g_centerCount == 0 || cap == 0) return 0;
    auto closer = [](const PresenceNear& a, const PresenceNear& b) {
        return a.d2 != b.d2 ? a.d2 < b.d2 : a.e < b.e;
    };
    std::uint32_t got = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        const Transform* tr = reg.try_get<const Transform>(items[i]);
        if (tr == nullptr) continue;
        float best = std::numeric_limits<float>::infinity();
        for (std::uint32_t k = 0; k < g_centerCount; ++k) {
            const float d2 = wrap_dist2(g_centers[k], tr->pos, kWorldExtent);
            if (d2 < best) best = d2;
        }
        // Нечисловое место оставляет бесконечность: такая сущность в пузырь не входит
        if (!std::isfinite(best)) continue;
        const PresenceNear cand{best, items[i]};
        if (got < cap) {
            out[got++] = cand;
            std::push_heap(out, out + got, closer);
        } else if (closer(cand, out[0])) {
            std::pop_heap(out, out + got, closer);
            out[got - 1] = cand;
            std::push_heap(out, out + got, closer);
        }
    }
    std::sort(out, out + got, closer);
    return got;
}

}
