#pragma once

#include <cstddef>
#include <cstdint>

#include "game/action_table.h"
#include "game/interact_table.h"
#include "game/verb_table.h"

namespace giga::game {

// Названное деяние навеса (Б6/Р5): строка interactables.csv называет действие
// по имени (колонка `actions` → kInteractActs); пока имя не названо — прежняя
// дверь словаря kVerbAction. Отказ — kActionCount, не тишина.
inline ActionId serve_interact_act(InteractId id, VerbId v) {
    if (!interact_valid(id) || v >= kVerbCount)
        return static_cast<ActionId>(kActionCount);
    for (const ActionId a : kInteractActs[static_cast<std::size_t>(id)])
        if (a < kActionCount && kActionVerb[a] == v) return a;
    return kVerbAction[v];
}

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
