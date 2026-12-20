#include "game/npc_pool.h"

#include "game/floor_registry.h"
#include "game/persona_table.h"

#include <cstring>

namespace giga::game {

namespace {

constexpr NpcId kFixedRecords = static_cast<NpcId>(kPersonaCount);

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
    } else {
        for_each_column([&]<class T>(NpcColumn<T>& col) {
            std::memset(static_cast<void*>(col.rows), 0, sizeof(T) * count_);
        });
    }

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
    for (NpcId id = kFixedRecords; id < count_; ++id) {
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
    worn_[id] = Equipped{};
    effects_[id] = EffectSlots{};
    words_[id] = BrainWords{};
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
    if (count_ >= kNpcPoolSize) {
        if (!recycle_ || freeCount_ == 0u) return kInvalidNpc;
        const NpcId id = pop_free();
        ++recycled_;
        reset_row(id);
        flags_[id] = NpcAlive;
        ++alive_;
        floor_[id] = kNoFloorLabel;
        look_[id] = id;
        return id;
    }

    NpcId id = count_++;
    rpg_[id] = RpgStats{};
    inv_[id] = Inventory{};
    worn_[id] = Equipped{};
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

    if (recycle_ && id >= kFixedRecords) push_free(id);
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

const std::array<Relationship, kRelSlots>* NpcPool::relations_if_present(
    NpcId id) const {
    return valid(id) ? &rel_[id] : nullptr;
}

bool NpcPool::set_relation(NpcId a, NpcId b, std::int16_t affinity,
                           RelKind kind, std::uint8_t days) {
    if (!valid(a) || !valid(b) || a == b) return false;
    auto& row = rel_[a];
    int freeSlot = -1;
    int reclaimSlot = -1;
    for (int i = 0; i < kRelSlots; ++i) {
        const std::size_t si = static_cast<std::size_t>(i);
        if (row[si].target == b) {
            row[si].affinity = affinity;
            if (kind != RelKind::None) row[si].kind = kind;
            row[si].days = days;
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
    row[d].days = days;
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

const std::array<char, kNameLen>& NpcPool::name(NpcId id) const { return name_[id]; }

const std::array<char, kNameLen>& NpcPool::surname(NpcId id) const { return surname_[id]; }

} // namespace giga::game
