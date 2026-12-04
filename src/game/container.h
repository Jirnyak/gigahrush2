#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/item_table.h"
#include "game/inventory.h"
#include "game/container_kind.h"
#include "game/floor_spec.h"
#include "game/interact_table.h"
#include "world/level_stack.h"

namespace giga::game {


// Per-kind share of the floor's value cap, in percent. This is the mechanism that
// keeps a public box a public box on floor -50.
inline constexpr std::uint8_t kContainerCapPct[static_cast<std::size_t>(
    ContainerKind::Count)] = {
    6,    // PublicBox   — 6% of an E4 cap is 15,000, still not a jackpot at the bottom
    30,   // RoomStash
    100,  // Safe        — the full band cap; this is what "deep is richer" means
    45,   // WeaponCrate
};

constexpr InteractId container_interact(ContainerKind kind) {
    switch (kind) {
        case ContainerKind::Safe: return InteractId::Safe;
        case ContainerKind::PublicBox:
        case ContainerKind::RoomStash:
        case ContainerKind::WeaponCrate:
        case ContainerKind::Count: break;
    }
    return InteractId::Crate;
}

inline constexpr int kContainerRollSlots = 4;

struct Container {
    Inventory inv{};
    std::uint8_t kind = 0;      // ContainerKind
    bool opened = false;        // stays in the world once emptied; see the comment
};

// How close you must be to empty one, metres. Slightly longer than the pickup reach:
// a container is a whole cell, so its centre is further away than a dropped item's.
inline constexpr float kContainerReach = 2.4f;

inline constexpr std::uint32_t kContainerFloorMin = 24;

// Half-extents of the drawn box, metres.
inline constexpr vec3 kContainerHalf{0.55f, 0.55f, 0.45f};

struct ItemInstances;

std::uint32_t spawn_floor_containers(Registry& reg, const World& world,
                                     int floorNumber, const FloorSpec& spec,
                                     LayerId layer, std::uint32_t seed,
                                     std::uint32_t cap,
                                     ItemInstances* inst = nullptr);

bool container_mark_opened(Registry& reg, Entity e, Container& c);

CondId container_lock(const Registry& reg, Entity e);

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot);
// Положить ОДИН предмет из слота сумки в держатель; true — лёг (слот сумки
// уменьшен на один).
bool container_put_one(Registry& reg, Entity box, ItemSlot& from);

// Roll the contents of one container. Exposed for tests: the value cap is the whole
// design and it needs to be checkable without generating a floor.
Container roll_container(ContainerKind kind, int floorZ, std::uint32_t seed);

std::uint32_t container_budget(std::size_t roomCount);

} // namespace giga::game
