// ГЛАГОЛ ВЕЩИ — аргмакс строки пропа по глаголам со строкой деяния (класс T,
// CANON S33). Две таблицы и ничего больше: `kPropVerbs` (колонка verbs
// props.csv) и `kVerbAction` (обратный индекс actions.csv). Читают фокус
// (табличка навеса называет деяние ДО нажатия) и выбиратель человека у места.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/action_table.h"  // kVerbAction, kActionCount
#include "game/prop_table.h"    // PropId, kPropVerbs, prop_valid
#include "game/verb_table.h"    // VerbId, kVerbCount

namespace giga::game {

// ГЛАГОЛ ВЕЩИ — деяние, которое вещь даёт (аргмакс `kPropVerbs` среди
// глаголов со строкой деяния): койка — сон, плита — трапеза, раковина — питьё,
// унитаз — облегчение. `kVerbCount` — вещь не для деяния нужды. Это выбиратель
// ЧЕЛОВЕКА у места (S13.7a: за носителя камеры решает человек — прицелом): F
// на вещи открывает окно её глагола, табличка называет его ДО нажатия.
//
// «МЕСТО — ЦЕЛЬ ПОСЛЕДНЕЙ ОЧЕРЕДИ» (F в пустоту комнаты) ВЫЖЖЕНО 2026-11-14 по
// плейтесту владельца: «теперь даже если не смотришь на кровать — так со всеми
// интеракциями». Это был костыль мимо закона фокуса — интеракция ровно с тем,
// на что смотришь. Величина деяния по-прежнему — у места (комната, S24.2), вещь
// называет ГЛАГОЛ.
inline VerbId serve_prop_verb(PropId prop) {
    VerbId best = static_cast<VerbId>(kVerbCount);
    if (!prop_valid(prop)) return best;
    const auto& pv = kPropVerbs[static_cast<std::size_t>(prop)];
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
