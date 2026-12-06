#pragma once

#include <cstdint>

namespace giga::game {

// дм/с: см/с переполнили бы u16 на винтовках, дм/с держат до 6553.5 м/с
inline constexpr float proj_speed_mps(std::uint16_t dmps) noexcept {
    return static_cast<float>(dmps) * 0.1f;
}

} // namespace giga::game
