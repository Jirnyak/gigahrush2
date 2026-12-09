#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/watch.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "game/verb_table.h"

namespace giga::game {

// «звена нет» — не ноль: seq 0 — законный первый факт мира
inline constexpr std::uint32_t kFactNone = 0xFFFFFFFFu;

constexpr int fact_price_bits(int d) {
    return d > 0 ? std::bit_width(static_cast<std::uint32_t>(d)) : 0;
}

constexpr std::uint64_t fact_window_ticks(VerbId kind) {
    if (kind >= kVerbCount) return 0;
    const int rep = static_cast<int>(kVerbRepDelta[kind]);
    const int mag = rep < 0 ? -rep : rep;
    if (mag == 0) return 0;
    return kTactTicks << (fact_price_bits(mag) - 1);
}

constexpr bool fact_kind_remembered(VerbId kind) {
    return fact_window_ticks(kind) != 0;
}

constexpr std::uint64_t fact_window_max() {
    std::uint64_t m = 0;
    for (VerbId v = 0; v < kVerbCount; ++v) {
        const std::uint64_t w = fact_window_ticks(v);
        if (w > m) m = w;
    }
    return m;
}
inline constexpr std::uint64_t kFactWindowMax = fact_window_max();

struct Fact {
    std::uint64_t tick = 0;     // когда (сим-тик продюсера)
    std::uint32_t seq = 0;      // порядковый номер факта в мире; закон 4
    // ЗВЕНО ЦЕПИ КОМНАТЫ: seq СЛЕДУЮЩЕГО звена, то есть факта ПОСТАРШЕ
    // (цепь идёт от свежего к старому). ПРОИЗВОДНАЯ — в сейв не едет (закон 5).
    std::uint32_t nextInRoom = kFactNone;
    NpcHandle subject = kInvalidHandle; // хэндл, не номер: слот пула переиспользуется
    NpcHandle object = kInvalidHandle;  // kInvalidHandle — жертвы нет
    std::int16_t floor = 0;      // метка этажа (не слой!)
    RoomId room = kNoRoom;       // комната этажа; kNoRoom — коридор/толща
    VerbId kind = 0;             // род = глагол деяния (verbs.csv)
    std::uint8_t pad_[3] = {};   // до 32; пишется нулями, в сейв не едет
};

// Проводная ширина факта: поле-за-полем LE, БЕЗ `nextInRoom` (закон 5) и без
// паддинга — 8 + 4 + 4 + 4 + 2 + 2 + 1.
inline constexpr std::size_t kFactWire = 25;

class Chronicle {
public:
    static constexpr std::uint32_t kCapacity = 4096;
    static constexpr std::uint32_t kMacroCapacity = 256;

    // корзин = фактов: различных комнат в кольце не больше, чем фактов в нём
    static constexpr std::uint32_t kBuckets = kCapacity;

    void init();

    bool file(std::uint64_t tick, VerbId kind, NpcHandle subject, NpcHandle object,
              std::int16_t floor, RoomId room);

    bool record_macro_event(const MacroEvent& e);
    std::uint32_t macro_filed() const { return macroNext_; }
    std::uint32_t macro_live() const { return macroNext_ - macroFirst_; }
    const MacroEvent* macro_nth(std::uint32_t i) const {
        if (i >= macro_live()) return nullptr;
        return &macroRing_[(macroFirst_ + i) % kMacroCapacity];
    }

    std::uint32_t filed() const { return next_; }
    std::uint32_t forgotten() const { return first_; }
    std::uint32_t live() const { return next_ - first_; }

    bool alive(std::uint32_t seq) const {
        return seq >= first_ && seq < next_;
    }
    // Факт по seq; nullptr — усечён, не существовал или звена нет.
    const Fact* at(std::uint32_t seq) const {
        return alive(seq) ? &ring_[seq % kCapacity] : nullptr;
    }

    // Голова цепи корзины комнаты — самый свежий факт, который МОГ быть в этой
    // комнате (корзина — хеш, см. kBuckets: род/этаж/комнату сверяет запрос).
    const Fact* bucket_head(RoomId room) const {
        return room_bucket_valid() ? at(head_[bucket_of(room)]) : nullptr;
    }
    // Следующее звено той же цепи — факт постарше. nullptr = цепь кончилась
    // (или усеклась, что для ответа одно и то же: мир дальше не помнит).
    const Fact* chain_next(const Fact& f) const { return at(f.nextInRoom); }

    // Факт по месту в кольце, от старого к свежему: 0 .. live()-1. Для сейва и
    // для обхода «всё, что помним», где цепь комнаты не нужна.
    const Fact* nth(std::uint32_t i) const {
        if (i >= live()) return nullptr;
        return &ring_[(first_ + i) % kCapacity];
    }

    // --- сейв: едут факты, цепи пересобираются (закон 5) --------------------
    // Выложить живые факты от СТАРОГО к СВЕЖЕМУ (`out` очищается).
    void save_facts(std::vector<Fact>& out) const;
    bool load_facts(const Fact* facts, std::size_t n);

    static std::uint32_t bucket_of(RoomId room) {
        return static_cast<std::uint32_t>(room) & (kBuckets - 1u);
    }

private:
    bool room_bucket_valid() const { return !head_.empty(); }

    std::vector<Fact> ring_;
    std::vector<std::uint32_t> head_;
    std::uint32_t first_ = 0;
    std::uint32_t next_ = 0;

    std::vector<MacroEvent> macroRing_;
    std::uint32_t macroFirst_ = 0;
    std::uint32_t macroNext_ = 0;
};

// «РЯДОМ»: что помнит ЭТА комната этого этажа — все роды, у каждого своё окно.
std::uint32_t chronicle_near(const Chronicle& ch, std::int16_t floor, RoomId room,
                             std::uint64_t now, const Fact** newest = nullptr);

enum class FactSide : std::uint8_t { Any, Subject, Object };

// «НЕДАВНО»: что помнит МИР об этом роде — любая комната, любой этаж.
// kind == kVerbCount — любой род; who — участник на стороне side
std::uint32_t chronicle_recent(const Chronicle& ch, VerbId kind,
                               std::uint64_t now, const Fact** newest = nullptr,
                               NpcHandle who = kInvalidHandle,
                               FactSide side = FactSide::Any);

// «РЯДОМ ЭТОГО РОДА»: пересечение двух предыдущих — цепь комнаты, фильтр рода.
std::uint32_t chronicle_near_kind(const Chronicle& ch, std::int16_t floor,
                                  RoomId room, VerbId kind, std::uint64_t now,
                                  const Fact** newest = nullptr);

std::size_t fact_line(const Fact& f, const NpcPool& pool, std::uint64_t now,
                      char* out, std::size_t cap);

std::uint32_t chronicle_macro_ingest(Chronicle& ch, const MacroSim& sim);

std::uint32_t chronicle_macro_recent(const Chronicle& ch, MacroEventKind kind,
                                     std::uint64_t nowTick,
                                     std::uint64_t windowTicks,
                                     const MacroEvent** newest = nullptr);

std::size_t macro_event_line(const MacroEvent& e, const NpcPool& pool,
                             char* out, std::size_t cap);

} // namespace giga::game

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::Fact, 32);

#include "core/po2.h"

GIGA_PO2(giga::game::Chronicle::kCapacity);
GIGA_PO2(giga::game::Chronicle::kBuckets);
GIGA_PO2(giga::game::Chronicle::kMacroCapacity);
