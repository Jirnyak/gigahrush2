#include "game/npc_pool.h"

#include "game/floor_registry.h"
#include "game/npc_pool_wire.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace giga::game {

template <class F>
void NpcPool::for_each_column(F&& f) {
    f(flags_);
    f(faction_);
    f(brain_);
    f(hp_);
    f(floor_);
    f(cx_);
    f(cy_);
    f(cz_);
    f(heightMm_);
    f(age_);
    f(sex_);
    f(look_);
    f(rpg_);
    f(account_);
    f(name_);
    f(surname_);
    f(rel_);
    f(inv_);
    f(needs_);
    f(idSlot_);
    f(gen_);
    f(nextFree_);
    f(slotInBucket_);
}

void NpcPool::init() {
    if (!block_) {
        std::size_t bytes = 0;
        for_each_column([&]<class T>(NpcColumn<T>&) { bytes += sizeof(T) * kNpcPoolSize; });
        block_.reset(std::calloc(bytes, 1));
        if (!block_) std::abort();
        std::byte* at = static_cast<std::byte*>(block_.get());
        for_each_column([&]<class T>(NpcColumn<T>& col) {
            col.rows = reinterpret_cast<T*>(at);
            at += sizeof(T) * kNpcPoolSize;
        });
        std::fill_n(idSlot_.rows, kNpcPoolSize, kInvalidHotSlot);
    } else {
        for_each_column([&]<class T>(NpcColumn<T>& col) {
            std::memset(static_cast<void*>(col.rows), 0, sizeof(T) * count_);
        });
        std::fill_n(idSlot_.rows, count_, kInvalidHotSlot);
    }
    named_ = false;
    related_ = false;

    // Горячая арена — ОДИН платёж при загрузке игры, дальше только переписывание
    arenaInv_.assign(kHotSlots, Inventory{});
    arenaNeeds_.assign(kHotSlots, Needs{});
    arenaRel_.assign(kHotSlots, std::array<Relationship, kRelSlots>{});
    arenaName_.assign(kHotSlots, std::array<char, kNameLen>{});
    arenaSurname_.assign(kHotSlots, std::array<char, kNameLen>{});
    slotId_.assign(kHotSlots, kInvalidNpc);
    arenaFree_.clear();
    arenaFree_.reserve(kHotSlots);
    for (std::uint32_t s = kHotSlots; s-- > 0;) arenaFree_.push_back(s);
    arenaUsed_ = 0;

    count_ = 0;
    alive_ = 0;
    freeHead_ = kInvalidNpc;
    freeTail_ = kInvalidNpc;
    freeCount_ = 0;
    recycled_ = 0;

    floorBuckets_.assign(static_cast<std::size_t>(kFloorSlots),
                         std::vector<NpcId>{});
    floorFaction_ = {};
}

// ---- Горячая арена: шов воплощения ([npcs.md]) ----

void NpcPool::arena_fold_back(NpcId id) {
    if (!valid(id)) return;
    const std::uint32_t s = idSlot_[id];
    if (s == kInvalidHotSlot) return; // уже холодный — тихий no-op
    inv_[id] = arenaInv_[s];
    needs_[id] = arenaNeeds_[s];
    rel_[id] = arenaRel_[s];
    name_[id] = arenaName_[s];
    surname_[id] = arenaSurname_[s];
    slotId_[s] = kInvalidNpc;
    idSlot_[id] = kInvalidHotSlot;
    arenaFree_.push_back(s);
    --arenaUsed_;
}

void NpcPool::arena_fold_all() {
    for (std::uint32_t s = 0; s < kHotSlots; ++s)
        if (slotId_[s] != kInvalidNpc) arena_fold_back(slotId_[s]);
}

bool NpcPool::arena_bind(NpcId id) {
    if (!valid(id)) return false;
    if (idSlot_[id] != kInvalidHotSlot) return true; // уже связан
    if (arenaFree_.empty()) return false; // бюджет воплощения исчерпан — отказ, не аллокация
    named_ = true;
    related_ = true;
    const std::uint32_t s = arenaFree_.back();
    arenaFree_.pop_back();
    arenaInv_[s] = inv_[id];
    arenaNeeds_[s] = needs_[id];
    arenaRel_[s] = rel_[id];
    arenaName_[s] = name_[id];
    arenaSurname_[s] = surname_[id];
    slotId_[s] = id;
    idSlot_[id] = s;
    ++arenaUsed_;
    return true;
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
    nextFree_[id] = kInvalidNpc;
    if (freeTail_ == kInvalidNpc) freeHead_ = id;
    else                         nextFree_[freeTail_] = id;
    freeTail_ = id;
    ++freeCount_;
}

NpcId NpcPool::pop_free() {
    if (freeCount_ == 0u) return kInvalidNpc;
    const NpcId id = freeHead_;
    freeHead_ = nextFree_[id];
    if (freeHead_ == kInvalidNpc) freeTail_ = kInvalidNpc;
    nextFree_[id] = kInvalidNpc;
    --freeCount_;
    return id;
}

void NpcPool::reset_row(NpcId id) {
    if (floor_[id] != kNoFloorLabel) set_floor(id, kNoFloorLabel);
    slotInBucket_[id] = 0u;

    // Переработка стирает строку: горячий слот освобождается БЕЗ write-back
    const std::uint32_t hs = idSlot_[id];
    if (hs != kInvalidHotSlot) {
        slotId_[hs] = kInvalidNpc;
        idSlot_[id] = kInvalidHotSlot;
        arenaFree_.push_back(hs);
        --arenaUsed_;
    }

    flags_[id] = 0;
    faction_[id] = 0;
    brain_[id] = 0;
    hp_[id] = 0;
    cx_[id] = 0;
    cy_[id] = 0;
    cz_[id] = 0;
    heightMm_[id] = 0;
    inv_[id] = Inventory{};
    needs_[id] = Needs{};
    age_[id] = 0;
    sex_[id] = SexUnset;
    look_[id] = 0;
    rpg_[id] = RpgStats{};
    account_[id] = 0;
    name_[id].fill('\0');
    surname_[id].fill('\0');
    rel_[id].fill(Relationship{});
}

NpcId NpcPool::spawn() {
    if (!block_) init();
    if (recycle_ && freeCount_ != 0u) {
        const NpcId id = pop_free();
        ++recycled_;
        reset_row(id);
        flags_[id] = NpcAlive;
        ++alive_;
        floor_[id] = kNoFloorLabel;
        look_[id] = id;
        return id;
    }

    if (count_ >= kNpcPoolSize) return kInvalidNpc;
    NpcId id = count_++;
    rpg_[id] = RpgStats{};
    inv_[id] = Inventory{};
    rel_[id].fill(Relationship{});
    flags_[id] = NpcAlive;
    ++alive_;
    // Нулевой хвост читался бы этажом 0 — настоящим; до set_floor() запись ни на каком этаже
    floor_[id] = kNoFloorLabel;
    look_[id] = id;
    return id;
}

void NpcPool::kill(NpcId id) {
    if (!valid(id)) return;
    // Повторное убийство дважды уменьшило бы alive_ и дважды поставило слот в очередь
    if (!(flags_[id] & NpcAlive)) return;
    tally(id, -1);
    // NpcPlayer снимается и тут: смерть идёт мимо fold_back, иначе мёртвый остался бы «игроком»
    flags_[id] &=
        static_cast<std::uint8_t>(~(NpcAlive | NpcEmbodied | NpcPlayer));
    --alive_;
    // ...and a corpse is on no floor: drop it from its bucket so a floor roster stays a
    // clean list of the living, which is what streaming enumerates.
    set_floor(id, kNoFloorLabel);

    const std::uint16_t next = static_cast<std::uint16_t>(gen_[id] + 1u);
    gen_[id] = next >= kInvalidGen ? static_cast<std::uint16_t>(0) : next;

    if (recycle_) push_free(id);
}

void NpcPool::set_floor(NpcId id, std::int16_t label) {
    if (!valid(id)) return;
    const std::int16_t old = floor_[id];
    if (old == label) return;
    tally(id, -1);

    const std::size_t oldSlot = bucket_slot(old);
    if (oldSlot < kInvalidBucketSlot) {
        std::vector<NpcId>& b = floorBuckets_[oldSlot];
        const std::uint32_t sl = slotInBucket_[id];
        if (sl < b.size() && b[sl] == id) {
            const NpcId moved = b.back();
            b[sl] = moved;
            slotInBucket_[moved] = sl;
            b.pop_back();
        }
    }

    floor_[id] = label;
    tally(id, +1);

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
    const std::uint32_t s = idSlot_[id];
    return s != kInvalidHotSlot ? arenaRel_[s] : rel_[id];
}

const std::array<Relationship, kRelSlots>* NpcPool::relations_if_present(
    NpcId id) const {
    if (!valid(id)) return nullptr;
    const std::uint32_t s = idSlot_[id];
    return s != kInvalidHotSlot ? &arenaRel_[s] : &rel_[id];
}

bool NpcPool::set_relation(NpcId a, NpcId b, std::int16_t affinity,
                           RelKind kind) {
    if (!valid(a) || !valid(b) || a == b) return false;
    related_ = true;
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

void NpcPool::set_name(NpcId id, const char* first, const char* last) {
    if (!valid(id)) return;
    named_ = true;
    const std::uint32_t s = idSlot_[id];
    constexpr std::size_t cap = static_cast<std::size_t>(kNameLen);
    auto copy = [](std::array<char, kNameLen>& dst, const char* src) {
        std::size_t n = 0;
        if (src) {
            for (; n + 1 < cap && src[n]; ++n) dst[n] = src[n];
        }
        for (std::size_t i = n; i < cap; ++i) dst[i] = '\0';
    };
    if (s != kInvalidHotSlot) {
        copy(arenaName_[s], first);
        copy(arenaSurname_[s], last);
        return;
    }
    copy(name_[id], first);
    copy(surname_[id], last);
}

const std::array<char, kNameLen>& NpcPool::name(NpcId id) const {
    const std::uint32_t s = idSlot_[id];
    return s != kInvalidHotSlot ? arenaName_[s] : name_[id];
}

const std::array<char, kNameLen>& NpcPool::surname(NpcId id) const {
    const std::uint32_t s = idSlot_[id];
    return s != kInvalidHotSlot ? arenaSurname_[s] : surname_[id];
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

} // namespace

// ---- Сейв v53 ([npcs.md]): needs — u16-фикспоинт (kNeedsWire = 15), maxHp с провода снесён,
// rel_ едет presence-битмапом. Сейв читает те же аксессоры: горячая строка — из арены, холодная — из столбца.

void NpcPool::save_rows(std::vector<std::uint8_t>& out) const {
    out.clear();
    const bool names = has_names();
    const bool relations = related_ && count_ != 0u;
    const std::size_t bitmapBytes =
        relations ? (static_cast<std::size_t>(count_) + 7) / 8 : 0;
    const std::size_t relBlocks = relations ? count_ : 0u;

    out.reserve(kPoolHeadWire + bitmapBytes +
                static_cast<std::size_t>(count_) *
                    (kPoolRowWire + (names ? kPoolNamesTailWire : 0)) +
                relBlocks * kRelRowBlockWire);
    put_u32(out, count_);
    put_u32(out, recycled_);
    put_u8(out, recycle_ ? 1 : 0);
    std::uint8_t colFlags = 0;
    if (names) colFlags |= kPoolFlagNames;
    if (relations) colFlags |= kPoolFlagRelations;
    put_u8(out, colFlags);
    if (relations) {
        for (std::size_t b = 0; b < bitmapBytes; ++b) {
            std::uint8_t byte = 0;
            for (int bit = 0; bit < 8; ++bit) {
                const NpcId i = static_cast<NpcId>(b * 8 + bit);
                if (i < count_) byte |= static_cast<std::uint8_t>(1u << bit);
            }
            put_u8(out, byte);
        }
    }
    for (NpcId id = 0; id < count_; ++id) {
        // Embodiment is a property of a BODY, and bodies never survive a save.
        put_u8(out, flags_[id] & static_cast<std::uint8_t>(~NpcEmbodied));
        put_u16(out, faction_[id]);
        put_u8(out, brain_[id]);
        put_i16(out, hp_[id]);
        put_i16(out, floor_[id]);
        put_u8(out, cx_[id]);
        put_u8(out, cy_[id]);
        put_u8(out, cz_[id]);
        put_u16(out, heightMm_[id]);
        put_u8(out, age_[id]);
        put_u8(out, sex_[id]);
        put_u32(out, look_[id]);
        const RpgStats& rs = rpg_[id];
        put_u32(out, rs.xp);
        put_u16(out, rs.psi);
        put_u8(out, rs.level);
        put_u8(out, rs.attrPoints);
        for (std::size_t a = 0; a < kAttrCount; ++a) put_u8(out, rs.attr[a]);
        for (const std::uint32_t w : rs.perks) put_u32(out, w);
        put_u16(out, gen_[id]);
        put_u32(out, static_cast<std::uint32_t>(account_[id]));
        const Needs& nd = hot_or_cold_needs(id);
        put_u16(out, nd.food.raw);
        put_u16(out, nd.water.raw);
        put_u16(out, nd.sleep.raw);
        put_u16(out, nd.pee.raw);
        put_u16(out, nd.poo.raw);
        put_u16(out, nd.hpDebt.raw);
        put_u8(out, nd.seeded);
        put_u8(out, 0); // запасной: до kNeedsWire = 15
        put_u8(out, 0);
        const Inventory& inv = hot_or_cold_inv(id);
        for (int s = 0; s < kInvSlots; ++s) {
            put_u32(out, item_bits(inv.slots[s].item));
            put_u16(out, inv.slots[s].count);
            put_u16(out, inv.slots[s].charge);
        }
        if (names) {
            for (char c : name(id)) put_u8(out, static_cast<std::uint8_t>(c));
            for (char c : surname(id)) put_u8(out, static_cast<std::uint8_t>(c));
        }
        if (relations) {
            for (const Relationship& edge : *relations_if_present(id)) {
                put_u32(out, edge.target);
                put_i16(out, edge.affinity);
                put_u8(out, static_cast<std::uint8_t>(edge.kind));
            }
        }
    }
}

bool NpcPool::load_rows(const std::uint8_t* bytes, std::size_t n) {
    if (!bytes || n < kPoolHeadWire) return false;
    if (count_ != 0) return false;
    if (!block_) init();
    ByteReader r{bytes, n};
    const std::uint32_t count = r.u32();
    const std::uint32_t recycled = r.u32();
    const bool recycle = r.u8() != 0;
    const std::uint8_t colFlags = r.u8();
    const bool names = (colFlags & kPoolFlagNames) != 0;
    const bool hasRel = (colFlags & kPoolFlagRelations) != 0;
    if (count > kNpcPoolSize) return false;
    const std::size_t bitmapBytes =
        hasRel ? (static_cast<std::size_t>(count) + 7) / 8 : 0;
    // Точный размер сверяется ДО чтения тел: битмап уже лежит за шапкой
    std::size_t relBlocks = 0;
    for (std::size_t b = 0; b < bitmapBytes; ++b)
        relBlocks += static_cast<std::size_t>(
            std::popcount(bytes[kPoolHeadWire + b]));
    const std::size_t want = kPoolHeadWire + bitmapBytes +
                             static_cast<std::size_t>(count) *
                                 (kPoolRowWire +
                                  (names ? kPoolNamesTailWire : 0)) +
                             relBlocks * kRelRowBlockWire;
    if (n != want) return false;
    for (std::size_t b = 0; b < bitmapBytes; ++b) r.u8(); // битмап — тоже провод

    count_ = count;
    named_ = names && count_ != 0u;
    related_ = relBlocks != 0u;
    alive_ = 0;
    recycled_ = recycled;
    for (NpcId id = 0; id < count_; ++id) {
        const std::uint8_t rawFl = r.u8();
        const std::uint8_t fl =
            (rawFl & static_cast<std::uint8_t>(~NpcEmbodied)) &
            ((rawFl & NpcAlive) != 0 ? static_cast<std::uint8_t>(0xFFu)
                                     : static_cast<std::uint8_t>(~NpcPlayer));
        flags_[id] = fl;
        faction_[id] = r.u16();
        brain_[id] = r.u8();
        hp_[id] = r.i16();
        const std::int16_t label = r.i16();
        cx_[id] = r.u8();
        cy_[id] = r.u8();
        cz_[id] = r.u8();
        heightMm_[id] = r.u16();
        age_[id] = r.u8();
        sex_[id] = r.u8();
        look_[id] = r.u32();
        RpgStats& rs = rpg_[id];
        rs.xp = r.u32();
        rs.psi = r.u16();
        rs.level = r.u8();
        rs.attrPoints = r.u8();
        for (std::size_t a = 0; a < kAttrCount; ++a) rs.attr[a] = r.u8();
        for (std::uint32_t& w : rs.perks) w = r.u32();
        gen_[id] = r.u16();
        account_[id] = static_cast<std::int32_t>(r.u32());
        Needs& nd = needs(id);
        nd.food.raw = r.u16();
        nd.water.raw = r.u16();
        nd.sleep.raw = r.u16();
        nd.pee.raw = r.u16();
        nd.poo.raw = r.u16();
        nd.hpDebt.raw = r.u16();
        nd.seeded = r.u8();
        r.u8(); // запасные байты v53
        r.u8();
        Inventory& inv = inventory(id);
        for (int s = 0; s < kInvSlots; ++s) {
            inv.slots[s].item = static_cast<ItemId>(r.u32());
            inv.slots[s].count = r.u16();
            inv.slots[s].charge = r.u16();
        }
        if (names) {
            for (char& c : name_[id]) c = static_cast<char>(r.u8());
            for (char& c : surname_[id]) c = static_cast<char>(r.u8());
            name_[id][kNameLen - 1] = '\0';
            surname_[id][kNameLen - 1] = '\0';
        }
        std::array<Relationship, kRelSlots>& rel = relations(id);
        if (hasRel && ((bytes[kPoolHeadWire + (id >> 3)] >> (id & 7)) & 1u)) {
            for (Relationship& edge : rel) {
                edge.target = r.u32();
                edge.affinity = r.i16();
                edge.kind = static_cast<RelKind>(r.u8());
                edge.pad = 0;
            }
        } else {
            rel.fill(Relationship{});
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
            tally(id, +1);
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
