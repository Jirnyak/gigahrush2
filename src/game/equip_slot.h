#pragma once

#include <cstddef>
#include <cstdint>

#include "game/prop_form_table.h"

namespace giga::game {

inline constexpr FormId kPersonForm = FormId::Humanoid;

enum class EquipSlot : std::uint8_t { None = 0 };

inline constexpr FormRole kNoEquipRole = FormRole::Count;

inline constexpr std::size_t kEquipSlotCount = kMaxFormSegs;
inline constexpr std::size_t kPersonFormFirst =
    kFormTable[static_cast<std::size_t>(kPersonForm)].first;
inline constexpr std::size_t kPersonSlots =
    kFormTable[static_cast<std::size_t>(kPersonForm)].count;
static_assert(kPersonSlots <= kEquipSlotCount, "ячейки снаряжения — по сегменту формы людей");

inline constexpr std::size_t slot_row(EquipSlot s) {
    return static_cast<std::size_t>(s) - 1u;
}
inline constexpr EquipSlot slot_of_row(std::size_t r) {
    return static_cast<EquipSlot>(r + 1u);
}
inline constexpr bool equip_slot_valid(EquipSlot s) {
    return s != EquipSlot::None && slot_row(s) < kPersonSlots;
}
inline constexpr const FormSegDef& slot_seg(EquipSlot s) {
    return kFormSegs[kPersonFormFirst + slot_row(s)];
}
inline constexpr FormRole slot_role(EquipSlot s) {
    return equip_slot_valid(s) ? slot_seg(s).partRole : kNoEquipRole;
}
inline constexpr const char* slot_name(EquipSlot s) { return slot_seg(s).seg; }

inline constexpr EquipSlot role_slot(FormRole role, std::uint8_t socket = kFormNoSocket) {
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        const FormSegDef& d = kFormSegs[kPersonFormFirst + r];
        if (d.partRole == role && (socket == kFormNoSocket || d.socket == socket))
            return slot_of_row(r);
    }
    return EquipSlot::None;
}

}  // namespace giga::game
