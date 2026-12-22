#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/anomalies/anomaly_window.h"
#include "game/antourage/antourage.h"
#include "game/chronicle.h"
#include "game/combat.h"
#include "game/condition.h"
#include "game/craft.h"
#include "game/desire.h"
#include "game/door.h"
#include "game/encumbrance.h"
#include "game/event_bus.h"
#include "game/floor_place.h"
#include "game/faction_relations.h"
#include "game/fast_travel.h"
#include "game/floor_column.h"
#include "game/floor_registry.h"
#include "game/floor_stream.h"
#include "game/geom_writer.h"
#include "game/guide_step.h"
#include "game/item_instance.h"
#include "game/look_step.h"
#include "game/macro_sim.h"
#include "game/needs.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "game/perceive.h"
#include "game/player_command.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/serve.h"
#include "game/trigger.h"
#include "game/world_passport.h"
#include "world/destruct.h"
#include "world/level_stack.h"

namespace giga::game {

struct Tower {
    WorldPassport passport{};
    Chronicle chron;
    FactionRelations factionRel = kBaseFactionMatrix;
    ItemInstances itemInstances;
    Desires desires;
    CraftingState crafting{};
    FastTravelState fastTravel;
    NpcPool pool;
    MacroSim sim;
    MacroParams params = MacroParams::world_calendar();
    MacroStats stats{};
    FloorRegistry registry;
    FloorColumn floors;
    FloorDeltas deltas;

    Tower() {
        chron.init();
        craft_init(crafting);
        pool.init();
        pool.set_recycling(true);
        sim.init();
    }
};

struct CarveTally {
    std::uint32_t proposals = 0;
    std::uint32_t droppedFull = 0;
    std::uint32_t droppedDegenerate = 0;
    std::uint32_t sites = 0;
    std::uint64_t cells = 0;
    float sphereMs = 0.0f;
    GeomDebtMs debt{};
};

// тело с вводом умерло в этом тике: снято до жнеца, пока Dead и запись пула целы
struct InputDeath {
    bool died = false;
    NpcId id = kInvalidNpc;
    DeathCause cause = DeathCause::Unknown;
    std::int32_t account = 0;
    char name[2 * kNameLen + 2] = {};
};

struct AnomalyTally {
    std::uint32_t rows = 0;
    std::uint32_t running = 0;
    std::uint32_t claimed = 0;
    std::uint32_t refused = 0;
    std::uint32_t atoms = 0;
    std::uint32_t atomsRefused = 0;
    std::uint32_t geometryCells = 0;
    std::uint32_t matterCells = 0;
    std::uint32_t spawned = 0;
    std::uint32_t spawnRefused = 0;
};

struct FloorTally {
    PerceiveTick perceive{};
    LookTick look{};
    ServeTick serve{};
    GuideTick guide{};
    NeedsTick needs{};
    EncumbranceTick encumbrance{};
    RelationTick relations{};
    BoiTally boi{};
    SwingLog swings{};
    PinTally pins{};
    std::uint32_t doorsOpened = 0;
    std::uint32_t physicsBad = 0;
    std::uint32_t handDrops = 0;
    std::uint32_t meleeHits = 0;
    std::uint32_t heardMobs = 0;
    std::uint32_t deaths = 0;
    std::uint32_t crowdDead = 0;
    std::uint32_t lotsCast = 0;
    std::uint32_t planBegun = 0;
    CarveTally carve{};
    AnomalyTally anomaly{};
    InputDeath inputDeath{};
};

struct GeomEcho {
    GeomWriter who = GeomWriter::Count;
    bool live = false;
    LayerId layer = kInvalidLayer;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

struct CarveEcho {
    CarveProposal proposal{};
    CarveApplied applied{};
    std::uint32_t destroyedFirst = 0;
    std::uint32_t destroyedCount = 0;
    std::uint32_t detachedFirst = 0;
    std::uint32_t detachedCount = 0;
};

struct InputSeat {
    PlayerCommand cmd{};
    // Итог деяния нужды тела с вводом в этом тике: оболочка показывает отказ, мир его не читает
    VerbId acted = kVerbNone;
    ServeRefusal refused = ServeRefusal::None;
};

enum class LiftPhase : std::uint8_t { Idle, Prebuilding, Seam, DoorsNav, Upload, WaitFresh };

struct LiftState {
    LiftPhase phase = LiftPhase::Idle;
    int wantFloor = FloorRegistry::kNoFloor;
    int wantHub = -1;
    int fromFloor = 0;
    int dstFloor = 0;
    int hub = -1;
    std::uint64_t t0 = 0;
    LayerId swapLayer = kInvalidLayer;
    bool restored = false;
    bool handoff = false;
    bool seamSynced = false;
    bool uploaded = false;
    bool shellHold = false;
    CabinCargo cargo;
    std::vector<std::uint32_t> arrivalDirt;
};

struct ActiveFloor {
    LevelStack stack;
    Registry reg;
    EventBus& bus = reg.ctx().emplace<EventBus>();
    FloorRooms& rooms = reg.ctx().emplace<FloorRooms>();
    TriggerSystem triggers;
    NoiseField noise;
    FloorPlace place;
    PerceiveScratch perceiveScratch;
    std::vector<std::uint16_t> witnessed =
        std::vector<std::uint16_t>(EventBus::kDeedWindowCap, std::uint16_t{0});
    std::uint32_t witnessCursor = 0;
    RebakeScheduler nav;
    Doors doors;
    FloorLights lights;

    int number = 0;
    LayerId layer = kInvalidLayer;
    AnomalyClaims anomalyClaims{};
    std::vector<std::uint32_t> anomalyCells = std::vector<std::uint32_t>(kAnomalyClaimBudget);
    LayerId anomalyLayer = kInvalidLayer;
    int anomalyFloor = 0;
    std::vector<std::uint32_t> anomalyGeometry;
    std::vector<std::uint32_t> anomalyMatter;
    Entity player = entt::null;
    InputSeat seat;
    LiftState lift;
    bool witnessHold = false;
    bool navWaitFresh = false;

    std::vector<std::uint32_t> doorDirty;
    std::vector<std::uint32_t> doorDirtyBuilt;
    LayerId doorDirtyBuiltLayer = kInvalidLayer;
    std::vector<std::uint32_t> excretedCells;
    std::vector<DetachedPiece> antourageFalling;
    CarveProposalQueue combatCarves;
    ParticleBurstQueue particleBursts;
    CarveScratch carveScratch;
    CarveResult carveResult;
    std::vector<std::uint32_t> judgeDirty;
    std::vector<std::uint32_t> pinCells;

    // слушатель — оболочка: зеркало вокселей и будильник автомата; без неё эхо не копится
    bool geomEcho = false;
    std::vector<GeomEcho> geomEchoes;
    std::vector<std::uint32_t> geomEchoCells;
    std::vector<CarveEcho> carveEchoes;
    std::vector<CarvedVoxel> carveEchoVoxels;
    std::uint32_t anchorsLost = 0;

    FloorTally tally{};

    ActiveFloor() {
        bus.init();
        triggers.init();
    }
    ActiveFloor(const ActiveFloor&) = delete;
    ActiveFloor& operator=(const ActiveFloor&) = delete;
};

struct Core {
    Tower tower;
    ActiveFloor floor;
    FloorStreamer streamer;
    CondView condView;
    // Фон ложится в том же тике: исход не зависит от скорости машины. С окном не ставить — тик ждёт воркер.
    bool navLockstep = false;

    Core() {
        condView.body = {&floor.reg,   &tower.pool,  &tower.passport.tick,
                         &floor.layer, &floor.stack, &floor.nav.light_vis(),
                         &floor.lights.table};
        condView.chron = &tower.chron;
        condView.rel = &tower.factionRel;
        floor.reg.ctx().emplace<const BodyView*>(&condView.body);
    }
};

std::uint32_t world_birth(Core& core, std::uint32_t worldSeed);

struct FloorUp {
    Entity player = entt::null;
    bool restored = false;
};

FloorUp core_floor_up(Core& core, int floor, NpcId seat);

void core_floor_fold(Core& core, bool leaving);

struct SaveState;

bool core_world_fold(Core& core, SaveState& out);

FloorUp core_world_up(Core& core, const SaveState& in);

void core_tick(Core& core);

std::uint32_t core_geometry_changed(Core& core, GeomWriter who, LayerId layer,
                                    const std::vector<std::uint32_t>& cells,
                                    std::uint32_t seed, GeomDebtMs* ms = nullptr);

}
