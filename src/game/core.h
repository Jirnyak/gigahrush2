#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/ai.h"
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
#include "game/network.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "game/perceive.h"
#include "game/place.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/serve.h"
#include "game/trigger.h"
#include "game/wander.h"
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
    std::uint32_t clampedRadius = 0;
    std::uint32_t sites = 0;
    std::uint64_t cells = 0;
    float sphereMs = 0.0f;
    GeomDebtMs debt{};
};

// тело с вводом умерло в этом тике: снято до жнеца, пока Dead и запись пула целы
struct InputDeath {
    bool died = false;
    NpcId id = kInvalidNpc;
    NpcHandle handle = kInvalidHandle;
    NpcHandle killer = kInvalidHandle;
    DeathCause cause = DeathCause::Unknown;
    RoomId room = kNoRoom;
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
    AiTick ai{};
    PlaceTick place{};
    ServeTick serve{};
    PatrolTick patrol{};
    WanderTick wander{};
    GuideTick guide{};
    NeedsTick needs{};
    EncumbranceTick encumbrance{};
    RelationTick relations{};
    BoiTally boi{};
    PlaceWindow hod{};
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
    DeathCauses deathCauses{};
    InputDeath inputDeath{};
    int needsHpLost = 0;
};

struct GeomEcho {
    GeomWriter who = GeomWriter::Count;
    bool live = false;
    LayerId layer = kInvalidLayer;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

// оболочке: что снял один карв боя — пыль и обломки рисует она
struct CarveEcho {
    CarveProposal proposal{};
    CarveApplied applied{};
    std::uint32_t destroyedFirst = 0;
    std::uint32_t destroyedCount = 0;
    std::uint32_t detachedFirst = 0;
    std::uint32_t detachedCount = 0;
};

struct ActiveFloor {
    LevelStack stack;
    Registry reg;
    EventBus& bus = reg.ctx().emplace<EventBus>();
    FloorRooms& rooms = reg.ctx().emplace<FloorRooms>();
    TriggerSystem triggers;
    ProgramWorldState programWorld{};
    NoiseField noise;
    RebakeScheduler nav;
    Doors doors;
    NetworkTopology network;
    AiConfig aiCfg;
    AiMemory aiMem;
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
    bool witnessHold = false;

    std::vector<std::uint32_t> doorDirty;
    std::vector<std::uint32_t> doorDirtyBuilt;
    LayerId doorDirtyBuiltLayer = kInvalidLayer;
    std::vector<std::uint32_t> stainDirty;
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
    GeomWriteStats geomStats{};

    FloorTally tally{};

    ActiveFloor() {
        bus.init();
        triggers.init();
        aiCfg.enabled = true;
        aiCfg.memory = true;
    }
    ActiveFloor(const ActiveFloor&) = delete;
    ActiveFloor& operator=(const ActiveFloor&) = delete;
};

struct Core {
    Tower tower;
    ActiveFloor floor;
    FloorStreamer streamer;
    CondView condView;

    Core() {
        condView.body = {&floor.reg,   &tower.pool,  &tower.passport.tick,
                         &floor.layer, &floor.stack, &floor.nav.light_vis(),
                         &floor.lights.table};
        condView.chron = &tower.chron;
        condView.rel = &tower.factionRel;
        floor.reg.ctx().emplace<const BodyView*>(&condView.body);
    }
};

enum class FloorStep : std::uint8_t {
    DeedXp,
    Witness,
    Supply,
    Triggers,
    BusClear,
    LampLevels,
    Anomalies,
    Noise,
    SoundCue,
    EquipForget,
    BigJudge,
    BigJudgeDebt,
    NetworkLeak,
    Perceive,
    Ai,
    AiEquip,
    Controller,
    InputSteer,
    AiFight,
    Patrol,
    Serve,
    Place,
    Wander,
    Guide,
    Look,
    DoorCrowd,
    PropPins,
    Physics,
    Gait,
    PoseDrive,
    BodyCarriers,
    Rigid,
    AttachmentReaper,
    ImpactDamage,
    MaterialDamage,
    Ranged,
    HandSwitch,
    Swing,
    MobAttack,
    Projectile,
    Charge,
    CombatCarve,
    Encumbrance,
    Needs,
    LootDeadMobs,
    DropDeadHands,
    Deaths,
    BodyParts,
    Anchors,
    EquipLamps,
    WorldClock,
    Count
};

std::uint32_t world_birth(Tower& t, std::uint32_t worldSeed);

void core_tick_rows(Core& core, FloorStep first, FloorStep last);

std::uint32_t core_geometry_changed(Core& core, GeomWriter who, LayerId layer,
                                    const std::vector<std::uint32_t>& cells,
                                    std::uint32_t seed, GeomDebtMs* ms = nullptr);

} // namespace giga::game
