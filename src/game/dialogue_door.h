#pragma once

#include <cstdint>

namespace giga::game {

// dialogue_answers.csv называет дверь перечислителем в snake_case, Program — именем строки programs.csv: переименование — отказ генератора
enum class ConvDoor : std::uint8_t {
    None = 0,
    Desire,
    Barter,
    Program,
    Count
};

// итоги двери X — перечисление XSaid; двери без него развилка по итогу не положена
enum class DesireSaid : std::uint8_t {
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
