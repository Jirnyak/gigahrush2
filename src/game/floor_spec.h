#pragma once

#include <cstddef>
#include <cstdint>

#include "game/container_kind.h"
#include "game/faction.h"
#include "game/interact_table.h"
#include "game/light_table.h"
#include "game/prop_table.h"

namespace giga::game {

enum class FloorKind : std::uint8_t {
    Padic,   // src/game/floors/padic/   — общага, 4D-фрактал ярусов
    Blame,   // src/game/floors/blame/   — мегаструктура, пустота
    Khrushi, // src/game/floors/khrushi/ — открытый микрорайон
    Count,
};

struct CrateBand {
    ContainerKind kind;
    std::uint8_t weight;
};
inline constexpr std::size_t kMaxCrateBands = 4;

struct DeviceBand {
    PropId prop;            // что ставить — строка props.csv (модель)
    std::uint16_t per2000;  // сколько из 2000 кандидатов достаётся этой полосе
    LightId light;          // строка lights.csv, kNoLight — без света
    InteractId interact;    // строка interactables.csv, kNoInteract — декор
};
inline constexpr std::size_t kMaxDeviceBands = 4;

struct FloorSpec {
    FloorKind kind;
    const char* name;            // static label for HUD/debug
    std::uint32_t population;     // how many alife records to seed here
    std::uint8_t factionMix[kSocietyCount];
    float hostility;             // 0..1 monster spawn-weight multiplier (used once mobs land)
    std::uint8_t minAge;         // demographic window: youngest resident...
    std::uint8_t maxAge;         // ...and oldest
    // Устройства ЭТОГО этажа — порядок полос значим (первая полоса забирает
    // младшие остатки хеша; менять порядок = передвинуть устройства).
    DeviceBand wallDevices[kMaxDeviceBands];   // висят на стене (панели)
    DeviceBand floorDevices[kMaxDeviceBands];
    // веса — смесь плафонов (per2000 / Σ), не плотность: число ламп задаёт решётка блоков
    DeviceBand ceilingLights[kMaxDeviceBands];
    // Какие ящики родит этаж и в какой доле (`spawn_floor_containers`).
    CrateBand crates[kMaxCrateBands];
};

const FloorSpec& floor_spec(FloorKind kind);


inline constexpr int kMobSoftCap = 384;

// |этаж| / 25: эталон шагает по route-z ±50 через ~2 z на этаж — та же глубина |z| / 50
float floor_depth01(int floor);

int floor_danger(int floor);

int floor_mob_count(int floor, const FloorSpec& spec);

int floor_mob_tier(int floor);

} // namespace giga::game
