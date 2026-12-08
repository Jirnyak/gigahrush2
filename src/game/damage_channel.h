#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

enum class DamageChannel : std::uint8_t {
    Kinetic = 0, Buckshot, Energy, Fire, Psi, Chemistry, Count
};
inline constexpr std::size_t kDamageChannels =
    static_cast<std::size_t>(DamageChannel::Count);

inline constexpr const char* kDamageChannelNames[kDamageChannels] = {
    "кинетика", "дробь", "энергия", "огонь", "пси", "химия"};

} // namespace giga::game
