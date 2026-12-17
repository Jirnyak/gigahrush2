#include "game/chronicle.h"

#include <cinttypes>
#include <cstdio>

#include "core/tick.h"
#include "game/faction.h"

namespace giga::game {

constexpr int remembered_kind_count() {
    int n = 0;
    for (VerbId v = 0; v < kVerbCount; ++v)
        if (fact_kind_remembered(v)) ++n;
    return n;
}
static_assert(remembered_kind_count() == 7,
              "роды летописи = строки verbs.csv с ненулевой ценой деяния "
              "(toilet, heal, strike, kill, rob; samosbor, samosbor_end — "
              "Б27: факты самосбора для сирены-навеса, rep-дельта — цена "
              "окна, свидетелем не потребляется). Число поехало — значит "
              "поехал словарь: сверь rel_delta/rep_delta и скажи вслух, что "
              "именно мир начал (или перестал) помнить");

static_assert(fact_window_ticks(kVerbStrike) == 32768);
static_assert(fact_window_ticks(kVerbHeal) == 32768);
static_assert(fact_window_ticks(kVerbToilet) == 65536);
static_assert(fact_window_ticks(kVerbRob) == 65536);
static_assert(fact_window_ticks(kVerbKill) == 131072);
static_assert(fact_window_ticks(kVerbWander) == 0,
              "глагол без цены мир не помнит — окно ноль, и это ЗНАЧЕНИЕ");

void Chronicle::init() {
    ring_.assign(kCapacity, Fact{});
    head_.assign(kBuckets, kFactNone);
    first_ = 0;
    next_ = 0;
    macroRing_.assign(kMacroCapacity, MacroEvent{});
    macroFirst_ = 0;
    macroNext_ = 0;
}

bool Chronicle::record_macro_event(const MacroEvent& e) {
    if (e.kind == MacroEventKind::None) return false;
    if (macroRing_.empty()) macroRing_.assign(kMacroCapacity, MacroEvent{});
    const std::uint32_t seq = macroNext_++;
    if (macroNext_ - macroFirst_ > kMacroCapacity) ++macroFirst_;
    macroRing_[seq % kMacroCapacity] = e;
    return true;
}

bool Chronicle::file(std::uint64_t tick, VerbId kind, NpcHandle subject,
                     NpcHandle object, std::int16_t floor, RoomId room) {
    if (fact_window_ticks(kind) == 0) return false;
    if (next_ == kFactNone) return false;
    if (ring_.empty()) init();

    const std::uint32_t seq = next_++;
    if (next_ - first_ > kCapacity) ++first_;
    Fact& f = ring_[seq % kCapacity];
    f.tick = tick;
    f.seq = seq;
    f.subject = subject;
    f.object = object;
    f.floor = floor;
    f.room = room;
    f.kind = kind;
    f.pad_[0] = f.pad_[1] = f.pad_[2] = 0;

    const std::uint32_t b = bucket_of(room);
    f.nextInRoom = head_[b];
    head_[b] = seq;
    return true;
}

void Chronicle::save_facts(std::vector<Fact>& out) const {
    out.clear();
    const std::uint32_t n = live();
    out.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) out.push_back(*nth(i));
}

bool Chronicle::load_facts(const Fact* facts, std::size_t n) {
    if (n > kCapacity) return false;
    if (n > 0 && facts == nullptr) return false;
    if (n > 0 && facts[0].seq > kFactNone - static_cast<std::uint32_t>(n))
        return false;
    for (std::size_t i = 1; i < n; ++i)
        if (facts[i].seq != facts[i - 1].seq + 1) return false;

    init();
    if (n == 0) return true;
    first_ = facts[0].seq;
    next_ = facts[n - 1].seq + 1;

    for (std::size_t i = 0; i < n; ++i) {
        Fact f = facts[i];
        const std::uint32_t b = bucket_of(f.room);
        f.nextInRoom = head_[b];
        f.pad_[0] = f.pad_[1] = f.pad_[2] = 0;
        ring_[f.seq % kCapacity] = f;
        head_[b] = f.seq;
    }
    return true;
}

namespace {

bool in_window(const Fact& f, std::uint64_t now) {
    if (now < f.tick) return false;
    const std::uint64_t w = fact_window_ticks(f.kind);
    if (w == 0) return false;
    return (now - f.tick) < w;
}

}

std::uint32_t chronicle_near(const Chronicle& ch, std::int16_t floor, RoomId room,
                             std::uint64_t now, const Fact** newest) {
    if (newest) *newest = nullptr;
    std::uint32_t n = 0;
    for (const Fact* f = ch.bucket_head(room); f != nullptr;
         f = ch.chain_next(*f)) {
        if (now < f->tick) continue;
        if ((now - f->tick) >= kFactWindowMax) break;
        if (f->room != room || f->floor != floor) continue;
        if (!in_window(*f, now)) continue;
        if (newest && *newest == nullptr) *newest = f;
        ++n;
    }
    return n;
}

std::uint32_t chronicle_recent(const Chronicle& ch, VerbId kind,
                               std::uint64_t now, const Fact** newest,
                               NpcHandle who, FactSide side) {
    if (newest) *newest = nullptr;
    const bool anyKind = kind == kVerbCount;
    const std::uint64_t w = anyKind ? kFactWindowMax : fact_window_ticks(kind);
    if (w == 0) return 0;
    std::uint32_t n = 0;
    const std::uint32_t live = ch.live();
    for (std::uint32_t i = live; i-- > 0;) {
        const Fact* f = ch.nth(i);
        if (f == nullptr) break;
        if (now < f->tick) continue;
        if ((now - f->tick) >= w) break;
        if (anyKind ? !in_window(*f, now) : f->kind != kind) continue;
        if (who != kInvalidHandle &&
            !(side != FactSide::Object && f->subject == who) &&
            !(side != FactSide::Subject && f->object == who))
            continue;
        if (newest && *newest == nullptr) *newest = f;
        ++n;
    }
    return n;
}

std::uint32_t chronicle_near_kind(const Chronicle& ch, std::int16_t floor,
                                  RoomId room, VerbId kind, std::uint64_t now,
                                  const Fact** newest) {
    if (newest) *newest = nullptr;
    const std::uint64_t w = fact_window_ticks(kind);
    if (w == 0) return 0;
    std::uint32_t n = 0;
    for (const Fact* f = ch.bucket_head(room); f != nullptr;
         f = ch.chain_next(*f)) {
        if (now < f->tick) continue;
        if ((now - f->tick) >= w) break;
        if (f->kind != kind) continue;
        if (f->room != room || f->floor != floor) continue;
        if (newest && *newest == nullptr) *newest = f;
        ++n;
    }
    return n;
}

std::uint32_t chronicle_floor_recent(const Chronicle& ch, std::int16_t floor,
                                     VerbId kind, std::uint64_t now,
                                     const Fact** newest) {
    if (newest) *newest = nullptr;
    const std::uint64_t w = fact_window_ticks(kind);
    if (w == 0) return 0;
    std::uint32_t n = 0;
    const std::uint32_t live = ch.live();
    for (std::uint32_t i = live; i-- > 0;) {
        const Fact* f = ch.nth(i);
        if (f == nullptr) break;
        if (now < f->tick) continue;
        if ((now - f->tick) >= w) break;
        if (f->kind != kind || f->floor != floor) continue;
        if (newest && *newest == nullptr) *newest = f;
        ++n;
    }
    return n;
}

namespace {

void write_who(const NpcPool& pool, NpcHandle h, char* buf, std::size_t cap) {
    if (cap == 0) return;
    const NpcId id = npc_handle_id(h);
    if (h == kInvalidHandle || !pool.valid(id)) {
        std::snprintf(buf, cap, "—");
        return;
    }
    if (!pool.handle_owns_row(h)) {
        std::snprintf(buf, cap, "забытый #%" PRIu32, id);
        return;
    }
    const char* dead = pool.alive(id) ? "" : " †";
    const std::uint16_t fx = pool.faction(id);
    const char* fxName =
        fx < kFactionCount ? faction_name(static_cast<Faction>(fx)) : "?";
    const char* nm = pool.name(id).data();
    const char* sn = pool.surname(id).data();
    if (nm[0] != '\0') {
        if (sn[0] != '\0')
            std::snprintf(buf, cap, "%s %s (%s)%s", nm, sn, fxName, dead);
        else
            std::snprintf(buf, cap, "%s (%s)%s", nm, fxName, dead);
        return;
    }
    std::snprintf(buf, cap, "%s #%" PRIu32 "%s", fxName, id, dead);
}

const char* macro_kind_tag(MacroEventKind k) {
    switch (k) {
        case MacroEventKind::Birth:          return "birth";
        case MacroEventKind::DeathOldAge:    return "death_age";
        case MacroEventKind::DeathAccident:  return "death_acc";
        case MacroEventKind::Marriage:       return "marriage";
        case MacroEventKind::Migration:      return "migration";
        case MacroEventKind::LevelMilestone: return "milestone";
        case MacroEventKind::YearTurned:     return "year_turn";
        case MacroEventKind::None:           break;
    }
    return "none";
}

} // namespace

std::size_t fact_line(const Fact& f, const NpcPool& pool, std::uint64_t now,
                      char* out, std::size_t cap) {
    if (out == nullptr || cap == 0) return 0;
    char who[80];
    char whom[80];
    write_who(pool, f.subject, who, sizeof(who));
    write_who(pool, f.object, whom, sizeof(whom));
    const std::uint64_t age = now >= f.tick ? (now - f.tick) : 0ull;
    const double ago =
        static_cast<double>(age) / static_cast<double>(kSimHz);
    const char* verb = f.kind < kVerbCount ? kVerbNames[f.kind] : "?";
    char date[32];
    (void)calendar_date_text(f.tick, date, sizeof(date));
    int w = 0;
    if (f.object != kInvalidHandle)
        w = std::snprintf(out, cap, "%s: %s → %s | этаж %d комната %" PRIu32 " | %s %.0f с",
                          verb, who, whom, static_cast<int>(f.floor),
                          static_cast<std::uint32_t>(f.room), date, ago);
    else
        w = std::snprintf(out, cap, "%s: %s | этаж %d комната %" PRIu32 " | %s %.0f с",
                          verb, who, static_cast<int>(f.floor),
                          static_cast<std::uint32_t>(f.room), date, ago);
    if (w < 0) {
        out[0] = '\0';
        return 0;
    }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w)
                                             : cap - 1;
}

std::uint32_t chronicle_macro_ingest(Chronicle& ch, const MacroSim& sim) {
    const MacroEvent* ev = sim.last_events();
    const std::uint32_t n = sim.last_event_count();
    if (ev == nullptr || n == 0u) return 0u;
    std::uint32_t filed = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (ch.record_macro_event(ev[i])) ++filed;
    }
    return filed;
}

std::uint32_t chronicle_macro_recent(const Chronicle& ch, MacroEventKind kind,
                                     std::uint64_t nowTick,
                                     std::uint64_t windowTicks,
                                     const MacroEvent** newest) {
    if (newest) *newest = nullptr;
    const bool anyKind = kind == MacroEventKind::None;
    const std::uint32_t live = ch.macro_live();
    std::uint32_t count = 0;
    for (std::uint32_t i = live; i-- > 0u;) {
        const MacroEvent* e = ch.macro_nth(i);
        if (e == nullptr) break;
        if (windowTicks > 0ull && nowTick >= e->simTick &&
            (nowTick - e->simTick) >= windowTicks)
            break;
        if (!anyKind && e->kind != kind) continue;
        if (newest && *newest == nullptr) *newest = e;
        ++count;
    }
    return count;
}

std::size_t macro_event_line(const MacroEvent& e, const NpcPool& pool,
                             char* out, std::size_t cap) {
    if (out == nullptr || cap == 0u) return 0u;
    char date[32];
    (void)calendar_date_text(e.simTick, date, sizeof(date));
    const char* tag = macro_kind_tag(e.kind);
    char subj[80] = {};
    char obj[80] = {};
    write_who(pool, e.subject, subj, sizeof(subj));
    write_who(pool, e.object, obj, sizeof(obj));
    int w = 0;
    if (e.kind == MacroEventKind::YearTurned) {
        w = std::snprintf(out, cap, "%s %s year=%" PRIu32,
                          date,
                          tag, static_cast<std::uint32_t>(e.param));
    } else if (e.object != kInvalidHandle) {
        w = std::snprintf(out, cap,
                          "%s %s: %s + %s | f=%d",
                          date,
                          tag, subj, obj, static_cast<int>(e.floor));
    } else if (e.kind == MacroEventKind::Migration) {
        w = std::snprintf(out, cap,
                          "%s %s: %s | f=%d->%d",
                          date,
                          tag, subj, static_cast<int>(e.auxFloor),
                          static_cast<int>(e.floor));
    } else {
        w = std::snprintf(out, cap,
                          "%s %s: %s | f=%d p=%" PRIu32,
                          date,
                          tag, subj, static_cast<int>(e.floor),
                          static_cast<std::uint32_t>(e.param));
    }
    if (w < 0) {
        out[0] = '\0';
        return 0u;
    }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w)
                                             : cap - 1u;
}

bool chronicle_record_host_death(Chronicle& ch, std::uint64_t tick,
                                 NpcHandle victim, NpcHandle killer,
                                 std::int16_t floor, RoomId room) {
    if (victim == kInvalidHandle) return false;
    bool alreadyFiled = false;
    const std::uint32_t n = ch.live();
    for (std::uint32_t i = n; i-- > 0u;) {
        const Fact* f = ch.nth(i);
        if (f == nullptr || f->tick < tick) break;
        if (f->tick == tick && f->kind == kVerbKill && f->object == victim) {
            alreadyFiled = true;
            break;
        }
    }
    const bool filed = alreadyFiled
                           ? true
                           : ch.file(tick, kVerbKill, killer, victim, floor, room);
    (void)ch.record_macro_event(MacroEvent{
        tick, victim, killer, floor, kNoFloorLabel, 0u,
        MacroEventKind::DeathAccident, 0u});
    return filed;
}

} // namespace giga::game
