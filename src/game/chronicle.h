#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/calendar.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/room.h"
#include "game/verb_table.h"

namespace giga::game {

// «звена нет» — не ноль: seq 0 — законный первый факт мира
inline constexpr std::uint32_t kFactNone = 0xFFFFFFFFu;

inline constexpr std::uint64_t kFactWindowBaseTicks = 32 * kMacroStepTicks;  // 8192 тиков = 65.5 с

constexpr int fact_price_bits(int d) {
    return d > 0 ? std::bit_width(static_cast<std::uint32_t>(d)) : 0;
}

constexpr std::uint64_t fact_window_ticks(VerbId kind) {
    if (kind >= kVerbCount) return 0;
    const int rep = static_cast<int>(kVerbRepDelta[kind]);
    const int mag = rep < 0 ? -rep : rep;
    if (mag == 0) return 0;
    return kFactWindowBaseTicks << (fact_price_bits(mag) - 1);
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

inline constexpr std::uint32_t kFactForever = 0xFFFFFFFFu;
inline constexpr std::uint32_t kFactNoCell = 0xFFFFFFFFu;
inline constexpr std::uint8_t kFactAnnounced = 1u << 0;
inline constexpr std::uint8_t kFactPlanned = 1u << 1;
inline constexpr std::uint8_t kFactBegun = 1u << 2;

struct Fact {
    std::uint64_t tick = 0;
    std::uint32_t seq = 0;
    std::uint32_t nextInRoom = kFactNone;
    NpcHandle subject = kInvalidHandle; // хэндл, не номер: слот пула переиспользуется
    NpcHandle object = kInvalidHandle;
    std::int16_t floor = 0;
    RoomId room = kNoRoom;
    VerbId kind = 0;
    std::uint8_t flags = 0;
    ObjectRef thing{};
    std::uint32_t amount = 0;
    std::uint32_t duration = 0;
    std::uint32_t cell = kFactNoCell;
    std::uint8_t pad_[4] = {};
};

// LE wire width without nextInRoom or padding: 8+4+4+4+(1+2+4)+4+4+4+2+2+1+1.
inline constexpr std::size_t kFactWire = 45;

constexpr bool fact_running(const Fact& f, std::uint64_t now) {
    return f.tick <= now && (f.duration == kFactForever || now - f.tick < f.duration);
}

class Chronicle {
public:
    static constexpr std::uint32_t kCapacity = 4096;
    static constexpr std::uint32_t kMacroCapacity = 256;
    static constexpr std::uint32_t kPlanCapacity = 1024;

    // корзин = фактов: различных комнат в кольце не больше, чем фактов в нём
    static constexpr std::uint32_t kBuckets = kCapacity;

    void init();

    bool put(const Fact& f);
    bool file(std::uint64_t tick, VerbId kind, NpcHandle subject, NpcHandle object,
              std::int16_t floor, RoomId room) {
        Fact f;
        f.tick = tick;
        f.kind = kind;
        f.subject = subject;
        f.object = object;
        f.floor = floor;
        f.room = room;
        return put(f);
    }
    bool plan(const Fact& f);
    std::uint32_t plan_step(std::uint64_t now);
    std::uint32_t plan_live() const { return planCount_; }
    const Fact* plan_nth(std::uint32_t i) const {
        return i < planCount_ ? &plan_[i] : nullptr;
    }

    bool record_macro_event(const MacroEvent& e) {
        if (e.kind == MacroEventKind::None) return false;
        if (macroRing_.empty()) macroRing_.assign(kMacroCapacity, MacroEvent{});
        const std::uint32_t seq = macroNext_++;
        if (macroNext_ - macroFirst_ > kMacroCapacity) ++macroFirst_;
        macroRing_[seq % kMacroCapacity] = e;
        return true;
    }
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
    const Fact* at(std::uint32_t seq) const {
        return alive(seq) ? &ring_[seq % kCapacity] : nullptr;
    }

    const Fact* bucket_head(RoomId room) const {
        return room_bucket_valid() ? at(head_[bucket_of(room)]) : nullptr;
    }
    const Fact* chain_next(const Fact& f) const { return at(f.nextInRoom); }

    const Fact* nth(std::uint32_t i) const {
        if (i >= live()) return nullptr;
        return &ring_[(first_ + i) % kCapacity];
    }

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
    std::vector<Fact> plan_;
    std::uint32_t planCount_ = 0;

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

// «Рядом на этаже»: плавающее окно летописи одного этажа без комнаты —
// род фильтруется, участник не важен. Читается сиреной-навесом.
std::uint32_t chronicle_floor_recent(const Chronicle& ch, std::int16_t floor,
                                     VerbId kind, std::uint64_t now,
                                     const Fact** newest = nullptr);

std::size_t fact_line(const Fact& f, const NpcPool& pool, std::uint64_t now,
                      char* out, std::size_t cap);

std::uint32_t chronicle_macro_ingest(Chronicle& ch, const MacroSim& sim);


std::size_t macro_event_line(const MacroEvent& e, const NpcPool& pool,
                             char* out, std::size_t cap);

bool chronicle_record_host_death(Chronicle& ch, std::uint64_t tick,
                                 NpcHandle victim, NpcHandle killer,
                                 std::int16_t floor, RoomId room);

} // namespace giga::game

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::Fact, 56);

#include "core/po2.h"

GIGA_PO2(giga::game::Chronicle::kCapacity);
GIGA_PO2(giga::game::Chronicle::kBuckets);
GIGA_PO2(giga::game::Chronicle::kMacroCapacity);
GIGA_PO2(giga::game::Chronicle::kPlanCapacity);
