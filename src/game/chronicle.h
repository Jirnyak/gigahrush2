#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/calendar.h"
#include "game/fact.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/verb_table.h"

namespace giga::game {

class Chronicle {
public:
    static constexpr std::uint32_t kCapacity = 4096;
    static constexpr std::uint32_t kPlanCapacity = 1024;

    void init();

    bool put(const Fact& f);
    bool file(std::uint64_t tick, const Deed& what, NpcHandle subject, std::int16_t floor,
              std::uint32_t value) {
        Fact f;
        f.tick = tick;
        f.what = what;
        f.subject = subject;
        f.floor = floor;
        f.value = value;
        return put(f);
    }
    bool plan(const Fact& f);
    std::uint32_t plan_step(std::uint64_t now);
    std::uint32_t plan_live() const { return planCount_; }
    const Fact* plan_nth(std::uint32_t i) const {
        return i < planCount_ ? &plan_[i] : nullptr;
    }


    std::uint32_t filed() const { return next_; }
    std::uint32_t forgotten() const { return first_; }
    std::uint32_t live() const { return next_ - first_; }

    bool alive(std::uint32_t seq) const {
        return seq >= first_ && seq < next_;
    }
    const Fact* at(std::uint32_t seq) const {
        return alive(seq) ? &ring_[seq % kCapacity] : nullptr;
    }

    const Fact* nth(std::uint32_t i) const {
        if (i >= live()) return nullptr;
        return &ring_[(first_ + i) % kCapacity];
    }

    void save_facts(std::vector<Fact>& out) const;
    bool load_facts(const Fact* facts, std::size_t n);

private:
    std::vector<Fact> ring_;
    std::uint32_t first_ = 0;
    std::uint32_t next_ = 0;
    std::vector<Fact> plan_;
    std::uint32_t planCount_ = 0;

};

std::uint32_t chronicle_recent(const Chronicle& ch, VerbId kind, std::uint64_t now,
                               NpcHandle subject, const ObjectRef& object);

std::uint32_t plan_running(const Chronicle& ch, std::int16_t floor, VerbId kind,
                           std::uint64_t now);

std::size_t fact_line(const Fact& f, const NpcPool& pool, std::uint64_t now,
                      char* out, std::size_t cap);

} // namespace giga::game

#include "core/po2.h"

GIGA_PO2(giga::game::Chronicle::kCapacity);
GIGA_PO2(giga::game::Chronicle::kPlanCapacity);
