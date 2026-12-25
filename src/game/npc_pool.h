#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <type_traits>
#include <vector>

#include "game/inventory.h"
#include "game/brain_table.h"
#include "game/brain_words.h"
#include "game/effect_slots.h"
#include "game/equip.h"
#include "game/object_ref.h"
#include "game/faction.h"
#include "game/rpg.h"
#include "game/floor_registry.h"

namespace giga::game {

inline constexpr std::uint32_t kNpcPoolBits = 20;
inline constexpr std::uint32_t kNpcPoolSize = 1u << kNpcPoolBits;
inline constexpr std::uint32_t kNpcIdMask = kNpcPoolSize - 1;

inline constexpr std::uint32_t kNpcGenBits = 32u - kNpcPoolBits;
inline constexpr std::uint32_t kNpcGenMask = (1u << kNpcGenBits) - 1u;
inline constexpr std::uint16_t kInvalidGen = static_cast<std::uint16_t>(kNpcGenMask);

inline constexpr NpcHandle npc_handle(NpcId id, std::uint16_t gen) {
    return (static_cast<NpcHandle>(gen & kNpcGenMask) << kNpcPoolBits) |
           (id & kNpcIdMask);
}
inline constexpr NpcId npc_handle_id(NpcHandle h) { return h & kNpcIdMask; }
inline constexpr std::uint16_t npc_handle_gen(NpcHandle h) {
    return static_cast<std::uint16_t>((h >> kNpcPoolBits) & kNpcGenMask);
}
static_assert(static_cast<std::uint8_t>(kPersonKind) == 0u, "обнулённая запись — человек");
static_assert(npc_handle(kNpcPoolSize - 1u, kInvalidGen) == kInvalidHandle,
              "kInvalidHandle must be the one packing the live counter never mints, "
              "which is what makes 0xFFF a reserved generation and not a usable one");

constexpr ObjectRef record_ref(NpcHandle h) {
    return h == kInvalidHandle ? ObjectRef{} : ObjectRef{ObjectKind::Record, {}, 0, h};
}
constexpr NpcHandle record_of(const ObjectRef& o) {
    return o.kind == ObjectKind::Record ? o.id : kInvalidHandle;
}
static_assert(record_of(record_ref(kInvalidHandle)) == kInvalidHandle);

// INT16_MIN, не 0xFFFF: метки знаковые, а −1 — законный этаж
inline constexpr std::int16_t kNoFloorLabel = -32768;

inline constexpr int kNameLen = 24;
inline constexpr int kRelSlots = 16;

enum class RelKind : std::uint8_t {
    None = 0,
    Spouse = 2,
    Parent = 3,
    Child = 4,
    Sibling = 5,
};

struct Relationship {
    NpcId target = kInvalidNpc;
    // сколько target должен хозяину ряда, в единицах стоимости: цена тела и вещи — u32
    std::uint32_t debt = 0;
    std::int16_t affinity = 0;
    // падение за неоплаченный вред, u8: глубже размаха шкалы −127…127 упасть нельзя
    std::uint8_t fallen = 0;
    RelKind kind = RelKind::None;
};
static_assert(sizeof(Relationship) == 12, "Relationship must stay a tight 12-byte edge");
static_assert(alignof(Relationship) == 4);

// личное число перебивает фракционное; снимок фракционного в месте не хранят — он застыл бы
inline int rel_number(const Relationship& r, int faction) {
    return (r.affinity != 0 ? r.affinity : faction) - r.fallen;
}

// выплата возвращает упавшее долей погашенного; место, где не осталось ничего, свободно
inline std::uint32_t rel_repay(Relationship& r, std::uint32_t value) {
    const std::uint32_t paid = value < r.debt ? value : r.debt;
    if (paid == 0u) return 0u;
    const int back = static_cast<int>(std::uint64_t{r.fallen} * paid / r.debt);
    r.debt -= paid;
    r.fallen = static_cast<std::uint8_t>(r.fallen - back);
    if (r.debt == 0u && r.fallen == 0u && r.affinity == 0 && r.kind == RelKind::None)
        r = Relationship{};
    return paid;
}

// Масштаб фикспоинта: 65535 = 100% = kNeedMax (demand.h static_assert ниже)
inline constexpr std::uint32_t kNeedsFixedMax = 65535;
inline constexpr float kNeedsBarFull = 100.0f;

// Детерминированный dither 0..1 из текущего raw бара (splitmix-финализация): округление срезает
// дробную часть кванта в одну сторону, dither делает ошибку случайной — интеграл сходится к точному.
inline float needs_dither01(std::uint16_t raw) {
    std::uint32_t h = static_cast<std::uint32_t>(raw) * 2654435761u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

// Целый бар ([npcs.md]): u16-фикспоинт 0..65535, где 65535 = 100%. Плавная арифметика
// (тики, тесты) идёт через конверсию туда-обратно; квант одной упаковки ≤ 0,0008 полосы.
struct NeedsBar {
    std::uint16_t raw = 0;

    NeedsBar() = default;
    NeedsBar& operator=(float v) { return assign(v, raw); }
    // Упаковка с ВНЕШНЕЙ солью (тик симуляции): dither-ключ меняется каждый тик, поэтому слив за тик
    // меньше кванта не застревает в неподвижной точке — интеграл расхода сходится случайно, без смещения
    NeedsBar& assign(float v, std::uint32_t salt) {
        const double scaled =
            static_cast<double>(v) * kNeedsFixedMax / kNeedsBarFull;
        // floor(scaled + dither) вместо round: dither разваливает систематическую
        // дробную часть слива (см. needs_dither01), долгий интеграл — точный
        const double d = needs_dither01(static_cast<std::uint16_t>(salt));
        const int q = static_cast<int>(scaled + d >= 0.0
                                           ? scaled + d
                                           // floor для отрицательных
                                           : scaled + d - 1.0);
        raw = static_cast<std::uint16_t>(
            q < 0 ? 0 : (q > static_cast<int>(kNeedsFixedMax) ? kNeedsFixedMax : q));
        return *this;
    }
    NeedsBar& operator+=(float v) { return *this = static_cast<float>(*this) + v; }
    NeedsBar& operator-=(float v) { return *this = static_cast<float>(*this) - v; }
    operator float() const {
        return static_cast<float>(static_cast<double>(raw) * kNeedsBarFull /
                                  static_cast<double>(kNeedsFixedMax));
    }
};

// В строке пула: тело пересоздаётся из записи; нули — seeded == 0, «не катилось», не голод.
// Нужды — ЦЕЛЫЕ бары: u16-фикспоинт 0..65535 (=100%), вмещает и hpDebt; плавная арифметика — NeedsFloat.
struct Needs {
    NeedsBar food;
    NeedsBar water;
    NeedsBar sleep;
    NeedsBar pee;
    NeedsBar poo;
    NeedsBar hpDebt;
    std::uint8_t seeded = 0;
    std::uint8_t pad_[3] = {};
};
static_assert(sizeof(Needs) == 16, "Needs must stay a tight 16-byte row");
static_assert(alignof(Needs) == 2);

template <class T>
struct NpcColumn {
    static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>,
                  "столбец пула лежит в calloc-блоке без конструкторов: ячейка обязана быть "
                  "тривиально копируемой и тривиально разрушаемой");
    T* rows = nullptr;
    T& operator[](NpcId id) { return rows[id]; }
    const T& operator[](NpcId id) const { return rows[id]; }
};

struct NpcBlockFree {
    void operator()(void* p) const { std::free(p); }
};

inline constexpr std::int16_t kRelFriendly    =   64;
// шкала матрицы фракций, int8, без −128: границы отношения симметричны
inline constexpr std::int16_t kRelMax = 127;

enum NpcFlag : std::uint8_t {
    NpcAlive    = 1u << 0,
    NpcEmbodied = 1u << 1,
    NpcBagFilled = 1u << 4,
};

enum NpcSex : std::uint8_t { SexUnset = 0, SexMale = 1, SexFemale = 2 };

class MacroSim;
struct MacroStep;

class NpcPool {
    friend class MacroSim;
    friend struct MacroStep;

public:
    NpcPool() = default;
    NpcPool(const NpcPool&) = delete;
    NpcPool& operator=(const NpcPool&) = delete;

    void init();

    NpcId spawn();

    void kill(NpcId id);

    bool valid(NpcId id) const { return id < count_; }
    bool alive(NpcId id) const { return valid(id) && (flags_[id] & NpcAlive) != 0; }
    bool embodied(NpcId id) const { return valid(id) && (flags_[id] & NpcEmbodied) != 0; }
    bool bag_filled(NpcId id) const { return valid(id) && (flags_[id] & NpcBagFilled) != 0; }
    void set_bag_filled(NpcId id) {
        if (valid(id)) flags_[id] |= NpcBagFilled;
    }

    void set_embodied(NpcId id, bool on) {
        if (!valid(id)) return;
        if (on) flags_[id] |= NpcEmbodied;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcEmbodied);
    }

    std::uint16_t generation(NpcId id) const {
        return valid(id) ? gen_[id] : static_cast<std::uint16_t>(0);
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

    void set_name(NpcId id, const char* first, const char* last);

    // Не убывает и не население: число живых — alive()
    std::uint32_t count() const { return count_; }

    std::uint32_t alive() const { return alive_; }

    std::uint32_t reserve_remaining() const {
        return (kNpcPoolSize - count_) + freeCount_;
    }

    std::uint16_t  faction(NpcId id) const { return faction_[id]; }
    void set_faction(NpcId id, std::uint16_t f) {
        if (!valid(id) || f >= kFactionCount) return;
        tally(id, -1);
        faction_[id] = f;
        tally(id, +1);
    }
    std::uint16_t residents(std::int16_t label, std::uint16_t faction) const {
        const std::size_t s = bucket_slot(label);
        return s < kInvalidBucketSlot && faction < kFactionCount ? floorFaction_[s][faction]
                                                                 : static_cast<std::uint16_t>(0);
    }
    BrainId&       brain(NpcId id)  { return brain_[id]; }
    BrainId        brain(NpcId id) const { return brain_[id]; }
    std::int16_t&  hp(NpcId id)      { return hp_[id]; }
    const std::int16_t& hp(NpcId id) const { return hp_[id]; }

    MobKind&       body_kind(NpcId id)       { return kind_[id]; }
    MobKind        body_kind(NpcId id) const { return kind_[id]; }
    const MobDef& body(NpcId id) const { return mob_def(body_kind(id)); }
    BodySheet sheet(NpcId id) {
        return {&rpg_[id], &hp_[id], &body(id), {id, static_cast<std::uint8_t>(faction_[id])},
                &inv_[id]};
    }
    BodySheetView sheet(NpcId id) const {
        return {&rpg_[id], &hp_[id], &body(id), {id, static_cast<std::uint8_t>(faction_[id])},
                &inv_[id]};
    }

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
    std::uint8_t&  hair(NpcId id)       { return hair_[id]; }
    std::uint8_t   hair(NpcId id) const { return hair_[id]; }
    std::uint16_t& height_mm(NpcId id) { return heightMm_[id]; }
    std::uint16_t  height_mm(NpcId id) const { return heightMm_[id]; }
    RpgStats&       rpg(NpcId id)       { return rpg_[id]; }
    const RpgStats& rpg(NpcId id) const { return rpg_[id]; }
    std::int32_t&  account(NpcId id)       { return account_[id]; }
    std::int32_t   account(NpcId id) const { return account_[id]; }

    Inventory&     inventory(NpcId id) { return inv_[id]; }
    const Inventory& inventory(NpcId id) const { return inv_[id]; }
    // The survival clock. Canonical here, not on the entity, so it survives the
    // body swap an elevator ride performs ([needs.h]).
    Needs&         needs(NpcId id)     { return needs_[id]; }
    const Needs&   needs(NpcId id) const { return needs_[id]; }
    Equipped&      equipped(NpcId id)  { return worn_[id]; }
    const Equipped& equipped(NpcId id) const { return worn_[id]; }
    EffectSlots&   effects(NpcId id)   { return effects_[id]; }
    const EffectSlots& effects(NpcId id) const { return effects_[id]; }
    BrainWords&    words(NpcId id)     { return words_[id]; }
    const BrainWords& words(NpcId id) const { return words_[id]; }
    const std::array<Relationship, kRelSlots>* relations_if_present(NpcId id) const;
    bool set_relation(NpcId a, NpcId b, std::int16_t affinity, RelKind kind = RelKind::None);
    std::uint32_t owed(NpcId creditor, NpcId debtor) const;
    void owe(NpcId creditor, NpcId debtor, std::uint32_t value, std::uint8_t drop);
    std::uint32_t repay(NpcId creditor, NpcId debtor, std::uint32_t value);
    NpcId find_relation(NpcId id, RelKind kind, bool requireAlive = true) const;
    const std::array<char, kNameLen>& name(NpcId id) const;
    const std::array<char, kNameLen>& surname(NpcId id) const;

private:
    template <class P, class F>
    static void for_each_record_column(P& p, F&& f) {
        f(p.flags_);
        f(p.faction_);
        f(p.brain_);
        f(p.kind_);
        f(p.hp_);
        f(p.floor_);
        f(p.cx_);
        f(p.cy_);
        f(p.cz_);
        f(p.heightMm_);
        f(p.age_);
        f(p.sex_);
        f(p.hair_);
        f(p.rpg_);
        f(p.account_);
        f(p.name_);
        f(p.surname_);
        f(p.rel_);
        f(p.inv_);
        f(p.needs_);
        f(p.worn_);
        f(p.effects_);
        f(p.words_);
        f(p.gen_);
        f(p.nextFree_);
    }
    template <class F>
    void for_each_column(F&& f) {
        for_each_record_column(*this, f);
        f(slotInBucket_);
    }
    void rebuild_derived() {
        alive_ = 0;
        floorFaction_ = {};
        for (std::vector<NpcId>& b : floorBuckets_) b.clear();
        for (NpcId id = 0; id < count_; ++id) {
            if ((flags_[id] & NpcAlive) == 0) continue;
            ++alive_;
            const std::size_t slot = bucket_slot(floor_[id]);
            if (slot < kInvalidBucketSlot) {
                slotInBucket_[id] = static_cast<std::uint32_t>(floorBuckets_[slot].size());
                floorBuckets_[slot].push_back(id);
            }
            tally(id, +1);
        }
    }

    void reset_row(NpcId id);
    void tally(NpcId id, int delta) {
        const std::size_t s = bucket_slot(floor_[id]);
        const std::uint16_t f = faction_[id];
        if (s >= kInvalidBucketSlot || f >= kFactionCount || (flags_[id] & NpcAlive) == 0) return;
        floorFaction_[s][f] = static_cast<std::uint16_t>(floorFaction_[s][f] + delta);
    }

    void push_free(NpcId id);
    NpcId pop_free();

    // bump pointer / high-water mark
    std::uint32_t count_ = 0;

    std::unique_ptr<void, NpcBlockFree> block_;
    NpcColumn<std::uint8_t>  flags_;
    NpcColumn<std::uint16_t> faction_;
    NpcColumn<BrainId>       brain_;
    // строка mobs.csv: ноль — человек
    NpcColumn<MobKind>       kind_;
    NpcColumn<std::int16_t>  hp_;
    // signed logical floor label ([floors.md])
    NpcColumn<std::int16_t>  floor_;
    NpcColumn<std::uint8_t>  cx_, cy_, cz_;
    NpcColumn<std::uint8_t>  age_;
    NpcColumn<std::uint8_t>  sex_;
    // строка kLookRows — пара «голова × причёска», 0 — нет
    NpcColumn<std::uint8_t>  hair_;
    NpcColumn<std::uint16_t> heightMm_;
    NpcColumn<RpgStats>      rpg_;
    NpcColumn<std::int32_t>  account_;
    NpcColumn<std::array<char, kNameLen>> name_;
    NpcColumn<std::array<char, kNameLen>> surname_;
    NpcColumn<std::array<Relationship, kRelSlots>> rel_;
    NpcColumn<Inventory> inv_;
    NpcColumn<Needs> needs_;
    NpcColumn<Equipped> worn_;
    NpcColumn<EffectSlots> effects_;
    NpcColumn<BrainWords> words_;

    std::uint32_t alive_ = 0;

    NpcColumn<std::uint16_t> gen_;

    NpcColumn<NpcId> nextFree_;
    NpcId freeHead_ = kInvalidNpc;
    NpcId freeTail_ = kInvalidNpc;
    std::uint32_t freeCount_ = 0;

    std::vector<std::vector<NpcId>> floorBuckets_;
    std::array<std::array<std::uint16_t, kFactionCount>, kFloorSlots> floorFaction_{};
    NpcColumn<std::uint32_t> slotInBucket_;

    static constexpr std::size_t kInvalidBucketSlot = static_cast<std::size_t>(kFloorSlots);

    static std::size_t bucket_slot(std::int16_t label) {
        if (label == kNoFloorLabel) return kInvalidBucketSlot;
        const int i = static_cast<int>(label) - kMinFloor;
        return (i >= 0 && i < kFloorSlots) ? static_cast<std::size_t>(i) : kInvalidBucketSlot;
    }

};

}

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
