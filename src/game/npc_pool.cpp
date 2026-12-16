#include "game/npc_pool.h"

#include "game/floor_registry.h"
#include "game/npc_pool_wire.h"

#include <bit>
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
    brain_.assign(kNpcPoolSize, 0);
    hp_.assign(kNpcPoolSize, 0);
    floor_.assign(kNpcPoolSize, 0);
    cx_.assign(kNpcPoolSize, 0);
    cy_.assign(kNpcPoolSize, 0);
    cz_.assign(kNpcPoolSize, 0);
    heightMm_.assign(kNpcPoolSize, 0);

    drop_column(age_);
    drop_column(sex_);
    drop_column(rpg_);
    drop_column(account_);

    // DEMAND-чанки: «никогда не освобождать, кроме init()» — здесь единственная
    // точка массового освобождения (лоад сейва идёт через init())
    name_.clear();
    surname_.clear();
    rel_.clear();
    inv_.clear();
    needs_.clear();

    // Горячая арена — ОДИН платёж при загрузке игры, дальше только переписывание
    arenaInv_.assign(kHotSlots, Inventory{});
    arenaNeeds_.assign(kHotSlots, Needs{});
    arenaRel_.assign(kHotSlots, std::array<Relationship, kRelSlots>{});
    arenaName_.assign(kHotSlots, std::array<char, kNameLen>{});
    arenaSurname_.assign(kHotSlots, std::array<char, kNameLen>{});
    slotId_.assign(kHotSlots, kInvalidNpc);
    idSlot_.assign(kNpcPoolSize, kInvalidHotSlot);
    arenaFree_.clear();
    arenaFree_.reserve(kHotSlots);
    for (std::uint32_t s = kHotSlots; s-- > 0;) arenaFree_.push_back(s);
    arenaUsed_ = 0;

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
    if (!nextFree_.empty()) grow_column(nextFree_, rows);
}

// ---- Горячая арена: шов воплощения ([npcs.md]) ----

void NpcPool::arena_fold_back(NpcId id) {
    if (!valid(id)) return;
    const std::uint32_t s = idSlot_[id];
    if (s == kInvalidHotSlot) return; // уже холодный — тихий no-op
    // Переписывание в живой чанк, не аллокация: arena_bind гарантирует,
    // что чанки связанной строки живы к моменту fold_back
    inv_.at(id) = arenaInv_[s];
    needs_.at(id) = arenaNeeds_[s];
    rel_.at(id) = arenaRel_[s];
    name_.at(id) = arenaName_[s];
    surname_.at(id) = arenaSurname_[s];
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
    // Подстраховка: чанки строки живы к fold_back (первое касание — при связывании)
    inv_.at(id);
    needs_.at(id);
    rel_.at(id);
    name_.at(id);
    surname_.at(id);
    const std::uint32_t s = arenaFree_.back();
    arenaFree_.pop_back();
    // Холодная строка → арена: у отсутствующего чанка строка честно равна T{}
    if (const Inventory* row = inv_.peek(id)) arenaInv_[s] = *row;
    else arenaInv_[s] = Inventory{};
    if (const Needs* row = needs_.peek(id)) arenaNeeds_[s] = *row;
    else arenaNeeds_[s] = Needs{};
    if (const auto* row = rel_.peek(id)) arenaRel_[s] = *row;
    else arenaRel_[s] = {};
    if (const auto* row = name_.peek(id)) arenaName_[s] = *row;
    else arenaName_[s] = {};
    if (const auto* row = surname_.peek(id)) arenaSurname_[s] = *row;
    else arenaSurname_[s] = {};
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
    grow_column(nextFree_, count_ ? count_ : 1u);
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
    inv_.at(id) = Inventory{};
    needs_.at(id) = Needs{};

    if (id < age_.size()) age_[id] = 0;
    if (id < sex_.size()) sex_[id] = SexUnset;
    if (id < rpg_.size()) rpg_[id] = RpgStats{};
    if (id < account_.size()) account_[id] = 0;

    // Чистим только живые чанки: reset не касается строк, которых никто не трогал
    if (auto* row = name_.peek(id)) row->fill('\0');
    if (auto* row = surname_.peek(id)) row->fill('\0');
    if (auto* row = rel_.peek(id)) {
        for (Relationship& r : *row) r = Relationship{};
    }
}

NpcId NpcPool::spawn() {
    if (flags_.size() != kNpcPoolSize) init();
    if (recycle_ && freeCount_ != 0u) {
        const NpcId id = pop_free();
        ++recycled_;
        reset_row(id);
        flags_[id] = NpcAlive;
        ++alive_;
        floor_[id] = kNoFloorLabel;
        return id;
    }

    if (count_ >= kNpcPoolSize) return kInvalidNpc;
    NpcId id = count_++;
    grow_live_columns(count_);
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
    return s != kInvalidHotSlot ? arenaRel_[s] : rel_.at(id);
}

const std::array<Relationship, kRelSlots>* NpcPool::relations_if_present(
    NpcId id) const {
    const std::uint32_t s = idSlot_[id];
    if (s != kInvalidHotSlot) return &arenaRel_[s];
    return rel_.peek(id);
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
    copy(name_.at(id), first);
    copy(surname_.at(id), last);
}

const std::array<char, kNameLen>& NpcPool::name(NpcId id) const {
    const std::uint32_t s = idSlot_[id];
    if (s != kInvalidHotSlot) return arenaName_[s];
    const auto* row = name_.peek(id);
    return row != nullptr ? *row : kBlankName;
}

const std::array<char, kNameLen>& NpcPool::surname(NpcId id) const {
    const std::uint32_t s = idSlot_[id];
    if (s != kInvalidHotSlot) return arenaSurname_[s];
    const auto* row = surname_.peek(id);
    return row != nullptr ? *row : kBlankName;
}

std::size_t NpcPool::resident_bytes() const {
    // Малые EAGER-колонки + LIVE + чанки + арена + таблицы соответствия;
    // slotInBucket_ и корзины этажей считаются честно (аудит §3.6)
    std::size_t buckets = 0;
    for (const std::vector<NpcId>& b : floorBuckets_)
        buckets += b.capacity() * sizeof(NpcId);
    return column_bytes(flags_) + column_bytes(faction_) + column_bytes(hp_) +
           column_bytes(floor_) + column_bytes(cx_) +
           column_bytes(cy_) + column_bytes(cz_) + column_bytes(heightMm_) +
           column_bytes(age_) + column_bytes(sex_) + column_bytes(rpg_) +
           column_bytes(account_) + column_bytes(gen_) +
           column_bytes(nextFree_) + column_bytes(slotInBucket_) + buckets +
           name_.resident_bytes() + surname_.resident_bytes() +
           rel_.resident_bytes() + inv_.resident_bytes() +
           needs_.resident_bytes() +
           arenaInv_.capacity() * sizeof(Inventory) +
           arenaNeeds_.capacity() * sizeof(Needs) +
           arenaRel_.capacity() * sizeof(std::array<Relationship, kRelSlots>) +
           (arenaName_.capacity() + arenaSurname_.capacity()) * kNameLen +
           slotId_.capacity() * sizeof(NpcId) +
           idSlot_.capacity() * sizeof(std::uint32_t) +
           arenaFree_.capacity() * sizeof(std::uint32_t);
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

// ---- Сейв v53 ([npcs.md]): needs — u16-фикспоинт (kNeedsWire = 15), maxHp со
// провода снесён (вычисляется на чтении из rpg_), rel_ едет presence-битмапом.
// Сейв читает через те же аксессоры, что и игра: связанная (горячая) строка —
// из арены, холодная — из чанка.

void NpcPool::save_rows(std::vector<std::uint8_t>& out) const {
    out.clear();
    const bool names = has_names();
    auto row_has_rel = [&](NpcId id) {
        return idSlot_[id] != kInvalidHotSlot || rel_.peek(id) != nullptr;
    };
    bool relations = false;
    for (NpcId id = 0; id < count_ && !relations; ++id)
        relations = row_has_rel(id);
    const std::size_t bitmapBytes =
        relations ? (static_cast<std::size_t>(count_) + 7) / 8 : 0;
    std::size_t relBlocks = 0;
    for (NpcId id = 0; relations && id < count_; ++id)
        if (row_has_rel(id)) ++relBlocks;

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
                if (i < count_ && row_has_rel(i))
                    byte |= static_cast<std::uint8_t>(1u << bit);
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
        if (relations && row_has_rel(id)) {
            const auto* rel = relations_if_present(id);
            for (const Relationship& edge : *rel) {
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
    if (flags_.size() != kNpcPoolSize) init();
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
    grow_live_columns(count_);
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
        RpgStats& rs = rpg_[id];
        rs.xp = r.u32();
        rs.psi = r.u16();
        rs.level = r.u8();
        rs.attrPoints = r.u8();
        for (std::size_t a = 0; a < kAttrCount; ++a) rs.attr[a] = r.u8();
        for (std::uint32_t& w : rs.perks) w = r.u32();
        gen_[id] = r.u16();
        account_[id] = static_cast<std::int32_t>(r.u32());
        Needs& nd = needs(id); // лоад холодный: чанк выделяется касанием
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
            for (char& c : name_.at(id)) c = static_cast<char>(r.u8());
            for (char& c : surname_.at(id)) c = static_cast<char>(r.u8());
            name_.at(id)[kNameLen - 1] = '\0';
            surname_.at(id)[kNameLen - 1] = '\0';
        }
        if (hasRel && ((bytes[kPoolHeadWire + (id >> 3)] >> (id & 7)) & 1u)) {
            std::array<Relationship, kRelSlots>& rel = relations(id);
            for (Relationship& edge : rel) {
                edge.target = r.u32();
                edge.affinity = r.i16();
                edge.kind = static_cast<RelKind>(r.u8());
                edge.pad = 0;
            }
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
