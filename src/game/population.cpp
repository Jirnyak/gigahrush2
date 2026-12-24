#include <cstdlib>
#include <cstring>
#include <span>

#include "core/lot.h"
#include "core/rng.h"
#include "game/population.h"

#include "game/body_mesh_table.h"
#include "game/item_table.h"
#include "game/look_table.h"
#include "game/name_table.h"

namespace giga::game {

namespace {


std::uint16_t sample_faction(const std::uint8_t mix[kSocietyCount],
                            std::uint32_t r) {
    const std::size_t row = row_lot(kSocietyCount, r, [&](std::size_t f) { return mix[f]; });
    return static_cast<std::uint16_t>(row < kSocietyCount ? row : r % kSocietyCount);
}

bool share_fits(const BrainShareRow& s, std::uint16_t faction, std::int16_t floor) {
    return (s.shareFaction == kShareAnyFaction || s.shareFaction == faction) &&
           (s.shareFloor == kShareAnyFloor || s.shareFloor == floor);
}

BrainId draw_brain(std::uint16_t faction, std::int16_t floor, std::uint32_t r) {
    const std::size_t row =
        row_lot(std::size(kBrainShares), r, [&](std::size_t i) -> std::uint32_t {
            const BrainShareRow& s = kBrainShares[i];
            return share_fits(s, faction, floor) ? s.shareWeight : 0u;
        });
    if (row == std::size(kBrainShares)) std::abort();
    return kBrainShares[row].shareBrain;
}

constexpr std::uint32_t kSaltHair = 0x48414952u;

// now — нынешняя пара, 0 — рождение; пара с истёкшей строкой веса не держит и уступает преемнице
std::uint8_t draw_hair(std::uint8_t sex, std::uint16_t faction, std::uint8_t age,
                       std::uint8_t now, std::uint32_t r) {
    const char who = sex == SexMale ? 'm' : sex == SexFemale ? 'f' : '\0';
    const std::size_t row =
        row_lot(kLookRuleCount, r, [&](std::size_t i) -> std::uint32_t {
            const LookRuleDef& s = kLookRules[i];
            const bool open = now == 0 || s.ruleLayer == now ||
                              (s.ruleFrom == now && s.ruleAgeMin == age);
            const bool fits =
                s.ruleKind == LookKind::Hair && kSilhouettes[s.ruleSilhouette].wearerSex == who &&
                (s.ruleFaction == kLookAnyFaction || s.ruleFaction == faction) &&
                age >= s.ruleAgeMin && age <= s.ruleAgeMax;
            return open && fits ? s.ruleWeight : 0u;
        });
    return row < kLookRuleCount ? kLookRules[row].ruleLayer : now;
}

constexpr bool names_fit() {
    for (const NameRow& row : kNameTable)
        for (const char* form : {row.ruM, row.ruF}) {
            std::size_t n = 0;
            while (form[n] != '\0') ++n;
            if (n + 1 > static_cast<std::size_t>(kNameLen)) return false;
        }
    return true;
}
static_assert(names_fit(), "форма имени в names.csv длиннее столбца имени пула");

}

NameRoll roll_name(std::uint8_t sex, std::uint32_t r,
                   const char* inheritSurname) {
    const std::uint32_t nr = hash_u32(r ^ 0x4e414d45u);
    const std::uint32_t sr = hash_u32(nr ^ 0x5355524eu);
    const std::span<const std::uint16_t> firsts =
        sex == SexFemale ? std::span<const std::uint16_t>(kFirstNamesFemale)
                         : std::span<const std::uint16_t>(kFirstNamesMale);
    const NameRow& first = kNameTable[firsts[nr % firsts.size()]];
    const char* firstName = sex == SexFemale ? first.ruF : first.ruM;
    const char* lastName = nullptr;
    if (inheritSurname != nullptr && inheritSurname[0] != '\0') {
        for (const std::uint16_t row : kSurnames) {
            const NameRow& sur = kNameTable[row];
            if (std::strcmp(inheritSurname, sur.ruM) == 0 ||
                std::strcmp(inheritSurname, sur.ruF) == 0) {
                lastName = sex == SexFemale ? sur.ruF : sur.ruM;
                break;
            }
        }
        if (lastName == nullptr) lastName = inheritSurname;
    } else {
        const NameRow& sur = kNameTable[kSurnames[sr % kSurnames.size()]];
        lastName = sex == SexFemale ? sur.ruF : sur.ruM;
    }
    return NameRoll{firstName, lastName};
}

std::uint16_t height_for_age(const MobDef& row, std::uint8_t age, std::uint32_t jitter) {
    constexpr int kAdultAge = 18;
    constexpr int kAdultMm = 1750;
    constexpr int kNewbornMm = 500;
    int base;
    if (age >= kAdultAge) {
        base = kAdultMm;
    } else {
        int a = age < 1 ? 1 : age;
        base = kNewbornMm + (kAdultMm - kNewbornMm) * a / kAdultAge;
    }
    int spread = age >= kAdultAge ? 240 : 60;
    int delta = static_cast<int>(jitter % static_cast<std::uint32_t>(spread)) -
                spread / 2;
    int mm = base + delta;
    if (mm < 300) mm = 300;
    if (mm > 2200) mm = 2200;
    // население меряно людьми; рост другого вида — в той же доле к росту его строки
    return static_cast<std::uint16_t>(mm * row.heightMm / kPersonHeightMm);
}

NpcId seed_floor(NpcPool& pool, const FloorClaimRow& row, std::uint32_t seed) {
    NpcId mid = kInvalidNpc;
    NpcId last = kInvalidNpc;
    std::uint32_t placed = 0;
    const std::uint32_t midIdx = row.population / 2u;

    int ageLo = row.ageLo < 1 ? 1 : row.ageLo;
    int ageHi = row.ageHi < ageLo ? ageLo : row.ageHi;
    int ageSpan = ageHi - ageLo + 1;

    for (std::uint32_t i = 0; i < row.population; ++i) {
        NpcId id = pool.spawn();
        if (id == kInvalidNpc) break;
        if (placed == midIdx) mid = id;
        last = id;

        std::uint32_t r = hash_u32(seed ^ (i * 0x9e3779b9u));

        RecordBirth b;
        b.floor = static_cast<std::int16_t>(row.number);
        b.age = static_cast<std::uint8_t>(ageLo + static_cast<int>(r % static_cast<std::uint32_t>(ageSpan)));
        b.sex = (r & 0x100u) ? SexFemale : SexMale;
        const NameRoll nm = roll_name(b.sex, r);
        b.name = nm.name;
        b.surname = nm.surname;
        b.heightMm = height_for_age(mob_def(b.body), b.age, hash_u32(r));
        b.look = id;
        b.sheet = random_rpg(static_cast<std::uint8_t>(1 + (r % 10u)), id,
                             mob_def(b.body));
        b.faction = sample_faction(row.mix, hash_u32(r ^ 0x51ed270bu));
        b.roll = hash_u32(r ^ 0x4d4f5a47u);
        birth_record(pool, id, b);
        ++placed;
    }

    if (placed == 0) return kInvalidNpc;
    return mid != kInvalidNpc ? mid : last;
}

void birth_record(NpcPool& pool, NpcId id, const RecordBirth& b) {
    if (!pool.valid(id)) return;
    pool.set_floor(id, b.floor);
    pool.cx(id) = b.cx;
    pool.cy(id) = b.cy;
    pool.cz(id) = b.cz;
    pool.age(id) = b.age;
    pool.sex(id) = b.sex;
    pool.body_kind(id) = b.body;
    pool.height_mm(id) = b.heightMm;
    pool.look(id) = b.look;
    pool.set_faction(id, b.faction);
    pool.brain(id) =
        b.brain != kBrainDraw ? b.brain : draw_brain(b.faction, b.floor, b.roll);
    pool.hair(id) = b.hair != 0 ? b.hair
                                : draw_hair(b.sex, b.faction, b.age, 0,
                                            hash3(id, b.roll, kSaltHair));
    RpgStats& sheet = pool.rpg(id);
    sheet = b.sheet;
    for (PerkId p = 0; p < kPerkCount; ++p)
        if (!perk_buyable(p) && perk_in(b.gifts, p)) take_perk(sheet, p, b.gifts, pool.body(id));
    pool.hp(id) = static_cast<std::int16_t>(max_hp(sheet, pool.body(id)));
    pool.inventory(id) = b.bag;
    for (const ItemSlot& s : b.bag.slots)
        if (s.item != kInvalidItem && s.count > 0) pool.set_bag_filled(id);
    pool.account(id) = b.account;
    if (b.name != nullptr || b.surname != nullptr)
        pool.set_name(id, b.name, b.surname);
}

void age_record(NpcPool& pool, NpcId id, std::uint8_t age, std::uint32_t roll) {
    if (!pool.valid(id)) return;
    // Шаг макропопа бывает длиннее года: порог преемницы внутри шага пропускать нельзя
    for (std::uint8_t& at = pool.age(id); at < age;) {
        ++at;
        pool.hair(id) =
            draw_hair(pool.sex(id), pool.faction(id), at, pool.hair(id), hash2(roll, at));
    }
}

}
