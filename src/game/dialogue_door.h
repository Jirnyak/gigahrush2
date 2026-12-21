#pragma once

#include <cstdint>

namespace giga::game {

// итоги глагола ответа — перечисление <Глагол>Said, у сеанса — итоги хода модуля программы;
// без них развилка по итогу не положена
enum class GiveSaid : std::uint8_t {
    Silent = 0,
    NoNeed,
    AskedWounded,
    AskedThirsty,
    AskedHungry,
    AskedNoAmmo,
    AskedBroken,
    Waiting,
    Done,
    Owed,
    Resting,
    NotGiven,
    Count
};

// слот текста узла пишется в фигурных скобках перечислителем в snake_case
enum class DialogueSlot : std::uint8_t {
    Item = 0,
    N,
    Debt,
    Bark,
    Count
};

inline constexpr std::uint8_t kDialogueAnyResult = 0xFF;

}
