#include "game/chronicle.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>

#include "core/tick.h"
#include "game/faction.h"
#include "game/mob_table.h"

namespace giga::game {

namespace {

// 2 × 4096: отбор случается не чаще раза на 4096 фактов — цена на факт постоянная
constexpr std::size_t kRoom = 2u * Chronicle::kCapacity;

void keep_dearest(std::vector<Fact>& facts, std::vector<std::uint64_t>& ranks) {
    if (facts.size() <= Chronicle::kCapacity) return;
    // цена в старших битах, номер записи в младших: среди равных по цене уходит старое
    const auto rank = [](const Fact& f) { return (std::uint64_t{f.value} << 32) | f.seq; };
    ranks.clear();
    for (const Fact& f : facts) ranks.push_back(rank(f));
    const auto least = ranks.end() - Chronicle::kCapacity;
    std::nth_element(ranks.begin(), least, ranks.end());
    std::erase_if(facts, [&](const Fact& f) { return rank(f) < *least; });
}

}

void Chronicle::init() {
    facts_.clear();
    facts_.reserve(kRoom);
    ranks_.reserve(kRoom);
    next_ = 0;
    plan_.assign(kPlanCapacity, Fact{});
    planCount_ = 0;
}

void Chronicle::put(const Fact& in) {
    if (in.what.verb >= kVerbCount || next_ == kFactNone) return;
    if (facts_.size() == kRoom) keep_dearest(facts_, ranks_);
    Fact& f = facts_.emplace_back(in);
    f.seq = next_++;
    f.flags = 0;
}

void Chronicle::plan(const Fact& in) {
    if (in.what.verb >= kVerbCount || planCount_ >= kPlanCapacity) return;
    Fact& r = plan_[planCount_++];
    r = in;
    r.seq = 0;
    r.flags = kFactPlanned;
}

void Chronicle::plan_step(std::uint64_t now) {
    for (std::uint32_t i = 0; i < planCount_;) {
        Fact& r = plan_[i];
        if ((r.flags & kFactBegun) == 0 && r.tick <= now) {
            put(r);
            r.flags |= kFactBegun;
        }
        if ((r.flags & kFactBegun) != 0 && !fact_running(r, now)) {
            r = plan_[--planCount_];
            continue;
        }
        ++i;
    }
    keep_dearest(facts_, ranks_);
}

void Chronicle::save_facts(std::vector<Fact>& out) const {
    out = facts_;
    std::vector<std::uint64_t> ranks;
    keep_dearest(out, ranks);
    out.insert(out.end(), plan_.begin(), plan_.begin() + planCount_);
}

bool Chronicle::load_facts(const Fact* facts, std::size_t total) {
    if (total > 0 && facts == nullptr) return false;
    std::size_t n = 0;
    while (n < total && (facts[n].flags & kFactPlanned) == 0) ++n;
    for (std::size_t i = n; i < total; ++i)
        if ((facts[i].flags & kFactPlanned) == 0) return false;
    if (n > kCapacity || total - n > kPlanCapacity) return false;
    if (n > 0 && facts[n - 1].seq == kFactNone) return false;
    for (std::size_t i = 1; i < n; ++i)
        if (facts[i].seq <= facts[i - 1].seq) return false;

    init();
    for (std::size_t i = n; i < total; ++i) plan_[planCount_++] = facts[i];
    if (n == 0) return true;
    facts_.assign(facts, facts + n);
    next_ = facts_.back().seq + 1;
    return true;
}

std::uint32_t chronicle_recent(const Chronicle& ch, VerbId kind, std::uint64_t now,
                               NpcHandle subject, const ObjectRef& object) {
    std::uint32_t n = 0;
    for (std::uint32_t i = ch.live(); i-- > 0;) {
        const Fact* f = ch.nth(i);
        if (f == nullptr) break;
        if (now < f->tick || f->what.verb != kind) continue;
        if (subject != kInvalidHandle && f->subject != subject) continue;
        if (object.kind != ObjectKind::None && f->what.object != object) continue;
        ++n;
    }
    return n;
}

std::uint32_t plan_running(const Chronicle& ch, std::int16_t floor, VerbId kind,
                           std::uint64_t now) {
    std::uint32_t n = 0;
    for (std::uint32_t i = 0; i < ch.plan_live(); ++i) {
        const Fact* r = ch.plan_nth(i);
        if (r->what.verb == kind && r->floor == floor && fact_running(*r, now)) ++n;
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
    const char* fxName = faction_name(fx);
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

}

std::size_t fact_line(const Fact& f, const NpcPool& pool, std::uint64_t now,
                      char* out, std::size_t cap) {
    if (out == nullptr || cap == 0) return 0;
    char who[80];
    char whom[80];
    write_who(pool, f.subject, who, sizeof(who));
    const ObjectRef& object = f.what.object;
    const bool mob = is_row(object, RowTable::Mobs);
    if (mob)
        std::snprintf(whom, sizeof whom, "%s", mob_name(static_cast<MobKind>(object.id)));
    else
        write_who(pool, record_of(object), whom, sizeof(whom));
    const std::uint64_t age = now >= f.tick ? (now - f.tick) : 0ull;
    const double ago =
        static_cast<double>(age) / static_cast<double>(kSimHz);
    const char* verb = f.what.verb < kVerbCount ? kVerbNames[f.what.verb] : "?";
    char date[32];
    (void)calendar_date_text(f.tick, date, sizeof(date));
    int w = 0;
    if (mob || object.kind == ObjectKind::Record)
        w = std::snprintf(out, cap, "%s: %s → %s | этаж %d | %s %.0f с", verb, who, whom,
                          static_cast<int>(f.floor), date, ago);
    else
        w = std::snprintf(out, cap, "%s: %s | этаж %d | %s %.0f с", verb, who,
                          static_cast<int>(f.floor), date, ago);
    if (w < 0) {
        out[0] = '\0';
        return 0;
    }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w)
                                             : cap - 1;
}

}
