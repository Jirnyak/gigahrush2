#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

#include "ecs/components.h"
#include "game/anomaly_runner.h"
#include "game/anomaly_window.h"
#include "game/combat.h"
#include "game/door.h"
#include "game/embody.h"
#include "game/fast_travel.h"
#include "game/flicker.h"
#include "game/floor_gen.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "game/samosbor.h"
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

    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();

        CHECK(samosbor_variant_def(static_cast<SamosborVariant>(200)).variant ==
              samosbor_variant_def(SamosborVariant::Classic).variant);
        CHECK(std::strcmp(
                  samosbor_variant_name(static_cast<SamosborVariant>(200)),
                  samosbor_variant_name(SamosborVariant::Classic)) == 0);
        CHECK(samosbor_seal_before_end_ms(static_cast<SamosborVariant>(200)) ==
              kSamosborSealBeforeEndMs);

        SamosborState over{};
        over.phaseTotalMs = 10000u;
        over.phaseMs = 25000u;
        CHECK(samosbor_phase01(over) == 0.0f);

        SamosborState maxWarn{};
        maxWarn.phase = static_cast<std::uint8_t>(SamosborPhase::Warning);
        maxWarn.phaseMs = 0xFFFFFFFFu;
        maxWarn.phaseTotalMs = 0xFFFFFFFFu;
        char warnBuf[kSamosborBeatTextCap] = {};
        CHECK(samosbor_beat_text(maxWarn, warnBuf, sizeof(warnBuf)) &&
              std::strstr(warnBuf, "4294968") != nullptr);

        const std::uint64_t nearMax = ~std::uint64_t{0} - 5ull;
        const SamosborScheduleSample maxSample =
            samosbor_sample_at(0x5A303B0Du, -50, nearMax);
        CHECK(!maxSample.hasWave && maxSample.phase == SamosborPhase::Idle &&
              maxSample.phaseEndTick >= nearMax);
        SamosborState maxSt{};
        samosbor_sync_floor(maxSt, 0x5A303B0Du, -50, nearMax);
        CHECK(maxSt.phase == static_cast<std::uint8_t>(SamosborPhase::Idle) &&
              maxSt.phaseTotalMs > 0u && maxSt.phaseMs <= maxSt.phaseTotalMs);

        const SamosborScheduleSample w0 =
            samosbor_sample_at(0x5A303B0Du, -50, kSamosborSlotTicks);
        SamosborState rewSt{};
        rewSt.sealed = true;
        const SamosborTransition rewTr = samosbor_step_floor(
            rewSt, 0x5A303B0Du, -50, w0.sealTick + 50ull,
            w0.activeStartTick + 1ull);
        CHECK(!rewTr.changed && rewTr.steps == 0u && !rewSt.sealed &&
              rewSt.phase == static_cast<std::uint8_t>(SamosborPhase::Active));

        const SamosborScheduleSample w8 =
            samosbor_sample_at(0x5A303B0Du, -50, kSamosborSlotTicks * 8ull);
        SamosborState staleSt{};
        staleSt.sealed = true;
        (void)samosbor_step_floor(staleSt, 0x5A303B0Du, -50, 0ull,
                                  w8.activeStartTick + 1ull);
        CHECK(staleSt.phase == static_cast<std::uint8_t>(SamosborPhase::Active) &&
              !staleSt.sealed);

        CHECK(samosbor_duration_mean_ms(std::numeric_limits<int>::min()) ==
                  kSamosborDurationAtDepthMs &&
              samosbor_cooldown_mean_ms(std::numeric_limits<int>::min()) ==
                  kSamosborCooldownAtDepthMs);

        ThreatCensus nanC{};
        samosbor_census_add(nanC, vec3{1.0f, 1.0f, 1.0f},
                            vec3{qnan, 1.0f, 1.0f}, nullptr);
        samosbor_census_add(nanC, vec3{qnan, 1.0f, 1.0f},
                            vec3{1.0f, 1.0f, 1.0f}, nullptr);
        CHECK(nanC.withinOuter == 0u && nanC.withinNear == 0u &&
              nanC.withLos == 0u);

        const GravityRegime sixAxes[] = {
            GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
            GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};
        int badIso = 0;
        for (GravityRegime r : sixAxes) {
            LevelStack isoStack;
            const LayerId isoLayer = isoStack.push_layer();
            World& isoW = isoStack.layer(isoLayer);
            isoW.gravity().regime = r;
            const CellStep d = regime_down(r);
            isoW.gravity().global = vec3{static_cast<float>(d.x) * 9.81f,
                                         static_cast<float>(d.y) * 9.81f,
                                         static_cast<float>(d.z) * 9.81f};
            stamp_protection(isoW, FloorRooms{}, std::vector<Doorway>{});
            FloorRooms isoRooms;
            rooms_reset(isoRooms);
            Registry isoReg;
            std::vector<std::uint32_t> isoDirty;
            const GravityFrame isoF = steer_frame_of(&isoW.gravity());
            const CabinCell cab = lift_cabin_cell(isoF, 0, 12);
            SubMask isoFull;
            isoFull.set_all();
            MaskGroup isoLiftDoor;
            isoLiftDoor.props = kMaskDoor;
            isoLiftDoor.mat = kMatDoorSteel;
            isoLiftDoor.mechanism = 1u;
            int doorCell[3] = {cab.cx, cab.cy, cab.cz};
            doorCell[isoF.tanA] = wrap_macro(doorCell[isoF.tanA] + 1);
            isoLiftDoor.cells.push_back(MaskCell{
                static_cast<std::uint32_t>(
                    macro_index(doorCell[0], doorCell[1], doorCell[2])),
                isoFull});
            const std::uint32_t isoPortals[1] = {0u};
            const std::span<const MaskGroup> isoDoors(&isoLiftDoor, 1);
            const vec3 cabPos{(static_cast<float>(cab.cx) + 0.5f) * kCellSize,
                              (static_cast<float>(cab.cy) + 0.5f) * kCellSize,
                              (static_cast<float>(cab.cz) + 0.5f) * kCellSize};
            CHECK_LOOP(badIso,
                       !body_is_sheltered(isoW, isoRooms, isoDoors, isoPortals,
                                          &door_closed, cabPos));
            CHECK_LOOP(badIso,
                       door_close(isoW, isoLiftDoor, isoReg, isoLayer, isoDirty));
            CHECK_LOOP(badIso,
                       body_is_sheltered(isoW, isoRooms, isoDoors, isoPortals,
                                         &door_closed, cabPos));
            CHECK_LOOP(badIso,
                       !body_is_sheltered(isoW, isoRooms, isoDoors, isoPortals,
                                          &door_closed,
                                          vec3{qnan, cabPos.y, cabPos.z}));
        }
        CHECK(badIso == 0);

        const GravityFrame negZ = regime_frame(GravityRegime::NegZ);
        const SlabTrainRoute r0 = slab_train_route(0x51AB2026u, -20, negZ);
        const std::uint64_t tHi = (~std::uint64_t{0}) - 17ull;
        const SlabTrainSample sHi =
            slab_train_sample(0x51AB2026u, -20, tHi, negZ);
        const std::uint64_t wantCycle =
            ((tHi % r0.lapTicks) + r0.phaseOffsetTicks) % r0.lapTicks;
        CHECK(sHi.cycleTick == wantCycle && sHi.subSlice >= 0 &&
              sHi.subSlice < kSubDim);

        const SlabTrainRoute rMin = slab_train_route(
            0x51AB2026u, std::numeric_limits<int>::min(), negZ);
        CHECK(rMin.ticksPerCell == kSlabTrainDeepTicksPerCell &&
              rMin.lapTicks > 0ull);

        int badCross = 0;
        for (std::uint32_t seed = 0u; seed < 256u; ++seed) {
            const SlabTrainRoute rr = slab_train_route(seed, -20, negZ);
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u;
                std::uint8_t hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int da =
                    wrap_delta(static_cast<int>(ha), rr.crossCell, kMacroDim);
                const int db =
                    wrap_delta(static_cast<int>(hb), rr.crossCell, kMacroDim);
                CHECK_LOOP(badCross, (da < 0 ? -da : da) > kFastShaftR);
                CHECK_LOOP(badCross, (db < 0 ? -db : db) > kFastShaftR);
            }
        }
        CHECK(badCross == 0);

        const GravityFrame badG{9, 0, 9, 9, true};
        const SlabTrainRoute rBad = slab_train_route(0x51AB2026u, 0, badG);
        CHECK(rBad.travelAxis >= 0 && rBad.travelAxis <= 2 &&
              rBad.crossAxis >= 0 && rBad.crossAxis <= 2 && rBad.upAxis >= 0 &&
              rBad.upAxis <= 2 && rBad.travelAxis != rBad.crossAxis &&
              rBad.travelAxis != rBad.upAxis && rBad.crossAxis != rBad.upAxis);

        World gw;
        AnomalyContext gctx{};
        gctx.world = &gw;
        CHECK(!anomaly_gravity_shift(gctx, vec3{0.0f, 0.0f, -9.81f},
                                     static_cast<GravityRegime>(99)) &&
              gw.gravity().regime == GravityRegime::NegZ);

        const vec3 wd = anomaly_wrap_delta(vec3{qnan, 0.0f, 0.0f},
                                           vec3{1.0f, 2.0f, 3.0f});
        CHECK(wd.x == 0.0f && wd.y == 0.0f && wd.z == 0.0f);

        LevelStack nStack;
        const LayerId nLayer = nStack.push_layer();
        World& nW = nStack.layer(nLayer);
        Registry nReg;
        NpcPool nPool;
        nPool.init();
        FloorRooms nRooms;
        rooms_reset(nRooms);
        const RoomBox originHerm{0u, 0u, 0u, 1u, 1u, 1u};
        (void)room_declare(nRooms, &originHerm, 1, kRoomTagHermetic, 0u);
        NoiseField nNoise{};
        std::vector<std::uint32_t> nDirty;

        const vec3 nearOrigin{0.5f, 0.5f, 0.5f};
        const NpcId liveNpc = nPool.spawn();
        nPool.hp(liveNpc) = 100;
        const Entity liveE = embody(nReg, nPool, liveNpc, nLayer);
        nReg.get<Transform>(liveE).pos = nearOrigin;

        const Entity zeroHpMob = nReg.create();
        nReg.emplace<Transform>(zeroHpMob, Transform{nearOrigin, nLayer});
        nReg.emplace<MobRef>(zeroHpMob, MobRef{0u, 1u, 0, 100});

        const Entity invalidNpcE = nReg.create();
        nReg.emplace<Transform>(invalidNpcE, Transform{nearOrigin, nLayer});
        nReg.emplace<NpcRef>(invalidNpcE, NpcRef{kInvalidNpc});

        AnomalyContext nctx{};
        nctx.world = &nW;
        nctx.reg = &nReg;
        nctx.pool = &nPool;
        nctx.rooms = &nRooms;
        nctx.doorClosed = &door_closed;
        nctx.noise = &nNoise;
        nctx.dirtyCells = &nDirty;
        nctx.layer = nLayer;
        nctx.simTick = 100ull;

        CHECK(!anomaly_pos_sheltered(nctx, vec3{qnan, 0.0f, 0.0f}));
        CHECK(anomaly_emit_noise(nctx, vec3{qnan, 0.0f, 0.0f},
                                 SoundRow::Carve) == 0u &&
              anomaly_emit_noise(nctx, nearOrigin, SoundRow::Count) == 0u &&
              nNoise.live() == 0u);

        const MatterWriteResult badSphere = anomaly_stamp_sphere(
            nctx, vec3{qnan, 0.0f, 0.0f}, 2.0f, kMatConcrete, 64u,
            MatterWriteMode::Replace);
        const MatterWriteResult negSphere = anomaly_stamp_sphere(
            nctx, vec3{10.0f, 10.0f, 10.0f}, -1.0f, kMatConcrete, 64u,
            MatterWriteMode::Replace);
        CHECK(badSphere.written == 0u && negSphere.written == 0u &&
              nDirty.empty());

        const AnomalyHitReport nanCentreDmg = anomaly_damage_bodies_in_radius(
            nctx, vec3{qnan, 0.0f, 0.0f}, 2.0f, 10, DamageChannel::Kinetic,
            false);
        const AnomalyHitReport nanRadDmg = anomaly_damage_bodies_in_radius(
            nctx, nearOrigin, qnan, 10, DamageChannel::Kinetic, false);
        CHECK(nanCentreDmg.tested == 0u && nanRadDmg.tested == 0u &&
              nPool.hp(liveNpc) == 100);

        const AnomalyHitReport realDmg = anomaly_damage_bodies_in_radius(
            nctx, nearOrigin, 2.0f, 10, DamageChannel::Kinetic, false);
        CHECK(realDmg.tested == 1u && realDmg.hit == 1u &&
              nPool.hp(liveNpc) < 100);

        EffectId timedEff = 0u;
        for (std::size_t i = 0u; i < kEffectCount; ++i) {
            if (kEffectTable[i].durTicks > 0u) {
                timedEff = static_cast<EffectId>(i);
                break;
            }
        }
        const std::uint32_t nanEff = anomaly_apply_effect_in_radius(
            nctx, vec3{qnan, 0.0f, 0.0f}, 2.0f, timedEff, false);
        const std::uint32_t nanRadEff = anomaly_apply_effect_in_radius(
            nctx, nearOrigin, qnan, timedEff, false);
        const std::uint32_t realEff = anomaly_apply_effect_in_radius(
            nctx, nearOrigin, 2.0f, timedEff, false);
        CHECK(nanEff == 0u && nanRadEff == 0u && realEff == 1u);

        const FlickerProfile profiles[] = {
            FlickerProfile::None, FlickerProfile::Mains, FlickerProfile::Arc,
            FlickerProfile::Pulse, FlickerProfile::Crt};
        const float sampleTimes[] = {-10.0f, -0.5f, 0.0f, 0.13f,
                                     1.7f,   42.3f, 1000.0f};
        const vec3 samplePos[] = {vec3{0.0f, 0.0f, 0.0f},
                                  vec3{-5.3f, 2.0f, -9.1f},
                                  vec3{123.4f, 5.0f, 77.7f}};
        int badFlicker = 0;
        for (FlickerProfile p : profiles) {
            for (const vec3& sp : samplePos) {
                for (float st : sampleTimes) {
                    const float v0 = flicker_factor(p, sp, st);
                    const float v1 = flicker_factor(p, sp, st);
                    CHECK_LOOP(badFlicker,
                               std::isfinite(v0) && v0 >= 0.05f && v0 <= 1.5f);
                    CHECK_LOOP(badFlicker, v0 == v1);
                }
            }
        }
        CHECK(badFlicker == 0);

        CHECK(flicker_factor(FlickerProfile::None, vec3{3.0f, 1.0f, 7.0f},
                             5.5f) == 1.0f &&
              flicker_factor(FlickerProfile::Crt, vec3{3.0f, 1.0f, 7.0f},
                             5.5f) == 1.0f &&
              flicker_factor(static_cast<FlickerProfile>(99),
                             vec3{3.0f, 1.0f, 7.0f}, 5.5f) == 1.0f &&
              flicker_factor(static_cast<FlickerProfile>(255),
                             vec3{3.0f, 1.0f, 7.0f}, 5.5f) == 1.0f);

        int mainsBright = 0;
        int mainsDim = 0;
        for (int i = 0; i < 100; ++i) {
            const float mv = flicker_factor(
                FlickerProfile::Mains, vec3{-12.3f, 0.0f, -45.7f},
                static_cast<float>(i) * 0.0005f);
            if (mv > 0.80f) ++mainsBright;
            if (mv < 0.70f) ++mainsDim;
        }
        CHECK(mainsBright > 50 && mainsDim > 0);

        CHECK(flicker_factor(FlickerProfile::Mains, vec3{4.0f, 0.0f, 9.0f},
                             -5.0f) ==
                  flicker_factor(FlickerProfile::Mains, vec3{4.0f, 0.0f, 9.0f},
                                 0.0f) &&
              flicker_factor(FlickerProfile::Arc, vec3{4.0f, 0.0f, 9.0f},
                             -2.5f) ==
                  flicker_factor(FlickerProfile::Arc, vec3{4.0f, 0.0f, 9.0f},
                                 0.0f) &&
              flicker_factor(FlickerProfile::Pulse, vec3{4.0f, 0.0f, 9.0f},
                             -1.0f) ==
                  flicker_factor(FlickerProfile::Pulse, vec3{4.0f, 0.0f, 9.0f},
                                 0.0f));

        int badNonFinite = 0;
        const FlickerProfile activeProfiles[] = {
            FlickerProfile::Mains, FlickerProfile::Arc, FlickerProfile::Pulse};
        const float badTimes[] = {qnan, inf, -inf, 1e38f};
        for (FlickerProfile p : activeProfiles) {
            for (float bt : badTimes) {
                CHECK_LOOP(badNonFinite,
                           flicker_factor(p, vec3{1.0f, 2.0f, 3.0f}, bt) ==
                               1.0f);
            }
            CHECK_LOOP(badNonFinite,
                       flicker_factor(p, vec3{qnan, 0.0f, 0.0f}, 1.0f) == 1.0f);
            CHECK_LOOP(badNonFinite,
                       flicker_factor(p, vec3{0.0f, inf, 0.0f}, 1.0f) == 1.0f);
        }
        CHECK(badNonFinite == 0);

        CHECK(flicker_hash11(qnan) == 0.0f && flicker_hash11(inf) == 0.0f &&
              flicker_hash11(-inf) == 0.0f && flicker_hash11(12.0f) >= 0.0f &&
              flicker_hash11(12.0f) < 1.0f &&
              flicker_hash11(-1e-10f) >= 0.0f &&
              flicker_hash11(-1e-10f) < 1.0f);
    }
}
