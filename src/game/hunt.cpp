#include "core/rng.h"
#include "game/hunt.h"

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/prey.h"
#include "world/types.h"

namespace giga::game {

namespace {


} // namespace

bool mob_hunts_npcs(std::uint32_t mobId, std::uint64_t tick) {
    const std::uint64_t phase =
        static_cast<std::uint64_t>(hash_u32(mobId ^ 0x2f6a1c7bu)) % kHuntEpochTicks;
    const std::uint32_t epoch =
        static_cast<std::uint32_t>((tick + phase) / kHuntEpochTicks);
    const std::uint32_t h = hash_u32((mobId * 0x9e3779b9u) ^ hash_u32(epoch));
    return h % kHuntShare == 0u;
}

void fill_npc_bins_8m(const Registry& reg, LayerId layer, CellBins& bins) {
    bins.clear();
    for (auto e : reg.view<const NpcRef, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.all_of<Dead>(e)) continue;
        bins.add(cell_bin_8m_key(static_cast<std::uint32_t>(layer),
                                 cell_bin_8m_coord(tr.pos.x),
                                 cell_bin_8m_coord(tr.pos.y),
                                 cell_bin_8m_coord(tr.pos.z)),
                 e);
    }
    bins.build();
}

Prey nearest_prey(const Registry& reg, const NpcPool& pool, LayerId layer,
                  const vec3& from, float radius, const CellBins* bins8m) {
    Prey best;
    float bestD2 = radius * radius;

    auto consider = [&](Entity e) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) return;
        // The camera holder belongs to the caller's own, longer-ranged target rule.
        if (reg.all_of<CameraTag>(e)) return;
        if (reg.all_of<Dead>(e)) return;

        const NpcId id = reg.get<const NpcRef>(e).id;
        if (!pool.valid(id)) return;
        if (!mob_hostile_to(pool, id)) return;   // Cultists, by body and not by row

        const float dx = wrap_delta_f(from.x, tr.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(from.y, tr.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(from.z, tr.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > bestD2 || (d2 == bestD2 && (best.e == entt::null || e >= best.e)))
            return;
        bestD2 = d2;
        best.e = e;
        best.pos = tr.pos;
    };

    if (bins8m != nullptr) {
        bins8m->for_each_near_8m(static_cast<std::uint32_t>(layer), from,
                                 consider);
    } else {
        for (auto e : reg.view<const NpcRef, const Transform>()) consider(e);
    }
    return best;
}

} // namespace giga::game
