#pragma once

#include <cstddef>
#include <cstdint>

#include "game/action_table.h"
#include "game/interact_table.h"
#include "game/verb_table.h"

namespace giga::game {

inline VerbId serve_interact_verb(InteractId id) {
    VerbId best = static_cast<VerbId>(kVerbCount);
    if (!interact_valid(id)) return best;
    const auto& pv = kInteractVerbs[static_cast<std::size_t>(id)];
    std::int16_t top = 0;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        if (kVerbAction[v] >= kActionCount) continue; // утолить деянием нельзя
        if (pv[v] <= top) continue; // ничья — младшему глаголу
        top = pv[v];
        best = static_cast<VerbId>(v);
    }
    return best;
}

} // namespace giga::game
