// ГЛАГОЛ ВЕЩИ — аргмакс строки интерактора по глаголам со строкой деяния
// (класс T, CANON S33). Две таблицы и ничего больше: `kInteractVerbs` (колонка
// verbs interactables.csv) и `kVerbAction` (обратный индекс actions.csv).
// Читают фокус и выбиратель человека у места (CANON S32 П4б).
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/action_table.h"   // kVerbAction, kActionCount
#include "game/interact_table.h" // InteractId, kInteractVerbs, interact_valid
#include "game/verb_table.h"     // VerbId, kVerbCount

namespace giga::game {

// ГЛАГОЛ ВЕЩИ — деяние, которое интерактор даёт (аргмакс `kInteractVerbs` среди
// глаголов со строкой деяния): койка — сон, плита — трапеза, раковина — питьё,
// унитаз — облегчение. `kVerbCount` — навес не для деяния нужды.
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
