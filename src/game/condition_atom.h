#pragma once

#include <cstddef>
#include <cstdint>

#include "game/object_ref.h"

namespace giga::game {

// conditions.csv называет перечислитель в нижнем регистре: переименование здесь — отказ генератора
enum class CondAtomKind : std::uint8_t {
    None = 0,
    Bag,
    Attr,
    Level,
    Perk,
    Worn,
    Faction,
    Room,
    Offers,
    Anomaly,
    Medium,
    Light,
    Persona,
    // граница ярусов: ниже — вопросы ступени тел, выше — ступени фракций; генератор режет по ней
    BodyRungEnd,
    Relation,
    Deed,
    // плавающее окно летописи ЭТАЖА (Б27): факт рода arg помнят на этаже контекста
    ChronicleFloor,
    Count
};

constexpr bool cond_atom_on_body_rung(CondAtomKind k) {
    return k != CondAtomKind::None && k < CondAtomKind::BodyRungEnd;
}

constexpr bool cond_atom_of_record(CondAtomKind k) {
    return k == CondAtomKind::Bag || k == CondAtomKind::Attr || k == CondAtomKind::Level ||
           k == CondAtomKind::Perk || k == CondAtomKind::Faction || k == CondAtomKind::Persona;
}

enum class CondRole : std::uint8_t {
    Self = 0,
    Partner,
    World,
    Count
};

struct CondAtom {
    CondAtomKind kind = CondAtomKind::None;
    CondRole role = CondRole::Self;
    bool negate = false;
    std::uint16_t arg = 0;
    std::int32_t n = 0;
    ObjectRef obj{};
};
static_assert(sizeof(CondAtom) == 20);

inline constexpr std::size_t kCondAtomsMax = 4;

// порог `@n` — «сколько» читателя; сентинель — последнее значение: порог 0 законен (отношение ≥ 0)
inline constexpr std::int32_t kCondNFromCtx = INT32_MAX;

struct CondDef {
    CondAtom atoms[kCondAtomsMax];
};

}
