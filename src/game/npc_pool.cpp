#include "game/npc_pool.h"

#include "game/floor_registry.h"

#include <cstring>

namespace giga::game {

namespace {

template <class T>
void grow_column(std::vector<T>& col, std::uint32_t rows) {
    if (col.size() >= rows) return;
    std::size_t next = col.empty() ? kNpcLazyChunk : col.size() * 2;
    if (next < rows) next = rows;
    if (next > kNpcPoolSize) next = kNpcPoolSize;
    col.resize(next);
}

template <class T>
std::size_t column_bytes(const std::vector<T>& col) {
    return col.capacity() * sizeof(T);
}

// Отдать память, не только clear: иначе column_bytes считал бы пустую колонку занятой
template <class T>
void drop_column(std::vector<T>& col) {
    col.clear();
    col.shrink_to_fit();
}

} // namespace

void NpcPool::init() {
    flags_.assign(kNpcPoolSize, 0);
    faction_.assign(kNpcPoolSize, 0);
    hp_.assign(kNpcPoolSize, 0);
    maxHp_.assign(kNpcPoolSize, 0);
    floor_.assign(kNpcPoolSize, 0);
    cx_.assign(kNpcPoolSize, 0);
    cy_.assign(kNpcPoolSize, 0);
    cz_.assign(kNpcPoolSize, 0);
    heightMm_.assign(kNpcPoolSize, 0);
    inv_.assign(kNpcPoolSize, Inventory{});
    needs_.assign(kNpcPoolSize, Needs{});

    drop_column(age_);
    drop_column(sex_);
    drop_column(rpg_);
    drop_column(account_);
    drop_column(name_);
    drop_column(surname_);
    drop_column(rel_);

    drop_column(gen_);
    drop_column(nextFree_);

    count_ = 0;
    alive_ = 0;
    freeHead_ = kInvalidNpc;
    freeTail_ = kInvalidNpc;
    freeCount_ = 0;
    recycled_ = 0;

    floorBuckets_.assign(static_cast<std::size_t>(kFloorSlots),
                         std::vector<NpcId>{});
    slotInBucket_.assign(kNpcPoolSize, 0u);
}

void NpcPool::grow_live_columns(std::uint32_t rows) {
    grow_column(age_, rows);
    grow_column(sex_, rows);
    grow_column(rpg_, rows);
    grow_column(account_, rows);
    grow_column(gen_, rows);
    if (!name_.empty()) grow_column(name_, rows);
    if (!surname_.empty()) grow_column(surname_, rows);
    if (!rel_.empty()) grow_column(rel_, rows);
    if (!nextFree_.empty()) grow_column(nextFree_, rows);
}

void NpcPool::set_recycling(bool on) {
    // Очередь без повторов держит не этот выход, а сброс списка в rebuild_free_list
    if (on == recycle_) return;
    recycle_ = on;
    if (on) {
        // Включение выводит очередь из битов жизни: иначе смерти до включения навсегда теряют слоты
        rebuild_free_list();
        return;
    }
    // Выключение забывает очередь: free_slots() > 0 ⇔ переработка включена, резерв не врёт
    freeHead_ = kInvalidNpc;
    freeTail_ = kInvalidNpc;
    freeCount_ = 0;
}

void NpcPool::rebuild_free_list() {
    freeHead_ = kInvalidNpc;
    freeTail_ = kInvalidNpc;
    freeCount_ = 0;
    // Не ускорение: до init() flags_ пуст, а set_recycling(true) до init() законен
    if (count_ == 0u) return;
    for (NpcId id = 0; id < count_; ++id) {
        if (flags_[id] & NpcAlive) continue;
        push_free(id);
    }
}

void NpcPool::push_free(NpcId id) {
    grow_column(nextFree_, count_ ? count_ : 1u);
    nextFree_[id] = kInvalidNpc;
    if (freeTail_ == kInvalidNpc) freeHead_ = id;   // list was empty
    else                         nextFree_[freeTail_] = id;
    freeTail_ = id;
    ++freeCount_;
}

NpcId NpcPool::pop_free() {
    if (freeCount_ == 0u) return kInvalidNpc;
    const NpcId id = freeHead_;
    freeHead_ = nextFree_[id];
    if (freeHead_ == kInvalidNpc) freeTail_ = kInvalidNpc;  // list is now empty
    nextFree_[id] = kInvalidNpc;
    --freeCount_;
    return id;
}

void NpcPool::reset_row(NpcId id) {
    if (floor_[id] != kNoFloorLabel) set_floor(id, kNoFloorLabel);
    slotInBucket_[id] = 0u;

    // EAGER columns.
    flags_[id] = 0;
    faction_[id] = 0;
    hp_[id] = 0;
    maxHp_[id] = 0;
    cx_[id] = 0;
    cy_[id] = 0;
    cz_[id] = 0;
    heightMm_[id] = 0;
    inv_[id] = Inventory{};
    // Needs{} is NOT all-zero in meaning: `seeded == 0` is "clock never rolled", which is
    // what a fresh body must read as rather than "starving and dehydrated" ([needs.h]).
    needs_[id] = Needs{};

    if (id < age_.size()) age_[id] = 0;
    if (id < sex_.size()) sex_[id] = SexUnset;
    // Чистый лист — уровень 1, пси 100 (NSDMI): тот же, что даёт рост колонки,
    // так что хвостовая и переработанная строки читаются одинаково.
    if (id < rpg_.size()) rpg_[id] = RpgStats{};
    if (id < account_.size()) account_[id] = 0;

    // DEMAND columns: only if something materialized them.
    if (id < name_.size()) name_[id].fill('\0');
    if (id < surname_.size()) surname_[id].fill('\0');
    if (id < rel_.size()) {
        for (Relationship& r : rel_[id]) r = Relationship{};
    }
}

NpcId NpcPool::spawn() {
    if (recycle_ && freeCount_ != 0u) {
        const NpcId id = pop_free();
        ++recycled_;
        // Blank every column BEFORE the alive bit goes on, so no reader can ever observe
        // a live record still carrying the previous occupant's row.
        reset_row(id);
        flags_[id] = NpcAlive;
        ++alive_;
        floor_[id] = kNoFloorLabel;
        return id;
    }

    if (count_ >= kNpcPoolSize) return kInvalidNpc; // reserve exhausted
    NpcId id = count_++;
    grow_live_columns(count_);
    // Slot came from the zeroed tail; just light the ALIVE bit.
    flags_[id] = NpcAlive;
    ++alive_;
    // Нулевой хвост читался бы этажом 0 — настоящим; до set_floor() запись ни на каком этаже
    floor_[id] = kNoFloorLabel;
    return id;
}

void NpcPool::kill(NpcId id) {
    if (!valid(id)) return;
    // Повторное убийство дважды уменьшило бы alive_ и дважды поставило слот в очередь
    if (!(flags_[id] & NpcAlive)) return;
    // NpcPlayer снимается и тут: смерть идёт мимо fold_back, иначе мёртвый остался бы «игроком»
    flags_[id] &=
        static_cast<std::uint8_t>(~(NpcAlive | NpcEmbodied | NpcPlayer));
    --alive_;
    // ...and a corpse is on no floor: drop it from its bucket so a floor roster stays a
    // clean list of the living, which is what streaming enumerates.
    set_floor(id, kNoFloorLabel);

    if (id < gen_.size()) {
        const std::uint16_t next = static_cast<std::uint16_t>(gen_[id] + 1u);
        gen_[id] = next >= kInvalidGen ? static_cast<std::uint16_t>(0) : next;
    }

    if (recycle_) push_free(id);
}

void NpcPool::set_floor(NpcId id, std::int16_t label) {
    if (!valid(id)) return;
    const std::int16_t old = floor_[id];
    if (old == label) return;

    // Splice out of the old bucket in O(1): overwrite this id's slot with the bucket's
    // last id, repoint that id's recorded slot, then pop the tail.
    const std::size_t oldSlot = bucket_slot(old);
    if (oldSlot < kInvalidBucketSlot) {
        std::vector<NpcId>& b = floorBuckets_[oldSlot];
        const std::uint32_t sl = slotInBucket_[id];
        if (sl < b.size()) {
            const NpcId moved = b.back();
            b[sl] = moved;
            slotInBucket_[moved] = sl;
            b.pop_back();
        }
    }

    floor_[id] = label;

    const std::size_t newSlot = bucket_slot(label);
    if (newSlot < kInvalidBucketSlot) {
        std::vector<NpcId>& b = floorBuckets_[newSlot];
        slotInBucket_[id] = static_cast<std::uint32_t>(b.size());
        b.push_back(id);
    }
}

const std::vector<NpcId>& NpcPool::floor_bucket(std::int16_t label) const {
    static const std::vector<NpcId> kEmpty;
    const std::size_t slot = bucket_slot(label);
    if (slot >= kInvalidBucketSlot) return kEmpty;
    return floorBuckets_[slot];
}

std::array<Relationship, kRelSlots>& NpcPool::relations(NpcId id) {
    grow_column(rel_, count_ ? count_ : 1u);
    return rel_[id];
}

const std::array<Relationship, kRelSlots>* NpcPool::relations_if_present(
    NpcId id) const {
    if (id >= rel_.size()) return nullptr;
    return &rel_[id];
}

bool NpcPool::set_relation(NpcId a, NpcId b, std::int16_t affinity,
                           RelKind kind) {
    if (!valid(a) || !valid(b) || a == b) return false;
    auto& row = relations(a);
    int freeSlot = -1;
    int reclaimSlot = -1;
    for (int i = 0; i < kRelSlots; ++i) {
        const std::size_t si = static_cast<std::size_t>(i);
        if (row[si].target == b) {
            row[si].affinity = affinity;
            if (kind != RelKind::None) row[si].kind = kind;
            return true;
        }
        if (row[si].target == kInvalidNpc) {
            if (freeSlot < 0) freeSlot = i;
            continue;
        }
        if (reclaimSlot < 0 && !alive(row[si].target) &&
            row[si].kind != RelKind::Parent &&
            row[si].kind != RelKind::Child) {
            reclaimSlot = i;
        }
    }
    const int dst = freeSlot >= 0 ? freeSlot : reclaimSlot;
    if (dst < 0) return false;
    const std::size_t d = static_cast<std::size_t>(dst);
    row[d].target = b;
    row[d].affinity = affinity;
    row[d].kind = kind;
    row[d].pad = 0;
    return true;
}

NpcId NpcPool::find_relation(NpcId id, RelKind kind, bool requireAlive) const {
    const auto* row = relations_if_present(id);
    if (!row) return kInvalidNpc;
    for (const Relationship& r : *row) {
        if (r.target == kInvalidNpc || r.kind != kind) continue;
        if (requireAlive && !alive(r.target)) continue;
        return r.target;
    }
    return kInvalidNpc;
}

std::uint32_t NpcPool::count_relations(NpcId id, RelKind kind,
                                       bool requireAlive) const {
    const auto* row = relations_if_present(id);
    if (!row) return 0u;
    std::uint32_t n = 0;
    for (const Relationship& r : *row) {
        if (r.target == kInvalidNpc || r.kind != kind) continue;
        if (requireAlive && !alive(r.target)) continue;
        ++n;
    }
    return n;
}

void NpcPool::set_name(NpcId id, const char* first, const char* last) {
    if (!valid(id)) return;
    // valid(id) means id < count_, so growing to count_ always covers the row.
    grow_column(name_, count_);
    grow_column(surname_, count_);
    constexpr std::size_t cap = static_cast<std::size_t>(kNameLen);
    auto copy = [](std::array<char, kNameLen>& dst, const char* src) {
        std::size_t n = 0;
        if (src) {
            for (; n + 1 < cap && src[n]; ++n) dst[n] = src[n];
        }
        for (std::size_t i = n; i < cap; ++i) dst[i] = '\0';
    };
    copy(name_[id], first);
    copy(surname_[id], last);
}

std::size_t NpcPool::resident_bytes() const {
    return column_bytes(flags_) + column_bytes(faction_) + column_bytes(hp_) +
           column_bytes(maxHp_) + column_bytes(floor_) + column_bytes(cx_) +
           column_bytes(cy_) + column_bytes(cz_) + column_bytes(heightMm_) +
           column_bytes(inv_) + column_bytes(needs_) + column_bytes(age_) +
           column_bytes(sex_) + column_bytes(rpg_) + column_bytes(account_) +
           column_bytes(name_) + column_bytes(surname_) + column_bytes(rel_) +
           column_bytes(gen_) + column_bytes(nextFree_);
}

namespace {

// Побайтно little-endian, без memcpy структур: паддинг и порядок байт хоста в сейв не попадут
void put_u8(std::vector<std::uint8_t>& o, std::uint8_t v) { o.push_back(v); }
void put_u16(std::vector<std::uint8_t>& o, std::uint16_t v) {
    o.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    o.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}
void put_u32(std::vector<std::uint8_t>& o, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        o.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
}
void put_i16(std::vector<std::uint8_t>& o, std::int16_t v) {
    put_u16(o, static_cast<std::uint16_t>(v));
}
void put_f32(std::vector<std::uint8_t>& o, float v) {
    std::uint32_t b = 0;
    std::memcpy(&b, &v, sizeof b);
    put_u32(o, b);
}

struct ByteReader {
    const std::uint8_t* p;
    std::size_t n;
    std::size_t at = 0;
    bool ok = true;
    std::uint8_t u8() {
        if (at >= n) { ok = false; return 0; }
        return p[at++];
    }
    std::uint16_t u16() {
        const std::uint32_t a = u8(), b = u8();
        return static_cast<std::uint16_t>(a | (b << 8));
    }
    std::uint32_t u32() {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(u8()) << (i * 8);
        return v;
    }
    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }
    float f32() {
        const std::uint32_t b = u32();
        float v = 0;
        std::memcpy(&v, &b, sizeof v);
        return v;
    }
};

inline constexpr std::size_t kRpgRowWire = 4 + 2 + 1 + 1 + kAttrCount + kPerkWords * 4;
static_assert(kRpgRowWire == 32);
inline constexpr std::size_t kPoolRowWire = (18 + kRpgRowWire + 4) + (6 * 4 + 1) + kInvSlots * (4 + 2 + 2);
inline constexpr std::size_t kPoolHeadWire = 4 + 4 + 1 + 1;

} // namespace

void NpcPool::save_rows(std::vector<std::uint8_t>& out) const {
    out.clear();
    const bool names = !name_.empty();
    out.reserve(kPoolHeadWire +
                static_cast<std::size_t>(count_) *
                    (kPoolRowWire + (names ? 2 * kNameLen : 0)));
    put_u32(out, count_);
    put_u32(out, recycled_);
    put_u8(out, recycle_ ? 1 : 0);
    put_u8(out, names ? 1 : 0);
    for (NpcId id = 0; id < count_; ++id) {
        // Embodiment is a property of a BODY, and bodies never survive a save.
        put_u8(out, flags_[id] & static_cast<std::uint8_t>(~NpcEmbodied));
        put_u16(out, faction_[id]);
        put_i16(out, hp_[id]);
        put_i16(out, maxHp_[id]);
        put_i16(out, floor_[id]);
        put_u8(out, cx_[id]);
        put_u8(out, cy_[id]);
        put_u8(out, cz_[id]);
        put_u16(out, heightMm_[id]);
        put_u8(out, id < age_.size() ? age_[id] : 0);
        put_u8(out, id < sex_.size() ? sex_[id] : SexUnset);
        const RpgStats rs = id < rpg_.size() ? rpg_[id] : RpgStats{};
        put_u32(out, rs.xp);
        put_u16(out, rs.psi);
        put_u8(out, rs.level);
        put_u8(out, rs.attrPoints);
        for (std::size_t a = 0; a < kAttrCount; ++a) put_u8(out, rs.attr[a]);
        for (const std::uint32_t w : rs.perks) put_u32(out, w);
        put_u16(out, id < gen_.size() ? gen_[id] : 0);
        put_u32(out, static_cast<std::uint32_t>(id < account_.size() ? account_[id] : 0));
        const Needs& nd = needs_[id];
        put_f32(out, nd.food);
        put_f32(out, nd.water);
        put_f32(out, nd.sleep);
        put_f32(out, nd.pee);
        put_f32(out, nd.poo);
        put_f32(out, nd.hpDebt);
        put_u8(out, nd.seeded);
        const Inventory& inv = inv_[id];
        for (int s = 0; s < kInvSlots; ++s) {
            put_u32(out, item_bits(inv.slots[s].item));
            put_u16(out, inv.slots[s].count);
            put_u16(out, inv.slots[s].charge);
        }
        if (names) {
            for (char c : name_[id])
                put_u8(out, static_cast<std::uint8_t>(c));
            for (char c : surname_[id])
                put_u8(out, static_cast<std::uint8_t>(c));
        }
    }
}

bool NpcPool::load_rows(const std::uint8_t* bytes, std::size_t n) {
    if (!bytes || n < kPoolHeadWire) return false;
    if (count_ != 0) return false; // contract: a freshly init()ed pool
    ByteReader r{bytes, n};
    const std::uint32_t count = r.u32();
    const std::uint32_t recycled = r.u32();
    const bool recycle = r.u8() != 0;
    const bool names = r.u8() != 0;
    if (count > kNpcPoolSize) return false;
    const std::size_t want =
        kPoolHeadWire + static_cast<std::size_t>(count) *
                            (kPoolRowWire + (names ? 2 * kNameLen : 0));
    if (n != want) return false;

    count_ = count;
    grow_live_columns(count_);
    if (names) {
        grow_column(name_, count_);
        grow_column(surname_, count_);
    }
    alive_ = 0;
    recycled_ = recycled;
    for (NpcId id = 0; id < count_; ++id) {
        const std::uint8_t fl =
            r.u8() & static_cast<std::uint8_t>(~NpcEmbodied);
        flags_[id] = fl;
        faction_[id] = r.u16();
        hp_[id] = r.i16();
        maxHp_[id] = r.i16();
        const std::int16_t label = r.i16();
        cx_[id] = r.u8();
        cy_[id] = r.u8();
        cz_[id] = r.u8();
        heightMm_[id] = r.u16();
        age_[id] = r.u8();
        sex_[id] = r.u8();
        RpgStats& rs = rpg_[id];
        rs.xp = r.u32();
        rs.psi = r.u16();
        rs.level = r.u8();
        rs.attrPoints = r.u8();
        for (std::size_t a = 0; a < kAttrCount; ++a) rs.attr[a] = r.u8();
        for (std::uint32_t& w : rs.perks) w = r.u32();
        gen_[id] = r.u16();
        account_[id] = static_cast<std::int32_t>(r.u32());
        Needs& nd = needs_[id];
        nd.food = r.f32();
        nd.water = r.f32();
        nd.sleep = r.f32();
        nd.pee = r.f32();
        nd.poo = r.f32();
        nd.hpDebt = r.f32();
        nd.seeded = r.u8();
        Inventory& inv = inv_[id];
        for (int s = 0; s < kInvSlots; ++s) {
            inv.slots[s].item = static_cast<ItemId>(r.u32());
            inv.slots[s].count = r.u16();
            inv.slots[s].charge = r.u16();
        }
        if (names) {
            for (char& c : name_[id]) c = static_cast<char>(r.u8());
            for (char& c : surname_[id]) c = static_cast<char>(r.u8());
        }
        if (fl & NpcAlive) {
            ++alive_;
            const std::size_t slot = bucket_slot(label);
            if (slot < kInvalidBucketSlot) {
                std::vector<NpcId>& b = floorBuckets_[slot];
                slotInBucket_[id] = static_cast<std::uint32_t>(b.size());
                b.push_back(id);
            }
            floor_[id] = label;
        } else {
            floor_[id] = label;
        }
    }
    if (!r.ok || r.at != n) return false;
    // Re-arm recycling THROUGH the public path: the OFF->ON transition is what
    // rebuilds the free list from the alive bits, per its own contract.
    if (recycle) set_recycling(true);
    return true;
}

} // namespace giga::game
