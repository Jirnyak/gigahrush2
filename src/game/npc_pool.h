#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/inventory.h"
#include "game/brain_table.h"
#include "game/rpg.h"
#include "game/floor_registry.h"

namespace giga::game {

inline constexpr std::uint32_t kNpcPoolBits = 20;
inline constexpr std::uint32_t kNpcPoolSize = 1u << kNpcPoolBits; // 1,048,576
inline constexpr std::uint32_t kNpcIdMask = kNpcPoolSize - 1;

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
// Масштаб фикспоинта: 65535 = 100% = kNeedMax (demand.h static_assert ниже)
inline constexpr std::uint32_t kNeedsFixedMax = 65535;
inline constexpr float kNeedsBarFull = 100.0f;

// Детерминированный dither 0..1 из текущего raw бара (splitmix-финализация).
// Зачем: слив за тик — константная ДРОБНАЯ часть кванта (23.4374 raw при dt=0.25,
// 1.5627 при dt=1/60), и округление к ближайшему систематически срезает её в одну
// сторону: вода течёт на 1.9% медленнее при одном шаге симуляции и на ~28% быстрее
// при другом. Dither от самого значения делает ошибку округления случайной по
// траектории — интеграл расхода сходится к точному при любом dt. Без состояния
// (сырое значение уже в памяти), детерминировано при сейв/лоад.
inline float needs_dither01(std::uint16_t raw) {
    std::uint32_t h = static_cast<std::uint32_t>(raw) * 2654435761u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

// Целый бар ([npcs.md], решение владельца 16.12.2026): u16-фикспоинт 0..65535,
// где 65535 = 100%. Плавная арифметика (тики, тесты) идёт через конверсию
// туда-обратно; квант одной упаковки ≤ 0,0008 полосы.
struct NeedsBar {
    std::uint16_t raw = 0;

    NeedsBar() = default;
    NeedsBar& operator=(float v) { return assign(v, raw); }
    // Упаковка с ВНЕШНЕЙ солью (тик симуляции): dither-ключ меняется каждый тик,
    // поэтому слив за тик меньше кванта не может застрять в неподвижной точке
    // детерминированной карты (floor(v ± d + n(v)) == v при неудачном n(v)) —
    // долгий интеграл расхода сходится к точному случайным обходом, без смещения
    NeedsBar& assign(float v, std::uint32_t salt) {
        const double scaled =
            static_cast<double>(v) * kNeedsFixedMax / kNeedsBarFull;
        // floor(scaled + dither) вместо round: dither разваливает систематическую
        // дробную часть слива (см. needs_dither01), долгий интеграл — точный
        const double d = needs_dither01(salt);
        const int q = static_cast<int>(scaled + d >= 0.0
                                           ? scaled + d
                                           : scaled + d - 1.0); // floor для отрицательных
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

// В строке пула: тело пересоздаётся из записи; нули — seeded == 0, «не катилось», не голод
// Нужды — ЦЕЛЫЕ бары (решение владельца 16.12.2026): u16-фикспоинт 0..65535,
// где 65535 = 100% = kNeedMax. Диапазон [0, 1] честно вмещает и hpDebt —
// он тоже доля, всегда 0..100%. Плавная арифметика идёт через NeedsFloat
// (needs_unpack/needs_pack, needs.h), чтобы тики не теряли дробную часть.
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

// DEMAND-чанки ([npcs.md]): ТОЛЬКО холодные колонки пула — отрезки id-строк
// по 4096, выделение по первому касанию, никогда не реаллокуются, не
// освобождаются (кроме init()). К горячему 3D-этажу отношения не имеют.
inline constexpr std::uint32_t kNpcLazyChunk = 4096;
inline constexpr std::uint32_t kNpcChunkBits = 12;
inline constexpr std::uint32_t kNpcChunkRows = kNpcLazyChunk;
static_assert(kNpcLazyChunk == (1u << kNpcChunkBits),
              "чанк — степень двойки: индекс строки маской, без деления");
inline constexpr std::uint32_t kNpcChunkCount = kNpcPoolBits - kNpcChunkBits; // 256

// Холодная DEMAND-колонка: отрезки id-строк по kNpcChunkRows, выделение чанка
// по первому касанию, никогда не реаллокуются (стабильность ссылок) и не
// освобождаются — кроме init(). Индекс маской из NpcId, без деления.
template <class T>
struct NpcChunkedColumn {
    std::array<T*, kNpcChunkCount> chunks{};   // nullptr — чанка нет

    // Касание: единственное место аллокации на колонку; чанк — один кусок
    T& at(NpcId id) {
        T*& chunk = chunks[id >> kNpcChunkBits];
        if (chunk == nullptr) chunk = new T[kNpcChunkRows]();
        return chunk[id & (kNpcChunkRows - 1u)];
    }
    // Чтение без касания: nullptr — чанка нет (строка честно равна T{})
    const T* peek(NpcId id) const {
        const T* chunk = chunks[id >> kNpcChunkBits];
        return chunk == nullptr ? nullptr : chunk + (id & (kNpcChunkRows - 1u));
    }
    T* peek(NpcId id) {
        T* chunk = chunks[id >> kNpcChunkBits];
        return chunk == nullptr ? nullptr : chunk + (id & (kNpcChunkRows - 1u));
    }
    void clear() {
        for (T*& c : chunks) {
            delete[] c;
            c = nullptr;
        }
    }
    bool any() const {
        for (const T* c : chunks)
            if (c != nullptr) return true;
        return false;
    }
    std::uint32_t live_chunks() const {
        std::uint32_t n = 0;
        for (const T* c : chunks)
            if (c != nullptr) ++n;
        return n;
    }
    std::size_t resident_bytes() const {
        return std::size_t(live_chunks()) * kNpcChunkRows * sizeof(T) +
               sizeof(chunks);
    }
};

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

// Горячая арена ([npcs.md], решение владельца 16.12.2026): кап АКТИВНОГО этажа
// = 2^14 тел; арена выделена ОДИН РАЗ при загрузке игры, пересменка этажей
// только переписывает значения. Пустые слоты — норма: ёмкость от капа, не от
// населения.
inline constexpr std::uint32_t kHotSlotBits = 14;
inline constexpr std::uint32_t kHotSlots = 1u << kHotSlotBits; // 16 384
// Маркер «не в арене» для idSlot_ (валидных слотов ровно kHotSlots)
inline constexpr std::uint32_t kInvalidHotSlot = kHotSlots;

// Бюджет воплощения: арена = kHotSlots × (inv 512 + rel 128 + имена 48 +
// needs 16 + таблицы 2×4) ≈ 11,1 МиБ — один платёж при загрузке игры
static_assert(kHotSlots * (sizeof(Inventory) + sizeof(Needs) +
                           sizeof(std::array<Relationship, kRelSlots>) +
                           2 * kNameLen + 2 * sizeof(NpcId)) <=
                  12u * 1024u * 1024u,
              "горячая арена дороже бюджета ~11,1 МиБ — проверить kHotSlots и "
              "размеры строк ([npcs.md])");

inline constexpr std::array<char, kNameLen> kBlankName{};

class NpcPool {
public:
    void init();

    NpcId spawn();

    void kill(NpcId id);

    void set_recycling(bool on);
    bool recycling() const { return recycle_; }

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
    // Модуль — ИИ-мозг NPC: ключ modules.csv, фракция чертами не занимается.
    std::uint8_t&  brain(NpcId id)  { return brain_[id]; }
    std::uint8_t   brain(NpcId id) const { return brain_[id]; }
    std::int16_t&  hp(NpcId id)      { return hp_[id]; }
    std::int16_t   hp(NpcId id) const { return hp_[id]; }
    // Максимум — производная RPG-листа, как в MMORPG (решение владельца
    // 16.12.2026): колонки-носителя больше нет, вычисляется на чтении.
    std::int16_t   max_hp(NpcId id) const {
        const std::uint16_t cap = giga::game::max_hp(rpg_[id]);
        return static_cast<std::int16_t>(cap > 32767u ? 32767u : cap);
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
    std::uint16_t& height_mm(NpcId id) { return heightMm_[id]; }
    std::uint16_t  height_mm(NpcId id) const { return heightMm_[id]; }
    RpgStats&       rpg(NpcId id)       { return rpg_[id]; }
    const RpgStats& rpg(NpcId id) const { return rpg_[id]; }
    std::uint8_t&  level(NpcId id)   { return rpg_[id].level; }
    std::int32_t&  account(NpcId id)       { return account_[id]; }
    std::int32_t   account(NpcId id) const { return account_[id]; }

    Inventory&     inventory(NpcId id) { return hot_or_cold_inv(id); }
    // Const read side, same rule as faction() above: the equip decider scores
    // the bag without earning write access to it.
    const Inventory& inventory(NpcId id) const { return hot_or_cold_inv(id); }
    // The survival clock. Canonical here, not on the entity, so it survives the
    // body swap an elevator ride performs ([needs.h]).
    Needs&         needs(NpcId id)     { return hot_or_cold_needs(id); }
    const Needs&   needs(NpcId id) const { return hot_or_cold_needs(id); }
    std::array<Relationship, kRelSlots>& relations(NpcId id);
    const std::array<Relationship, kRelSlots>* relations_if_present(NpcId id) const;
    bool has_names() const { return name_.any(); }
    bool set_relation(NpcId a, NpcId b, std::int16_t affinity,
                      RelKind kind = RelKind::None);
    NpcId find_relation(NpcId id, RelKind kind, bool requireAlive = true) const;
    std::uint32_t count_relations(NpcId id, RelKind kind,
                                  bool requireAlive = true) const;
    const std::array<char, kNameLen>& name(NpcId id) const;
    const std::array<char, kNameLen>& surname(NpcId id) const;

    // ---- Шов воплощения: горячая арена ([npcs.md], решение владельца) ----
    // Пока тело воплощено, его DEMAND-строки живут в арене — каноническом
    // носителе; холодный чанк в это время не пишется.
    // Холодная строка → арена; false — слоты арены исчерпаны (отказ
    // воплощения с явным логом, аллокации нет). Чанк гарантированно жив к
    // fold_back: связывание подстраховывает его выделением один раз.
    bool arena_bind(NpcId id);
    // Арена → холодный чанк, слот освобождён (переписывание, не аллокация);
    // для не связанного id — тиший no-op.
    void arena_fold_back(NpcId id);
    // Пересменка: вернуть ВСЕ горячие строки в холод (вызывается из
    // ensure_loaded перед воплощением нового этажа).
    void arena_fold_all();
    std::uint32_t arena_used() const { return arenaUsed_; }
    bool arena_bound(NpcId id) const { return idSlot_[id] != kInvalidHotSlot; }

private:
    void grow_live_columns(std::uint32_t rows);

    // Двухъярусный доступ: связанный id читает/пишет арену, холодный — чанк
    Inventory& hot_or_cold_inv(NpcId id) {
        const std::uint32_t s = idSlot_[id];
        return s != kInvalidHotSlot ? arenaInv_[s] : inv_.at(id);
    }
    const Inventory& hot_or_cold_inv(NpcId id) const {
        const std::uint32_t s = idSlot_[id];
        if (s != kInvalidHotSlot) return arenaInv_[s];
        const Inventory* row = inv_.peek(id);
        static const Inventory kDefault{};
        return row != nullptr ? *row : kDefault;
    }
    Needs& hot_or_cold_needs(NpcId id) {
        const std::uint32_t s = idSlot_[id];
        return s != kInvalidHotSlot ? arenaNeeds_[s] : needs_.at(id);
    }
    const Needs& hot_or_cold_needs(NpcId id) const {
        const std::uint32_t s = idSlot_[id];
        if (s != kInvalidHotSlot) return arenaNeeds_[s];
        const Needs* row = needs_.peek(id);
        static const Needs kDefault{};
        return row != nullptr ? *row : kDefault;
    }

    void reset_row(NpcId id);

    void push_free(NpcId id);
    NpcId pop_free();

    void rebuild_free_list();

    std::uint32_t count_ = 0;  // bump pointer / high-water mark

    // Parallel SoA arrays: EAGER sized to kNpcPoolSize, LIVE to count_, DEMAND on touch.
    std::vector<std::uint8_t>  flags_;
    std::vector<std::uint16_t> faction_;
    std::vector<std::uint8_t>  brain_;  // ключ modules.csv
    std::vector<std::int16_t>  hp_;
    std::vector<std::int16_t>  floor_;  // signed logical floor label ([floors.md])
    std::vector<std::uint8_t>  cx_, cy_, cz_;  // macro cell within the floor
    std::vector<std::uint8_t>  age_;    // LIVE — years, 1..100
    std::vector<std::uint8_t>  sex_;    // LIVE — NpcSex code (0 = unset)
    std::vector<std::uint16_t> heightMm_; // stature in mm; drives embodied AABB
    std::vector<RpgStats>      rpg_;
    std::vector<std::int32_t>  account_;
    // DEMAND-колонки — чанками по 4096 строк ([npcs.md]); арена держит
    // горячие строки воплощённых тел активного этажа.
    NpcChunkedColumn<std::array<char, kNameLen>> name_;
    NpcChunkedColumn<std::array<char, kNameLen>> surname_;
    NpcChunkedColumn<std::array<Relationship, kRelSlots>> rel_;
    NpcChunkedColumn<Inventory> inv_;
    NpcChunkedColumn<Needs> needs_;

    // Горячая арена: плоские массивы на кап этажа, выделены ОДИН РАЗ в init();
    // заселение и пересменка только переписывают значения. Канонический носитель
    // DEMAND-строк, пока тело воплощено.
    std::vector<Inventory> arenaInv_;
    std::vector<Needs> arenaNeeds_;
    std::vector<std::array<Relationship, kRelSlots>> arenaRel_;
    std::vector<std::array<char, kNameLen>> arenaName_;
    std::vector<std::array<char, kNameLen>> arenaSurname_;
    std::vector<NpcId> slotId_;        // hot slot → NpcId (kInvalidNpc — пусто)
    std::vector<std::uint32_t> idSlot_; // NpcId → hot slot (kInvalidHotSlot — холодный)
    std::vector<std::uint32_t> arenaFree_; // стек свободных слотов, преаллокован
    std::uint32_t arenaUsed_ = 0;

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
