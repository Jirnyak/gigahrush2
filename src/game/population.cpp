#include <vector>

#include "core/rng.h"
#include "game/population.h"

#include "game/loot_roll.h"  // закон снаряжения — одна выдача по стоимости

#include "game/floor_gen.h" // floor_ground_z — the module's ground storey
#include "game/item_table.h" // pockets: depth-gated draws + kItemRuble cash

namespace giga::game {

namespace {


// МЕСТА У ХОЛОДНОЙ ЗАПИСИ НЕТ, и это закон, а не пробел (CANON S26). Запись —
// житель «на числе»: её этаж может ещё не существовать, а когда существует —
// может быть разрушен до неузнаваемости. Место тело получает на каждом входе
// игрока на этаж у ДОСЕЛЕНИЯ ([game/settle.h]): по зонам модуля и по
// фактической геометрии, ключом — собственным номером записи.
//
// Здесь до 2026-11-12 сеялись слепые хеш-координаты cx/cy/cz по всему тору
// («ни один ярус не привилегирован»), а шов воплощения принимал любую клетку,
// в которую тело помещается. На открытой геометрии 97 % тора — небо: замер
// `[voploshenie]` дал 366 тел из 378, рождённых в воздухе, и 339 разбившихся.
// Колонки `cx/cy/cz` строки пула остались: их пишут `fold_back` и поездка
// лифта, читает прибытие носителя камеры.

// Sample a SOCIETY from relative weights (население «Своих» не рождает —
// [faction.h] kSocietyCount). Zero total falls back to a flat spread so a blank
// spec still produces a mixed crowd rather than all faction 0.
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

// ---------------------------------------------------------------------------
// Pockets — what a citizen is carrying when you talk to them
// ---------------------------------------------------------------------------
// [conversation.md] made every living body a trade partner, and a partner with
// an empty bag and zero cash is scenery with a menu: the deal's liquidity law
// ("платят тем, что лежит в кармане") needs the pocket to EXIST. Until the
// production loop stocks real shops (increment D), the crowd's own pockets ARE
// the floor's market.
//
// ЧТО ЛЕЖИТ В КАРМАНЕ — ЗАКОН СНАРЯЖЕНИЯ (владелец 2026-11-30): одна выдача по
// стоимости `loot_roll` ([game/loot_roll.h]) с профилем «фракция × модуль этажа»
// из `data/loot_profiles.csv`. Здесь прежде стоял свой каталог: треть полосы на
// вещь, ноль-три вещи и ЗАПРЕТ оружия и всего носимого («нож в кармане вооружил
// бы 950 тысяч горожан»). Запрет стал данными: у горожанина вес оружия ноль, у
// дикого и ликвидатора — нет, и ствол приходит со своими патронами из того же
// бюджета. Наличные — кошелёк, ниже, своим правилом.
//
// Deterministic per record id + floor seed, like every other column here: two
// identically-seeded pools stay digest-identical ([suite_macrosim.inl]).

// Советско-гигахрущёвский словарь имён и фамилий (U2.5). Каждая строка строго
// <= 22 байт UTF-8 (<= 11 кириллических букв), чтобы гарантированно помещаться
// в фиксированный слот kNameLen == 24 без обрыва многобайтного символа.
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

void seed_pocket(NpcPool& pool, NpcId id, int floor, const FloorSpec& spec,
                 std::uint32_t r) {
    Inventory& inv = pool.inventory(id);
    const std::uint32_t pr = hash_u32(r ^ 0xB0CCA700u);

    // Вещи — ОДНОЙ выдачей по профилю фракции × модуля. Пустой карман — законный
    // исход броска: экран бартера обязан встречать его честно.
    // Бюджет — БОГАТСТВО ЗАПИСИ (О4): своё случайное число со средним профиля;
    // профиль решает, НА ЧТО тратить (веса категорий, магазины), а не сколько.
    if (const LootProfile* lo = loot_profile_pick(kLootProfiles, kLootProfileCount,
                                            pool.faction(id), spec.name)) {
        LootQuery q = loot_query_of(*lo, floor);
        q.budget = record_wealth(q.budget, r);
        (void)loot_roll(q, r, inv);
    }

    // Pocket cash: an eighth of the band cap plus walking-around money, capped
    // by what a person can physically lug ([inventory.h] — the coin is 1 g).
    std::int32_t cashCap = kLootValueCap[economy_band(floor)] / 8 + 15;
    if (cashCap > 5000) cashCap = 5000;
    std::uint32_t cash =
        hash_u32(pr ^ 0xCA5Bu) % static_cast<std::uint32_t>(cashCap + 1);
    if (pool.age(id) < 14) cash /= 4;
    if (cash != 0)
        (void)inventory_give(inv, kItemRuble, static_cast<std::uint16_t>(cash));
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

        // The label is signed end to end: `floor` is an int (FloorRegistry's range is
        // kMinFloor -127 .. kMaxFloor +127) and the column is std::int16_t, so a
        // descending floor round-trips. It used to arrive here as std::uint16_t, i.e.
        // floor -50 already wrecked into 65486 before the store.
        pool.set_floor(id, static_cast<std::int16_t>(floor));
        // Demographics: age from the spec window, sex, height from age.
        std::uint8_t age =
            static_cast<std::uint8_t>(ageLo + static_cast<int>(r % static_cast<std::uint32_t>(ageSpan)));
        pool.age(id) = age;
        const std::uint8_t sex = (r & 0x100u) ? SexFemale : SexMale;
        pool.sex(id) = sex;
        {
            const std::uint32_t nr = hash_u32(r ^ 0x4e414d45u);
            const std::uint32_t sr = hash_u32(nr ^ 0x5355524eu);
            const char* firstName =
                (sex == SexFemale ? kFirstNamesFemale : kFirstNamesMale)
                    [nr % kFirstNameCount];
            const char* lastName =
                (sex == SexFemale ? kSurnamesFemale : kSurnamesMale)
                    [sr % kSurnameCount];
            pool.set_name(id, firstName, lastName);
        }
        pool.height_mm(id) = height_for_age(age, hash_u32(r));

        // Здесь сеялся безымянный блок перков — восемь байт 3..15 из хеша на
        // каждую голову. ЭТО БЫЛ ЕДИНСТВЕННЫЙ ПИСАТЕЛЬ в src/, и читателей у него
        // не было ни одного: 8 МиБ таблицы при 2^20 и 8 Б в каждой строке сейва
        // уходили в никуда. Снесено 2026-10-12 решением владельца («перков пока
        // нет и не будет до пострелиза») — надгробие с числами в шапке
        // [npc_pool.h]. Демография выше (возраст/пол/рост) и уровень/фракция
        // ниже остаются: у них читатели есть.
        //
        // ПОСЕВ РОЛИ УШЁЛ ОТСЮДА 2026-11-08 вместе со снесённой системой ролей
        // (`pool.role(id) = role_for(id, spec.kind)`). Различие тел на этаже
        // несёт `spec.factionMix` — это ДАННЫЕ строки этажа, а не пять
        // архетипов с шестью десятками чисел в заголовке.
        // АНКЕТА РОЖДАЕТСЯ С ЗАПИСЬЮ (шаг 2 анкеты, S30 п.7): лист целиком —
        // уровень и розданные по нему очки — одним роллом, сид — id записи.
        // Тот же ролл `embody_as_player` делал на лету, поэтому лист игрока
        // бит-в-бит прежний; у жителя он теперь есть и без воплощения.
        // Здоровье — по листу той же дверью (`give_sheet`), не литералом 100.
        give_sheet(pool, id,
                   random_rpg(static_cast<std::uint8_t>(1 + (r % 10u)), id));
        pool.faction(id) = sample_faction(spec.factionMix, hash_u32(r ^ 0x51ed270bu));
        seed_pocket(pool, id, floor, spec, r);
        ++placed;
    }

    if (placed == 0) return kInvalidNpc;

    // The middle record of the seeded range is the player candidate. It becomes
    // "the player" only when embody_as_player() sets the NpcPlayer bit; here we
    // just pick the id. ГДЕ он встанет, решает доселение, как у любого жителя.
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
