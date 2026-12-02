#pragma once

#include "world/gravity.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/faction_relations.h"
#include "game/chronicle.h"
#include "game/equip.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/light_table.h"
#include "game/npc_pool.h"
#include "game/craft.h"
#include "game/economy.h"
#include "game/combat.h"
#include "game/container.h"
#include "game/status.h"
#include "game/samosbor.h"
#include "game/fast_travel.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/level_stack.h"

namespace giga::game {

class FloorRegistry;
class FloorStreamer;
class EventBus; // spawn_prop_records публикует PropDetached (закон 3)

// On-disk bytes spell "GH2S". Written little-endian byte by byte, so the four
// leading bytes of a save file are readable in a hex dump on any host.
inline constexpr std::uint32_t kSaveMagic = 0x53324847u;

inline constexpr std::uint32_t kSaveVersion = 31u;

std::uint32_t item_table_fingerprint();
std::uint32_t mob_table_fingerprint();

enum class SaveError : std::uint8_t {
    None = 0,
    TooShort,            // buffer ends before the format does
    BadMagic,            // not a gigahrush2 save at all
    BadVersion,          // a different kSaveVersion wrote it
    ItemCountMismatch,   // data/items.csv changed row count  (the weak check)
    MobCountMismatch,    // data/mobs.csv changed row count    (the weak check)
    ItemTableChanged,    // items.csv identities moved         (the strong check)
    MobTableChanged,     // mobs.csv identities moved          (the strong check)
    LayoutMismatch,      // a serialized struct changed size in this build
    SizeMismatch,        // declared payload length disagrees with its own contents
    BadChecksum,         // payload corrupt
    ModuleChanged,
    Count
};
const char* save_error_text(SaveError e);

struct SaveHeader {
    std::uint32_t magic = 0;              //  0
    std::uint32_t version = 0;            //  4
    std::uint32_t tickHz = 0;             //  8  giga::kSimHz at write time; advisory
    std::uint32_t itemCount = 0;          // 12  kItemCount        (weak)
    std::uint32_t mobKindCount = 0;       // 16  kMobKindCount     (weak)
    std::uint32_t itemFingerprint = 0;    // 20  item name hash    (strong)
    std::uint32_t mobFingerprint = 0;     // 24  mob name hash     (strong)
    std::uint32_t containerCount = 0;     // 28  ContainerRecord rows that follow (v15)
    std::uint16_t ledgerBytes = 0;        // 32  sizeof(RunLedger) in the writing build
    std::uint16_t reserved34_ = 0;        // 34  (был bookBytes)
    std::uint16_t needsBytes = 0;         // 36  sizeof(Needs)
    std::uint16_t invBytes = 0;           // 38  sizeof(Inventory)
    std::uint32_t payloadBytes = 0;       // 40
    std::uint32_t payloadCrc = 0;         // 44  CRC-32 of every byte after the header
    // Счётчик в шапке, а не в секции: длина payload обязана сойтись до чтения тела
    std::uint32_t factCount = 0;          // 48  (был questCount)
    std::uint32_t reserved52_ = 0;        // 52  (был questFingerprint)
    // Version 6 additions: byte lengths of the pool and macro-sim blobs that ride
    // between the opened-container list and the faction matrix.
    std::uint32_t poolBytes = 0;          // 56
    std::uint32_t macroBytes = 0;         // 60
};

// Проводные ширины, а не sizeof: поля пишутся поштучно LE, паддинг хоста в файл не едет
inline constexpr std::size_t kSaveHeaderWire = 64;   // 48 v1; +8 v2 quests; +8 v6 pool/macro
inline constexpr std::size_t kLedgerWire = 13;
inline constexpr std::size_t kNeedsWire = 37;        // 9 floats + seeded (v11: +hpBank)
// v14: item u16 + count u16 + condition u8 = 5 B per slot; the pad byte stays home.
inline constexpr std::size_t kInventoryWire = static_cast<std::size_t>(kInvSlots) * 5;
inline constexpr std::size_t kPlayerWire =
    kNeedsWire + kInventoryWire + 4 + 4 + 4 + 3 + 4;  // +4: Equipped cells (v13)
inline constexpr std::size_t kRangedWire =
    2 * (2 + 2) + 4 + 4;  // hand[2] = mag + weapon; + shots, hits = 16
static_assert(kRangedWire == 16);
inline constexpr std::size_t kCombatSaveWire =
    1 + kRangedWire + 4 + kActingWire;  // hasRanged + ranged + kills + занятость
static_assert(kCombatSaveWire == 51);
// Version 9 / SAVSTAT: StatusSet field-by-field (NOT sizeof — host padding).
// 6 x u32 remainMs + 6 x u16 intensityE3 + 6 x u8 alt = 24+12+6 = 42.
inline constexpr std::size_t kStatusWire =
    kStatusCount * 4 + kStatusCount * 2 + kStatusCount * 1;  // 42
static_assert(kStatusWire == 42);
inline constexpr std::size_t kSamosborWire =
    4 + 4 + 4 + 2 + 1 + 1 + 1;  // phaseMs, phaseTotalMs, activeMs, count, phase, variant, sealed
static_assert(kSamosborWire == 17);
inline constexpr std::size_t kFastTravelWire = 32;
inline constexpr std::size_t kCorpseRecWire = 2 + 36 + 2 + 7 + 64 * 5; // 367 (v14: входы вида)
// v18: сорванный проп — 2 (floor) + 3 × 12 (pos/half/colour) + 3 × 4 (масса и
// контактная пара) + 1 (флаг сферы) = 51.
inline constexpr std::size_t kDebrisRecWire = 2 + 36 + 12 + 1;        // 51
inline constexpr std::size_t kSaveFixedWire =
    kLedgerWire + kPlayerWire + kCraftingWire +
    kCombatSaveWire + kStatusWire + kSamosborWire + kFastTravelWire;
static_assert(kSaveFixedWire == 620,
              "kSaveFixedWire поехал — сверь слагаемые выше и бампни "
              "kSaveVersion в той же правке");

inline constexpr std::uint32_t kMaxFloorRecords = 65536u;
// 2^20 строк × 434 Б (kPoolRowWire с именами) ≈ 455 МБ: 512 МиБ — с запасом
inline constexpr std::uint32_t kMaxPoolBytes = 512u * 1024u * 1024u;
inline constexpr std::uint32_t kMaxMacroBytes = 64u * 1024u * 1024u;
// The faction matrix rides fixed-size: 36 signed bytes ([faction_relations.h]).
inline constexpr std::size_t kFactionWire =
    kRelFactionCount * kRelFactionCount;

// 1 ГиБ: битая шапка с гигабайтами отвергается, а сильно разрушенный этаж законно растёт
inline constexpr std::uint32_t kMaxSnapBytes = 1024u * 1024u * 1024u;

inline constexpr std::size_t save_bytes_for(std::size_t poolBytes = 0,
                                            std::size_t macroBytes = 0,
                                            std::size_t factCount = 0) {
    return kSaveHeaderWire + kSaveFixedWire + kFactionWire + poolBytes +
           macroBytes + factCount * kFactWire;
}

struct DebrisRecord {
    std::int16_t floor = 0;
    vec3 pos{};
    vec3 half{};   // габарит бокса; у сферы — все три равны радиусу
    vec3 colour{};
    float massKg = 1.0f;
    float restitution = 0.3f;
    float friction = 0.5f;
    std::uint8_t sphere = 0; // 1 — тело-сфера (нет ContactForm)
};

struct CorpseRecord {
    std::int16_t floor = 0;      // signed floor label, same convention as the key
    vec3 pos{};                  // exact resting position, not a cell
    vec3 colour{};               // the darkened body tint finalize computed
    vec3 half{};                 // the flattened silhouette
    std::uint8_t mobKind = 0xFF; // MobKind, or 0xFF for an NPC's body
    std::uint8_t searched = 0;
    std::uint8_t lookSex = 0;
    std::uint8_t lookAge = 0;
    std::uint8_t lookFaction = 0;
    std::uint32_t lookSeed = 0;
    Inventory inv{};
};

inline constexpr std::uint8_t kPropRecDetached = 1u << 0;
inline constexpr std::uint8_t kPropRecInactive = 1u << 1; // Interactable.active == false
inline constexpr std::uint8_t kPropRecHasContainer = 1u << 2;

struct PropRecord {
    std::uint16_t propId = 0;   // строка props.csv (PropId)
    std::uint8_t flags = 0;     // kPropRec*
    vec3 pos{};
    quat q{};
    std::uint8_t animPhase = 0;
    std::uint8_t meshFlags = 0; // PropMesh.flags как есть (мерцание и пр.)
    SubVoxelAnchor anchor{};    // осмыслен только без kPropRecDetached
    std::uint32_t doorGroup = 0xFFFFFFFFu; // DoorRef (kNoPortal = нет)
    std::uint16_t lightId = kNoLightId;    // строка lights.csv (v10, kNoLightId = нет)
    std::uint16_t interactId = kNoInteractId; // строка interactables.csv (v11, kNoInteractId = нет)
    Container box{};            // осмыслен только под kPropRecHasContainer
};

struct PickupRecord {
    std::uint16_t item = 0;      // ItemId
    std::uint16_t count = 0;
    std::uint8_t condition = 255;
    vec3 pos{};
};

struct RoomDelta {
    std::uint16_t roomId = 0; // 1-based RoomId
    std::int16_t rep = 0;     // репутация/отношение к игроку
    std::uint16_t owner = 0;
};
static_assert(sizeof(RoomDelta) == 6 && alignof(RoomDelta) == 2 &&
              std::is_trivially_copyable_v<RoomDelta>);

struct FloorEntityState {
    std::vector<PropRecord> props;
    std::vector<CorpseRecord> corpses;
    std::vector<PickupRecord> pickups;
    std::vector<DebrisRecord> debris; // тела БЕЗ PropOf (мяч стенда и т.п.)
    std::vector<std::uint64_t> powerKeys;
    std::vector<RoomDelta> roomDeltas;
};

// Проводные ширины записей. Якорь: клетка 3×u8 (макро-координаты — байты по
// построению) + субвоксель 3×u8 + грань u8 = 7.
inline constexpr std::size_t kPropRecWire =
    2 + 1 + 12 + 16 + 1 + 1 + 7 + 4 + 2 + 2;              // 48: +2 lightId (v10), +2 interactId (v11), −4 yaw (v15)
inline constexpr std::size_t kPropRecContainerWire = 1 + 1 + 64 * 5; // 322
inline constexpr std::size_t kPickupRecWire = 2 + 2 + 1 + 12;        // 17

struct FloorModuleKey {
    std::uint8_t kind = 0;        // FloorKind
    std::uint32_t seed = 0;       // сид модуля (FloorModule.seed)
    std::uint32_t genVersion = 0; // module_gen_version(kind)
};

inline constexpr std::uint32_t kFloorMagic = 0x46324847u; // 'G','H','2','F'
inline constexpr std::uint32_t kFloorFileVersion = 15u;
inline constexpr std::size_t kFloorHeaderWire = 16;

void floor_file_write(const World& w, int floorNumber,
                      std::vector<std::uint8_t>& out,
                      const FloorEntityState* ents = nullptr,
                      const FloorModuleKey* key = nullptr,
                      const World* baseline = nullptr);

bool floor_file_read(const std::uint8_t* bytes, std::size_t n, World& w,
                     std::int32_t* floorOut = nullptr, SaveError* err = nullptr,
                     const FloorModuleKey* expect = nullptr,
                     FloorEntityState* entsOut = nullptr);

struct PlayerSnapshot {
    Needs clock{};              // the survival clock; canonical in the pool row
    Inventory inv{};            // 64 slots, 256 B
    std::int32_t hp = 0;        // also pool-row state, also unreproducible
    std::int32_t maxHp = 0;
    // Хранится отдельно: NpcPool::floor() — метка посева, поездка её не меняет, а LayerId — слот
    std::int32_t floorNumber = 0;
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
    std::uint8_t pad_ = 0;
    Equipped eq{};
};

struct SaveState {
    RunLedger ledger{};
    PlayerSnapshot player{};
    CraftingState craft{};
    std::uint8_t hasRanged = 0;
    PlayerRanged ranged{};
    std::uint32_t kills = 0;
    ActingSnap acting{};
    // Version 9 / SAVSTAT: live status effects. Local `playerStatus` in main —
    // not an ECS component — so capture/restore is a direct assignment.
    StatusSet status{};
    SamosborState samosbor{};
    FastTravelState fastTravel{};
    std::vector<std::uint8_t> poolBlob;
    std::vector<std::uint8_t> macroBlob;
    FactionRelations factions = kBaseFactionMatrix;
    std::vector<Fact> facts;
};

std::size_t snapshot_floor(const World& w, int floorNumber,
                           std::vector<std::uint8_t>& out,
                           const World* baseline = nullptr);

bool apply_floor_snapshot(World& w, const std::uint8_t* bytes, std::size_t n,
                          std::int32_t* floorOut = nullptr,
                          const World* baseline = nullptr);

// Serialize. `out` is cleared first and ends up exactly `save_bytes_for(opened.size())`
// long. Cannot fail: there is no allocation to check and nothing to validate.
void save_write(const SaveState& st, std::vector<std::uint8_t>& out);

bool save_read(const std::uint8_t* bytes, std::size_t n, SaveState& st,
               SaveError* err = nullptr, SaveHeader* hdrOut = nullptr);

std::size_t spawn_corpse_records(Registry& reg, LayerId layer, int floorNumber,
                                 const CorpseRecord* recs, std::size_t n,
                                 const GravityFrame& gf);

std::size_t spawn_debris_records(Registry& reg, LayerId layer, int floorNumber,
                                 const DebrisRecord* recs, std::size_t n);

struct FloorRooms; // game/room.h — репутация комнат едет секцией снимка
std::size_t gather_floor_entities(Registry& reg, LayerId layer, int floorNumber,
                                  FloorEntityState& out,
                                  const PowerGridState* power = nullptr,
                                  const FloorRooms* rooms = nullptr);

std::size_t spawn_prop_records(Registry& reg, const World& world, LayerId layer,
                               const PropRecord* recs, std::size_t n,
                               EventBus& bus);

// Пересоздать лут на полу. Destroy-first по Pickup на слое.
std::size_t spawn_pickup_records(Registry& reg, LayerId layer,
                                 const PickupRecord* recs, std::size_t n);

void restore_power_keys(PowerGridState& power, const std::uint64_t* keys,
                        std::size_t n);

void restore_room_reps(FloorRooms& rooms, const std::int16_t* reps,
                       std::size_t n);
void restore_room_deltas(FloorRooms& rooms, std::span<const RoomDelta> deltas);

inline constexpr std::uint8_t kArrivalCoord = 3;

// Не меньше kFloorSlots: ход монотонен, каждую метку проходит не больше раза
inline constexpr int kMaxLoadHops = 255;

struct LoadTravel {
    int floor = 0;                // where the player actually ended up
    Entity player = entt::null;   // the CURRENT player entity: a ride rebuilds the body
    LayerId layer = kInvalidLayer;
    std::uint8_t hops = 0;        // labelled floors crossed
    bool moved = false;           // the floor changed, so the caller must re-arm it
    bool arrived = false;         // ...and it is the floor the save named
};

LoadTravel travel_to_saved_floor(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                                 NpcPool& pool, FloorStreamer& streamer, Entity player,
                                 int fromFloor, int targetFloor,
                                 std::uint8_t arrivalCoord = kArrivalCoord);

inline constexpr int kPlaceRadius = 8;

// (2·24+1)³ = 117 649 клеток — уже в 24 раза больше 17³ по умолчанию
inline constexpr int kPlaceRadiusMax = 24;

// Where a body may actually stand, and how far that is from where it was asked to.
struct PlacedCell {
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
    std::uint8_t rings = 0;   // Chebyshev distance in cells from the requested cell
    bool ok = false;          // false: no cell in the neighbourhood fits a body at all
    bool moved = false;       // the requested cell was solid; this is a substitute
    bool supported = false;   // something solid under the feet (see below)
};

void macro_cell_of(const vec3& pos, std::uint8_t& cx, std::uint8_t& cy,
                   std::uint8_t& cz);

// The world-space centre of a macro cell — exactly where `embody` places a body standing
// in it ([embody.cpp]), so a placed body and an embodied one are in the same place.
vec3 macro_cell_centre(std::uint8_t cx, std::uint8_t cy, std::uint8_t cz);

PlacedCell find_standable_cell(const World& world, const vec3& half, std::uint8_t cx,
                               std::uint8_t cy, std::uint8_t cz,
                               int radius = kPlaceRadius);


PlacedCell place_body_at_cell(Registry& reg, const World& world, Entity body,
                              std::uint8_t cx, std::uint8_t cy, std::uint8_t cz,
                              int radius = kPlaceRadius);

PlacedCell place_body_safely(Registry& reg, const World& world, Entity body,
                             int radius = kPlaceRadius);

void apply_player_snapshot(NpcPool& pool, NpcId id, const PlayerSnapshot& snap);

} // namespace giga::game
