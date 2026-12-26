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

struct Doors {
    std::vector<MaskGroup> list;
    // Лифтовые створки по хабам [0, kFastHubsPerFloor) — индексы в list.
    std::uint32_t lift[4] = {kNoPortal, kNoPortal, kNoPortal, kNoPortal};
    std::vector<SubMask> pocket;
};

struct CabinFixture {};

void door_declare(Doors& doors, const std::vector<Doorway>& ways, CellType leafMat);

// Группа включена — её вещество стоит не так, как при рождении этажа; спрашивают у мира и кармана
bool group_on(const World& w, const Doors& doors, std::uint32_t group);

DeedRefusal group_switch(World& w, const Doors& doors, std::uint32_t group, bool on,
                         const Registry& reg, LayerId layer, std::vector<std::uint32_t>& dirty,
                         NoiseField* noise = nullptr, std::uint32_t actor = 0u);

// Исполнитель деяния «включить»: выключатель на якоре называет группу; досягаемость судит зовущий
DeedRefusal switch_use(World& w, const Registry& reg, const Doors& doors, LayerId layer,
                       Entity sw, bool on, std::vector<std::uint32_t>& dirty,
                       NoiseField* noise = nullptr, std::uint32_t actor = 0u);

void dress_lift_portals(Registry& reg, World& w, const Doors& doors, LayerId layer,
                        std::vector<std::uint32_t>& dirty, bool corridor);

}
