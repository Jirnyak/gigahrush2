#pragma once

#include <array>
#include <cstdint>
#include <type_traits>

#include "game/item_table.h"

namespace giga::game {

inline constexpr std::size_t kStatusCount = 6;

enum class StatusId : std::uint8_t {};

// POD, 24 bytes. Fixed-point throughout; see the header note for the x1000 scale.
struct StatusDef {
    std::uint32_t durationMs;     //  0  primary duration
    std::uint32_t altDurationMs;  //  4  duration under the alternate condition
    std::uint16_t moveMultE3;     //  8  horizontal speed multiplier x1000
    std::uint16_t altMoveMultE3;  // 10  ... while rooted (paupsina)
    std::uint16_t aimMultE3;      // 12  aim SPREAD multiplier x1000; >1000 is worse
    std::uint16_t altAimMultE3;   // 14  ... with the gate item worn
    std::uint16_t rootMs;         // 16  leading window with no movement at all
    std::uint16_t meleeMultE3;    // 18  outgoing melee damage multiplier x1000
    std::uint16_t healMultE3;     // 20  healing received multiplier x1000
    std::uint16_t waterDrainE3;   // 22  extra water drain per second x1000
    ItemId gateItem;             // 24
    std::uint8_t stacks;         // 26  1 = intensity accumulates (the govnyak three)
    // = 0 обязателен: генератор не пишет pad_ — без умолчания байт неопределён и -Wextra ругается
    std::uint8_t pad_ = 0;       // 27
};
static_assert(sizeof(StatusDef) == 28, "StatusDef must stay a tight row");
static_assert(std::is_trivially_copyable_v<StatusDef>);

// Generated from data/status.csv by tools/gen_status_table.py.
extern const std::array<StatusDef, kStatusCount> kStatusTable;
extern const std::array<const char*, kStatusCount> kStatusNames;
// ASCII id строки (столбец `id` CSV) — для лога и поиска строки по имени.
extern const std::array<const char*, kStatusCount> kStatusIds;

inline bool status_valid(StatusId id) {
    return static_cast<std::size_t>(id) < kStatusCount;
}

inline const StatusDef& status_def(StatusId id) {
    return kStatusTable[static_cast<std::size_t>(id)];
}

inline const char* status_name(StatusId id) {
    return status_valid(id) ? kStatusNames[static_cast<std::size_t>(id)] : "";
}

inline const char* status_token(StatusId id) {
    return status_valid(id) ? kStatusIds[static_cast<std::size_t>(id)] : "";
}

StatusId status_by_token(const char* token);

struct StatusSet {
    std::uint32_t remainMs[kStatusCount] = {};
    // Accumulated intensity for the stacking statuses, x1000. The reference caps this
    // (`GOVNYAK_STATUS_INTENSITY_CAP`); non-stacking rows leave it at 1000.
    std::uint16_t intensityE3[kStatusCount] = {};
    // Защёлка при наложении: снятый посреди эффекта противогаз не удлиняет уже укороченный
    std::uint8_t alt[kStatusCount] = {};
};

// The reference's cap on accumulated intensity (govnyak.ts). x1000.
inline constexpr std::uint16_t kStatusIntensityCapE3 = 3000;

void status_apply(StatusSet& set, StatusId id, bool useAlt);

// Advance every slot by `dtMs`. Returns how many statuses expired on this call.
std::uint32_t status_step(StatusSet& set, std::uint32_t dtMs);

bool status_active(const StatusSet& set, StatusId id);
// Хоть один статус держится — для лога и HUD, перебором строк, а не по именам.
bool status_any_active(const StatusSet& set);

// Множители перемножаются: два независимых замедления обязаны укусить оба
std::uint16_t status_move_mult_e3(const StatusSet& set);
std::uint16_t status_aim_mult_e3(const StatusSet& set);
std::uint16_t status_melee_mult_e3(const StatusSet& set);
std::uint16_t status_heal_mult_e3(const StatusSet& set);

// Extra water drain per second, x1000, summed. A drain is a RATE and rates add.
std::uint32_t status_water_drain_e3(const StatusSet& set);

// True while any status is inside its leading root window. Paupsina's 0.65 s.
bool status_is_rooted(const StatusSet& set);

} // namespace giga::game
