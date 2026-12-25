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

    void put(const Fact& f);
    void plan(const Fact& f);
    void plan_step(std::uint64_t now);
    std::uint32_t plan_live() const { return planCount_; }
    const Fact* plan_nth(std::uint32_t i) const {
        return i < planCount_ ? &plan_[i] : nullptr;
    }

    std::uint32_t live() const { return static_cast<std::uint32_t>(facts_.size()); }

    const Fact* nth(std::uint32_t i) const { return i < live() ? &facts_[i] : nullptr; }

    void save_facts(std::vector<Fact>& out) const;
    bool load_facts(const Fact* facts, std::size_t n);

private:
    // между отборами держит до двух пределов: лишнее уходит в plan_step, раз в тик
    std::vector<Fact> facts_;
    std::vector<std::uint64_t> ranks_;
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

}

#include "core/po2.h"

GIGA_PO2(giga::game::Chronicle::kCapacity);
GIGA_PO2(giga::game::Chronicle::kPlanCapacity);
