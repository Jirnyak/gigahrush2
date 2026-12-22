#pragma once

#include "world/gravity.h"

#include <cstddef>
#include <cstdint>
#include <future>
#include <span>
#include <vector>

#include "core/math.h"
#include "core/row_law.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/faction_relations.h"
#include "game/chronicle.h"
#include "game/equip.h"
#include "game/trigger.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/light_table.h"
#include "game/npc_pool.h"
#include "game/craft.h"
#include "game/economy.h"
#include "game/combat.h"
#include "game/container.h"
#include "game/effect.h"
#include "game/fast_travel.h"
#include "game/floor_column.h"
#include "game/desire.h"
#include "game/item_instance.h"
#include "game/world_passport.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/level_stack.h"

namespace giga::game {

class FloorRegistry;
class FloorStreamer;
class EventBus;

// On-disk bytes spell "GH2S". Written little-endian byte by byte, so the four
// leading bytes of a save file are readable in a hex dump on any host.
inline constexpr std::uint32_t kSaveMagic = 0x53324847u;

inline constexpr std::uint32_t kSaveVersion = 84u;

enum class SaveError : std::uint8_t {
    None = 0,
    TooShort,
    BadMagic,
    BadVersion,
    // data/items.csv changed row count  (the weak check)
    ItemCountMismatch,
    // data/mobs.csv changed row count    (the weak check)
    MobCountMismatch,
    // items.csv identities moved         (the strong check)
    ItemTableChanged,
    // mobs.csv identities moved          (the strong check)
    MobTableChanged,
    // a serialized struct changed size in this build
    LayoutMismatch,
    // declared payload length disagrees with its own contents
    SizeMismatch,
    BadChecksum,
    ModuleChanged,
    RowTableChanged,
    FloorTableChanged,
    Count
};
const char* save_error_text(SaveError e);

struct SaveHeader {
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    //  8  giga::kSimHz at write time; advisory
    std::uint32_t tickHz = 0;
    // 12  kItemCount        (weak)
    std::uint32_t itemCount = 0;
    // 16  kMobKindCount     (weak)
    std::uint32_t mobKindCount = 0;
    // 20  item id hash      (strong)
    std::uint32_t itemFingerprint = 0;
    // 24  mob id hash       (strong)
    std::uint32_t mobFingerprint = 0;
    // 28  reserved 0 (legacy slot)
    std::uint32_t containerCount = 0;
    // 32  sizeof(RunLedger) in the writing build
    std::uint16_t ledgerBytes = 0;
    // 34  pack_run_meta_u16(RunLedger); 0 в старых v53 сейвах
    std::uint16_t runMeta = 0;
    // 36  sizeof(Needs)
    std::uint16_t needsBytes = 0;
    // 38  sizeof(Inventory)
    std::uint16_t invBytes = 0;
    std::uint32_t payloadBytes = 0;
    // 44  CRC-32 of every byte after the header
    std::uint32_t payloadCrc = 0;
    // Счётчик в шапке, а не в секции: длина payload обязана сойтись до чтения тела
    std::uint32_t factCount = 0;
    // 52  effects/perks/quests/craft_axes/actions/verbs ids
    std::uint32_t rowFingerprint = 0;
    std::uint32_t macroBytes = 0;
    std::uint32_t instanceCount = 0;
    std::uint32_t desireCount = 0;
    // 68 — строк журнала повторов триггеров
    std::uint32_t journalCount = 0;
};

// Проводные ширины, а не sizeof: поля пишутся поштучно LE, паддинг хоста в файл не едет
inline constexpr std::size_t kSaveHeaderWire = 72;
inline constexpr std::size_t kLedgerWire = 4;
inline constexpr std::size_t kInventoryWire = static_cast<std::size_t>(kInvSlots) * (4 + 2 + 2);
inline constexpr std::size_t kFastTravelWire = 32;
inline constexpr std::size_t kCorpseRecWire = 2 + 36 + 2 + 7 + kInventoryWire;
// сид u32, тик u64, этаж i32, место ввода u32
inline constexpr std::size_t kPassportWire = 4 + 8 + 4 + 4;
inline constexpr std::size_t kSaveFixedWire =
    // 4 — счёт убитых
    kPassportWire + kLedgerWire + kCraftingWire + 4 + kFastTravelWire;
static_assert(kSaveFixedWire == 60 + kCraftingWire,
              "kSaveFixedWire поехал — сверь слагаемые выше и бампни "
              "kSaveVersion в той же правке");

inline constexpr std::uint32_t kMaxFloorRecords = 65536u;
// объектов на этаж — до 2^20, номер строки 32-битный
inline constexpr std::uint32_t kMaxSolidRows = 1u << 20;
// 2^20 строк × (966 Б записи + 8 Б макропопа) ≈ 974 МиБ; 1024 — с запасом
inline constexpr std::uint32_t kMaxMacroBytes = 1024u * 1024u * 1024u;
// The faction matrix rides fixed-size: 64 signed bytes ([faction_relations.h]).
inline constexpr std::size_t kFactionWire =
    kRelFactionCount * kRelFactionCount;

// 1 ГиБ: битая шапка с гигабайтами отвергается, а сильно разрушенный этаж законно растёт
inline constexpr std::uint32_t kMaxSnapBytes = 1024u * 1024u * 1024u;

// строка; привязка: род, таблица, этаж, номер
inline constexpr std::size_t kItemInstanceWire = 2 + (1 + 1 + 2 + 4);
// тик, заказчик, исполнитель, «что»: объект, сколько, глагол; квест, долг
inline constexpr std::size_t kDesireWire = 8 + (1 + 1 + 2 + 4) + 4 + (1 + 1 + 2 + 4) + 4 + 1 + 1 + 4;

inline std::size_t save_bytes_for(std::size_t macroBytes = 0,
                                  std::size_t factCount = 0,
                                  std::size_t instanceCount = 0,
                                  std::size_t desireCount = 0,
                                  std::size_t journalCount = 0) {
    return kSaveHeaderWire + kSaveFixedWire + kFactionWire +
           macroBytes + factCount * kFactWire + instanceCount * kItemInstanceWire +
           desireCount * kDesireWire + journalCount * (4 + 8);
}

struct CorpseRecord {
    std::int16_t floor = 0;
    // exact resting position, not a cell
    vec3 pos{};
    vec3 colour{};
    vec3 half{};
    // MobKind, or 0xFF for an NPC's body
    std::uint8_t mobKind = 0xFF;
    std::uint8_t searched = 0;
    std::uint8_t lookSex = 0;
    std::uint8_t lookAge = 0;
    std::uint8_t lookFaction = 0;
    std::uint32_t lookSeed = 0;
    Inventory inv{};
};

inline constexpr std::uint8_t kPropRecDetached = 1u << 0;
// Interactable.active == false
inline constexpr std::uint8_t kPropRecInactive = 1u << 1;
inline constexpr std::uint8_t kPropRecHasContainer = 1u << 2;
inline constexpr std::uint8_t kPropRecLootPending = 1u << 3;
// срок слома пропа на якоре; у сорванного срок лежит в его строке SolidRow
inline constexpr std::uint8_t kPropRecTerm = 1u << 4;

struct PropRecord {
    // kPropRec*
    std::uint8_t flags = 0;
    // номер строки solids, осмыслен только под kPropRecDetached
    std::uint32_t solid = 0xFFFFFFFFu;
    // строка, место, поворот и якорь осмыслены только без kPropRecDetached
    std::uint16_t propId = 0;
    vec3 pos{};
    quat q{};
    SubVoxelAnchor anchor{};
    // PropMesh.flags как есть (мерцание и пр.)
    std::uint8_t meshFlags = 0;
    // DoorRef (kNoPortal = нет)
    std::uint32_t doorGroup = 0xFFFFFFFFu;
    // строка lights.csv (v10, kNoLightId = нет)
    std::uint16_t lightId = kNoLightId;
    // строка interactables.csv (v11, kNoInteractId = нет)
    std::uint16_t interactId = kNoInteractId;
    ItemId needItem = kInvalidItem;
    // осмыслен только под kPropRecHasContainer
    Container box{};
    std::uint32_t lootSeed = 0;
    // осмыслены только под kPropRecTerm, счёт — как у SolidRow
    std::uint8_t channel = 0;
    std::uint16_t term = 0;
};

enum class SolidKind : std::uint8_t { Prop = 0, Item, Count };

struct SolidRow {
    BodyState at{};
    // PropId пропа или биты ItemId предмета
    std::uint32_t who = 0;
    std::uint16_t count = 0;
    std::uint16_t charge = 0;
    SolidKind kind = SolidKind::Prop;
    std::uint8_t channel = 0;
    // 0 — срока нет, k — слом через k−1 тиков: взведённое на этот же тик не должно читаться как «без срока»
    std::uint16_t term = 0;
};
// 52 состояние + 4 кто + 2 стопка + 2 заряд + 1 род + 1 канал + 2 срок
GIGA_ROW_BYTES(giga::game::SolidRow, 52 + 4 + 2 + 2 + 1 + 1 + 2);

struct RoomDelta {
    // 1-based RoomId
    std::uint16_t roomId = 0;
    std::uint16_t owner = 0;
};
GIGA_ROW_BYTES(giga::game::RoomDelta, 2 + 2);

struct MobBodyRecord {
    std::uint16_t kind = 0;
    std::int16_t hp = 0;
    vec3 pos{};
};
GIGA_ROW_BYTES(giga::game::MobBodyRecord, 2 + 2 + 12);

struct ResidentBodyRecord {
    NpcHandle who = kInvalidHandle;
    vec3 pos{};
    vec3 look{};
};
GIGA_ROW_BYTES(giga::game::ResidentBodyRecord, 4 + 12 + 12);

struct FloorEntityState {
    std::vector<PropRecord> props;
    std::vector<CorpseRecord> corpses;
    std::vector<SolidRow> solids;
    std::vector<RoomDelta> roomDeltas;
    bool bodies = false;
    std::vector<MobBodyRecord> mobs;
    std::vector<ResidentBodyRecord> residents;
    std::vector<Fact> deeds;
    std::uint32_t deedsUnread = 0;
};

// Проводные ширины записей. Якорь: клетка 3×u8 (макро-координаты — байты по
// построению) + субвоксель 3×u8 + грань u8 = 7.
inline constexpr std::size_t kPropRecAnchoredWire = 2 + 12 + 16 + 7;
inline constexpr std::size_t kPropRecDetachedWire = 4;
// флаги и навесы — у обоих состояний пропа
inline constexpr std::size_t kPropRecCommonWire = 1 + 1 + 4 + 2 + 2 + 4;
inline constexpr std::size_t kPropRecContainerWire = 1 + 1 + kInventoryWire;
inline constexpr std::size_t kPropRecTermWire = 1 + 2;

struct FloorModuleKey {
    // FloorKind
    std::uint8_t kind = 0;
    std::uint32_t seed = 0;
    // module_gen_version(kind)
    std::uint32_t genVersion = 0;
};

// 'G','H','2','F'
inline constexpr std::uint32_t kFloorMagic = 0x46324847u;
inline constexpr std::uint32_t kFloorFileVersion = 39u;
// magic, version, blob, crc, отпечаток таблиц, чьи номера лежат в файле
inline constexpr std::size_t kFloorHeaderWire = 20;

struct FloorRooms;

// leaving: страницы вещества уводятся из w, кодировка идёт в фоне — w после этого только под выгрузку;
// живые тела и окно деяний пишет только свёртка без ухода
std::shared_future<void> floor_fold(Registry& reg, World& w, LayerId layer,
                                    int floorNumber, const FloorRooms& rooms,
                                    const EventBus& bus, const FloorModuleKey& key,
                                    FloorDeltas& deltas, bool leaving, std::uint64_t tick);

bool floor_file_read(const std::uint8_t* bytes, std::size_t n, World& w,
                     std::int32_t* floorOut = nullptr, SaveError* err = nullptr,
                     const FloorModuleKey* expect = nullptr,
                     FloorEntityState* entsOut = nullptr);

struct SaveState {
    WorldPassport passport{};
    CraftingState craft{};
    std::uint32_t kills = 0;
    FastTravelState fastTravel{};
    std::vector<std::uint8_t> macroBlob;
    FactionRelations factions = kBaseFactionMatrix;
    std::vector<Fact> facts;
    std::vector<ItemInstance> instances;
    std::vector<Desire> desires;
    std::vector<TriggerJournalEntry> triggerJournal;
};

void save_write(const SaveState& st, std::vector<std::uint8_t>& out);

bool save_read(const std::uint8_t* bytes, std::size_t n, SaveState& st,
               SaveError* err = nullptr, SaveHeader* hdrOut = nullptr);

void floor_things_raise(Registry& reg, const World& world, LayerId layer,
                        int floorNumber, const FloorEntityState& ents,
                        FloorRooms& rooms, EventBus& bus, std::uint64_t tick);

void floor_things_by_seed(const World& world, const FloorRooms& rooms, FloorKind kind,
                          LayerId layer, int floorNumber, unsigned seed,
                          FloorEntityState& out);

inline constexpr std::uint8_t kArrivalCoord = 3;

// Не меньше kFloorSlots: ход монотонен, каждую метку проходит не больше раза
inline constexpr int kMaxLoadHops = 255;

inline constexpr int kPlaceRadius = 8;

// (2·24+1)³ = 117 649 клеток — уже в 24 раза больше 17³ по умолчанию
inline constexpr int kPlaceRadiusMax = 24;

struct PlacedCell {
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
    // Chebyshev distance in cells from the requested cell
    std::uint8_t rings = 0;
    // false: no cell in the neighbourhood fits a body at all
    bool ok = false;
    // the requested cell was solid; this is a substitute
    bool moved = false;
    bool supported = false;
};

void macro_cell_of(const vec3& pos, std::uint8_t& cx, std::uint8_t& cy,
                   std::uint8_t& cz);

vec3 macro_cell_centre(std::uint8_t cx, std::uint8_t cy, std::uint8_t cz);

PlacedCell place_body_at_cell(Registry& reg, const World& world, Entity body,
                              std::uint8_t cx, std::uint8_t cy, std::uint8_t cz,
                              int radius = kPlaceRadius);

PlacedCell place_body_safely(Registry& reg, const World& world, Entity body,
                             int radius = kPlaceRadius);

PlacedCell place_body_at(Registry& reg, const World& world, Entity body, const vec3& pos,
                         int radius = kPlaceRadius);

struct BodiesPlaced {
    std::uint32_t inSolid = 0;
    std::uint32_t slid = 0;
    std::uint32_t placed = 0;
};
BodiesPlaced place_bodies_safely(Registry& reg, const World& world, LayerId layer);

}
