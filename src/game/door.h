#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/fast_travel.h"
#include "game/interactor.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/mask.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr std::uint32_t kNoPortal = 0xFFFFFFFFu;
inline constexpr int kDoorBinShift = 2; // 4 клетки = 8 м (> дальности открытия)
inline constexpr int kDoorBinDim = kMacroDim >> kDoorBinShift;
inline constexpr std::size_t kDoorBinCount =
    static_cast<std::size_t>(kDoorBinDim) * kDoorBinDim * kDoorBinDim;

struct DoorLock {
    CondId cond = kNoCond;
    ItemId item = kInvalidItem;
};

struct Doors {
    std::vector<MaskGroup> list;
    std::vector<DoorLock> locks;
    std::uint32_t lift[4] = {kNoPortal, kNoPortal, kNoPortal, kNoPortal};
    std::vector<std::uint32_t> binOffsets;
    std::vector<std::uint32_t> binIds;
    std::size_t indexedCount = 0;
};

struct DoorRef {
    std::uint32_t group = kNoPortal; // индекс в Doors.list этого этажа
};

void door_declare(Doors& doors, const FloorRooms& rooms,
                  const std::vector<Doorway>& ways, const LiftEntrances& lifts);

// «Закрыта» — вопрос к миру (закон 2): в allow-битах группы есть
// субвоксели её материала.
bool door_closed(const World& w, const MaskGroup& g);

DoorLock door_lock(const Doors& doors, std::uint32_t id);
void door_set_lock(Doors& doors, std::uint32_t id, CondId cond,
                   ItemId item = kInvalidItem);
bool door_can_open(const Doors& doors, std::uint32_t id, Entity actor,
                   const LockGate& gate);

std::uint32_t door_query_near(const Doors& doors, const vec3& pos);
std::uint32_t door_query_near_closed(const World& w, const Doors& doors,
                                     const vec3& pos);
std::uint32_t door_query_near_closed(const World& w, const Doors& doors,
                                     const vec3& pos, Entity actor,
                                     const LockGate& gate);

bool door_try_open_at(World& w, const Doors& doors, std::uint32_t id,
                      Entity actor, const LockGate& gate,
                      std::vector<std::uint32_t>& dirty);
bool door_try_toggle_at(World& w, Doors& doors, std::uint32_t id,
                        const Registry& reg, LayerId layer, Entity actor,
                        const LockGate& gate,
                        std::vector<std::uint32_t>& dirty);
std::uint32_t door_try_toggle_near(World& w, Doors& doors, const Registry& reg,
                                   LayerId layer, const vec3& pos, Entity actor,
                                   const LockGate& gate,
                                   std::vector<std::uint32_t>& dirty);

bool door_toggle_at(World& w, Doors& doors, std::uint32_t id,
                    const Registry& reg, LayerId layer,
                    std::vector<std::uint32_t>& dirty);
std::uint32_t door_toggle_near(World& w, Doors& doors, const Registry& reg,
                               LayerId layer, const vec3& pos,
                               std::vector<std::uint32_t>& dirty);

// Механизм-API (лифт): прямое закрытие/открытие группы.
// door_close отказывает (false), если в проёме тело.
bool door_close(World& w, const MaskGroup& g, const Registry& reg,
                LayerId layer, std::vector<std::uint32_t>& dirty);
void door_open(World& w, const MaskGroup& g,
               std::vector<std::uint32_t>& dirty);

void dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                        const LiftEntrances& lifts, LayerId layer,
                        std::vector<std::uint32_t>& dirty);

} // namespace giga::game
