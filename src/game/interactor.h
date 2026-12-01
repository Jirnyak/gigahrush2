// НАВЕС ИНТЕРАКТОРА — смысл места на носителе (ступень навесов L5, CANON
// S32.4–5; items-as-props П4б).
//
// Носитель — проп или голый якорь; навес — компонент `Interactable`
// ([prop_system.h]) с ВИДОМ поведения и строкой смысла из data/interactors.csv
// (глаголы для комнаты, станция крафта). Проп — только модель: ни вида, ни
// глаголов в props.csv нет.
#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/level_stack.h" // LayerId

namespace giga::game {

// ПЕРЕПИСЬ ИНТЕРАКТОРОВ ПРОПОВ ЭТАЖА — прибор, печатается на каждом прибытии
// рядом с `[свет]`. Считаются навесы на носителях-ПРОПАХ (с `PropOf`): тела,
// трупы и лут — свои двери. Отпечаток — сумма хешей (позиция носителя, вид,
// active), от порядка обхода не зависит.
struct InteractorCensus {
    std::uint32_t hangs = 0; // интеракторов на пропах слоя
    std::uint32_t serve = 0; // из них вида Serve (деяние нужды у места)
    std::uint64_t print = 0; // отпечаток
};
InteractorCensus interactor_census(const Registry& reg, LayerId layer);

} // namespace giga::game
