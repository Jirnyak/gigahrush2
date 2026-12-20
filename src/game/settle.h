#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "game/faction.h"
#include "game/room.h"

namespace giga {
class MacroGrid;
class World;
enum class GravityRegime : std::uint8_t;
}

namespace giga::game {

// Быстрая проверка опоры + высоты стояния + бокового выхода по `MacroGrid`
// для наводки `place_errand_step` (без полного `World`).
bool cell_standable_on_grid(const MacroGrid& grid, GravityRegime regime,
                            int cx, int cy, int cz);

// Запечь `fr.boxAnchors` по фактической геометрии `world` при входе на этаж.
void rooms_bake_anchors(FloorRooms& fr, const World& world);

} // namespace giga::game
