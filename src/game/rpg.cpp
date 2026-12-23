#include "game/rpg.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>

#include "core/lot.h"
#include "core/rng.h"
#include "game/attr_table.h"
#include "game/verb_table.h"

namespace giga::game {
namespace {

static_assert(kAttrTupleWidth == kAttrCount, "кортеж матрицы законов — восемь атрибутов листа");

consteval bool attr_laws_lawful() {
    for (std::size_t q = 0; q < kQuantityCount; ++q) {
        const AttrLaw& l = kAttrLaws[q];
        if (l.shape != EffectOp::Pct && l.shape != EffectOp::Inv) return false;
        bool any = false;
        for (const float k : l.k) {
            if (k < 0.0f) return false;
            any = any || k > 0.0f;
        }
        const Quantity qq = static_cast<Quantity>(q);
        if (any && (quantity_is_bar(qq) || quantity_is_attr(qq))) return false;
    }
    return true;
}
static_assert(attr_laws_lawful(),
              "attr_laws.csv: отклик pct или inv, коэффициенты не меньше нуля, только множители");

std::uint16_t round_u16(float v) {
    if (!(v > 0.0f)) return 0;
    const int r = static_cast<int>(v + 0.5f);
    return static_cast<std::uint16_t>(r > 65535 ? 65535 : r);
}

// убийца берёт десятую долю опыта, накопленного жертвой, сверх цены самого деяния
constexpr std::uint64_t kKillShareDiv = 10;

std::uint8_t clamp_rpg_level(int level) {
    if (level < 1) return 1;
    return static_cast<std::uint8_t>(level > kRpgLevelCap ? kRpgLevelCap : level);
}

}

std::uint32_t xp_for_level(std::uint8_t level) {
    if (level <= 1) return 0;
    const std::uint32_t rank = static_cast<std::uint32_t>(level) - 1u;
    return 75u + 25u * rank + 10u * rank * (rank - 1u);
}

void perk_effects(const RpgStats& r, EffectMask& m) {
    for (std::size_t w = 0; w < kPerkWords; ++w)
        for (std::uint32_t bits = r.perks[w]; bits != 0; bits &= bits - 1u) {
            const std::size_t p = w * 32u + static_cast<std::size_t>(std::countr_zero(bits));
            if (p >= kPerkCount) return;
            for (const EffectId id : kPerkTable[p].effects) effect_mask_add(m, id);
        }
}

namespace {

float effect_factor(EffectId id, Quantity q) {
    if (id >= kEffectCount) return 1.0f;
    const EffectDef& d = kEffectTable[id];
    if ((d.op != EffectOp::Pct && d.op != EffectOp::Inv) || d.quantity != q ||
        !std::isfinite(d.value))
        return 1.0f;
    const float f = op_factor(d.op, d.value, 1.0f);
    if (!std::isfinite(f)) return 1.0f;
    return f > 0.0f ? f : 0.0f;
}

void held_attrs(const RpgStats* r, const EffectMask& held, float out[kAttrCount]) {
    for (std::size_t a = 0; a < kAttrCount; ++a)
        out[a] = r != nullptr ? static_cast<float>(r->attr[a]) : 0.0f;
    for (std::size_t w = 0; w < std::size(held.bits); ++w)
        for (std::uint64_t bits = held.bits[w]; bits != 0; bits &= bits - 1u) {
            const EffectDef& d =
                kEffectTable[w * 64u + static_cast<std::size_t>(std::countr_zero(bits))];
            if (d.op == EffectOp::Add && quantity_is_attr(d.quantity))
                out[quantity_attr(d.quantity)] += d.value;
        }
    for (std::size_t a = 0; a < kAttrCount; ++a)
        if (!(out[a] >= 0.0f)) out[a] = 0.0f;
}

float laws_at(const float attrs[kAttrCount], Quantity q) {
    const AttrLaw& law = kAttrLaws[static_cast<std::size_t>(q)];
    float s = 1.0f;
    for (std::size_t a = 0; a < kAttrCount; ++a) s = std::fma(law.k[a], attrs[a], s);
    return law.shape == EffectOp::Inv ? 1.0f / s : s;
}

}

float held_quantity(const RpgStats* r, const EffectMask& held, Quantity q) {
    float attrs[kAttrCount];
    held_attrs(r, held, attrs);
    if (quantity_is_attr(q)) return attrs[quantity_attr(q)];
    float k = r != nullptr ? laws_at(attrs, q) : 1.0f;
    for (std::size_t w = 0; w < std::size(held.bits); ++w)
        for (std::uint64_t bits = held.bits[w]; bits != 0; bits &= bits - 1u)
            k *= effect_factor(
                static_cast<EffectId>(w * 64u + static_cast<std::size_t>(std::countr_zero(bits))), q);
    return std::isfinite(k) && k >= 0.0f ? k : 1.0f;
}

float sheet_quantity(const RpgStats& r, Quantity q) {
    EffectMask held;
    perk_effects(r, held);
    for (std::size_t w = 0; w < std::size(held.bits); ++w)
        for (std::uint64_t bits = held.bits[w]; bits != 0; bits &= bits - 1u) {
            const std::size_t bit = static_cast<std::size_t>(std::countr_zero(bits));
            if (kEffectTable[w * 64u + bit].when != kNoCond)
                held.bits[w] &= ~(std::uint64_t{1} << bit);
        }
    return held_quantity(&r, held, q);
}

// Зажим в u16, а не перенос: переполненный множитель читался бы как дебафф
std::uint16_t quantity_e3(float k) {
    const float scaled = k * 1000.0f;
    // also catches NaN
    if (!(scaled > 0.0f)) return 0;
    const int r = static_cast<int>(scaled + 0.5f);
    return static_cast<std::uint16_t>(r > 65535 ? 65535 : r);
}

std::uint32_t carry_capacity_g(float carryQ) {
    const float g = static_cast<float>(BodyBase{}.carryG) * carryQ;
    return g > 0.0f ? static_cast<std::uint32_t>(g + 0.5f) : 0u;
}

std::uint16_t level_ceiling(std::uint16_t base, int levelsUp, float q) {
    const float raised = static_cast<float>(base * (100 + levelsUp)) / 100.0f;
    // здоровье лежит в int16: потолок выше его края читался бы отрицательным
    return std::min(round_u16(raised * q), std::uint16_t{32767});
}

std::uint16_t max_hp(const RpgStats& r, const BodyBase& base) {
    return level_ceiling(base.hp, levels_grown(r, base), sheet_quantity(r, Quantity::Hpmax));
}

std::uint16_t max_psi(const RpgStats& r, const BodyBase& base) {
    return level_ceiling(base.psi, levels_grown(r, base), sheet_quantity(r, Quantity::Psimax));
}

PerkMask perk_free_mask() {
    PerkMask m;
    for (PerkId p = 0; p < kPerkCount; ++p)
        if (kPerkTable[p].need == kNoCond && perk_buyable(p)) perk_add(m, p);
    return m;
}

std::uint32_t perks_taken(const RpgStats& r, const BodyBase& base) {
    std::uint32_t n = 0;
    for (std::size_t w = 0; w < kPerkWords; ++w) {
        const std::uint32_t born = base.perks != nullptr ? base.perks[w] : 0u;
        n += static_cast<std::uint32_t>(std::popcount(r.perks[w] & kPerkBuyable[w] & ~born));
    }
    return n;
}

std::uint32_t perk_points(const RpgStats& r, const BodyBase& base) {
    const std::uint32_t granted =
        (static_cast<std::uint32_t>(levels_grown(r, base)) + 2u) / kPerkEveryLevels;
    const std::uint32_t taken = perks_taken(r, base);
    return granted > taken ? granted - taken : 0u;
}

bool take_perk(RpgStats& r, PerkId p, const PerkMask& allowed, const BodyBase& base) {
    if (!perk_in(allowed, p) || has_perk(r, p)) return false;
    if (perk_buyable(p) && perk_points(r, base) == 0) return false;
    const PerkId prev = kPerkTable[p].prev;
    if (prev != kNoPerk && !has_perk(r, prev)) return false;
    r.perks[p >> 5] |= 1u << (p & 31u);
    return true;
}

static PerkId pick_perk(const RpgStats& r, std::uint32_t seed, const PerkMask& allowed) {
    const std::size_t row =
        row_lot(kPerkCount, hash_u32(seed), [&](std::size_t i) -> std::uint32_t {
            const PerkId p = static_cast<PerkId>(i);
            const PerkId prev = kPerkTable[i].prev;
            if (!perk_in(allowed, p) || has_perk(r, p) ||
                (prev != kNoPerk && !has_perk(r, prev)))
                return 0;
            return kPerkTable[i].weight;
        });
    return row < kPerkCount ? static_cast<PerkId>(row) : kNoPerk;
}

static void spend_perks(RpgStats& r, const BodyBase& base, std::uint32_t seed,
                        const PerkMask& allowed) {
    for (std::uint32_t k = 0; perk_points(r, base) > 0; ++k)
        if (!take_perk(r, pick_perk(r, hash2(seed ^ 0x9E3779B9u, k), allowed), allowed, base))
            break;
}

RpgStats random_rpg(std::uint8_t level, std::uint32_t seed) {
    RpgStats r;
    r.level = clamp_rpg_level(level);
    const std::uint32_t points = kStartAttrPoints + static_cast<std::uint32_t>(r.level) - 1u;
    for (std::uint32_t i = 0; i < points; ++i) {
        const std::size_t slot = hash2(seed, i) & (kAttrCount - 1u);
        if (r.attr[slot] < kRpgAttributeCap) ++r.attr[slot];
    }
    spend_perks(r, BodyBase{}, seed, perk_free_mask());
    r.psi = max_psi(r);
    return r;
}

std::uint16_t heavy_cooldown_e3(std::uint16_t heavyE3, std::uint16_t baseCooldownMs) {
    return baseCooldownMs < kHeavyWeaponCooldownMs ? std::uint16_t{1000} : heavyE3;
}

std::uint32_t kill_price(const BodySheetView& victim) {
    std::uint64_t earned = 0;
    if (victim.rpg != nullptr) {
        earned = victim.rpg->xp;
        for (int l = levels_grown(*victim.rpg, victim.base); l > 0; --l)
            earned += xp_for_level(static_cast<std::uint8_t>(l + 1));
    }
    const std::uint64_t price = victim.base.killXp + earned / kKillShareDiv;
    return price > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(price);
}

namespace {

template <class Grow>
void credit_growth(const BodySheet& s, Grow&& grow) {
    const int hpWas = max_hp(*s.rpg, s.base);
    const int psiWas = max_psi(*s.rpg, s.base);
    grow();
    const int hp = *s.hp + std::max(max_hp(*s.rpg, s.base) - hpWas, 0);
    const int psi = s.rpg->psi + std::max(max_psi(*s.rpg, s.base) - psiWas, 0);
    *s.hp = static_cast<std::int16_t>(std::min(hp, 32767));
    s.rpg->psi = static_cast<std::uint16_t>(std::min(psi, 65535));
}

bool raise_attr(RpgStats& r, Attr a) {
    if (a >= Attr::Count || r.attrPoints == 0) return false;
    std::uint8_t& attr = r.attr[static_cast<std::size_t>(a)];
    if (attr >= kRpgAttributeCap) return false;
    --r.attrPoints;
    ++attr;
    return true;
}

}

std::uint32_t sheet_grow(const BodySheet& s, std::uint32_t amount, std::uint16_t xpE3,
                         const GrowthLot* lot) {
    RpgStats& r = *s.rpg;
    r.level = clamp_rpg_level(r.level);
    const std::uint64_t pooled =
        r.xp + (static_cast<std::uint64_t>(amount) * xpE3 + 500ull) / 1000ull;
    r.xp = pooled > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(pooled);
    const auto need = [&] {
        return xp_for_level(static_cast<std::uint8_t>(levels_grown(r, s.base) + 2));
    };
    const auto ripe = [&] { return r.level < kRpgLevelCap && r.xp >= need(); };
    std::uint32_t levels = 0;
    if (ripe())
        credit_growth(s, [&] {
            for (; ripe(); ++levels) {
                r.xp -= need();
                ++r.level;
                if (r.attrPoints < 255) ++r.attrPoints;
            }
            if (lot == nullptr) return;
            for (std::uint32_t i = 0; r.attrPoints > 0; ++i)
                if (!raise_attr(r, static_cast<Attr>(hash2(lot->seed, i) & (kAttrCount - 1u))))
                    break;
        });
    if (r.level >= kRpgLevelCap) r.xp = 0;
    if (levels != 0 && lot != nullptr)
        spend_perks(r, s.base, lot->seed ^ 0x51a7b3c1u, lot->perks);
    return levels;
}

bool spend_attr_point(const BodySheet& s, Attr a) {
    bool spent = false;
    credit_growth(s, [&] { spent = raise_attr(*s.rpg, a); });
    return spent;
}

}
