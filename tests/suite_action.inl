#include "game/action.h"

namespace action_suite {

using namespace giga;
using namespace giga::game;

static ActCarrier carry(std::uint32_t len, std::uint32_t windup = 0,
                        bool right = false) {
    const auto ms = static_cast<std::uint32_t>(kSimStepMs);
    return ActCarrier{.windupMs = windup * ms, .lenMs = len * ms, .right = right};
}

static void test_action_busy_is_a_question() {
    Acting a{};
    // Свежий носитель свободен всеми слотами.
    for (std::size_t i = 0; i < kActSlotCount; ++i)
        CHECK(!act_busy(a.slot[i], 0u));
    CHECK(!acting_open(a, 0u));

    CHECK(act_start(a, kActMaul, carry(10), 100u));
    CHECK(acting_busy(a, ActSlot::Body, 100u));
    CHECK(acting_busy(a, ActSlot::Body, 109u));
    CHECK(!acting_busy(a, ActSlot::Body, 110u)); // окно кончилось РОВНО тут
    CHECK(!acting_busy(a, ActSlot::Body, 1000u));
    CHECK(acting_open(a, 100u));
    CHECK(!acting_open(a, 110u));
    // Чем занят — род из строки; свободный слот отвечает «ничем».
    CHECK(acting_what(a, ActSlot::Body, 100u) == kActMaul);
    CHECK(acting_what(a, ActSlot::Body, 110u) == kActionCount);

    // ЧАСТНЫЙ СЛУЧАЙ НОЛЬ: носитель длины не дал, у строки `maul` её тоже нет —
    // действие законно и мгновенно, занятости нет ни на один тик.
    Acting z{};
    CHECK(act_start(z, kActMaul, carry(0), 50u));
    CHECK(!acting_busy(z, ActSlot::Body, 50u));

    // Глагола без строки не бывает — id вне таблицы отвергается.
    CHECK(!act_start(z, static_cast<ActionId>(kActionCount), carry(10), 50u));
    CHECK(!acting_busy(z, ActSlot::HandL, 50u));

    // Часы НЕ идут назад: вопрос о прошлом тике не даёт огромного беззнакового
    // «прошло» (та же ловушка, что и у перебазированной летописи).
    Acting past{};
    CHECK(act_start(past, kActMaul, carry(10), 100u));
    CHECK(acting_busy(past, ActSlot::Body, 1u));
}

static void test_action_is_monotone() {
    Acting a{};
    CHECK(act_start(a, kActReload, carry(100), 10u));
    // ВТОРОЙ ПИСАТЕЛЬ НЕВОЗМОЖЕН: пока окно идёт, начать заново нельзя — ни
    // тем же действием, ни другим. Это и есть лечение шрама донора.
    CHECK(!act_start(a, kActReload, carry(100), 50u));
    CHECK(!act_start(a, kActShoot, carry(5), 50u));
    // Окно не удлинилось и не укоротилось от попыток.
    CHECK(act_slot(a, ActSlot::HandL).durTicks == 100);
    CHECK(act_slot(a, ActSlot::HandL).startTick == 10u);
    CHECK(!acting_busy(a, ActSlot::HandL, 110u));
    // А после окна — законно.
    CHECK(act_start(a, kActShoot, carry(5), 110u));

    Acting d{};
    CHECK(act_start(d, kActMaul, carry(0, 40), 0u));
    CHECK(act_owes(act_slot(d, ActSlot::Body)));
    CHECK(!acting_busy(d, ActSlot::Body, 60u));                 // по времени — всё
    CHECK(!act_start(d, kActMaul, carry(10), 60u)); // по смыслу — нет
    // ...а окно с контактом ВНУТРИ, истёкшее без опроса, не держит никого:
    // его судьба — дело его системы, и удар не должен стоять вечно.
    Acting m{};
    CHECK(act_start(m, kActMaul, carry(40), 0u));
    CHECK(!act_owes(act_slot(m, ActSlot::Body)));
    CHECK(act_start(m, kActMaul, carry(10), 60u));
    // Долг отдан опросом — и слот свободен.
    CHECK(acting_take_apply(d, ActSlot::Body, 60u));
    CHECK(act_start(d, kActMaul, carry(10), 60u));

    const ActionId sip = kVerbAction[kVerbDrink];
    CHECK(sip < kActionCount);
    Acting f{};
    CHECK(act_start(f, sip, carry(10), 100u));
    CHECK(act_is_flow(act_slot(f, ActSlot::Body)));
    CHECK(!act_is_flow(act_slot(d, ActSlot::Body)));         // удар — не поток
    CHECK(!acting_take_apply(f, ActSlot::Body, 200u));        // контакта у потока нет
    CHECK(acting_take_flow(f, ActSlot::Body, 100u) == 0u);    // тик начала — ноль
    CHECK(acting_take_flow(f, ActSlot::Body, 103u) == 3u);
    CHECK(acting_take_flow(f, ActSlot::Body, 103u) == 0u);    // дважды не отдаёт
    CHECK(act_slot(f, ActSlot::Body).applied == 0);
    CHECK(act_owes(act_slot(f, ActSlot::Body)));
    CHECK(act_open(act_slot(f, ActSlot::Body), 150u));        // истекло, но должно
    CHECK(!act_start(f, kActMaul, carry(5), 150u));
    CHECK(acting_take_flow(f, ActSlot::Body, 150u) == 7u);    // хвост — разом, не больше длины
    CHECK(act_slot(f, ActSlot::Body).applied == 1);
    CHECK(!act_open(act_slot(f, ActSlot::Body), 150u));
    CHECK(acting_take_flow(f, ActSlot::Body, 160u) == 0u);
    {
        Acting h{};
        CHECK(act_start(h, sip, carry(10), 0u));
        CHECK(act_start(h, kActReload, carry(30), 2u));
        CHECK(act_slot(h, ActSlot::Body).durTicks == 0);
        Acting sw{};
        CHECK(act_start(sw, kActMaul, carry(10), 0u));
        CHECK(act_start(sw, kActShoot, carry(5, 0, true), 2u));
        CHECK(acting_busy(sw, ActSlot::Body, 2u)); // удар цел
    }
    // УРОН РВЁТ ПОТОК БЕЗ ЧАСОВ (`break_flow`): открытость потока — курсор, а
    // не тик. Окно, отдавшее всё, урон не трогает.
    {
        Acting u{};
        CHECK(act_start(u, sip, carry(10), 50u));
        CHECK(break_flow(u, ActSlot::Body, kBreakHurt).broken);
        Acting done{};
        CHECK(act_start(done, sip, carry(10), 0u));
        CHECK(acting_take_flow(done, ActSlot::Body, 10u) == 10u);
        CHECK(!break_flow(done, ActSlot::Body, kBreakHurt).broken);
        // Причина «урон» законна ТОЛЬКО у потока (генератор сторожит): ни одна
        // строка без глагола нужды её не несёт.
        std::uint32_t hurtRows = 0, hurtNonFlow = 0;
        for (std::size_t i = 0; i < kActionCount; ++i) {
            if ((kActionBreakMask[i] & kBreakHurt) == 0) continue;
            ++hurtRows;
            if (kActionVerb[i] >= kVerbCount) ++hurtNonFlow;
        }
        CHECK(hurtRows == 4u);
        CHECK(hurtNonFlow == 0u);
    }
    // Обрыв посреди потока: отданное остаётся отданным, дальше — ничего.
    Acting g{};
    CHECK(act_start(g, sip, carry(10), 0u));
    CHECK(acting_take_flow(g, ActSlot::Body, 4u) == 4u);
    CHECK(break_action(g, ActSlot::Body, kBreakLeave, 4u).broken);
    CHECK(acting_take_flow(g, ActSlot::Body, 20u) == 0u);
}

static void test_action_apply_frame() {
    Acting a{};
    // Окно 20 тиков, контакт на 8-м (мобий выстрел: виндап внутри окна).
    CHECK(act_start(a, kActShot, carry(12, 8), 1000u));
    CHECK(!acting_applied(a, ActSlot::Body));
    CHECK(!acting_take_apply(a, ActSlot::Body, 1000u)); // рано
    CHECK(!acting_take_apply(a, ActSlot::Body, 1007u)); // всё ещё рано
    CHECK(acting_take_apply(a, ActSlot::Body, 1008u));  // контакт
    CHECK(acting_applied(a, ActSlot::Body));
    // ОДНОРАЗОВО: сколько ни спрашивай.
    CHECK(!acting_take_apply(a, ActSlot::Body, 1008u));
    CHECK(!acting_take_apply(a, ActSlot::Body, 1009u));
    // Окно при этом ИДЁТ: эффект упал, темп держится до конца.
    CHECK(acting_busy(a, ActSlot::Body, 1019u));
    CHECK(!acting_busy(a, ActSlot::Body, 1020u));

    // ПРОПУЩЕННЫЙ ТИК НЕ ТЕРЯЕТ ЭФФЕКТ — вот почему одноразовость битом, а не
    // сравнением `elapsed == applyTicks`: равенство верно ровно на одном тике.
    Acting late{};
    CHECK(act_start(late, kActShot, carry(12, 8), 0u));
    CHECK(acting_take_apply(late, ActSlot::Body, 15u)); // спросили поздно — снято
    CHECK(!acting_take_apply(late, ActSlot::Body, 16u));

    // Контакт ЗА пределом окна клампится к окну, а не теряется навсегда.
    Acting clamped{};
    CHECK(act_start(clamped, kActShoot, carry(5, 0x10000u, true), 0u));
    CHECK(act_slot(clamped, ActSlot::HandR).applyTicks == 0xFFFFu);
    CHECK(acting_take_apply(clamped, ActSlot::HandR, 0xFFFFu));
}

static void test_action_break_is_one_door() {
    // `reload` признаёт причину «смена руки» (kBreakHand) и не признаёт «цель
    // ушла» — маска живёт в строке CSV, не в этой проверке.
    CHECK((kActionBreakMask[kActReload] & kBreakHand) != 0);
    CHECK((kActionBreakMask[kActReload] & kBreakTarget) == 0);
    CHECK((kActionBreakMask[kActShot] & kBreakTarget) != 0);
    CHECK(kActionBreakMask[kActMaul] == kBreakLock);
    bool allLock = true;
    for (std::size_t i = 0; i < kActionCount; ++i)
        allLock = allLock && (kActionBreakMask[i] & kBreakLock) != 0;
    CHECK(allLock);

    Acting a{};
    CHECK(act_start(a, kActReload, carry(100), 10u));
    // ПРИЧИНА ВНЕ МАСКИ ДЕЙСТВИЕ НЕ РВЁТ — и это не отказ, а закон.
    BreakResult wrong = break_action(a, ActSlot::HandL, kBreakTarget, 20u);
    CHECK(!wrong.broken);
    CHECK(acting_busy(a, ActSlot::HandL, 20u));
    // Законная причина — рвёт, и слот свободен тем же тиком.
    BreakResult ok = break_action(a, ActSlot::HandL, kBreakHand, 20u);
    CHECK(ok.broken);
    CHECK(!ok.effectLanded);          // перезарядка контакта не имеет
    CHECK(!acting_busy(a, ActSlot::HandL, 20u));
    CHECK(act_start(a, kActShoot, carry(5), 20u)); // можно сразу
    // Обрыв свободного слота — не падение и не ложная правда.
    CHECK(!break_action(a, ActSlot::Body, kBreakTarget, 20u).broken);

    // ДО КОНТАКТА — ВОЗВРАТ, ПОСЛЕ — ЭФФЕКТ УПАЛ. Разница ровно та, из-за
    // которой обрыв вообще сообщает что-то вызывающему.
    Acting b{};
    CHECK(act_start(b, kActShot, carry(12, 8), 0u));
    CHECK(!break_action(b, ActSlot::Body, kBreakTarget, 4u).effectLanded);
    Acting c{};
    CHECK(act_start(c, kActShot, carry(12, 8), 0u));
    CHECK(acting_take_apply(c, ActSlot::Body, 8u));
    const BreakResult after = break_action(c, ActSlot::Body, kBreakTarget, 9u);
    CHECK(after.broken);
    CHECK(after.effectLanded);
}

static void test_action_slots_are_independent() {
    Acting a{};
    CHECK(act_start(a, kActReload, carry(100), 0u));
    // Правая рука и тело свободны — «один слот не должен знать о втором».
    CHECK(!acting_busy(a, ActSlot::HandR, 0u));
    CHECK(!acting_busy(a, ActSlot::Body, 0u));
    CHECK(act_start(a, kActShoot, carry(10, 0, true), 0u));
    CHECK(act_start(a, kActMaul, carry(50), 0u));
    // Три разных рода одновременно, и каждый свой.
    CHECK(acting_what(a, ActSlot::HandL, 0u) == kActReload);
    CHECK(acting_what(a, ActSlot::HandR, 0u) == kActShoot);
    CHECK(acting_what(a, ActSlot::Body, 0u) == kActMaul);
    // Обрыв одного не трогает остальных.
    CHECK(break_action(a, ActSlot::HandL, kBreakHand, 5u).broken);
    CHECK(acting_busy(a, ActSlot::HandR, 5u));
    CHECK(acting_busy(a, ActSlot::Body, 5u));
    // Фаза окна — время клипа анимации, и оно БЕСПЛАТНО (вывод, не поле).
    CHECK(acting_phase_e3(a, ActSlot::Body, 0u) == 0);
    CHECK(acting_phase_e3(a, ActSlot::Body, 25u) == 500);
    CHECK(acting_phase_e3(a, ActSlot::Body, 50u) == 1000);  // окно кончилось
    CHECK(acting_phase_e3(a, ActSlot::HandL, 5u) == 1000);  // свободен
}

static void test_action_ms_matches_the_dead_decrement() {
    const std::uint32_t probes[] = {0u, 1u, 7u, 8u, 9u, 340u, 500u, 520u,
                                    1000u, 1234u, 65535u};
    for (std::uint32_t ms : probes) {
        std::uint32_t left = ms;
        std::uint32_t ticks = 0;
        while (left > 0) {
            left = left > static_cast<std::uint32_t>(kSimStepMs)
                       ? left - static_cast<std::uint32_t>(kSimStepMs)
                       : 0u;
            ++ticks;
        }
        CHECK(ms_to_ticks(ms) == ticks);
    }
    // И самое важное следствие: кулак (340 мс) занимает 43 тика, а не 42.
    CHECK(ms_to_ticks(340u) == 43u);
    CHECK(ms_to_ticks(520u) == 65u); // 0.52 с макарова делится ровно
}

} // namespace action_suite

static void test_action_all() {
    action_suite::test_action_busy_is_a_question();
    action_suite::test_action_is_monotone();
    action_suite::test_action_apply_frame();
    action_suite::test_action_break_is_one_door();
    action_suite::test_action_slots_are_independent();
    action_suite::test_action_ms_matches_the_dead_decrement();
}
