#include "game/elevator.h"

#include "ecs/components.h"
#include "game/embody.h"
#include "game/fast_travel.h"

namespace giga::game {

RideResult ride_elevator(Registry& reg, NpcPool& pool,
                         const FloorRegistry& registry, Entity player,
                         int fromFloor, int dir, std::uint8_t arrivalCoord,
                         int landHub) {
    RideResult r;
    r.player = player;
    r.floor = fromFloor;
    if (auto* tr = reg.try_get<Transform>(player)) r.layer = tr->layer;

    // Resolve the destination FIRST, before touching the player, so a blocked
    // ride leaves no half-folded state.
    const int dstFloor = fromFloor + dir;
    const LayerId dstLayer = registry.layer_at(dstFloor);
    if (dstLayer == kInvalidLayer) return r; // no such loaded floor -> no-op

    // Recover the alife record behind this body; refuse if it isn't embodied.
    NpcRef npcRef{};
    if (auto* ref = reg.try_get<NpcRef>(player)) npcRef = *ref;
    const NpcId id = npcRef.id;
    if (id == kInvalidNpc) return r;
    // Протухшая ссылка (слот записи переиздан) — не поездка: тело вселилось бы
    // в чужую запись. И без положения ехать нечему.
    if (!npc_ref_current(pool, npcRef) || !reg.all_of<Transform>(player))
        return r;

    Transform& tr = reg.get<Transform>(player);
    // Клетка записи — из живого положения (тем же правилом, что fold_back),
    // координата вдоль шахты — этаж прибытия.
    pool.cx(id) = cell_of_body(tr.pos.x);
    pool.cy(id) = cell_of_body(tr.pos.y);
    pool.cz(id) = arrivalCoord;
    if (landHub >= 0 && landHub < kFastHubsPerFloor)
        fast_hub_cell(landHub, pool.cx(id), pool.cy(id));
    pool.set_floor(id, static_cast<std::int16_t>(dstFloor));

    tr.pos = embody_cell_centre(pool, id);
    tr.layer = dstLayer;
    // Привязанное к геометрии покинутого этажа с телом не едет: скорость и
    // отчёт об ударе — про тот мир.
    if (auto* v = reg.try_get<Velocity>(player)) *v = Velocity{};
    reg.remove<Impact>(player);

    r.player = player;
    r.layer = dstLayer;
    r.floor = dstFloor;
    r.moved = true;
    return r;
}

} // namespace giga::game
