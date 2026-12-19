#include "game/chronicle.h"
#include "game/save.h"

namespace chronicle_suite {

using namespace giga;
using namespace giga::game;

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
    CHECK(back.at(wire[0].seq)->tick == 100u);
    // Ответы совпадают с теми, что давала живая летопись в свой момент.
    CHECK(chronicle_near(back, 0, roomA, nowAfterLoad) ==
          chronicle_near(ch, 0, roomA, 250u));
    CHECK(chronicle_near(back, -7, roomA, nowAfterLoad) == 1);
    CHECK(chronicle_near(back, 0, roomB, nowAfterLoad) == 1);
    CHECK(chronicle_near_kind(back, 0, roomA, kVerbHeal, nowAfterLoad) == 1);
    CHECK(chronicle_recent(back, kVerbKill, nowAfterLoad) == 1);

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

    // Сейв, объявивший фактов больше, чем летопись способна помнить,
    // отвергается ДО всякого чтения тела.
    SaveState tooMany;
    tooMany.facts.assign(Chronicle::kCapacity + Chronicle::kPlanCapacity + 1u, Fact{});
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

} // namespace chronicle_suite

static void test_chronicle_all() {
    chronicle_suite::test_chronicle_save_rebuilds_chains();
}
