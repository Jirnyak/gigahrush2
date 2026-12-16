#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/barter.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/item_table.h"
#include "game/npc_pool.h"

namespace giga::game {

enum class DeathMode : std::uint8_t {
    Reload = 0,
    Reincarnate = 1,
    IronMan = 2,
};
inline constexpr std::uint8_t kDeathModeCount = 3u;
inline constexpr std::uint8_t kRunFlagModeMask = 0x03u;
inline constexpr std::uint8_t kRunFlagRunDead = 0x04u;
inline constexpr std::uint16_t kRunMetaReservedMask = 0x0008u;
inline constexpr std::uint16_t kDeathCountMax = 4095u;

struct RunLedger {
    std::int32_t deepestFloor = 0; // подписанный: подвал [-127, +127] — та половина, что важна
    std::uint8_t deepestBand = 0;
    std::uint8_t runFlags = 0;
    std::uint16_t deathCount = 0;
};
static_assert(sizeof(RunLedger) == 8,
              "RunLedger — глубина рана, сейв пинит его размер; рост — руками "
              "вместе с kSaveVersion в той же правке");
static_assert(alignof(RunLedger) == 4);

inline DeathMode death_mode_from_int(int v) noexcept {
    if (v == static_cast<int>(DeathMode::Reincarnate)) return DeathMode::Reincarnate;
    if (v == static_cast<int>(DeathMode::IronMan)) return DeathMode::IronMan;
    return DeathMode::Reload;
}

inline const char* death_mode_token(DeathMode mode) noexcept {
    switch (mode) {
    case DeathMode::Reload:      return "reload";
    case DeathMode::Reincarnate: return "reincarnate";
    case DeathMode::IronMan:     return "ironman";
    }
    return "reload";
}

inline DeathMode death_mode(const RunLedger& led) noexcept {
    const std::uint8_t raw = static_cast<std::uint8_t>(led.runFlags & kRunFlagModeMask);
    return raw < kDeathModeCount ? static_cast<DeathMode>(raw) : DeathMode::Reload;
}

inline void set_death_mode(RunLedger& led, DeathMode mode) noexcept {
    const std::uint8_t bits = static_cast<std::uint8_t>(mode) & kRunFlagModeMask;
    led.runFlags = static_cast<std::uint8_t>((led.runFlags & ~kRunFlagModeMask) | bits);
}

inline bool run_dead(const RunLedger& led) noexcept {
    return (led.runFlags & kRunFlagRunDead) != 0u;
}

inline void set_run_dead(RunLedger& led, bool dead) noexcept {
    if (dead) led.runFlags = static_cast<std::uint8_t>(led.runFlags | kRunFlagRunDead);
    else      led.runFlags = static_cast<std::uint8_t>(led.runFlags & ~kRunFlagRunDead);
}

inline void record_host_death(RunLedger& led) noexcept {
    if (led.deathCount < kDeathCountMax) ++led.deathCount;
}

inline std::uint16_t pack_run_meta_u16(const RunLedger& led) noexcept {
    const std::uint16_t modeBits =
        static_cast<std::uint16_t>(death_mode(led)) & 0x0003u;
    const std::uint16_t deadBit = run_dead(led) ? 0x0004u : 0u;
    const std::uint16_t clampedDeaths =
        led.deathCount > kDeathCountMax ? kDeathCountMax : led.deathCount;
    return static_cast<std::uint16_t>(modeBits | deadBit | (clampedDeaths << 4));
}

inline bool unpack_run_meta_u16(RunLedger& led, std::uint16_t bits) noexcept {
    const std::uint8_t rawMode = static_cast<std::uint8_t>(bits & 0x0003u);
    if (rawMode >= kDeathModeCount) return false;
    if ((bits & kRunMetaReservedMask) != 0u) return false;
    set_death_mode(led, static_cast<DeathMode>(rawMode));
    set_run_dead(led, (bits & 0x0004u) != 0u);
    led.deathCount = static_cast<std::uint16_t>((bits >> 4) & kDeathCountMax);
    return true;
}

void record_floor(RunLedger& led, int floorZ);

std::int32_t teller_deposit_cash(Inventory& inv, std::int32_t& account);

std::int32_t teller_withdraw_cash(Inventory& inv, std::int32_t& account,
                                  std::int32_t amount);

} // namespace giga::game
