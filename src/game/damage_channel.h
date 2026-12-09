#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/table_guard.h"

namespace giga::game {

enum class DamageChannel : std::uint8_t {
    Kinetic = 0, Buckshot, Energy, Fire, Psi, Chemistry, Count
};
inline constexpr std::size_t kDamageChannels =
    static_cast<std::size_t>(DamageChannel::Count);

struct DamageChannelRow {
    DamageChannel channel;
    const char* name;
};

inline constexpr DamageChannelRow kDamageChannelRows[] = {
    {DamageChannel::Kinetic,   "кинетика"},
    {DamageChannel::Buckshot,  "дробь"},
    {DamageChannel::Energy,    "энергия"},
    {DamageChannel::Fire,      "огонь"},
    {DamageChannel::Psi,       "пси"},
    {DamageChannel::Chemistry, "химия"},
};
GIGA_TABLE_BY_ENUM(kDamageChannelRows, &DamageChannelRow::channel,
                   DamageChannel::Count);

inline constexpr std::array<const char*, kDamageChannels> kDamageChannelNames = [] {
    std::array<const char*, kDamageChannels> out{};
    for (std::size_t i = 0; i < kDamageChannels; ++i)
        out[i] = kDamageChannelRows[i].name;
    return out;
}();

} // namespace giga::game
