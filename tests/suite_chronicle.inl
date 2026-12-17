#include "app/bloknet_proc.h"
#include "game/chronicle.h"
#include "game/floor_kind.h"
#include "game/save.h"
#include <unordered_set>

namespace chronicle_suite {

using namespace giga;
using namespace giga::game;

static void test_chronicle_kinds_are_data() {
    // Ровно пять родов помнятся, и это те самые пять строк verbs.csv.
    int remembered = 0;
    for (VerbId v = 0; v < kVerbCount; ++v)
        if (fact_kind_remembered(v)) ++remembered;
    CHECK(remembered == 7);
    CHECK(fact_kind_remembered(kVerbToilet));
    CHECK(fact_kind_remembered(kVerbHeal));
    CHECK(fact_kind_remembered(kVerbStrike));
    CHECK(fact_kind_remembered(kVerbKill));
    CHECK(fact_kind_remembered(kVerbRob));
    CHECK(fact_kind_remembered(kVerbSamosbor));
    CHECK(fact_kind_remembered(kVerbSamosborEnd));
    // Пятнадцать нулей: «мир этого не помнит» — и это ОТКАЗ, а не молчание.
    Chronicle ch;
    ch.init();
    const VerbId peaceful[5] = {kVerbSleep, kVerbEat, kVerbWork, kVerbWander,
                                kVerbCraft};
    for (VerbId v : peaceful) {
        CHECK(!fact_kind_remembered(v));
        CHECK(!ch.file(100u, v, 1u, kInvalidNpc, 0, 5u));
    }
    CHECK(ch.live() == 0);
    CHECK(ch.filed() == 0);
    // И тот же вызов с ПЛАТНЫМ родом проходит — то есть отказ выше про род, а
    // не про аргументы (обратная полярность той же мутации).
    CHECK(ch.file(100u, kVerbKill, 1u, 2u, 0, 5u));
    CHECK(ch.live() == 1);
}

static void test_chronicle_windows_derived() {
    CHECK(fact_window_ticks(kVerbKill) == 2 * fact_window_ticks(kVerbToilet));
    CHECK(fact_window_ticks(kVerbToilet) == 2 * fact_window_ticks(kVerbStrike));
    CHECK(fact_window_ticks(kVerbToilet) == 65536);
    CHECK(fact_window_ticks(kVerbWander) == 0);
    CHECK(kFactWindowMax == fact_window_ticks(kVerbKill));

    // Удар и убийство в одной комнате в один тик; спрашиваем через пять минут
    // (37 500 тиков: больше окна удара 32 768, меньше окна убийства 131 072).
    Chronicle ch;
    ch.init();
    const RoomId room = 42;
    CHECK(ch.file(1000u, kVerbStrike, 1u, 2u, 0, room));
    CHECK(ch.file(1000u, kVerbKill, 1u, 3u, 0, room));
    const std::uint64_t now = 1000u + 37500u;
    CHECK(chronicle_near_kind(ch, 0, room, kVerbStrike, now) == 0);
    CHECK(chronicle_near_kind(ch, 0, room, kVerbKill, now) == 1);
    // «Рядом» видит убийство и НЕ видит удар — то есть у каждого звена цепи
    // работает СВОЁ окно, а не окно головы.
    const Fact* newest = nullptr;
    CHECK(chronicle_near(ch, 0, room, now, &newest) == 1);
    CHECK(newest != nullptr && newest->kind == kVerbKill);
    // В тот же тик помнятся оба — окно не отсекает свежее.
    CHECK(chronicle_near(ch, 0, room, 1000u) == 2);
    // И у мира тот же ответ по роду (запрос «недавно»).
    CHECK(chronicle_recent(ch, kVerbStrike, now) == 0);
    CHECK(chronicle_recent(ch, kVerbKill, now) == 1);
    CHECK(chronicle_recent(ch, kVerbWander, 1000u) == 0); // род без памяти
}

static void test_chronicle_seq_orders_one_tick() {
    Chronicle ch;
    ch.init();
    const RoomId room = 7;
    CHECK(ch.file(500u, kVerbRob, 1u, 2u, 0, room));
    CHECK(ch.file(500u, kVerbHeal, 1u, 2u, 0, room));
    CHECK(ch.live() == 2);
    CHECK(ch.nth(0)->tick == ch.nth(1)->tick); // время одно
    CHECK(ch.nth(0)->seq + 1 == ch.nth(1)->seq); // порядок — разный
    // Голова цепи — ПОСЛЕДНИЙ, а не первый с этим тиком.
    const Fact* head = ch.bucket_head(room);
    CHECK(head != nullptr && head->kind == kVerbHeal);
    CHECK(ch.chain_next(*head) != nullptr);
    CHECK(ch.chain_next(*head)->kind == kVerbRob);
    CHECK(ch.chain_next(*ch.chain_next(*head)) == nullptr); // цепь кончилась
}

static void test_chronicle_three_queries() {
    Chronicle ch;
    ch.init();
    const RoomId roomA = 11;
    const RoomId roomB = 12;
    const RoomId roomCollide =
        static_cast<RoomId>(roomA + Chronicle::kBuckets);
    CHECK(Chronicle::bucket_of(roomA) == Chronicle::bucket_of(roomCollide));
    CHECK(roomA != roomCollide);

    CHECK(ch.file(10u, kVerbKill, 1u, 2u, /*floor*/ 0, roomA));
    CHECK(ch.file(11u, kVerbKill, 3u, 4u, /*floor*/ 0, roomCollide));
    CHECK(ch.file(12u, kVerbStrike, 5u, 6u, /*floor*/ 0, roomA));
    CHECK(ch.file(13u, kVerbKill, 7u, 8u, /*floor*/ -3, roomA)); // другой этаж
    CHECK(ch.file(14u, kVerbRob, 9u, kInvalidNpc, /*floor*/ 0, roomB));

    const std::uint64_t now = 20u;
    // «РЯДОМ» — только своя комната своего этажа: два факта (kill + strike).
    CHECK(chronicle_near(ch, 0, roomA, now) == 2);
    CHECK(chronicle_near(ch, 0, roomCollide, now) == 1);  // коллизия не смешала
    CHECK(chronicle_near(ch, -3, roomA, now) == 1);       // чужой этаж — свой счёт
    CHECK(chronicle_near(ch, 0, roomB, now) == 1);
    CHECK(chronicle_near(ch, 0, 999u, now) == 0);         // в комнате без фактов
    // «РЯДОМ ЭТОГО РОДА» — пересечение: в roomA на этаже 0 одно убийство.
    CHECK(chronicle_near_kind(ch, 0, roomA, kVerbKill, now) == 1);
    CHECK(chronicle_near_kind(ch, 0, roomA, kVerbStrike, now) == 1);
    CHECK(chronicle_near_kind(ch, 0, roomA, kVerbRob, now) == 0);
    // «НЕДАВНО» — мир целиком, без оглядки на место: три убийства, где бы ни.
    const Fact* newest = nullptr;
    CHECK(chronicle_recent(ch, kVerbKill, now, &newest) == 3);
    CHECK(newest != nullptr && newest->floor == -3); // свежайшее из трёх
    CHECK(chronicle_recent(ch, kVerbRob, now) == 1);
    CHECK(chronicle_recent(ch, kVerbToilet, now) == 0);

    // Коридор (kNoRoom) — законное место факта, а не причина потерять его.
    CHECK(ch.file(15u, kVerbStrike, 20u, 21u, 0, kNoRoom));
    CHECK(chronicle_near(ch, 0, kNoRoom, now) == 1);
}

static void test_chronicle_self_truncates() {
    Chronicle ch;
    ch.init();
    const RoomId room = 3;
    // Переполнить кольцо ровно на одну запись.
    const std::uint32_t over = Chronicle::kCapacity + 1u;
    for (std::uint32_t i = 0; i < over; ++i)
        CHECK(ch.file(1000u, kVerbKill, i, kInvalidNpc, 0, room));
    CHECK(ch.filed() == over);
    CHECK(ch.live() == Chronicle::kCapacity);
    CHECK(ch.forgotten() == 1u);
    // Факт 0 ВЫТЕСНЕН: его seq в кольце уже не живёт, и `at` молчит.
    CHECK(!ch.alive(0u));
    CHECK(ch.at(0u) == nullptr);
    CHECK(ch.alive(1u));
    // Цепь комнаты самоусеклась ровно на вытесненном звене: обход даёт
    // kCapacity звеньев и кончается — ни мёртвой ссылки, ни зацикливания.
    std::uint32_t walked = 0;
    for (const Fact* f = ch.bucket_head(room); f != nullptr;
         f = ch.chain_next(*f)) {
        ++walked;
        CHECK(walked <= Chronicle::kCapacity); // страховка от цикла
    }
    CHECK(walked == Chronicle::kCapacity);
    // И запрос отвечает по живому, а не по забытому.
    CHECK(chronicle_near(ch, 0, room, 1000u) == Chronicle::kCapacity);
    // Голова — самый свежий (subject = последний поданный номер).
    const Fact* head = ch.bucket_head(room);
    CHECK(head != nullptr && head->subject == over - 1u);
}

static void test_chronicle_save_rebuilds_chains() {
    Chronicle ch;
    ch.init();
    const RoomId roomA = 21;
    const RoomId roomB = 22;
    CHECK(ch.file(100u, kVerbKill, 1u, 2u, 0, roomA));
    CHECK(ch.file(150u, kVerbStrike, 3u, 4u, 0, roomB));
    CHECK(ch.file(200u, kVerbRob, 5u, kInvalidNpc, -7, roomA));
    CHECK(ch.file(250u, kVerbHeal, 6u, 7u, 0, roomA));

    std::vector<Fact> wire;
    ch.save_facts(wire);
    CHECK(wire.size() == 4);
    CHECK(wire[0].tick == 100u && wire[3].tick == 250u); // от старого к свежему
    for (Fact& f : wire) f.nextInRoom = 123456u;

    Chronicle back;
    back.init();
    const std::uint64_t nowAfterLoad = 250u;
    CHECK(back.load_facts(wire.data(), wire.size()));
    CHECK(back.live() == 4);
    CHECK(back.filed() == wire.back().seq + 1u);
    CHECK(back.bucket_head(roomA)->tick == 250u);
    CHECK(back.at(wire[0].seq)->tick == 100u);
    // Ответы совпадают с теми, что давала живая летопись в свой момент.
    CHECK(chronicle_near(back, 0, roomA, nowAfterLoad) ==
          chronicle_near(ch, 0, roomA, 250u));
    CHECK(chronicle_near(back, -7, roomA, nowAfterLoad) == 1);
    CHECK(chronicle_near(back, 0, roomB, nowAfterLoad) == 1);
    CHECK(chronicle_near_kind(back, 0, roomA, kVerbHeal, nowAfterLoad) == 1);
    CHECK(chronicle_recent(back, kVerbKill, nowAfterLoad) == 1);
    // Цепь roomA пересобрана целиком и в том же порядке: heal → kill (rob той
    // же комнаты лежит на другом ЭТАЖЕ и в цепи стоит между ними).
    const Fact* h = back.bucket_head(roomA);
    CHECK(h != nullptr && h->kind == kVerbHeal);
    CHECK(back.chain_next(*h) != nullptr);
    CHECK(back.chain_next(*h)->kind == kVerbRob);

    std::vector<Fact> broken = wire;
    const std::uint32_t s0 = broken[0].seq;
    broken[0].seq = broken[1].seq;
    broken[1].seq = s0;
    Chronicle refused;
    refused.init();
    CHECK(!refused.load_facts(broken.data(), broken.size()));
    CHECK(refused.live() == 0);
    std::vector<Fact> gapped = wire;
    gapped[2].seq += 100u;
    gapped[3].seq += 100u;
    CHECK(!refused.load_facts(gapped.data(), gapped.size()));
    // Пустая пачка — законная загрузка (новый мир), а не отказ.
    CHECK(refused.load_facts(nullptr, 0));

    std::vector<Fact> late;
    for (std::uint32_t i = 0; i < 10u; ++i)
        late.push_back(Fact{500u + i, 5000u + i, kFactNone, i, kInvalidNpc, 2,
                            static_cast<RoomId>(30u + i), kVerbKill, {}});
    const std::uint64_t lateNow = 510u;
    Chronicle resumed;
    resumed.init();
    CHECK(resumed.load_facts(late.data(), late.size()));
    CHECK(resumed.live() == 10u);
    CHECK(resumed.forgotten() == 5000u);
    CHECK(resumed.filed() == 5010u);
    CHECK(!resumed.alive(4999u));          // ниже окна — забыто
    CHECK(resumed.at(4999u) == nullptr);
    CHECK(resumed.alive(5000u));
    // «Недавно» видит РОВНО десять убийств, а не кольцо пустых слотов.
    CHECK(chronicle_recent(resumed, kVerbKill, lateNow) == 10u);
    CHECK(chronicle_near(resumed, 2, 35u, lateNow) == 1u);
    // Подшивка продолжает счёт с сохранённого номера, а не с нуля.
    CHECK(resumed.file(lateNow, kVerbRob, 7u, kInvalidNpc, 2, 35u));
    CHECK(resumed.filed() == 5011u);
    CHECK(chronicle_near(resumed, 2, 35u, lateNow) == 2u);

    // КРУГ ЧЕРЕЗ RUN.SAV (v27): секция фактов едет и возвращается байт в байт
    // по значащим полям — ширина 25 Б на факт, не sizeof(Fact).
    SaveState out;
    ch.save_facts(out.facts);
    std::vector<std::uint8_t> bytes;
    save_write(out, bytes);
    CHECK(bytes.size() == save_bytes_for(0, 0, out.facts.size()));
    SaveState in;
    SaveError err = SaveError::Count;
    CHECK(save_read(bytes.data(), bytes.size(), in, &err));
    CHECK(err == SaveError::None);
    CHECK(in.facts.size() == out.facts.size());
    for (std::size_t i = 0; i < in.facts.size(); ++i) {
        CHECK(in.facts[i].tick == out.facts[i].tick);
        CHECK(in.facts[i].seq == out.facts[i].seq);
        CHECK(in.facts[i].subject == out.facts[i].subject);
        CHECK(in.facts[i].object == out.facts[i].object);
        CHECK(in.facts[i].floor == out.facts[i].floor);
        CHECK(in.facts[i].room == out.facts[i].room);
        CHECK(in.facts[i].kind == out.facts[i].kind);
    }
    // Сейв, объявивший фактов больше, чем летопись способна помнить,
    // отвергается ДО всякого чтения тела.
    SaveState tooMany;
    tooMany.facts.assign(Chronicle::kCapacity + 1u, Fact{});
    for (std::size_t i = 0; i < tooMany.facts.size(); ++i) {
        tooMany.facts[i].seq = static_cast<std::uint32_t>(i);
        tooMany.facts[i].kind = kVerbKill;
    }
    std::vector<std::uint8_t> big;
    save_write(tooMany, big);
    SaveState nope;
    SaveError bigErr = SaveError::Count;
    CHECK(!save_read(big.data(), big.size(), nope, &bigErr));
    CHECK(bigErr == SaveError::SizeMismatch);
}

static void test_chronicle_line_is_a_view() {
    NpcPool pool;
    pool.init();
    const NpcId a = pool.spawn();
    const NpcId b = pool.spawn();
    pool.faction(a) = static_cast<std::uint16_t>(Faction::Wild);
    pool.faction(b) = static_cast<std::uint16_t>(Faction::Citizens);

    Chronicle ch;
    ch.init();
    CHECK(ch.file(1000u, kVerbKill, a, b, -3, 17u));
    const Fact* f = ch.bucket_head(17u);
    CHECK(f != nullptr);

    char line[160] = {};
    const std::size_t n = fact_line(*f, pool, 1000u + 125u * 42u, line,
                                    sizeof(line));
    CHECK(n > 0);
    CHECK(n < sizeof(line));
    CHECK(line[n] == '\0');
    // Глагол — из verbs.csv (а не литерал здесь), подлежащее — из пула.
    CHECK(std::strstr(line, kVerbNames[kVerbKill]) != nullptr);
    CHECK(std::strstr(line, faction_name(Faction::Wild)) != nullptr);
    CHECK(std::strstr(line, faction_name(Faction::Citizens)) != nullptr);
    CHECK(std::strstr(line, "42") != nullptr); // 42 с назад — возраст из тиков

    // Факт без жертвы — короткая форма, без стрелки.
    CHECK(ch.file(1000u, kVerbToilet, a, kInvalidNpc, -3, 18u));
    const Fact* g = ch.bucket_head(18u);
    CHECK(g != nullptr);
    char line2[160] = {};
    CHECK(fact_line(*g, pool, 1000u, line2, sizeof(line2)) > 0);
    CHECK(std::strstr(line2, "→") == nullptr);
    // Тесный буфер не рвёт ничего и возвращает честную длину.
    char tiny[8] = {};
    const std::size_t m = fact_line(*g, pool, 1000u, tiny, sizeof(tiny));
    CHECK(m == sizeof(tiny) - 1);
    CHECK(tiny[sizeof(tiny) - 1] == '\0');

    // U2.5: при заполненном имени и фамилии в летописи видны и Имя Фамилия,
    // и фракция (а не безликое #id).
    const NpcId c = pool.spawn();
    const NpcId d = pool.spawn();
    pool.faction(c) = static_cast<std::uint16_t>(Faction::Liquidators);
    pool.faction(d) = static_cast<std::uint16_t>(Faction::Cultists);
    pool.set_name(c, "Иван", "Петров");
    pool.set_name(d, "Анна", "Волкова");
    CHECK(ch.file(1100u, kVerbStrike, c, d, 0, 19u));
    const Fact* named = ch.bucket_head(19u);
    CHECK(named != nullptr);
    char lineNamed[256] = {};
    const std::size_t nn =
        fact_line(*named, pool, 1100u, lineNamed, sizeof(lineNamed));
    CHECK(nn > 0 && nn < sizeof(lineNamed));
    CHECK(std::strstr(lineNamed, "Иван Петров") != nullptr);
    CHECK(std::strstr(lineNamed, "Анна Волкова") != nullptr);
    CHECK(std::strstr(lineNamed, faction_name(Faction::Liquidators)) != nullptr);
    CHECK(std::strstr(lineNamed, faction_name(Faction::Cultists)) != nullptr);

    pool.kill(d);
    char lineDead[256] = {};
    (void)fact_line(*named, pool, 1100u, lineDead, sizeof(lineDead));
    CHECK(std::strstr(lineDead, "Анна Волкова") != nullptr);
    CHECK(std::strstr(lineDead, "†") != nullptr);
    pool.set_recycling(true);
    const NpcId reborn = pool.spawn();
    CHECK(reborn == d);
    pool.set_name(reborn, "Новенький", "Слот");
    char lineReborn[256] = {};
    (void)fact_line(*named, pool, 1100u, lineReborn, sizeof(lineReborn));
    CHECK(std::strstr(lineReborn, "Новенький") == nullptr);
    CHECK(std::strstr(lineReborn, "забытый") != nullptr);
}

static void test_procedural_bloknet_sut() {
    static_assert(kBloknetGrammarCount >= 500u, "bloknet grammar floor");
    std::size_t bakedRows = 0u;
    for (std::uint16_t sz : kBloknetSlotSize) bakedRows += sz;
    CHECK(bakedRows == kBloknetGrammarCount);

    const std::string_view cyrSample = "Сводка по #15 Скотобойне и #20 Криосводу: гермодверь держит.";
    int badTrunc = 0;
    for (std::size_t cap = 0u; cap <= cyrSample.size(); ++cap) {
        const std::string_view cut = bloknet_proc_truncate_utf8(cyrSample, cap);
        CHECK_LOOP(badTrunc, cut.size() <= cap && bloknet_proc_valid_utf8(cut));
    }
    CHECK(badTrunc == 0);

    BloknetProcInput base{};
    base.runSeed = 0x12345678u;
    base.currentFloor = 6;
    base.simTick = 1000u;
    const std::uint64_t k0 = bloknet_proc_dirty_key(base);
    BloknetProcInput sameShift = base;
    sameShift.simTick = 2000u;
    CHECK(bloknet_proc_dirty_key(sameShift) == k0);
    BloknetProcInput nextShift = base;
    nextShift.simTick = kShiftTicks + 1000u;
    CHECK(bloknet_proc_dirty_key(nextShift) != k0);
    BloknetProcInput otherFloor = base;
    otherFloor.currentFloor = 15;
    CHECK(bloknet_proc_dirty_key(otherFloor) != k0);

    std::vector<BloknetProcPost> runA;
    std::vector<BloknetProcPost> runB;
    bloknet_proc_generate(base, runA);
    bloknet_proc_generate(base, runB);
    int badDet = (runA.size() != runB.size() || runA.empty()) ? 1 : 0;
    for (std::size_t i = 0u; i < runA.size() && badDet == 0; ++i) {
        if (runA[i].id != runB[i].id || runA[i].title != runB[i].title ||
            runA[i].body != runB[i].body || runA[i].authorTag != runB[i].authorTag) {
            ++badDet;
        }
    }
    CHECK(badDet == 0);

    std::unordered_set<std::string> uniqueOps;
    std::size_t totalOps = 0u;
    int badUtf8 = 0;
    int badEmpty = 0;
    int badPlaceholder = 0;
    int badIdRange = 0;
    int badIdCollision = 0;
    int badReplyGraph = 0;
    int badTopicCoherence = 0;
    int badRefLink = 0;

    std::vector<BloknetProcPost> posts;
    for (std::uint32_t s = 0u; s < 140u; ++s) {
        BloknetProcInput in{};
        in.runSeed = 0x9e3779b9u ^ (s * 2654435761u);
        in.currentFloor = kFloorClaims[s % kFloorClaimCount].number;
        in.simTick = static_cast<std::uint64_t>(s % 32u) * kShiftTicks + 512u;
        in.samosborWarning = (s % 11u == 1u);
        in.samosborActive = (s % 13u == 2u);
        in.samosborAftermath = (s % 17u == 3u);
        in.samosborCount = static_cast<std::uint16_t>(s % 7u);
        in.powerOutages = (s % 9u == 0u) ? (1u + (s % 3u)) : 0u;
        in.waterBreaches = (s % 10u == 0u) ? (1u + (s % 2u)) : 0u;
        in.psi01 = (s % 7u == 0u) ? 0.22f : ((s % 5u == 0u) ? 0.42f : 0.92f);

        if (s % 2u == 0u) {
            BloknetProcEvent& ev = in.events[in.eventCount++];
            static constexpr BloknetProcEventKind kKinds[8] = {
                BloknetProcEventKind::ChronicleKill,
                BloknetProcEventKind::ChronicleStrike,
                BloknetProcEventKind::ChronicleRob,
                BloknetProcEventKind::ChronicleHeal,
                BloknetProcEventKind::MacroAccident,
                BloknetProcEventKind::MacroMigration,
                BloknetProcEventKind::MacroBirth,
                BloknetProcEventKind::MacroYearTurn,
            };
            ev.kind = kKinds[(s / 2u) % 8u];
            ev.floor = kFloorClaims[(s + 5u) % kFloorClaimCount].number;
            ev.tick = in.simTick;
            ev.seq = 100u + s;
            ev.param = 1u + (s % 5u);
            ev.factSummary = "Событие сектора: патруль доложил о контакте у шлюза";
        }

        bloknet_proc_generate(in, posts);
        std::unordered_set<std::uint32_t> snapIds;
        for (const BloknetProcPost& p : posts) {
            CHECK_LOOP(badIdRange,
                       p.id >= kBloknetProcIdBase && p.id <= kBloknetProcIdMax);
            CHECK_LOOP(badIdCollision, snapIds.insert(p.id).second);
            CHECK_LOOP(badUtf8, bloknet_proc_valid_utf8(p.title) &&
                                    bloknet_proc_valid_utf8(p.body) &&
                                    bloknet_proc_valid_utf8(p.authorTag) &&
                                    bloknet_proc_valid_utf8(p.floorTag));
            CHECK_LOOP(badEmpty, !p.body.empty() && !p.authorTag.empty() &&
                                     !p.floorTag.empty() &&
                                     (p.parentId != 0u || !p.title.empty()));
            const bool hasBrace =
                p.title.find('{') != std::string::npos ||
                p.title.find('}') != std::string::npos ||
                p.body.find('{') != std::string::npos ||
                p.body.find('}') != std::string::npos;
            CHECK_LOOP(badPlaceholder, !hasBrace);
        }

        for (const BloknetProcPost& op : posts) {
            if (op.parentId != 0u) continue;
            ++totalOps;
            uniqueOps.insert(op.title + "\n" + op.body);
            std::uint32_t repCnt = 0u;
            std::unordered_set<std::uint32_t> threadIds;
            threadIds.insert(op.id);
            for (const BloknetProcPost& r : posts) {
                if (r.parentId != op.id) continue;
                ++repCnt;
                threadIds.insert(r.id);
                CHECK_LOOP(badTopicCoherence,
                           r.topic == op.topic && r.board == op.board);
            }
            CHECK_LOOP(badReplyGraph, repCnt >= 2u && repCnt <= 5u);
            for (const BloknetProcPost& r : posts) {
                if (r.parentId != op.id) continue;
                std::size_t pos = 0u;
                bool sawRef = false;
                while ((pos = r.body.find(">>", pos)) != std::string::npos) {
                    pos += 2u;
                    std::uint32_t refId = 0u;
                    std::size_t digits = 0u;
                    while (pos < r.body.size() && r.body[pos] >= '0' &&
                           r.body[pos] <= '9') {
                        refId = refId * 10u + static_cast<std::uint32_t>(r.body[pos] - '0');
                        ++pos;
                        ++digits;
                    }
                    if (digits > 0u) {
                        sawRef = true;
                        CHECK_LOOP(badRefLink, threadIds.count(refId) == 1u);
                    }
                }
                CHECK_LOOP(badRefLink, sawRef);
            }
        }
    }

    CHECK(totalOps >= 500u);
    CHECK(badUtf8 == 0);
    CHECK(badEmpty == 0);
    CHECK(badPlaceholder == 0);
    CHECK(badIdRange == 0);
    CHECK(badIdCollision == 0);
    CHECK(badReplyGraph == 0);
    CHECK(badTopicCoherence == 0);
    CHECK(badRefLink == 0);
    CHECK(uniqueOps.size() * 100u >= totalOps * 95u);

    std::size_t calmOps = 0u;
    std::size_t calmMad = 0u;
    std::size_t hotOps = 0u;
    std::size_t hotMad = 0u;
    for (std::uint32_t s = 0u; s < 100u; ++s) {
        BloknetProcInput calm{};
        calm.runSeed = 0x55aa1100u + s * 7919u;
        calm.currentFloor = 6;
        calm.simTick = static_cast<std::uint64_t>(s) * kShiftTicks;
        calm.psi01 = 1.0f;
        bloknet_proc_generate(calm, posts);
        for (const BloknetProcPost& p : posts) {
            if (p.parentId != 0u) continue;
            ++calmOps;
            if (p.isMadness) ++calmMad;
        }

        BloknetProcInput hot = calm;
        hot.currentFloor = -2;
        hot.samosborActive = true;
        hot.psi01 = 0.20f;
        bloknet_proc_generate(hot, posts);
        for (const BloknetProcPost& p : posts) {
            if (p.parentId != 0u) continue;
            ++hotOps;
            if (p.isMadness) ++hotMad;
        }
    }
    CHECK(calmOps > 0u && calmMad * 100u >= calmOps * 2u &&
          calmMad * 100u <= calmOps * 18u);
    CHECK(hotOps > 0u && hotMad * 100u > hotOps * 25u &&
          hotMad * 100u < hotOps * 75u);

    NpcPool pool;
    pool.init();
    const NpcId a = pool.spawn();
    const NpcId b = pool.spawn();
    pool.faction(a) = static_cast<std::uint16_t>(Faction::Liquidators);
    pool.faction(b) = static_cast<std::uint16_t>(Faction::Wild);
    pool.set_name(a, "Борис", "Кротов");
    pool.set_name(b, "Глеб", "Сыч");
    Chronicle ch;
    ch.init();
    const std::uint64_t evTick = 3ull * kShiftTicks + 400u;
    CHECK(ch.file(evTick, kVerbKill, a, b, 15, 9u));
    char fline[192] = {};
    (void)fact_line(*ch.nth(0), pool, evTick + 125u, fline, sizeof fline);

    BloknetProcInput liveIn{};
    liveIn.runSeed = 0x77771234u;
    liveIn.currentFloor = 20;
    liveIn.simTick = evTick + 125u;
    liveIn.events[0].kind = BloknetProcEventKind::ChronicleKill;
    liveIn.events[0].floor = 15;
    liveIn.events[0].tick = evTick;
    liveIn.events[0].seq = 1u;
    liveIn.events[0].factSummary = fline;
    liveIn.eventCount = 1u;
    bloknet_proc_generate(liveIn, posts);

    bool foundFloor15Event = false;
    bool foundFloor20Shift = false;
    for (const BloknetProcPost& p : posts) {
        if (p.parentId != 0u) continue;
        if (p.floorTag == "ЭТ-15" && p.body.find("Борис Кротов") != std::string::npos &&
            p.title.find("[Y0 S03]") != std::string::npos) {
            foundFloor15Event = true;
        }
        if (p.floorTag == "ЭТ-20") {
            foundFloor20Shift = true;
        }
    }
    CHECK(foundFloor15Event);
    CHECK(foundFloor20Shift);
}

} // namespace chronicle_suite

static void test_chronicle_all() {
    chronicle_suite::test_chronicle_kinds_are_data();
    chronicle_suite::test_chronicle_windows_derived();
    chronicle_suite::test_chronicle_seq_orders_one_tick();
    chronicle_suite::test_chronicle_three_queries();
    chronicle_suite::test_chronicle_self_truncates();
    chronicle_suite::test_chronicle_save_rebuilds_chains();
    chronicle_suite::test_chronicle_line_is_a_view();
    chronicle_suite::test_procedural_bloknet_sut();
}
