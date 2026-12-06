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
    // граница ярусов: ниже — вопросы ступени тел, выше — ступени фракций; генератор режет по ней
    BodyRungEnd,
    Count
};

constexpr bool cond_atom_on_body_rung(CondAtomKind k) {
    return k != CondAtomKind::None && k < CondAtomKind::BodyRungEnd;
}

enum class CondRole : std::uint8_t {
    Self = 0,
    Partner,
    Count
};

struct CondAtom {
    CondAtomKind kind = CondAtomKind::None;
    CondRole role = CondRole::Self;
    bool negate = false;
    std::uint8_t attr = 0;
    std::int32_t n = 0;
    ObjectRef obj{};
};
static_assert(sizeof(CondAtom) == 16);

inline constexpr std::size_t kCondAtomsMax = 4;

// порог `@n` — «сколько» читателя (желания); литерал 0 у bag генератор отказывает, путаницы нет
inline constexpr std::int32_t kCondNFromCtx = 0;

struct CondDef {
    CondAtom atoms[kCondAtomsMax];
};

}
