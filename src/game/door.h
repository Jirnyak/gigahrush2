#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/deed.h"
#include "game/fast_travel.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/mask.h"

namespace giga {
class World;
}

namespace giga::game {

struct NoiseField;

// 4 клетки = 8 м (> дальности открытия)
inline constexpr int kDoorBinShift = 2;
inline constexpr int kDoorBinDim = kMacroDim >> kDoorBinShift;
inline constexpr std::size_t kDoorBinCount =
    static_cast<std::size_t>(kDoorBinDim) * kDoorBinDim * kDoorBinDim;

struct Doors {
    std::vector<MaskGroup> list;
    // Лифтовые створки по хабам [0, kFastHubsPerFloor) — индексы в list.
    std::uint32_t lift[4] = {kNoPortal, kNoPortal, kNoPortal, kNoPortal};
    // kDoorBinCount + 1, пуст до door_declare
    std::vector<std::uint32_t> binOffsets;
    std::vector<std::uint32_t> binIds;
    // list.size() на момент build; при дрейфе — откат на скан
    std::size_t indexedCount = 0;
};

struct CabinFixture {};

void door_declare(Doors& doors, const std::vector<Doorway>& ways,
                  const LiftEntrances& lifts, CellType leafMat);

// «Закрыта» — вопрос к миру (закон 2): в allow-битах группы есть
// субвоксели её материала.
bool door_closed(const World& w, const MaskGroup& g);

std::uint32_t door_query_near_closed(const World& w, const Doors& doors,
                                     const vec3& pos);

// false — только отказ «в проёме тело»; его судят до записи, даже если полотно уже стоит.
bool group_switch(World& w, const MaskGroup& g, bool open, const Registry& reg,
                  LayerId layer, std::vector<std::uint32_t>& dirty,
                  NoiseField* noise = nullptr, std::uint32_t actor = 0u);

// Исполнитель деяния «включить»: выключатель на якоре называет группу; досягаемость судит зовущий
DeedRefusal switch_use(World& w, const Registry& reg, const Doors& doors, LayerId layer,
                       Entity sw, bool on, std::vector<std::uint32_t>& dirty,
                       NoiseField* noise = nullptr, std::uint32_t actor = 0u);

void dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                        const LiftEntrances& lifts, LayerId layer,
                        std::vector<std::uint32_t>& dirty, bool corridor);

}
