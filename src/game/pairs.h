#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

#include "core/row_law.h"

namespace giga::game {

// номер участника — младшие 20 бит адреса: у тела этажа и у ручки записи раскладка одна, 20 бит номера и 12 поколения
inline constexpr std::uint32_t kPairWhoBits = 20;
inline constexpr std::uint32_t kPairWhoMask = (1u << kPairWhoBits) - 1u;
inline constexpr std::uint32_t kPairNone = 0xFFFFFFFFu;
inline constexpr std::uint32_t kPairNobody = 0xFFFFFFFFu;
inline constexpr int kPairNearMax = 127;
// 2^20 тиков на единицу возраста: u8 держит 2^28 тиков — 64 года мира, дальше возраст стоит
inline constexpr std::uint32_t kPairBornShift = 20;

// род связи пары: закон долга и суд «свой — чужой» его не читают; у Parent первый в паре — родитель
enum class RelKind : std::uint8_t { None = 0, Spouse, Parent, Sibling };

struct PairRow {
    std::uint32_t who[2];
    // плюс — второй должен первому
    std::int32_t debt;
    std::uint32_t next[2];
    std::int8_t near[2];
    RelKind kind;
    std::uint8_t born;
};

struct PairFree {
    void operator()(void* p) const { std::free(p); }
};

struct PairBook {
    std::unique_ptr<PairRow, PairFree> rows;
    std::unique_ptr<std::uint32_t, PairFree> head;
    std::vector<std::uint64_t> ranks;
    std::uint32_t count = 0;
    std::uint32_t cap = 0;
};

// что пара значит для того, кто спрашивает: owed — сколько другой должен мне, меньше нуля — должен я
struct PairView {
    std::uint32_t other = kPairNobody;
    std::int32_t owed = 0;
    std::int8_t mine = 0;
    std::int8_t theirs = 0;
    RelKind kind = RelKind::None;
    std::uint8_t born = 0;
    bool lead = false;
};

struct PairWire {
    std::uint32_t who[2];
    std::int32_t debt;
    std::int8_t near[2];
    RelKind kind;
    std::uint8_t born;
};

void pairs_init(PairBook& b, std::uint32_t bits);

PairView pairs_view(const PairBook& b, std::uint32_t self, std::uint32_t other);

void pairs_put(PairBook& b, std::uint32_t self, const PairView& v);

void pairs_near(PairBook& b, std::uint32_t self, std::uint32_t other, int mine, int theirs,
                RelKind kind, std::uint64_t tick);

std::int32_t pairs_owe(PairBook& b, std::uint32_t creditor, std::uint32_t debtor,
                       std::uint32_t value, std::uint64_t tick);

void pairs_forget(PairBook& b, std::uint32_t self);

void pairs_dump(const PairBook& b, PairWire* out);

bool pairs_raise(PairBook& b, const PairWire* in, std::uint32_t count);

template <class Visit>
void pairs_each(const PairBook& b, std::uint32_t self, Visit&& visit) {
    if (self == kPairNobody || b.cap == 0) return;
    const PairRow* const rows = b.rows.get();
    for (std::uint32_t i = b.head.get()[self & kPairWhoMask]; i != kPairNone;) {
        const PairRow& r = rows[i];
        const int s = ((r.who[0] ^ self) & kPairWhoMask) == 0u ? 0 : 1;
        i = r.next[s];
        // строка прежнего поколения того же номера — не моя: её снимет забвение номера
        if (r.who[s] != self) continue;
        visit(PairView{r.who[1 - s], s == 0 ? r.debt : -r.debt, r.near[s], r.near[1 - s], r.kind,
                       r.born, s == 0});
    }
}

}

GIGA_ROW_BYTES(giga::game::PairRow, 24);
GIGA_ROW_BYTES(giga::game::PairWire, 16);
