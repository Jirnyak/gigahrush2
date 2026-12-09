#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/inventory.h"
#include "game/rpg.h"
#include "game/floor_registry.h"

namespace giga::game {

inline constexpr std::uint32_t kNpcPoolBits = 20;
inline constexpr std::uint32_t kNpcPoolSize = 1u << kNpcPoolBits; // 1,048,576
inline constexpr std::uint32_t kNpcIdMask = kNpcPoolSize - 1;

inline constexpr std::uint32_t kNpcActiveTarget = 950000;
static_assert(kNpcActiveTarget < kNpcPoolSize,
              "the reserve plast must be non-empty: the pool never reclaims a dead "
              "slot, so every runtime spawn comes from kNpcPoolSize - "
              "kNpcActiveTarget ([npcs.md])");

using NpcId = std::uint32_t;
inline constexpr NpcId kInvalidNpc = 0xFFFFFFFFu;

inline constexpr std::uint32_t kNpcGenBits = 32u - kNpcPoolBits;          // 12
inline constexpr std::uint32_t kNpcGenMask = (1u << kNpcGenBits) - 1u;    // 0xFFF
inline constexpr std::uint16_t kInvalidGen = static_cast<std::uint16_t>(kNpcGenMask);

using NpcHandle = std::uint32_t;
inline constexpr NpcHandle kInvalidHandle = 0xFFFFFFFFu;

inline constexpr NpcHandle npc_handle(NpcId id, std::uint16_t gen) {
    return (static_cast<NpcHandle>(gen & kNpcGenMask) << kNpcPoolBits) |
           (id & kNpcIdMask);
}
inline constexpr NpcId npc_handle_id(NpcHandle h) { return h & kNpcIdMask; }
inline constexpr std::uint16_t npc_handle_gen(NpcHandle h) {
    return static_cast<std::uint16_t>((h >> kNpcPoolBits) & kNpcGenMask);
}
static_assert(npc_handle(kNpcPoolSize - 1u, kInvalidGen) == kInvalidHandle,
              "kInvalidHandle must be the one packing the live counter never mints, "
              "which is what makes 0xFFF a reserved generation and not a usable one");

// INT16_MIN, не 0xFFFF: метки знаковые, а −1 — законный этаж
inline constexpr std::int16_t kNoFloorLabel = -32768;

inline constexpr int kNameLen = 24;
inline constexpr int kRelSlots = 16;

enum class RelKind : std::uint8_t {
    None = 0,
    Acquaintance = 1,
    Spouse = 2,
    Parent = 3,
    Child = 4,
    Sibling = 5,
};

struct Relationship {
    NpcId target = kInvalidNpc;
    std::int16_t affinity = 0;
    RelKind kind = RelKind::None;
    std::uint8_t pad = 0;
};
static_assert(sizeof(Relationship) == 8, "Relationship must stay a tight 8-byte edge");
static_assert(alignof(Relationship) == 4);

// В строке пула: тело пересоздаётся из записи; нули — seeded == 0, «не катилось», не голод
struct Needs {
    float food = 0.0f;
    float water = 0.0f;
    float sleep = 0.0f;
    float pee = 0.0f;
    float poo = 0.0f;
    float hpDebt = 0.0f;
    std::uint8_t seeded = 0;
    std::uint8_t pad_[3] = {};
};
static_assert(sizeof(Needs) == 28, "Needs must stay a tight 28-byte row");
static_assert(alignof(Needs) == 4);

inline constexpr std::int16_t kRelAffinityMin = -127;
inline constexpr std::int16_t kRelAffinityMax =  127;
inline constexpr std::int16_t kRelHostile     =  -64;
inline constexpr std::int16_t kRelFriendly    =   64;

enum NpcFlag : std::uint8_t {
    NpcAlive    = 1u << 0,
    NpcEmbodied = 1u << 1,
    NpcStory    = 1u << 2,
    NpcPlayer   = 1u << 3,
};

enum NpcSex : std::uint8_t { SexUnset = 0, SexMale = 1, SexFemale = 2 };

inline constexpr std::uint32_t kNpcLazyChunk = 4096;

inline constexpr std::array<char, kNameLen> kBlankName{};

class NpcPool {
public:
    void init();

    NpcId spawn();

    void kill(NpcId id);

    void set_recycling(bool on);
    bool recycling() const { return recycle_; }

    // Slots queued for reuse right now (dead, and spawn() will hand them back).
    std::uint32_t free_slots() const { return freeCount_; }

    std::uint32_t recycled() const { return recycled_; }

    bool valid(NpcId id) const { return id < count_; }
    bool alive(NpcId id) const { return valid(id) && (flags_[id] & NpcAlive) != 0; }
    bool embodied(NpcId id) const { return valid(id) && (flags_[id] & NpcEmbodied) != 0; }
    bool is_story(NpcId id) const { return valid(id) && (flags_[id] & NpcStory) != 0; }
    bool is_player(NpcId id) const { return valid(id) && (flags_[id] & NpcPlayer) != 0; }

    void set_embodied(NpcId id, bool on) {
        if (!valid(id)) return;
        if (on) flags_[id] |= NpcEmbodied;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcEmbodied);
    }
    void set_story(NpcId id, bool on) {
        if (!valid(id)) return;
        if (on) flags_[id] |= NpcStory;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcStory);
    }
    void set_player(NpcId id, bool on) {
        if (!valid(id)) return;
        if (on) flags_[id] |= NpcPlayer;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcPlayer);
    }

    std::uint16_t generation(NpcId id) const {
        return id < gen_.size() ? gen_[id] : static_cast<std::uint16_t>(0);
    }

    // Хранить его, а не голый id, где ссылка переживает запись: ловит и смерть, и переработку
    NpcHandle handle(NpcId id) const { return npc_handle(id, generation(id)); }

    // смерть поднимает поколение: мёртвый держит строку при поколении +1, пока слот не переработан
    bool handle_owns_row(NpcHandle h) const {
        if (h == kInvalidHandle) return false;
        const NpcId id = npc_handle_id(h);
        if (id >= count_) return false;
        const std::uint16_t g = generation(id);
        const std::uint16_t hg = npc_handle_gen(h);
        if ((flags_[id] & NpcAlive) != 0) return g == hg;
        return g == static_cast<std::uint16_t>((hg + 1u) & kNpcGenMask);
    }

    bool handle_valid(NpcHandle h) const {
        if (h == kInvalidHandle) return false;
        const NpcId id = npc_handle_id(h);
        if (id >= count_) return false;
        if (npc_handle_gen(h) != generation(id)) return false;
        return (flags_[id] & NpcAlive) != 0;
    }

    // Copy a name/surname into the fixed-width inline field, truncating and
    // null-terminating as needed.
    void set_name(NpcId id, const char* first, const char* last);

    // Не убывает и не население: число живых — alive()
    std::uint32_t count() const { return count_; }

    std::uint32_t alive() const { return alive_; }
    std::uint32_t capacity() const { return kNpcPoolSize; }

    std::uint32_t reserve_remaining() const {
        return (kNpcPoolSize - count_) + freeCount_;
    }

    std::size_t resident_bytes() const;

    void save_rows(std::vector<std::uint8_t>& out) const;

    bool load_rows(const std::uint8_t* bytes, std::size_t n);

    std::uint8_t&  flags(NpcId id)   { return flags_[id]; }
    std::uint16_t& faction(NpcId id) { return faction_[id]; }
    // Const read side, for passes that take `const NpcPool&` (the panic
    // publisher reads faction traits and must not be handed write access).
    std::uint16_t  faction(NpcId id) const { return faction_[id]; }
    std::int16_t&  hp(NpcId id)      { return hp_[id]; }
    std::int16_t   hp(NpcId id) const { return hp_[id]; }
    std::int16_t&  max_hp(NpcId id)  { return maxHp_[id]; }
    std::int16_t   max_hp(NpcId id) const { return maxHp_[id]; }

    std::uint8_t&  cx(NpcId id)      { return cx_[id]; }
    std::uint8_t&  cy(NpcId id)      { return cy_[id]; }
    std::uint8_t&  cz(NpcId id)      { return cz_[id]; }

    // Только чтение: пишет set_floor() — прямая запись рассинхронит корзины этажей
    std::int16_t floor(NpcId id) const { return floor_[id]; }
    void set_floor(NpcId id, std::int16_t label);

    const std::vector<NpcId>& floor_bucket(std::int16_t label) const;

    std::uint8_t&  age(NpcId id)     { return age_[id]; }
    std::uint8_t   age(NpcId id) const { return age_[id]; }
    std::uint8_t&  sex(NpcId id)     { return sex_[id]; }
    std::uint8_t   sex(NpcId id) const { return sex_[id]; }
    std::uint16_t& height_mm(NpcId id) { return heightMm_[id]; }
    std::uint16_t  height_mm(NpcId id) const { return heightMm_[id]; }
    RpgStats&       rpg(NpcId id)       { return rpg_[id]; }
    const RpgStats& rpg(NpcId id) const { return rpg_[id]; }
    std::uint8_t&  level(NpcId id)   { return rpg_[id].level; }
    std::int32_t&  account(NpcId id)       { return account_[id]; }
    std::int32_t   account(NpcId id) const { return account_[id]; }

    Inventory&     inventory(NpcId id) { return inv_[id]; }
    // Const read side, same rule as faction() above: the equip decider scores
    // the bag without earning write access to it.
    const Inventory& inventory(NpcId id) const { return inv_[id]; }
    // The survival clock. Canonical here, not on the entity, so it survives the
    // body swap an elevator ride performs ([needs.h]).
    Needs&         needs(NpcId id)     { return needs_[id]; }
    const Needs&   needs(NpcId id) const { return needs_[id]; }
    std::array<Relationship, kRelSlots>& relations(NpcId id);
    const std::array<Relationship, kRelSlots>* relations_if_present(NpcId id) const;
    bool has_relations() const { return !rel_.empty(); }
    bool has_names() const { return !name_.empty(); }
    bool set_relation(NpcId a, NpcId b, std::int16_t affinity,
                      RelKind kind = RelKind::None);
    NpcId find_relation(NpcId id, RelKind kind, bool requireAlive = true) const;
    std::uint32_t count_relations(NpcId id, RelKind kind,
                                  bool requireAlive = true) const;
    const std::array<char, kNameLen>& name(NpcId id) const {
        return id < name_.size() ? name_[id] : kBlankName;
    }
    const std::array<char, kNameLen>& surname(NpcId id) const {
        return id < surname_.size() ? surname_[id] : kBlankName;
    }

private:
    void grow_live_columns(std::uint32_t rows);

    // Blank every column the pool owns for `id`, so a recycled slot cannot resurrect a
    // corpse's inventory, clock, name, relationships or floor membership.
    void reset_row(NpcId id);

    // Append / pop the intrusive FIFO free list. Append is kill order, which is what
    // makes reuse deterministic; pop takes the oldest death.
    void push_free(NpcId id);
    NpcId pop_free();

    void rebuild_free_list();

    std::uint32_t count_ = 0;  // bump pointer / high-water mark

    // Parallel SoA arrays: EAGER sized to kNpcPoolSize, LIVE to count_, DEMAND on touch.
    std::vector<std::uint8_t>  flags_;
    std::vector<std::uint16_t> faction_;
    std::vector<std::int16_t>  hp_;
    std::vector<std::int16_t>  maxHp_;
    std::vector<std::int16_t>  floor_;  // signed logical floor label ([floors.md])
    std::vector<std::uint8_t>  cx_, cy_, cz_;  // macro cell within the floor
    std::vector<std::uint8_t>  age_;    // LIVE — years, 1..100
    std::vector<std::uint8_t>  sex_;    // LIVE — NpcSex code (0 = unset)
    std::vector<std::uint16_t> heightMm_; // stature in mm; drives embodied AABB
    std::vector<RpgStats>      rpg_;
    std::vector<std::int32_t>  account_;
    std::vector<std::array<char, kNameLen>> name_;      // DEMAND
    std::vector<std::array<char, kNameLen>> surname_;   // DEMAND
    std::vector<std::array<Relationship, kRelSlots>> rel_; // DEMAND — 128 B/row
    std::vector<Inventory> inv_;

    std::vector<Needs> needs_;
    std::uint32_t alive_ = 0;

    std::vector<std::uint16_t> gen_;

    std::vector<NpcId> nextFree_;
    NpcId freeHead_ = kInvalidNpc;
    NpcId freeTail_ = kInvalidNpc;
    std::uint32_t freeCount_ = 0;   // queued right now
    std::uint32_t recycled_ = 0;    // cumulative reuses
    bool recycle_ = false;


    std::vector<std::vector<NpcId>> floorBuckets_;
    std::vector<std::uint32_t> slotInBucket_;

    static constexpr std::size_t kInvalidBucketSlot = static_cast<std::size_t>(kFloorSlots);

    static std::size_t bucket_slot(std::int16_t label) {
        if (label == kNoFloorLabel) return kInvalidBucketSlot;
        const int i = static_cast<int>(label) - kMinFloor;
        return (i >= 0 && i < kFloorSlots) ? static_cast<std::size_t>(i) : kInvalidBucketSlot;
    }

};

} // namespace giga::game

#include "core/po2.h"

// Степень двойки несущая: id берётся маской kNpcPoolSize − 1
GIGA_PO2(giga::game::kNpcPoolSize);

static_assert(giga::game::kNpcIdMask + 1 == giga::game::kNpcPoolSize,
              "маска id и размер пула — ОДНО число, записанное дважды: маска "
              "обязана покрывать пул ровно, без недобора (часть пула "
              "недостижима) и без перебора (id уезжает за массив)");
static_assert(giga::po2_log2(giga::game::kNpcPoolSize)
                  == int(giga::game::kNpcPoolBits),
              "2^20 = 1048576: число бит и размер пула не разъехались "
              "(CANON S6 — «порядок 2^20 жителей»)");
