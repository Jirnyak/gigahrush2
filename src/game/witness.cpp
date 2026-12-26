#include "game/witness.h"

#include "core/calendar.h"
#include "game/npc_ref.h"
#include "game/perceive.h"

namespace giga::game {

namespace {

// Сбор отстаёт от шага башни на тик: деяние тика свидетель метит в начале следующего
constexpr std::uint64_t collected_until(std::uint64_t now) {
    const std::uint64_t step = now & ~(kMacroStepTicks - 1u);
    return step > 1u ? step - 1u : 0u;
}

NpcHandle doer_of(const Registry& reg, Entity actor, const Fact& f) {
    const NpcRef* const ref = reg.valid(actor) ? reg.try_get<const NpcRef>(actor) : nullptr;
    return ref != nullptr ? npc_handle(ref->id, ref->gen) : f.subject;
}

// тварь — тело без записи: жителей считает пул
void count_mobs(FloorColumn& floors, std::int16_t here, const Fact& f, NpcHandle doer) {
    const bool died = f.what.verb == kVerbKill && is_row(f.what.object, RowTable::Mobs);
    const bool came = f.what.verb == kVerbArrive && doer == kInvalidHandle;
    const std::int16_t to = f.what.object.floor;
    if (died || (came && to != here))
        if (FloorRow* const left = floors.at(here); left != nullptr && left->mobs != 0) --left->mobs;
    if (came)
        if (FloorRow* const row = floors.at(to)) ++row->mobs;
}

}

void facts_collect(const Registry& reg, const NpcPool& pool, const EventBus& bus,
                   Chronicle& chron, FloorColumn& floors,
                   std::int16_t floor, std::uint64_t now, bool leaving) {
    constexpr std::uint32_t kCap = EventBus::kDeedWindowCap;
    const std::uint64_t from = collected_until(leaving ? now : now - 1u);
    const std::uint64_t to = leaving ? ~std::uint64_t{0} : collected_until(now);
    const std::uint32_t end = bus.deeds_end();
    const std::uint32_t oldest = end > kCap ? end - kCap : 0u;
    std::uint32_t at = end;
    while (at != oldest && bus.deed(at - 1u).tick >= from) --at;
    for (; at != end && bus.deed(at).tick < to; ++at) {
        const Fact& f = bus.deed(at);
        const bool seen = (f.flags & kFactKnown) != 0u;
        if (f.outcome != DeedRefusal::None) continue;
        const NpcHandle doer = doer_of(reg, bus.deed_actor(at), f);
        count_mobs(floors, floor, f, doer);
        // гибель записи летопись помнит всегда, а деятеля в ней называет только свидетель
        const bool death = f.what.verb == kVerbKill && f.what.object.kind == ObjectKind::Record;
        if (!death && (!seen || f.value == 0u)) continue;
        Fact kept = f;
        kept.subject = seen && pool.handle_owns_row(doer) ? doer : kInvalidHandle;
        kept.floor = floor;
        chron.put(kept);
    }
}

}
