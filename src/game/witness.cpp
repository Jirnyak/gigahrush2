#include "game/witness.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "ecs/components.h"
#include "game/body_sheet.h"
#include "game/npc_ref.h"
#include "world/types.h"

namespace giga::game {

void witness_step(Registry& reg, NpcPool& pool,
                  EventBus& bus, FloorRooms& rooms, Chronicle& chron,
                  std::uint16_t* witnessed, std::uint32_t& cursor, LayerId layer,
                  std::int16_t floor, std::uint64_t tick) {
    constexpr std::uint32_t kCap = EventBus::kDeedWindowCap;
    const std::uint32_t end = bus.deeds_end();
    if (cursor > end || end - cursor > kCap) {
        std::fill_n(witnessed, kCap, std::uint16_t{0});
        cursor = end;
    }

    constexpr std::size_t kDedupCap = 64;
    std::uint32_t seenDeeds[kDedupCap];
    std::size_t seenDeedCount = 0;

    for (; cursor != end; ++cursor) {
        const std::uint32_t i = cursor;
        const Fact& ev = bus.deed(i);
        if (ev.tick + kPerceivePeriod + 1u > tick) break;
        const std::uint16_t marks = witnessed[i & (kCap - 1u)];
        witnessed[i & (kCap - 1u)] = 0;
        const Entity actor = bus.deed_actor(i);
        bool duplicate = false;
        for (std::size_t s = 0; s < seenDeedCount; ++s) {
            const Fact& prev = bus.deed(seenDeeds[s]);
            if (bus.deed_actor(seenDeeds[s]) == actor && prev.tick == ev.tick &&
                prev.cell == ev.cell && prev.what.verb == ev.what.verb &&
                prev.what.object.kind == ev.what.object.kind &&
                prev.what.object.id == ev.what.object.id) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (seenDeedCount < kDedupCap) seenDeeds[seenDeedCount++] = i;

        const VerbId verb = ev.what.verb;
        const std::uint32_t merit = deed_merit(ev);
        if (merit == 0) continue;

        constexpr std::uint32_t kDim = static_cast<std::uint32_t>(kMacroDim);
        const int dx = static_cast<int>(ev.cell % kDim);
        const int dy = static_cast<int>((ev.cell / kDim) % kDim);
        const int dz = static_cast<int>(ev.cell / (kDim * kDim));

        if (actor == entt::null || !reg.valid(actor)) continue;
        if (const auto* actorTr = reg.try_get<const Transform>(actor);
            actorTr != nullptr && actorTr->layer != layer)
            continue;
        const NpcRef* const ref = reg.try_get<const NpcRef>(actor);
        const NpcHandle actorHandle = ref != nullptr ? npc_handle(ref->id, ref->gen) : kInvalidHandle;
        if (ref != nullptr && !pool.handle_owns_row(actorHandle)) continue;
        if (body_sheet(std::as_const(reg), pool, actor).row == nullptr) continue;

        const RoomId rid = room_at(rooms, dx, dy, dz);
        const bool validRoom = (rid != kNoRoom && rid <= rooms.records.size());
        if (validRoom && room_offers(rooms, rid, verb)) continue;

        // летопись переживает этаж, а номер тела — нет: деяние над телом без записи в неё не идёт
        if ((marks != 0u || (ev.flags & kFactKnown) != 0) &&
            ev.what.object.kind != ObjectKind::Body)
            (void)chron.file(ev.tick != 0 ? ev.tick : tick, ev.what, actorHandle, floor,
                             merit);
    }
}

}
