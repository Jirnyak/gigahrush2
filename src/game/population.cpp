#include <cstring>

#include "core/rng.h"
#include "game/population.h"

#include "game/loot_roll.h"

#include "game/item_table.h"

namespace giga::game {

namespace {


std::uint16_t sample_faction(const std::uint8_t mix[kSocietyCount],
                            std::uint32_t r) {
    std::uint32_t total = 0;
    for (std::size_t f = 0; f < kSocietyCount; ++f) total += mix[f];
    if (total == 0)
        return static_cast<std::uint16_t>(r % kSocietyCount);
    std::uint32_t pick = r % total;
    std::uint32_t acc = 0;
    for (std::uint16_t f = 0; f < kSocietyCount; ++f) {
        acc += mix[f];
        if (pick < acc) return f;
    }
    return static_cast<std::uint16_t>(kSocietyCount - 1);
}

constexpr const char* kFirstNamesMale[] = {
    "Иван",     "Пётр",     "Сергей",   "Алексей",
    "Дмитрий",  "Николай",  "Андрей",   "Виктор",
    "Михаил",   "Борис",    "Геннадий", "Леонид",
    "Фёдор",    "Юрий",     "Вадим",    "Артём",
    "Василий",  "Григорий", "Евгений",  "Анатолий",
    "Владимир", "Валерий",  "Игорь",    "Олег",
    "Павел",    "Роман",    "Степан",   "Семён",
    "Аркадий",  "Виталий",  "Георгий",  "Илья",
};
constexpr const char* kFirstNamesFemale[] = {
    "Анна",      "Мария",     "Елена",    "Ольга",
    "Наталья",   "Татьяна",   "Ирина",    "Светлана",
    "Галина",    "Любовь",    "Зинаида",  "Нина",
    "Вера",      "Людмила",   "Тамара",   "Клара",
    "Надежда",   "Валентина", "Екатерина","Лариса",
    "Раиса",     "Лидия",     "Зоя",      "Таисия",
    "Антонина",  "Клавдия",   "Нинель",   "Римма",
    "Майя",      "Алла",      "Евгения",  "Маргарита",
};
constexpr const char* kSurnamesMale[] = {
    "Петров",   "Иванов",   "Сидоров",  "Смирнов",
    "Кузнецов", "Волков",   "Морозов",  "Козлов",
    "Соколов",  "Зайцев",   "Павлов",   "Семёнов",
    "Голубев",  "Беляев",   "Громов",   "Круглов",
    "Фёдоров",  "Васильев", "Михайлов", "Новиков",
    "Попов",    "Лебедев",  "Егоров",   "Орлов",
    "Макаров",  "Никитин",  "Захаров",  "Тихонов",
    "Борисов",  "Степанов", "Яковлев",  "Сорокин",
};
constexpr const char* kSurnamesFemale[] = {
    "Петрова",   "Иванова",   "Сидорова",  "Смирнова",
    "Кузнецова", "Волкова",   "Морозова",  "Козлова",
    "Соколова",  "Зайцева",   "Павлова",   "Семёнова",
    "Голубева",  "Беляева",   "Громова",   "Круглова",
    "Фёдорова",  "Васильева", "Михайлова", "Новикова",
    "Попова",    "Лебедева",  "Егорова",   "Орлова",
    "Макарова",  "Никитина",  "Захарова",  "Тихонова",
    "Борисова",  "Степанова", "Яковлева",  "Сорокина",
};
constexpr std::uint32_t kFirstNameCount = 32u;
constexpr std::uint32_t kSurnameCount = 32u;
static_assert(sizeof(kFirstNamesMale) / sizeof(kFirstNamesMale[0]) == kFirstNameCount);
static_assert(sizeof(kFirstNamesFemale) / sizeof(kFirstNamesFemale[0]) == kFirstNameCount);
static_assert(sizeof(kSurnamesMale) / sizeof(kSurnamesMale[0]) == kSurnameCount);
static_assert(sizeof(kSurnamesFemale) / sizeof(kSurnamesFemale[0]) == kSurnameCount);

} // namespace

std::int32_t pocket_fill(std::uint16_t faction, int floor, const char* module,
                         std::uint32_t r, Inventory& inv) {
    const LootProfile* lo =
        loot_profile_pick(kLootProfiles, kLootProfileCount, faction, module);
    if (lo == nullptr) return 0;
    LootQuery q = loot_query_of(*lo, floor);
    q.budget = record_wealth(q.budget, r);
    return loot_roll(q, r, inv).bank;
}

void seed_pocket(NpcPool& pool, NpcId id, int floor, const FloorSpec& spec,
                 std::uint32_t r) {
    pool.account(id) = pocket_fill(pool.faction(id), floor, spec.name, r, pool.inventory(id));
}

void assign_npc_name(NpcPool& pool, NpcId id, std::uint32_t r,
                     const char* inheritSurname) {
    if (!pool.valid(id)) return;
    const std::uint8_t sex = pool.sex(id);
    const std::uint32_t nr = hash_u32(r ^ 0x4e414d45u);
    const std::uint32_t sr = hash_u32(nr ^ 0x5355524eu);
    const char* firstName =
        (sex == SexFemale ? kFirstNamesFemale : kFirstNamesMale)
            [nr % kFirstNameCount];
    const char* lastName = nullptr;
    if (inheritSurname != nullptr && inheritSurname[0] != '\0') {
        for (std::uint32_t i = 0; i < kSurnameCount; ++i) {
            if (std::strcmp(inheritSurname, kSurnamesMale[i]) == 0 ||
                std::strcmp(inheritSurname, kSurnamesFemale[i]) == 0) {
                lastName = (sex == SexFemale ? kSurnamesFemale : kSurnamesMale)[i];
                break;
            }
        }
        if (lastName == nullptr) lastName = inheritSurname;
    } else {
        lastName = (sex == SexFemale ? kSurnamesFemale : kSurnamesMale)
                       [sr % kSurnameCount];
    }
    pool.set_name(id, firstName, lastName);
}

std::uint16_t height_for_age(std::uint8_t age, std::uint32_t jitter) {
    // Children grow roughly linearly from ~0.5 m (age 1) to adult by ~18; adults
    // settle around 1.75 m with +/- ~12 cm of deterministic per-record variation.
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
    // Variation only for adults; children's spread stays small via the ramp.
    int spread = age >= kAdultAge ? 240 : 60;
    int delta = static_cast<int>(jitter % static_cast<std::uint32_t>(spread)) -
                spread / 2;
    int mm = base + delta;
    if (mm < 300) mm = 300;
    if (mm > 2200) mm = 2200;
    return static_cast<std::uint16_t>(mm);
}

NpcId seed_floor_from_spec(NpcPool& pool, int floor, const FloorSpec& spec,
                           std::uint32_t seed) {
    NpcId first = kInvalidNpc;
    NpcId last = kInvalidNpc;
    std::uint32_t placed = 0;

    // Age window from the spec (guard against an inverted/empty window).
    int ageLo = spec.minAge < 1 ? 1 : spec.minAge;
    int ageHi = spec.maxAge < ageLo ? ageLo : spec.maxAge;
    int ageSpan = ageHi - ageLo + 1;

    for (std::uint32_t i = 0; i < spec.population; ++i) {
        NpcId id = pool.spawn();
        if (id == kInvalidNpc) break; // reserve exhausted
        if (first == kInvalidNpc) first = id;
        last = id;

        std::uint32_t r = hash_u32(seed ^ (i * 0x9e3779b9u));

        pool.set_floor(id, static_cast<std::int16_t>(floor));
        // Demographics: age from the spec window, sex, height from age.
        std::uint8_t age =
            static_cast<std::uint8_t>(ageLo + static_cast<int>(r % static_cast<std::uint32_t>(ageSpan)));
        pool.age(id) = age;
        const std::uint8_t sex = (r & 0x100u) ? SexFemale : SexMale;
        pool.sex(id) = sex;
        assign_npc_name(pool, id, r);
        pool.height_mm(id) = height_for_age(age, hash_u32(r));

        give_sheet(pool, id,
                   random_rpg(static_cast<std::uint8_t>(1 + (r % 10u)), id));
        pool.faction(id) = sample_faction(spec.factionMix, hash_u32(r ^ 0x51ed270bu));
        seed_pocket(pool, id, floor, spec, r);
        ++placed;
    }

    if (placed == 0) return kInvalidNpc;

    NpcId playerId = first + placed / 2;
    if (playerId > last) playerId = last;
    return playerId;
}

void give_sheet(NpcPool& pool, NpcId id, const RpgStats& sheet) {
    pool.rpg(id) = sheet;
    const std::int16_t hp = static_cast<std::int16_t>(max_hp(sheet));
    pool.max_hp(id) = hp;
    pool.hp(id) = hp;
}

NpcId seed_floor_population(NpcPool& pool, int floor, std::uint32_t n,
                            std::uint32_t seed) {
    // A plain count with no floor character: flat faction mix, full adult age
    // range. Everything else routes through the spec-driven path.
    FloorSpec uniform{};
    uniform.name = "uniform";
    uniform.population = n;
    for (std::size_t f = 0; f < kSocietyCount; ++f) uniform.factionMix[f] = 1;
    uniform.hostility = 0.0f;
    uniform.minAge = 1;
    uniform.maxAge = 100;
    return seed_floor_from_spec(pool, floor, uniform, seed);
}

} // namespace giga::game
