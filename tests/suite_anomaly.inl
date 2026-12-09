#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "ecs/components.h"
#include "game/anomaly_runner.h"
#include "game/anomaly_window.h"
#include "game/combat.h"
#include "game/door.h"
#include "game/embody.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/mask.h"
#include "world/materials.h"
#include "world/world.h"

static void test_anomaly_all() {
    using namespace giga;
    using namespace giga::game;

    {
        constexpr std::uint32_t kSeed = 0x51AB2026u;
        const GravityFrame negZ = regime_frame(GravityRegime::NegZ);

        const SlabTrainSample a0 = slab_train_sample(kSeed, 0, 0ull, negZ);
        const SlabTrainSample a1 = slab_train_sample(kSeed, 0, 0ull, negZ);
        CHECK(a0.headCell == a1.headCell);
        CHECK(a0.tailCell == a1.tailCell);
        CHECK(a0.eraseCell == a1.eraseCell);
        CHECK(a0.subSlice == a1.subSlice);
        CHECK(std::fabs(a0.headPos.x - a1.headPos.x) < 1e-6f);
        CHECK(std::fabs(a0.headPos.y - a1.headPos.y) < 1e-6f);
        CHECK(std::fabs(a0.headPos.z - a1.headPos.z) < 1e-6f);

        const SlabTrainSample wrapLap =
            slab_train_sample(kSeed, 0, a0.route.lapTicks, negZ);
        CHECK(wrapLap.headCell == a0.headCell);
        CHECK(wrapLap.tailCell == a0.tailCell);
        CHECK(wrapLap.subSlice == a0.subSlice);
        CHECK(wrapLap.cycleTick == a0.cycleTick);

        const SlabTrainSample farFuture =
            slab_train_sample(kSeed, 0, 1000000ull * a0.route.lapTicks, negZ);
        CHECK(farFuture.headCell == a0.headCell);
        CHECK(farFuture.cycleTick == a0.cycleTick);

        const SlabTrainRoute surf = slab_train_route(kSeed, 0, negZ);
        const SlabTrainRoute deep = slab_train_route(kSeed, -25, negZ);
        const SlabTrainRoute high = slab_train_route(kSeed, 25, negZ);
        CHECK(surf.ticksPerCell == kSlabTrainSurfaceTicksPerCell);
        CHECK(deep.ticksPerCell == kSlabTrainDeepTicksPerCell);
        CHECK(high.ticksPerCell == kSlabTrainDeepTicksPerCell);
        CHECK(deep.lapTicks < surf.lapTicks);

        std::uint32_t occupied = 0u;
        for (std::uint32_t i = 0u; i < kSlabTrainSpanCells; ++i)
            if (slab_train_car_cell_occupied(i)) ++occupied;
        CHECK(occupied ==
              static_cast<std::uint32_t>(kSlabTrainCarCount) *
                  kSlabTrainCarLenCells);
        CHECK(!slab_train_car_cell_occupied(kSlabTrainCarLenCells));
        CHECK(!slab_train_car_cell_occupied(kSlabTrainSpanCells));
    }

    {
        constexpr std::uint32_t kSeed = 0x1507709Eu;
        const GravityRegime regimes[] = {
            GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
            GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ,
            GravityRegime::Zero};
        int badFrame = 0;
        for (GravityRegime r : regimes) {
            const GravityFrame f = regime_frame(r);
            const SlabTrainSample s0 = slab_train_sample(kSeed, -20, 0ull, f);
            const SlabTrainSample s1 =
                slab_train_sample(kSeed, -20, s0.route.ticksPerCell, f);
            CHECK_LOOP(badFrame, s0.route.travelAxis != f.axis);
            CHECK_LOOP(badFrame, s0.route.crossAxis != f.axis);
            CHECK_LOOP(badFrame, s0.route.travelAxis != s0.route.crossAxis);
            CHECK_LOOP(badFrame,
                       s1.headCell == wrap_macro(s0.headCell + s0.route.dir));
            CHECK_LOOP(badFrame,
                       s0.headPos.x >= 0.0f && s0.headPos.x < kWorldExtent);
            CHECK_LOOP(badFrame,
                       s0.headPos.y >= 0.0f && s0.headPos.y < kWorldExtent);
            CHECK_LOOP(badFrame,
                       s0.headPos.z >= 0.0f && s0.headPos.z < kWorldExtent);
            const vec3 delta = anomaly_wrap_delta(s0.headPos, s1.headPos);
            const float stepDist = length(delta);
            CHECK_LOOP(badFrame, std::fabs(stepDist - kCellSize) < 1e-3f);
            int hx = 0, hy = 0, hz = 0;
            slab_train_cell_at(s0.route, s0.headCell, hx, hy, hz);
            CHECK_LOOP(badFrame, cell_of_metres(s0.headPos.x) == hx &&
                                     cell_of_metres(s0.headPos.y) == hy &&
                                     cell_of_metres(s0.headPos.z) == hz);
        }
        CHECK(badFrame == 0);
    }

    {
        World w;
        AnomalyContext ctx{};
        ctx.world = &w;
        CHECK(anomaly_gravity_shift(ctx, vec3{9.81f, 0.0f, 0.0f},
                                    GravityRegime::PosX));
        const GravityFrame shifted = anomaly_gravity_frame(ctx);
        CHECK(shifted.axis == 0);
        CHECK(shifted.upSign == -1);
        CHECK(!anomaly_gravity_shift(
            ctx, vec3{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f},
            GravityRegime::Custom));
        CHECK(anomaly_gravity_frame(ctx).axis == 0);
    }

    {
        World w;
        GeomWriteStats stats{};
        std::vector<std::uint32_t> dirty;
        dirty.reserve(256u);

        constexpr std::uint32_t kSeed = 0x51ABFACEu;
        constexpr int kFloorZ = -20;
        const GravityFrame frame = steer_frame_of(&w.gravity());
        const SlabTrainRoute route = slab_train_route(kSeed, kFloorZ, frame);

        const std::uint64_t entryTick =
            (route.lapTicks - route.phaseOffsetTicks) % route.lapTicks;
        const SlabTrainSample entrySample =
            slab_train_sample(kSeed, kFloorZ, entryTick, frame);
        CHECK(entrySample.cellEntry);
        CHECK(entrySample.sliceEntry);
        CHECK(entrySample.bellDue);

        int headX = 0, headY = 0, headZ = 0;
        slab_train_cell_at(route, entrySample.headCell, headX, headY, headZ);

        AnomalyContext ctx{};
        ctx.world = &w;
        ctx.geomStats = &stats;
        ctx.dirtyCells = &dirty;
        ctx.simTick = entryTick;

        const AnomalyApplyReport budgetCap =
            slab_train_apply(ctx, kSeed, kFloorZ, 4u);
        CHECK(budgetCap.atomsWritten == 4u);
        CHECK(budgetCap.atomsBudgetSkipped > 0u);
        CHECK(stats.calls[static_cast<std::size_t>(GeomWriter::Samosbor)] == 4u);

        const AnomalyApplyReport fullSlice =
            anomaly_run_persistent(ctx, PersistentAnomalyKind::SlabTrain, kSeed,
                                   kFloorZ, kSlabTrainDefaultAtomBudget);
        CHECK(fullSlice.atomsWritten ==
              static_cast<std::uint32_t>(kSubDim * kSlabTrainSlabSubLayers - 4));
        CHECK(fullSlice.atomsBudgetSkipped == 0u);

        const std::uint64_t nextCellTick = entryTick + route.ticksPerCell;
        const SlabTrainSample nextSample =
            slab_train_sample(kSeed, kFloorZ, nextCellTick, frame);
        int shieldX = 0, shieldY = 0, shieldZ = 0;
        slab_train_cell_at(route, nextSample.headCell, shieldX, shieldY,
                           shieldZ);

        SubMask fullMask;
        fullMask.set_all();
        MaskGroup shield;
        shield.props = kMaskShield;
        shield.cells.push_back(MaskCell{
            static_cast<std::uint32_t>(macro_index(shieldX, shieldY, shieldZ)),
            fullMask});
        w.masks().groups.push_back(shield);
        w.masks().rebuild_shield_cache();
        CHECK(anomaly_cell_shielded(w, shieldX, shieldY, shieldZ));

        ctx.simTick = nextCellTick;
        const AnomalyApplyReport blocked =
            slab_train_apply(ctx, kSeed, kFloorZ, kSlabTrainDefaultAtomBudget);
        CHECK(blocked.atomsWritten == 0u);
        CHECK(blocked.atomsShielded ==
              static_cast<std::uint32_t>(kSubDim * kSlabTrainSlabSubLayers));
        CHECK(w.grid().mask(shieldX, shieldY, shieldZ).empty());

        const std::uint64_t eraseTick =
            entryTick +
            static_cast<std::uint64_t>(kSlabTrainSpanCells) * route.ticksPerCell;
        const SlabTrainSample eraseSample =
            slab_train_sample(kSeed, kFloorZ, eraseTick, frame);
        CHECK(eraseSample.eraseCell == entrySample.headCell);

        ctx.simTick = eraseTick;
        const AnomalyApplyReport erased =
            slab_train_apply(ctx, kSeed, kFloorZ, kSlabTrainDefaultAtomBudget);
        CHECK(erased.atomsCarved ==
              static_cast<std::uint32_t>(kSubDim * kSlabTrainSlabSubLayers));
        CHECK(w.grid().mask(headX, headY, headZ).empty());

        const std::uint64_t matTick = entryTick + 200ull;
        ctx.simTick = matTick;
        const AnomalyApplyReport matRep =
            slab_train_materialize(ctx, kSeed, kFloorZ, 4096u);
        CHECK(matRep.atomsWritten > 0u);
    }

    {
        LevelStack stack;
        const LayerId layer = stack.push_layer();
        World& w = stack.layer(layer);
        Registry reg;
        NpcPool pool;
        pool.init();
        FloorRooms rooms;
        rooms_reset(rooms);
        NoiseField noise{};
        std::vector<std::uint32_t> dirty;

        constexpr std::uint32_t kSeed = 0x51AB900Du;
        constexpr int kFloorZ = -20;
        const GravityFrame frame = steer_frame_of(&w.gravity());
        const SlabTrainRoute route = slab_train_route(kSeed, kFloorZ, frame);
        const std::uint64_t bellTick =
            (route.lapTicks - route.phaseOffsetTicks) % route.lapTicks;
        const SlabTrainSample s =
            slab_train_sample(kSeed, kFloorZ, bellTick, frame);
        CHECK(s.cellEntry);
        CHECK(s.bellDue);

        int hx = 0, hy = 0, hz = 0;
        slab_train_cell_at(route, s.headCell, hx, hy, hz);
        const RoomBox hermBox{static_cast<std::uint8_t>(hx),
                              static_cast<std::uint8_t>(hy),
                              static_cast<std::uint8_t>(hz), 1u, 1u, 1u};
        const RoomId hermId =
            room_declare(rooms, &hermBox, 1, kRoomTagHermetic, 0u);
        CHECK(hermId != kNoRoom);

        SubMask full;
        full.set_all();
        MaskGroup door;
        door.props = kMaskDoor;
        door.mat = kMatDoorSteel;
        door.mechanism = 0u;
        door.cells.push_back(MaskCell{
            static_cast<std::uint32_t>(
                macro_index(wrap_macro(hx - 1), hy, hz)),
            full});
        CHECK(door_close(w, door, reg, layer, dirty));
        const std::span<const MaskGroup> doors(&door, 1);

        const NpcId npcId = pool.spawn();
        CHECK(npcId != kInvalidNpc);
        pool.hp(npcId) = 100;
        const Entity npcE = embody(reg, pool, npcId, layer);
        CHECK(npcE != entt::null);
        reg.get<Transform>(npcE).pos = s.headPos;

        const Entity mobE = reg.create();
        reg.emplace<Transform>(mobE, Transform{s.headPos, layer});
        reg.emplace<MobRef>(mobE, MobRef{0u, 1u, 100, 100});

        AnomalyContext ctx{};
        ctx.world = &w;
        ctx.reg = &reg;
        ctx.pool = &pool;
        ctx.rooms = &rooms;
        ctx.doors = doors;
        ctx.doorClosed = &door_closed;
        ctx.noise = &noise;
        ctx.dirtyCells = &dirty;
        ctx.layer = layer;
        ctx.simTick = bellTick;

        CHECK(anomaly_pos_sheltered(ctx, s.headPos));
        const AnomalyApplyReport shelteredRep =
            slab_train_apply(ctx, kSeed, kFloorZ, 0u);
        CHECK(shelteredRep.bodiesTested == 2u);
        CHECK(shelteredRep.bodiesSheltered == 2u);
        CHECK(shelteredRep.bodiesHit == 0u);
        CHECK(pool.hp(npcId) == 100);
        CHECK(reg.get<MobRef>(mobE).hp == 100);
        CHECK(shelteredRep.noiseId != 0u);
        CHECK(noise.live() == 1u);

        door_open(w, door, dirty);
        CHECK(!anomaly_pos_sheltered(ctx, s.headPos));
        const AnomalyApplyReport hitRep =
            slab_train_apply(ctx, kSeed, kFloorZ, 0u);
        CHECK(hitRep.bodiesTested == 2u);
        CHECK(hitRep.bodiesSheltered == 0u);
        CHECK(hitRep.bodiesHit == 2u);
        CHECK(pool.hp(npcId) < 100);
        CHECK(reg.get<MobRef>(mobE).hp < 100);
    }
}
