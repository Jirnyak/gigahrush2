#include "game/pairs.h"

#include <algorithm>
#include <cstring>
#include <limits>

#include "core/cheapest.h"

namespace giga::game {

namespace {

// симметрично: смена стороны меняет знак, и минимум i32 обратного числа не имеет
constexpr std::int64_t kDebtMax = std::numeric_limits<std::int32_t>::max();

std::uint32_t& head_of(PairBook& b, std::uint32_t who) {
    return b.head.get()[who & kPairWhoMask];
}

// сторона — по номеру, а не по поколению: строка умершего поколения остаётся звеном цепочки своего номера
int side_of(const PairRow& r, std::uint32_t who) {
    return ((r.who[0] ^ who) & kPairWhoMask) == 0u ? 0 : 1;
}

std::int32_t debt_fit(std::int64_t v) {
    return static_cast<std::int32_t>(std::clamp(v, -kDebtMax, kDebtMax));
}

std::int8_t near_fit(int v) {
    return static_cast<std::int8_t>(std::clamp(v, -kPairNearMax, kPairNearMax));
}

std::uint8_t born_of(std::uint64_t tick) {
    return static_cast<std::uint8_t>(std::min<std::uint64_t>(tick >> kPairBornShift, 0xFFu));
}

bool empty_row(const PairRow& r) {
    return r.debt == 0 && r.near[0] == 0 && r.near[1] == 0 && r.kind == RelKind::None;
}

bool no_pair(std::uint32_t a, std::uint32_t b) {
    return a == kPairNobody || b == kPairNobody || a == b;
}

std::uint32_t find(const PairBook& b, std::uint32_t self, std::uint32_t other) {
    const PairRow* const rows = b.rows.get();
    for (std::uint32_t i = b.head.get()[self & kPairWhoMask]; i != kPairNone;) {
        const PairRow& r = rows[i];
        const int s = side_of(r, self);
        if (r.who[s] == self && r.who[1 - s] == other) return i;
        i = r.next[s];
    }
    return kPairNone;
}

std::uint32_t* link_to(PairBook& b, std::uint32_t who, std::uint32_t row) {
    PairRow* const rows = b.rows.get();
    std::uint32_t* at = &head_of(b, who);
    while (*at != row) {
        PairRow& p = rows[*at];
        at = &p.next[side_of(p, who)];
    }
    return at;
}

void chain(PairBook& b) {
    PairRow* const rows = b.rows.get();
    for (std::uint32_t i = 0; i < b.count; ++i)
        for (int s = 0; s < 2; ++s) {
            std::uint32_t& h = head_of(b, rows[i].who[s]);
            rows[i].next[s] = h;
            h = i;
        }
}

void unchain(PairBook& b) {
    const PairRow* const rows = b.rows.get();
    for (std::uint32_t i = 0; i < b.count; ++i)
        for (int s = 0; s < 2; ++s) head_of(b, rows[i].who[s]) = kPairNone;
}

std::uint64_t rank_of(const PairRow& r) {
    const std::int64_t debt = r.debt;
    const std::uint64_t price = static_cast<std::uint64_t>(debt < 0 ? -debt : debt) +
                                static_cast<std::uint64_t>(std::abs(int{r.near[0]})) +
                                static_cast<std::uint64_t>(std::abs(int{r.near[1]}));
    return (price << 8) | r.born;
}

// полная книга отдаёт шестнадцатую часть: отбор и пересборка цепочек идут раз на cap / 16 новых пар
void evict(PairBook& b) {
    unchain(b);
    b.count = static_cast<std::uint32_t>(drop_cheapest(
        b.rows.get(), b.count, std::max<std::uint32_t>(b.cap >> 4, 1u), b.ranks, rank_of));
    chain(b);
}

std::uint32_t add(PairBook& b, std::uint32_t a, std::uint32_t c, std::uint8_t born) {
    if (b.count == b.cap) evict(b);
    const std::uint32_t i = b.count++;
    b.rows.get()[i] =
        PairRow{{a, c}, 0, {head_of(b, a), head_of(b, c)}, {0, 0}, RelKind::None, born};
    head_of(b, a) = i;
    head_of(b, c) = i;
    return i;
}

void erase(PairBook& b, std::uint32_t i) {
    PairRow* const rows = b.rows.get();
    for (int s = 0; s < 2; ++s) *link_to(b, rows[i].who[s], i) = rows[i].next[s];
    const std::uint32_t last = --b.count;
    if (i == last) return;
    for (int s = 0; s < 2; ++s) *link_to(b, rows[last].who[s], last) = i;
    rows[i] = rows[last];
}

}

void pairs_init(PairBook& b, std::uint32_t bits) {
    const std::uint32_t cap = 1u << bits;
    if (b.cap != cap) {
        b.rows.reset(static_cast<PairRow*>(std::calloc(cap, sizeof(PairRow))));
        b.head.reset(static_cast<std::uint32_t*>(
            std::malloc(sizeof(std::uint32_t) << kPairWhoBits)));
        b.cap = cap;
    }
    // calloc даёт нули, а ноль — законный номер строки: головы заполняются явно
    std::memset(b.head.get(), 0xFF, sizeof(std::uint32_t) << kPairWhoBits);
    b.count = 0;
}

PairView pairs_view(const PairBook& b, std::uint32_t self, std::uint32_t other) {
    if (b.cap == 0 || no_pair(self, other)) return PairView{other};
    const std::uint32_t i = find(b, self, other);
    if (i == kPairNone) return PairView{other};
    const PairRow& r = b.rows.get()[i];
    const int s = side_of(r, self);
    return PairView{other, s == 0 ? r.debt : -r.debt, r.near[s], r.near[1 - s], r.kind, r.born,
                    s == 0};
}

void pairs_put(PairBook& b, std::uint32_t self, const PairView& v) {
    if (b.cap == 0 || no_pair(self, v.other)) return;
    if (v.owed == 0 && v.mine == 0 && v.theirs == 0 && v.kind == RelKind::None) return;
    std::uint32_t i = find(b, self, v.other);
    if (i == kPairNone)
        i = v.lead ? add(b, self, v.other, v.born) : add(b, v.other, self, v.born);
    PairRow& r = b.rows.get()[i];
    const int s = side_of(r, self);
    if (v.kind != RelKind::None) r.kind = v.kind;
    r.debt = debt_fit(std::int64_t{r.debt} + (s == 0 ? std::int64_t{v.owed} : -std::int64_t{v.owed}));
    if (v.mine != 0) r.near[s] = v.mine;
    if (v.theirs != 0) r.near[1 - s] = v.theirs;
    r.born = std::min(r.born, v.born);
    if (empty_row(r)) erase(b, i);
}

// род направлен от того, кто назван первым: прежняя строка пары с обратным порядком переворачивается
void pairs_near(PairBook& b, std::uint32_t self, std::uint32_t other, int mine, int theirs,
                RelKind kind, std::uint64_t tick) {
    if (b.cap == 0 || no_pair(self, other)) return;
    std::uint32_t i = find(b, self, other);
    if (i == kPairNone) {
        if (mine == 0 && theirs == 0 && kind == RelKind::None) return;
        i = add(b, self, other, born_of(tick));
    }
    PairRow* r = &b.rows.get()[i];
    if (kind != RelKind::None && r->who[0] != self) {
        const PairRow old = *r;
        erase(b, i);
        i = add(b, self, other, old.born);
        r = &b.rows.get()[i];
        r->debt = -old.debt;
    }
    const int s = side_of(*r, self);
    r->near[s] = near_fit(mine);
    r->near[1 - s] = near_fit(theirs);
    r->kind = kind;
    if (empty_row(*r)) erase(b, i);
}

std::int32_t pairs_owe(PairBook& b, std::uint32_t creditor, std::uint32_t debtor,
                       std::uint32_t value, std::uint64_t tick) {
    if (b.cap == 0 || no_pair(creditor, debtor) || value == 0u) return 0;
    std::uint32_t i = find(b, creditor, debtor);
    if (i == kPairNone) i = add(b, creditor, debtor, born_of(tick));
    PairRow& r = b.rows.get()[i];
    const int s = side_of(r, creditor);
    std::int64_t owed = s == 0 ? std::int64_t{r.debt} : -std::int64_t{r.debt};
    std::int64_t born = value;
    if (owed < 0) {
        const std::int64_t met = std::min(born, -owed);
        owed += met;
        born -= met;
    }
    if (const int near = r.near[s]; near > 0) born = born * (kPairNearMax - near) / kPairNearMax;
    owed += born;
    r.debt = debt_fit(s == 0 ? owed : -owed);
    if (empty_row(r)) erase(b, i);
    return debt_fit(born);
}

void pairs_forget(PairBook& b, std::uint32_t self) {
    if (b.cap == 0 || self == kPairNobody) return;
    for (std::uint32_t& h = head_of(b, self); h != kPairNone;) erase(b, h);
}

// порядок строк записи — по адресам пары, а не по месту в массиве: место зависит от истории вытеснений и переездов
void pairs_dump(const PairBook& b, PairWire* out) {
    const PairRow* const rows = b.rows.get();
    for (std::uint32_t i = 0; i < b.count; ++i)
        out[i] = PairWire{{rows[i].who[0], rows[i].who[1]}, rows[i].debt,
                          {rows[i].near[0], rows[i].near[1]}, rows[i].kind, rows[i].born};
    std::sort(out, out + b.count, [](const PairWire& x, const PairWire& y) {
        return x.who[0] != y.who[0] ? x.who[0] < y.who[0] : x.who[1] < y.who[1];
    });
}

bool pairs_raise(PairBook& b, const PairWire* in, std::uint32_t count) {
    if (b.cap == 0 || count > b.cap) return false;
    unchain(b);
    b.count = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const PairWire& w = in[i];
        if (no_pair(w.who[0], w.who[1]) || find(b, w.who[0], w.who[1]) != kPairNone) return false;
        PairRow& r = b.rows.get()[add(b, w.who[0], w.who[1], w.born)];
        r.debt = w.debt;
        r.near[0] = w.near[0];
        r.near[1] = w.near[1];
        r.kind = w.kind;
    }
    return true;
}

}
