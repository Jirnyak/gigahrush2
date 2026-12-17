#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/fast_travel.h"
#include "game/network.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/mask.h"

namespace giga {
class World;
}

namespace giga::game {

struct NoiseField;

inline constexpr std::uint32_t kNoPortal = 0xFFFFFFFFu;
inline constexpr int kDoorBinShift = 2; // 4 клетки = 8 м (> дальности открытия)
inline constexpr int kDoorBinDim = kMacroDim >> kDoorBinShift;
inline constexpr std::size_t kDoorBinCount =
    static_cast<std::size_t>(kDoorBinDim) * kDoorBinDim * kDoorBinDim;

struct Doors {
    std::vector<MaskGroup> list; // props=kMaskDoor; ГДЕ (cells) и ЧЕМ (mat)
    // Лифтовые створки по хабам [0, kFastHubsPerFloor) — индексы в list.
    std::uint32_t lift[4] = {kNoPortal, kNoPortal, kNoPortal, kNoPortal};
    std::vector<std::uint32_t> binOffsets; // kDoorBinCount + 1, пуст до door_declare
    std::vector<std::uint32_t> binIds;
    std::size_t indexedCount = 0; // list.size() на момент build; при дрейфе — откат на скан
};

struct DoorRef {
    std::uint32_t group = kNoPortal; // индекс в Doors.list этого этажа
};

void door_declare(Doors& doors, const std::vector<Doorway>& ways,
                  const LiftEntrances& lifts, CellType leafMat,
                  const FloorRooms* rooms = nullptr);

// «Закрыта» — вопрос к миру (закон 2): в allow-битах группы есть
// субвоксели её материала.
bool door_closed(const World& w, const MaskGroup& g);

// Ближайшая НЕ-механизм группа в досягаемости (для промпта), или kNoPortal.
std::uint32_t door_query_near(const Doors& doors, const vec3& pos);
std::uint32_t door_query_near_closed(const World& w, const Doors& doors,
                                     const vec3& pos);

bool door_in_hermetic_zone(const World& w, const MaskGroup& g);
bool door_powered(const World& w, const NetworkField* network, const MaskGroup& g,
                  std::uint64_t simTick = 0u);

bool door_toggle_at(World& w, Doors& doors, std::uint32_t id,
                    const Registry& reg, LayerId layer,
                    std::vector<std::uint32_t>& dirty,
                    const NetworkField* network = nullptr,
                    std::uint64_t simTick = 0u,
                    NoiseField* noise = nullptr,
                    std::uint32_t actor = 0u);
std::uint32_t door_toggle_near(World& w, Doors& doors, const Registry& reg,
                               LayerId layer, const vec3& pos,
                               std::vector<std::uint32_t>& dirty,
                               const NetworkField* network = nullptr,
                               std::uint64_t simTick = 0u,
                               NoiseField* noise = nullptr,
                               std::uint32_t actor = 0u);

// Механизм-API (лифт): прямое закрытие/открытие группы.
// door_close отказывает (false), если в проёме тело.
bool door_close(World& w, const MaskGroup& g, const Registry& reg,
                LayerId layer, std::vector<std::uint32_t>& dirty,
                NoiseField* noise = nullptr, std::uint32_t actor = 0u);
void door_open(World& w, const MaskGroup& g,
               std::vector<std::uint32_t>& dirty,
               LayerId layer = 0u, NoiseField* noise = nullptr,
               std::uint32_t actor = 0u);

void dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                        const LiftEntrances& lifts, LayerId layer,
                        std::vector<std::uint32_t>& dirty);

} // namespace giga::game
