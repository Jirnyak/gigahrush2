#include "game/trigger.h"

#include <cstdio>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/chronicle.h"
#include "game/deed.h"
#include "game/trigger_table.h"
#include "world/types.h"

namespace giga::game {
namespace {

// Тик последнего срабатывания строки — nullptr, если строка ещё не стреляла
const std::uint64_t* journal_last(const std::array<TriggerJournalEntry,
                                                  kTriggerJournalMax>& journal,
                                  std::size_t count, std::uint32_t rowId) {
    for (std::size_t i = 0; i < count; ++i)
        if (journal[i].rowId == rowId) return &journal[i].lastTick;
    return nullptr;
}

bool event_matches(const TriggerRow& r, const Event& e) {
    if ((r.filterMask & 0x1u) != 0u && r.filterA != e.a) return false;
    if ((r.filterMask & 0x2u) != 0u && r.filterB != e.b) return false;
    if ((r.filterMask & 0x4u) != 0u && r.filterC != e.c) return false;
    return true;
}

bool deed_matches(const TriggerRow& r, const Fact& f, Entity actor) {
    if ((r.filterMask & 0x1u) != 0u &&
        r.filterA != static_cast<std::uint32_t>(entt::to_integral(actor)))
        return false;
    if ((r.filterMask & 0x2u) != 0u && r.filterB != record_of(f.what.object)) return false;
    if ((r.filterMask & 0x4u) != 0u && r.filterC != f.cell) return false;
    if ((r.filterMask & 0x8u) != 0u && r.filterC != f.what.verb) return false;
    if ((r.filterMask & 0x10u) != 0u && r.filterObject != f.what.object) return false;
    return true;
}

bool where_holds(const TriggerCtx& ctx, const TriggerRow& r) {
    switch (static_cast<TriggerWhere>(r.where)) {
        case TriggerWhere::None: return true;
        case TriggerWhere::Floor: return r.whereFloor == ctx.floor;
        default: return false;
    }
}

bool cond_holds(const TriggerCtx& ctx, const TriggerRow& r) {
    if (r.condId == kNoCond) return true;
    if (ctx.view == nullptr) return false;
    CondCtx c;
    c.view = ctx.view;
    c.floor = ctx.floor;
    return cond_eval(c, r.condId);
}

} // namespace

void TriggerSystem::init() { journalCount_ = 0; }

void TriggerSystem::mark_fired(std::uint32_t rowId, std::uint64_t tick) {
    for (std::size_t i = 0; i < journalCount_; ++i) {
        if (journal_[i].rowId == rowId) {
            journal_[i].lastTick = tick;
            return;
        }
    }
    if (journalCount_ >= kTriggerJournalMax) {
        std::fprintf(stderr, "[trigger] журнал повторов полон (%zu) — строка %u "
                             "потеряет память once/cooldown\n",
                     kTriggerJournalMax, rowId);
        return;
    }
    journal_[journalCount_] = TriggerJournalEntry{rowId, 0u, tick};
    ++journalCount_;
}

void TriggerSystem::drain(const TriggerCtx& ctx) {
    if (ctx.bus != nullptr) {
        const std::size_t n = ctx.bus->size();
        const Event* evs = ctx.bus->events();
        for (std::size_t i = 0; i < n; ++i) dispatch_bus(ctx, evs[i]);
        for (std::uint32_t s = ctx.bus->deeds_begin(); s != ctx.bus->deeds_end(); ++s)
            dispatch_deed(ctx, ctx.bus->deed(s), ctx.bus->deed_actor(s));
    }
    dispatch_cold(ctx);
}

void TriggerSystem::dispatch_bus(const TriggerCtx& ctx, const Event& e) {
    for (const TriggerRow& r : kTriggerTable) {
        if (!r.enabled) continue;
        if (r.source != static_cast<std::uint8_t>(TriggerSource::Bus)) continue;
        if (r.eventType != static_cast<std::uint8_t>(e.type)) continue;
        if (!event_matches(r, e)) continue;
        if (!repeat_opens(r, ctx.simTick)) continue;
        if (!cond_holds(ctx, r)) continue;
        fire(ctx, r, kFactNoCell);
    }
}

void TriggerSystem::dispatch_deed(const TriggerCtx& ctx, const Fact& f, Entity actor) {
    for (const TriggerRow& r : kTriggerTable) {
        if (!r.enabled) continue;
        if (r.source != static_cast<std::uint8_t>(TriggerSource::Deed)) continue;
        if (!deed_matches(r, f, actor)) continue;
        if (!repeat_opens(r, ctx.simTick)) continue;
        if (!cond_holds(ctx, r)) continue;
        fire(ctx, r, f.cell);
    }
}

void TriggerSystem::dispatch_cold(const TriggerCtx& ctx) {
    for (const TriggerRow& r : kTriggerTable) {
        if (!r.enabled) continue;
        if (r.source != static_cast<std::uint8_t>(TriggerSource::Poll)) continue;
        if (r.pollPeriod == 0u || ctx.simTick % r.pollPeriod != 0u) continue;
        if (!where_holds(ctx, r)) continue;
        if (!repeat_opens(r, ctx.simTick)) continue;
        if (!cond_holds(ctx, r)) continue;
        fire(ctx, r,
             hash2(r.id, static_cast<std::uint32_t>(ctx.simTick)) %
                 static_cast<std::uint32_t>(kMacroCells));
    }
}

// Разрешён ли повтор строки журналом: once — ровно один раз, cooldown — не
// раньше конца кулдауна, every — всегда (журнал не тратится).
bool TriggerSystem::repeat_opens(const TriggerRow& r, std::uint64_t now) const {
    switch (static_cast<TriggerRepeat>(r.repeat)) {
        case TriggerRepeat::Every: return true;
        case TriggerRepeat::Once: return !fired(r.id);
        case TriggerRepeat::Cooldown: {
            const std::uint64_t* last = journal_last(journal_, journalCount_, r.id);
            return last == nullptr || now >= *last + r.cooldownTicks;
        }
        default: return false;
    }
}

void TriggerSystem::fire(const TriggerCtx& ctx, const TriggerRow& r, std::uint32_t cell) {
    // память ограниченного повтора пишется самим выстрелом
    if (static_cast<TriggerRepeat>(r.repeat) != TriggerRepeat::Every)
        mark_fired(r.id, ctx.simTick);
    if (ctx.chron == nullptr) return;
    Fact f;
    f.tick = ctx.simTick;
    f.what = r.what;
    if (f.what.object.kind != ObjectKind::None) f.what.object.floor = ctx.floor;
    f.duration = r.durationTicks;
    f.cell = cell;
    f.floor = ctx.floor;
    (void)ctx.chron->plan(f);
}

void TriggerSystem::save_journal(TriggerJournalEntry* out, std::size_t cap,
                                 std::size_t& count) const {
    count = 0;
    for (std::size_t i = 0; i < journalCount_ && count < cap; ++i)
        out[count++] = journal_[i];
}

bool TriggerSystem::load_journal(const TriggerJournalEntry* entries,
                                 std::size_t count) {
    if (count > kTriggerJournalMax) return false;
    if (count > 0 && entries == nullptr) return false;
    for (std::size_t i = 0; i < count; ++i) journal_[i] = entries[i];
    journalCount_ = count;
    return true;
}

} // namespace giga::game
