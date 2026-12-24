#pragma once

#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_frame.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga::game {

inline constexpr float kEmbodyCellSize = kCellSize;

inline std::uint8_t cell_of_body(float metres) {
    return static_cast<std::uint8_t>(cell_of_metres(metres));
}
inline vec3 embody_cell_centre(NpcPool& pool, NpcId id) {
    return vec3{(static_cast<float>(pool.cx(id)) + 0.5f) * kEmbodyCellSize,
                (static_cast<float>(pool.cy(id)) + 0.5f) * kEmbodyCellSize,
                (static_cast<float>(pool.cz(id)) + 0.5f) * kEmbodyCellSize};
}

inline constexpr std::uint16_t kDefaultHeightMm = kPersonHeightMm;

inline constexpr float kBodyHalfWidth = static_cast<float>(kPersonWidthMm) / 2000.0f;

inline constexpr float kBodyWidthSub = 2.0f * kBodyHalfWidth / kVoxelSize;
inline constexpr int kBodyClearanceSub =
    static_cast<int>(kBodyWidthSub) +
    (static_cast<float>(static_cast<int>(kBodyWidthSub)) < kBodyWidthSub ? 1
                                                                         : 0);
static_assert(kBodyClearanceSub == 4, "derivation: ceil(0.8 m / 0.25 m) = 4");

float body_half_height(std::uint16_t height_mm);

// рост записи против роста строки вида: ширина и масса тела идут за ним
vec3 body_half_of(const MobDef& row, std::uint16_t height_mm);

float body_mass_kg(const MobDef& row, std::uint16_t height_mm);

float body_walk_scale(const MobDef& row, std::uint16_t height_mm, float gravityMps2);


// The eye height for a body of this stature (world units above Transform::pos).
// Eyes sit a little below the crown; whoever holds the camera sees from here.
float body_eye_height(std::uint16_t height_mm);

float body_reach(std::uint16_t height_mm);

Entity body_put(Registry& reg, LayerId layer, const vec3& pos, MobKind kind,
                std::uint16_t height_mm, const vec3& color);

Entity embody(Registry& reg, NpcPool& pool, NpcId id, LayerId layer);

void fold_back(Registry& reg, NpcPool& pool, const NpcRef& ref, Entity e);

void sheets_to_rows(const Registry& reg, NpcPool& pool);

}
