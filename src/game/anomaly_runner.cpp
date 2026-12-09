#include "game/anomaly_runner.h"

#include <cmath>
#include <cstdint>

#include "ecs/components.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/mob_spawn.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/samosbor.h"

namespace giga::game {

namespace {

constexpr std::uint32_t kSlabTrainSalt = 0x51AB7A1Eu;
constexpr std::uint32_t kSlabTrainPhaseSalt = 0x51AB0F57u;
constexpr int kFastHubCellA = 32;
constexpr int kFastHubCellB = 96;

int abs_floor_z(int floorZ) { return floorZ < 0 ? -floorZ : floorZ; }

float& axis_comp(vec3& v, int axis) {
    if (axis == 0) return v.x;
    if (axis == 1) return v.y;
    return v.z;
}

int& axis_comp_i(int& cx, int& cy, int& cz, int axis) {
    if (axis == 0) return cx;
    if (axis == 1) return cy;
    return cz;
}

void note_geom_write(GeomWriteStats* stats, std::uint64_t writtenCells) {
    if (stats == nullptr || writtenCells == 0u) return;
    const std::size_t slot = static_cast<std::size_t>(GeomWriter::Samosbor);
    ++stats->calls[slot];
    stats->cells[slot] += writtenCells;
}

int sub_slice_at_tick(std::uint32_t subTick, std::uint32_t ticksPerCell) {
    return static_cast<int>((subTick * static_cast<std::uint32_t>(kSubDim)) /
                            ticksPerCell);
}

void write_or_carve_slice(AnomalyContext& ctx, const SlabTrainRoute& route,
                          int travelCell, int slice, bool stamp,
                          std::uint32_t& budgetLeft, AnomalyApplyReport& rep) {
    int cx = 0;
    int cy = 0;
    int cz = 0;
    slab_train_cell_at(route, travelCell, cx, cy, cz);
    const int travelSub = route.dir > 0 ? slice : (kSubDim - 1 - slice);
    for (int layer = 0; layer < kSlabTrainSlabSubLayers; ++layer) {
        const int upSub = route.upSign > 0 ? layer : (kSubDim - 1 - layer);
        for (int crossSub = 0; crossSub < kSubDim; ++crossSub) {
            if (budgetLeft == 0u) {
                ++rep.atomsBudgetSkipped;
                continue;
            }
            int sx = 0;
            int sy = 0;
            int sz = 0;
            axis_comp_i(sx, sy, sz, route.travelAxis) = travelSub;
            axis_comp_i(sx, sy, sz, route.crossAxis) = crossSub;
            axis_comp_i(sx, sy, sz, route.upAxis) = upSub;

            if (stamp) {
                const MatterAtomStatus st = anomaly_stamp_atom(
                    ctx, cx, cy, cz, sx, sy, sz, kMatSlabTan,
                    MatterWriteMode::ReplaceAirAndMedium);
                if (st == MatterAtomStatus::Written) {
                    ++rep.atomsWritten;
                    --budgetLeft;
                } else if (st == MatterAtomStatus::Shielded) {
                    ++rep.atomsShielded;
                }
            } else {
                const CellType cur =
                    sub_material_at(*ctx.world, cx, cy, cz, sx, sy, sz);
                if (cur != kMatSlabTan) continue;
                const MatterAtomStatus st =
                    anomaly_carve_atom(ctx, cx, cy, cz, sx, sy, sz);
                if (st == MatterAtomStatus::Written) {
                    ++rep.atomsCarved;
                    --budgetLeft;
                } else if (st == MatterAtomStatus::Shielded) {
                    ++rep.atomsShielded;
                }
            }
        }
    }
}

}

bool anomaly_pos_sheltered(const AnomalyContext& ctx, const vec3& pos) {
    if (ctx.world == nullptr || ctx.rooms == nullptr ||
        ctx.doorClosed == nullptr)
        return false;
    return body_is_sheltered(*ctx.world, *ctx.rooms, ctx.doors, ctx.liftPortals,
                             ctx.doorClosed, anomaly_wrap_pos(pos));
}

MatterAtomStatus anomaly_stamp_atom(AnomalyContext& ctx, int cx, int cy, int cz,
                                    int sx, int sy, int sz, CellType mat,
                                    MatterWriteMode mode) {
    if (ctx.world == nullptr) return MatterAtomStatus::Invalid;
    const MatterAtomStatus st = write_matter_atom(
        *ctx.world, cx, cy, cz, sx, sy, sz, mat, mode, ctx.dirtyCells);
    if (st == MatterAtomStatus::Written) note_geom_write(ctx.geomStats, 1u);
    return st;
}

MatterAtomStatus anomaly_carve_atom(AnomalyContext& ctx, int cx, int cy, int cz,
                                    int sx, int sy, int sz) {
    if (ctx.world == nullptr) return MatterAtomStatus::Invalid;
    const MatterAtomStatus st =
        write_matter_atom(*ctx.world, cx, cy, cz, sx, sy, sz, kCellAir,
                          MatterWriteMode::Replace, ctx.dirtyCells);
    if (st == MatterAtomStatus::Written) note_geom_write(ctx.geomStats, 1u);
    return st;
}

MatterWriteResult anomaly_stamp_sphere(AnomalyContext& ctx, const vec3& centre,
                                       float radius, CellType mat,
                                       std::uint32_t maxAtoms,
                                       MatterWriteMode mode) {
    if (ctx.world == nullptr || ctx.dirtyCells == nullptr)
        return MatterWriteResult{};
    const std::size_t before = ctx.dirtyCells->size();
    const MatterWriteResult r = write_matter_sphere(
        *ctx.world, anomaly_wrap_pos(centre), radius, mat, maxAtoms, mode,
        *ctx.dirtyCells);
    const std::size_t added = ctx.dirtyCells->size() - before;
    if (added > 0u) note_geom_write(ctx.geomStats, added);
    return r;
}

std::uint32_t anomaly_emit_noise(AnomalyContext& ctx, const vec3& pos,
                                 SoundRow sound) {
    if (ctx.noise == nullptr) return 0u;
    return noise_publish(*ctx.noise, ctx.layer, anomaly_wrap_pos(pos),
                         sound_noise(sound), kNoiseAnonActor);
}

AnomalyHitReport anomaly_damage_bodies_in_radius(AnomalyContext& ctx,
                                                 const vec3& centre,
                                                 float radiusM,
                                                 std::int16_t rawDamage,
                                                 DamageChannel channel,
                                                 bool respectShelter) {
    AnomalyHitReport rep{};
    if (ctx.reg == nullptr || ctx.pool == nullptr || ctx.world == nullptr ||
        radiusM <= 0.0f || rawDamage <= 0)
        return rep;

    const vec3 wrappedCentre = anomaly_wrap_pos(centre);
    const float r2 = radiusM * radiusM;

    auto hit_one = [&](Entity e, const vec3& pos) {
        if (wrap_dist2(wrappedCentre, pos, kWorldExtent) > r2) return;
        ++rep.tested;
        if (respectShelter && anomaly_pos_sheltered(ctx, pos)) {
            ++rep.sheltered;
            return;
        }
        const DamageResult dr = apply_damage(
            *ctx.reg, *ctx.pool, e, rawDamage, channel, kWorldActor,
            &ctx.world->grid(), nullptr, &ctx.world->gravity(), 0u, nullptr,
            ctx.simTick);
        if (dr.hit) {
            ++rep.hit;
            rep.damageTotal += static_cast<std::int32_t>(dr.applied);
        }
    };

    for (auto e : ctx.reg->view<const NpcRef, const Transform>()) {
        if (ctx.reg->any_of<Dead, Corpse, MobRef>(e)) continue;
        const Transform& tr = ctx.reg->get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        hit_one(e, tr.pos);
    }
    for (auto e : ctx.reg->view<const MobRef, const Transform>()) {
        if (ctx.reg->any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = ctx.reg->get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        hit_one(e, tr.pos);
    }
    return rep;
}

std::uint32_t anomaly_apply_effect_in_radius(AnomalyContext& ctx,
                                             const vec3& centre, float radiusM,
                                             EffectId effectId,
                                             bool respectShelter) {
    if (ctx.reg == nullptr || radiusM <= 0.0f || effectId >= kEffectCount)
        return 0u;
    const vec3 wrappedCentre = anomaly_wrap_pos(centre);
    const float r2 = radiusM * radiusM;
    std::uint32_t applied = 0u;

    auto apply_one = [&](Entity e, const vec3& pos) {
        if (wrap_dist2(wrappedCentre, pos, kWorldExtent) > r2) return;
        if (respectShelter && anomaly_pos_sheltered(ctx, pos)) return;
        if (effect_apply(*ctx.reg, e, effectId, ctx.simTick)) ++applied;
    };

    for (auto e : ctx.reg->view<const NpcRef, const Transform>()) {
        if (ctx.reg->any_of<Dead, Corpse, MobRef>(e)) continue;
        const Transform& tr = ctx.reg->get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        apply_one(e, tr.pos);
    }
    for (auto e : ctx.reg->view<const MobRef, const Transform>()) {
        if (ctx.reg->any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = ctx.reg->get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        apply_one(e, tr.pos);
    }
    return applied;
}

Entity anomaly_spawn_mob(AnomalyContext& ctx, MobKind kind, std::uint8_t level,
                         int cx, int cy, int cz, std::uint32_t salt) {
    if (ctx.reg == nullptr || ctx.world == nullptr) return entt::null;
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    if (anomaly_cell_shielded(*ctx.world, wx, wy, wz)) return entt::null;
    return spawn_mob_at(*ctx.reg, ctx.layer, kind, level, wx, wy, wz, salt,
                        ctx.simTick);
}

SlabTrainRoute slab_train_route(std::uint32_t floorSeed, int floorZ,
                                const GravityFrame& frame) {
    SlabTrainRoute r{};
    const std::uint32_t h =
        hash3(floorSeed, static_cast<std::uint32_t>(floorZ), kSlabTrainSalt);
    const bool useB = (h & 1u) != 0u;
    r.travelAxis = useB ? frame.tanB : frame.tanA;
    r.crossAxis = useB ? frame.tanA : frame.tanB;
    r.upAxis = frame.axis;
    r.upSign = frame.upSign < 0 ? -1 : 1;
    r.dir = (h & 2u) != 0u ? 1 : -1;

    int cross = wrap_macro(8 + static_cast<int>((h >> 4) & 63u) * 2);
    if (cross == kFastHubCellA || cross == kFastHubCellB)
        cross = wrap_macro(cross + 2);
    r.crossCell = cross;
    r.upCell = wrap_macro(static_cast<int>((h >> 12) & 0x7Fu));

    r.ticksPerCell = abs_floor_z(floorZ) >= kSlabTrainDeepFloorZ
                         ? kSlabTrainDeepTicksPerCell
                         : kSlabTrainSurfaceTicksPerCell;
    r.lapTicks = static_cast<std::uint64_t>(kMacroDim) * r.ticksPerCell;
    r.phaseOffsetTicks =
        static_cast<std::uint64_t>(hash2(h, kSlabTrainPhaseSalt)) % r.lapTicks;
    return r;
}

void slab_train_cell_at(const SlabTrainRoute& route, int travelCell, int& cx,
                        int& cy, int& cz) {
    cx = 0;
    cy = 0;
    cz = 0;
    axis_comp_i(cx, cy, cz, route.travelAxis) = wrap_macro(travelCell);
    axis_comp_i(cx, cy, cz, route.crossAxis) = wrap_macro(route.crossCell);
    axis_comp_i(cx, cy, cz, route.upAxis) = wrap_macro(route.upCell);
}

bool slab_train_car_cell_occupied(std::uint32_t offsetFromHead) {
    if (offsetFromHead >= kSlabTrainSpanCells) return false;
    const std::uint32_t stride =
        static_cast<std::uint32_t>(kSlabTrainCarLenCells) +
        static_cast<std::uint32_t>(kSlabTrainCarGapCells);
    return (offsetFromHead % stride) < kSlabTrainCarLenCells;
}

SlabTrainSample slab_train_sample(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t simTick,
                                  const GravityFrame& frame) {
    SlabTrainSample s{};
    s.route = slab_train_route(floorSeed, floorZ, frame);
    s.cycleTick = (simTick + s.route.phaseOffsetTicks) % s.route.lapTicks;

    const std::uint32_t stepCell =
        static_cast<std::uint32_t>(s.cycleTick / s.route.ticksPerCell);
    const std::uint32_t subTick =
        static_cast<std::uint32_t>(s.cycleTick % s.route.ticksPerCell);

    s.headCell = wrap_macro(s.route.dir * static_cast<int>(stepCell));
    s.tailCell = wrap_macro(
        s.headCell - s.route.dir * static_cast<int>(kSlabTrainSpanCells - 1u));
    s.eraseCell = wrap_macro(
        s.headCell - s.route.dir * static_cast<int>(kSlabTrainSpanCells));
    s.subSlice = sub_slice_at_tick(subTick, s.route.ticksPerCell);
    s.subFrac01 =
        static_cast<float>(subTick) / static_cast<float>(s.route.ticksPerCell);
    s.cellEntry = (subTick == 0u);
    s.sliceEntry =
        (subTick == 0u) ||
        (s.subSlice != sub_slice_at_tick(subTick - 1u, s.route.ticksPerCell));
    s.bellDue = s.cellEntry && ((stepCell % kSlabTrainBellPeriodCells) == 0u);

    auto make_pos = [&](int cellAlong, float fracAlong) {
        vec3 p{0.0f, 0.0f, 0.0f};
        constexpr float kHalfSubFrac = 0.5f / static_cast<float>(kSubDim);
        const float span = 1.0f - 2.0f * kHalfSubFrac;
        const float local = s.route.dir > 0
                                ? (kHalfSubFrac + fracAlong * span)
                                : (1.0f - kHalfSubFrac - fracAlong * span);
        const float along = (static_cast<float>(cellAlong) + local) * kCellSize;
        axis_comp(p, s.route.travelAxis) = along;
        axis_comp(p, s.route.crossAxis) =
            (static_cast<float>(s.route.crossCell) + 0.5f) * kCellSize;
        axis_comp(p, s.route.upAxis) =
            (static_cast<float>(s.route.upCell) + 0.5f) * kCellSize;
        return anomaly_wrap_pos(p);
    };
    s.headPos = make_pos(s.headCell, s.subFrac01);
    s.tailPos = make_pos(s.tailCell, s.subFrac01);
    return s;
}

AnomalyApplyReport slab_train_apply(AnomalyContext& ctx,
                                    std::uint32_t floorSeed, int floorZ,
                                    std::uint32_t atomBudget) {
    AnomalyApplyReport rep{};
    if (ctx.world == nullptr) return rep;

    const GravityFrame frame = anomaly_gravity_frame(ctx);
    const SlabTrainSample s =
        slab_train_sample(floorSeed, floorZ, anomaly_sim_time(ctx), frame);
    rep.headCell = s.headCell;

    std::uint32_t budgetLeft = atomBudget;
    if (s.sliceEntry) {
        write_or_carve_slice(ctx, s.route, s.headCell, s.subSlice, true,
                             budgetLeft, rep);
        write_or_carve_slice(ctx, s.route, s.eraseCell, s.subSlice, false,
                             budgetLeft, rep);
    }

    if (s.cellEntry) {
        const AnomalyHitReport hit = anomaly_damage_bodies_in_radius(
            ctx, s.headPos, kSlabTrainHitRadiusM, kSlabTrainCrushDamage,
            DamageChannel::Kinetic, true);
        rep.bodiesTested = hit.tested;
        rep.bodiesSheltered = hit.sheltered;
        rep.bodiesHit = hit.hit;
    }

    if (s.bellDue)
        rep.noiseId = anomaly_emit_noise(ctx, s.headPos, SoundRow::Carve);

    return rep;
}

AnomalyApplyReport slab_train_materialize(AnomalyContext& ctx,
                                          std::uint32_t floorSeed, int floorZ,
                                          std::uint32_t atomBudget) {
    AnomalyApplyReport rep{};
    if (ctx.world == nullptr) return rep;

    const GravityFrame frame = anomaly_gravity_frame(ctx);
    const SlabTrainSample s =
        slab_train_sample(floorSeed, floorZ, anomaly_sim_time(ctx), frame);
    rep.headCell = s.headCell;

    std::uint32_t budgetLeft = atomBudget;
    for (std::uint32_t off = 0u; off < kSlabTrainSpanCells; ++off) {
        if (!slab_train_car_cell_occupied(off)) continue;
        const int cell =
            wrap_macro(s.headCell - s.route.dir * static_cast<int>(off));
        const int sliceLimit = (off == 0u) ? (s.subSlice + 1) : kSubDim;
        for (int slice = 0; slice < sliceLimit; ++slice) {
            write_or_carve_slice(ctx, s.route, cell, slice, true, budgetLeft,
                                 rep);
        }
    }
    return rep;
}

AnomalyApplyReport anomaly_run_persistent(AnomalyContext& ctx,
                                          PersistentAnomalyKind kind,
                                          std::uint32_t floorSeed, int floorZ,
                                          std::uint32_t atomBudget) {
    switch (kind) {
    case PersistentAnomalyKind::SlabTrain:
        return slab_train_apply(ctx, floorSeed, floorZ, atomBudget);
    default:
        return AnomalyApplyReport{};
    }
}

}
