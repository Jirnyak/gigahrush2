#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/registry.h"
#include "game/anomaly_table.h"
#include "game/damage_channel.h"
#include "game/effect_table.h"
#include "game/geom_writer.h"
#include "game/mob_kind.h"
#include "game/noise.h"
#include "game/room.h"
#include "game/sound_table.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/mask.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

class NpcPool;

using AnomalyDoorClosedFn = bool (*)(const World&, const MaskGroup&);

struct AnomalyContext {
    World* world = nullptr;
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    const FloorRooms* rooms = nullptr;
    std::span<const MaskGroup> doors{};
    std::span<const std::uint32_t> liftPortals{};
    AnomalyDoorClosedFn doorClosed = nullptr;
    NoiseField* noise = nullptr;
    GeomWriteStats* geomStats = nullptr;
    std::vector<std::uint32_t>* dirtyCells = nullptr;
    LayerId layer = 0;
    std::uint64_t simTick = 0;
};

struct AnomalyHitReport {
    std::uint32_t tested = 0;
    std::uint32_t sheltered = 0;
    std::uint32_t hit = 0;
    std::int32_t damageTotal = 0;
};
static_assert(std::is_trivially_copyable_v<AnomalyHitReport>);
static_assert(std::is_standard_layout_v<AnomalyHitReport>);

inline std::uint64_t anomaly_sim_time(const AnomalyContext& ctx) {
    return ctx.simTick;
}

inline GravityFrame anomaly_gravity_frame(const AnomalyContext& ctx) {
    return steer_frame_of(ctx.world != nullptr ? &ctx.world->gravity() : nullptr);
}

inline bool anomaly_gravity_shift(AnomalyContext& ctx, vec3 g,
                                  GravityRegime regime) {
    if (ctx.world == nullptr) return false;
    if (static_cast<std::uint8_t>(regime) >
        static_cast<std::uint8_t>(GravityRegime::Custom))
        return false;
    if (!std::isfinite(g.x) || !std::isfinite(g.y) || !std::isfinite(g.z))
        return false;
    ctx.world->gravity().global = g;
    ctx.world->gravity().regime = regime;
    return true;
}

inline vec3 anomaly_wrap_pos(const vec3& pos) {
    return wrap_pos(pos, kWorldExtent);
}

inline vec3 anomaly_wrap_delta(const vec3& from, const vec3& to) {
    if (!std::isfinite(from.x) || !std::isfinite(from.y) ||
        !std::isfinite(from.z) || !std::isfinite(to.x) ||
        !std::isfinite(to.y) || !std::isfinite(to.z))
        return vec3{0.0f, 0.0f, 0.0f};
    return wrap_delta3(from, to, kWorldExtent);
}

inline bool anomaly_cell_shielded(const World& w, int cx, int cy, int cz) {
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    return w.masks().shielded_cell(ci);
}

inline bool anomaly_atom_shielded(const World& w, int cx, int cy, int cz,
                                  int sx, int sy, int sz) {
    if (sx < 0 || sx >= kSubDim || sy < 0 || sy >= kSubDim || sz < 0 ||
        sz >= kSubDim)
        return false;
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    return w.masks().shielded(ci, sub_bit(sx, sy, sz));
}

bool anomaly_pos_sheltered(const AnomalyContext& ctx, const vec3& pos);

MatterAtomStatus anomaly_stamp_atom(AnomalyContext& ctx, int cx, int cy, int cz,
                                    int sx, int sy, int sz, CellType mat,
                                    MatterWriteMode mode);

MatterAtomStatus anomaly_carve_atom(AnomalyContext& ctx, int cx, int cy, int cz,
                                    int sx, int sy, int sz);

MatterWriteResult anomaly_stamp_sphere(AnomalyContext& ctx, const vec3& centre,
                                       float radius, CellType mat,
                                       std::uint32_t maxAtoms,
                                       MatterWriteMode mode);

std::uint32_t anomaly_emit_noise(AnomalyContext& ctx, const vec3& pos,
                                 SoundRow sound);

AnomalyHitReport anomaly_damage_bodies_in_radius(AnomalyContext& ctx,
                                                 const vec3& centre,
                                                 float radiusM,
                                                 std::int16_t rawDamage,
                                                 DamageChannel channel,
                                                 bool respectShelter = true);

std::uint32_t anomaly_apply_effect_in_radius(AnomalyContext& ctx,
                                             const vec3& centre, float radiusM,
                                             EffectId effectId,
                                             bool respectShelter = true);

Entity anomaly_spawn_mob(AnomalyContext& ctx, MobKind kind, std::uint8_t level,
                         int cx, int cy, int cz, std::uint32_t salt);

}
