#include "game/chronicle.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>

#include "core/cheapest.h"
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
    facts.resize(drop_cheapest(facts.data(), facts.size(), facts.size() - Chronicle::kCapacity, ranks,
                               [](const Fact& f) { return (std::uint64_t{f.value} << 32) | f.seq; }));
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

}
