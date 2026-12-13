#pragma once

#include <cstddef>
#include <cstdint>

#include "game/container_kind.h"
#include "game/faction.h"
#include "game/floor_kind.h"
#include "game/interact_table.h"
#include "game/light_table.h"
#include "game/prop_table.h"

namespace giga::game {

struct FloorSpec {
    FloorKind kind;
    const char* name;            // static label for HUD/debug
    std::uint32_t population;     // how many alife records to seed here
    std::uint8_t factionMix[kSocietyCount];
    float hostility;             // 0..1 monster spawn-weight multiplier (used once mobs land)
    std::uint8_t minAge;         // demographic window: youngest resident...
    std::uint8_t maxAge;         // ...and oldest
};

const FloorSpec& floor_spec(FloorKind kind);



// |этаж| / 25: эталон шагает по route-z ±50 через ~2 z на этаж — та же глубина |z| / 50
float floor_depth01(int floor);

int floor_danger(int floor);


int floor_mob_tier(int floor);

} // namespace giga::game
