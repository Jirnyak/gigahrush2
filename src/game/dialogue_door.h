#pragma once

#include <cstdint>

namespace giga::game {

// dialogue_answers.csv называет дверь и её итог перечислителем в snake_case: переименование — отказ генератора
enum class ConvDoor : std::uint8_t {
    None = 0,
    Desire,
    Barter,
    Dice,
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

enum class DiceSaid : std::uint8_t {
    Ready = 0,
    PartnerBroke,
    SelfBroke,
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
