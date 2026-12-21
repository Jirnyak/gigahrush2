#include "game/witness.h"

#include <algorithm>
#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/brain_table.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/noise.h"
#include "game/npc_ref.h"
#include "game/sound_field.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

static_assert(kVerbRelDelta[kVerbKill] == kKillRelationDelta,
              "цена глагола «убить» (verbs.csv) обязана равняться прежней "
              "kKillRelationDelta — поведение матрицы сохранено по выводу");

WitnessTick witness_step(Registry& reg, NpcPool& pool, FactionRelations& rel,
                         EventBus& bus, FloorRooms& rooms, Chronicle& chron,
                         std::uint16_t* witnessed, std::uint32_t& cursor, LayerId layer,
                         std::int16_t floor, std::uint64_t tick) {
    WitnessTick out;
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
        ++out.deeds;

        const VerbId verb = ev.what.verb;
        if (verb >= kVerbCount) continue;
        const bool priced = kVerbRelDelta[verb] != 0;
        if (!priced && ev.value == 0) continue;
        if (ev.what.object.kind == ObjectKind::Body) continue;

        constexpr std::uint32_t kDim = static_cast<std::uint32_t>(kMacroDim);
        const int dx = static_cast<int>(ev.cell % kDim);
        const int dy = static_cast<int>((ev.cell / kDim) % kDim);
        const int dz = static_cast<int>(ev.cell / (kDim * kDim));

        if (actor == entt::null || !reg.valid(actor)) continue;
        if (!reg.all_of<NpcRef>(actor)) continue;
        if (const auto* actorTr = reg.try_get<const Transform>(actor);
            actorTr != nullptr && actorTr->layer != layer)
            continue;
        const NpcRef& actorRef = reg.get<const NpcRef>(actor);
        const NpcId actorId = actorRef.id;
        const NpcHandle actorHandle = npc_handle(actorId, actorRef.gen);
        if (!pool.handle_owns_row(actorHandle)) continue;
        const std::uint8_t rowA = rel_row(pool, actorId);
        if (rowA >= kRelFactionCount) continue;

        // Жертва (опционально) — её строка нужна и гейту «враг свидетеля»,
        // и множителю «своя жертва».
        const NpcHandle victimHandle = record_of(ev.what.object);
        const NpcId victim = npc_handle_id(victimHandle);
        const bool hasVictim = victimHandle != kInvalidHandle && pool.handle_owns_row(victimHandle);
        const bool overSelf = hasVictim && victimHandle == actorHandle;
        const std::uint8_t rowV = hasVictim ? rel_row(pool, victim) : 0;
        const bool combatVerb = (verb == kVerbStrike || verb == kVerbKill);
        const Offence* actorOff = combatVerb ? reg.try_get<const Offence>(actor) : nullptr;
        const bool selfDefense = hasVictim && actorOff != nullptr &&
                                 actorOff->whoHandle == victimHandle &&
                                 !actorOff->retaliatory;

        const RoomId rid = room_at(rooms, dx, dy, dz);
        const bool validRoom = (rid != kNoRoom && rid <= rooms.records.size());
        RoomRecord* rec = validRoom ? &rooms.records[rid - 1] : nullptr;
        if (validRoom && room_offers(rooms, rid, verb)) {
            ++out.free;
            continue;
        }

        const bool anyWitness = marks != 0u;
        for (std::uint8_t rowW = 0; anyWitness && !overSelf && rowW < kRelFactionCount; ++rowW) {
            if (((marks >> rowW) & 1u) == 0u || rowW == rowA) continue;
            // Жертва, ВРАЖДЕБНАЯ свидетелю, зануляет цену для него:
            // лечишь врага — не заслуга, бьёшь врага — не преступление.
            if (hasVictim && rel.at(rowW, rowV) < 0) continue;
            if (selfDefense) continue;

            int delta = kVerbRelDelta[verb];
            if (rec != nullptr && rec->owner >= 1 &&
                rec->owner <= kSocietyCount &&
                static_cast<std::uint8_t>(rec->owner - 1) == rowW)
                delta = delta * kVerbTurfMultE3[verb] / 1000;
            if (hasVictim && rowV == rowW)
                delta = delta * kVerbVictimMultE3[verb] / 1000;
            if (delta == 0) continue;

            (void)rel.add_mutual(rowA, rowW, delta);
            ++out.changes;
        }

        if (anyWitness) ++out.witnessed;
        if ((anyWitness || (ev.flags & kFactKnown) != 0) && ev.value > 0 &&
            chron.file(ev.tick != 0 ? ev.tick : tick, ev.what, actorHandle, floor, ev.value))
            ++out.filed;
    }
    return out;
}

} // namespace giga::game
