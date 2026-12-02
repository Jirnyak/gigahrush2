#pragma once

#include <vector>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga {
class MacroGrid; // world/macro_grid.h — body_wall_adjacent читает маски законом клиренса
}

namespace giga::game {

struct NpcRef {
    NpcId id = kInvalidNpc;
    // поколение слота при воплощении: слоты записей переиспользуются, голый id указал бы на наследника
    std::uint16_t gen = 0;
};

inline bool npc_ref_current(const NpcPool& pool, const NpcRef& ref) {
    return pool.valid(ref.id) && pool.generation(ref.id) == ref.gen;
}

// World units per macro cell (2 m cells; see worldgen). Kept here so embodiment
// can place a record's macro cell into world-space without pulling in app code.
inline constexpr float kEmbodyCellSize = 2.0f;

// Клетка записи <-> положение тела. Один дом на воплощение, свёртку и поездку
// на лифте (та переносит живое тело и обязана звать те же две формулы).
inline std::uint8_t cell_of_body(float metres) {
    float c = metres / kEmbodyCellSize;
    if (c < 0.0f) c = 0.0f;
    if (c > 255.0f) c = 255.0f;
    return static_cast<std::uint8_t>(c);
}
inline vec3 embody_cell_centre(NpcPool& pool, NpcId id) {
    return vec3{(static_cast<float>(pool.cx(id)) + 0.5f) * kEmbodyCellSize,
                (static_cast<float>(pool.cy(id)) + 0.5f) * kEmbodyCellSize,
                (static_cast<float>(pool.cz(id)) + 0.5f) * kEmbodyCellSize};
}

// A record shorter than this (mm) is treated as unset and embodied at a default
// adult stature, so a zeroed reserve slot still produces a sane body.
inline constexpr std::uint16_t kDefaultHeightMm = 1800; // 1.8 m

inline constexpr float kBodyHalfWidth = 0.4f;

inline constexpr float kBodyWidthSub = 2.0f * kBodyHalfWidth / kVoxelSize;
inline constexpr int kBodyClearanceSub =
    static_cast<int>(kBodyWidthSub) +
    (static_cast<float>(static_cast<int>(kBodyWidthSub)) < kBodyWidthSub ? 1
                                                                         : 0);
static_assert(kBodyClearanceSub == 4, "derivation: ceil(0.8 m / 0.25 m) = 4");

bool body_wall_adjacent(const MacroGrid& grid, const vec3& pos);

// Convert a record's stature to the collider half-height (world units). Half of
// the height, since the AABB is expressed as half-extents around Transform::pos.
float body_half_height(std::uint16_t height_mm);

float body_mass_kg(std::uint16_t height_mm);

float body_walk_scale(std::uint16_t height_mm, float gravityMps2);

float body_strength(const RpgStats& sheet);

void body_forces(Climb& c, float bodyKg, const RpgStats& sheet);

// The eye height for a body of this stature (world units above Transform::pos).
// Eyes sit a little below the crown; whoever holds the camera sees from here.
float body_eye_height(std::uint16_t height_mm);

float eye_lift_of_height(float heightM);
vec3 body_eye(const vec3& pos, const vec3& half, const GravityFrame& gf);

float body_reach(std::uint16_t height_mm);

Entity embody(Registry& reg, NpcPool& pool, NpcId id, LayerId layer);

// Embody `id` and hand it the camera through `take_camera`. This is the ONLY
// thing that makes a record "the player" — there is no separate player object.
Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer);

void take_camera(Registry& reg, NpcPool& pool, Entity e, NpcId id);

void fold_back(Registry& reg, NpcPool& pool, const NpcRef& ref, Entity e);

void sheets_to_rows(const Registry& reg, NpcPool& pool);

struct SheetCensus {
    std::uint32_t bodies = 0;  // живых тел слоя с листом
    std::uint32_t grown = 0;   // лист впереди строки (опыт или уровень)
    std::uint32_t levels = 0;  // уровней набрано сверх строки, сумма
    std::uint8_t top = 0;      // высший уровень живого листа на слое
};
SheetCensus sheet_census(const Registry& reg, const NpcPool& pool, LayerId layer);

bool possessable(Registry& reg, const NpcPool& pool, Entity e);

} // namespace giga::game
