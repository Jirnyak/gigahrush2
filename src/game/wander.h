// Wander locomotion — ПОСЛЕДНИЙ из трёх проходов ходьбы, переведённый на нав по
// зонам (§88/F.2). Он же был ПЕРВЫМ потребителем решётки 4x4x4, и обе эти роли
// стоит держать рядом: на решётке он не доходил НИ РАЗУ.
//
// ЗАМЕР 30000 КАДРОВ, ЭТАЖ 6, 2026-10-12, нормировка НА ЗАМЕР (не на кадры):
// `errand` (зоны) 3.83 прибытий на 100 замеров, `patrol` (решётка) 0.00,
// `wander` (решётка) 0.00 — при 22.7 ведомых телах на замер у прогулки. Это и
// была цена расхождения №7 реестра, которую эпик знал прозой и не знал числом.
//
// Шаг стоит по-прежнему **O(1) на агента** и по-прежнему без поиска, но читает
// ДВА массива вместо двух ярусов решётки: таблица зон даёт соседку на пути к
// цели, плоскость этой соседки даёт направление шага
// ([game/zone_nav.h] `zone_walk_dir`). Ни A*, ни пути на агенте, ни памяти
// маршрута — ничего, что росло бы с толпой сверх самой толпы.
//
// Cost is further divided by an **identity-hash stagger**: an agent is visited
// once every `kWanderPeriod` ticks, selected by its own entity id, so the per-tick
// cost is O(n / period) and there is *zero* per-agent scheduling state — no
// timers, no queues, no next-update field. That is the trick that lets the crowd
// grow without the tick growing with it.
#pragma once

#include <cstdint>

#include "core/tick.h"
#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/guide.h"     // kWalkSpeedMps — бюджет ноги ВЫВОДИТСЯ из шага
#include "game/zone_nav.h"  // ZoneNav — ОДНА дверь «куда шагнуть» (§88/F.2)
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/nav.h"

namespace giga {
struct GravityField;
}

namespace giga::game {

// ЗОНА, в которую этот агент идёт. Прежде здесь лежал УЗЕЛ РЕШЁТКИ 4x4x4 — один
// из 64 якорей на весь тор, то есть одна клетка из 2 097 152, — и прибытие
// спрашивалось у поля потока ЭТОЙ ТОЧКИ. Замер 30000 кадров (этаж 6, 2026-10-12)
// назвал цену: прибытий у прогулки НОЛЬ при 22.7 ведомых телах на замер. Теперь
// цель — ЗОНА, а прибытие — «стою в ней» (§88/F.2).
//
// ЧЕТЫРЕ БАЙТА, И ЧИСЛО ВЫВЕДЕНО ЗАНОВО, А НЕ ПОДКРУЧЕНО. Пин говорил «вся
// навигация агента — три байта», и у него был смысл: ни пути, ни таймера, ни
// очереди на агенте. Этот смысл ЦЕЛ, а число изменилось, и вот его вывод:
//
//   * цель перестала быть одним из 64 якорей и стала одной из зон этажа — 5700
//     на шестом, 14742 на нулевом. `std::uint8_t` называет 256 штук: зону им не
//     назвать ВООБЩЕ, поэтому `RoomId` (u16) — та же арифметика, которой u16
//     стал `roomAt`;
//   * оба оставшихся байта держат читатели, и каждый куплен ЗАМЕРОМ, а не
//     привычкой: `cooldown` есть стаггер пере-выбора (редакция наряда без него
//     потеряла 40% тиков прогона и уронила ход по делам 3.83 -> 0.90 прибытий
//     на 100 замеров), `pack` есть когезия (пачка, рассыпающаяся на первом
//     прибытии, — это баг, который `pack_target_zone` и закрывает);
//   * 2 + 1 + 1 = 4, и дырки нет: выравнивание u16 — два байта.
//
// ЗАПАСНОГО БАЙТА ЗДЕСЬ НЕ БЫЛО, и это отличие от `PatrolPlan` (4 Б до и после):
// там `nodeFrom` ТОЛЬКО ПИСАЛСЯ — читали его одни тесты, — и, уйдя вместе с
// предметом, сам оплатил расширение цели. Здесь читатель есть у каждого байта,
// платить нечем, и подкрутить пин значило бы лишить его смысла утверждения.
struct WanderTarget {
    RoomId zone = kNoRoom;      // зона-цель; kNoRoom = ноги ещё нет
    std::uint8_t cooldown = 0;  // staggered visits to wait before repathing
    std::uint8_t pack = 0;      // spawn group (MobRef::pack); 0 = walks alone
};
static_assert(sizeof(WanderTarget) == 4,
              "вся навигация агента — четыре байта: зона (u16) и два байта, "
              "купленных замером (стаггер пере-выбора и пачка)");

// Visit each agent once every N ticks. 8 at the 120 Hz sim step means ~15
// steering decisions per agent per second, which is far finer than a walking
// body needs and still costs an eighth of the naive sweep.
inline constexpr std::uint32_t kWanderPeriod = 8;

// Sight-aggro range, metres. Inside this a mob drops navigation and closes on the
// camera holder directly. 20 m is a corridor-and-a-half: far enough that a floor
// feels hunted, near enough that the whole roster does not converge at once. From
// the reference's `MONSTER_DETECT = 20`.
//
// Promoted out of wander.cpp's anonymous namespace because [investigate.h] needs the same
// number to answer "is this mob already coming for you, or is it free to
// investigate a sound". A value two systems must agree on cannot live private to
// one of them — a copied 20.0f is a divergence waiting for one of the two to be
// tuned.
inline constexpr float kAggroRadius = 20.0f;

// Sim ticks a pack holds one shared destination before agreeing on another.
//
// This is the whole cohesion mechanism, and that it is a TIME QUANTUM rather than a
// stored decision is the load-bearing part. Members sit in different stagger slots
// and reach their repath at different moments, so a destination rolled "whenever I
// happened to repath" differs member to member and the pack disperses — which is
// exactly what makes spawn-only grouping a lie: `wander_init` randomises each node
// independently and the nav bake takes ~3.7 s, so a pack looks perfect for the
// length of the bake and scatters the instant the flow fields arrive.
//
// Quantising the tick makes the destination a pure function of (pack, epoch) that
// every member recomputes for itself and all of them get the same answer. No
// leader, no shared mutable state, no message passing, no path — and no write to
// another entity, so it cannot dangle a live view.
//
// 15 s. Lattice nodes are 32 cells = 64 m apart, so that is long enough for a pack
// to cover real ground between decisions, and short enough that a pack aimed at a
// node it cannot reach stands about for 15 s rather than forever.
//
// Derived from kSimHz rather than written as a tick count, because it was a tick
// count — 1800, authored as "15 s at the 120 Hz step" — and when core/tick.h moved
// the sim to 125 Hz the epoch silently became 14.4 s while the comment kept saying
// 15. Nothing failed, which is the problem: a duration authored in seconds and
// stored in ticks is a comment away from a lie on every rate change. Spelling the
// seconds in the expression makes the rate change carry it.
inline constexpr std::uint64_t kPackEpochTicks = 15u * static_cast<std::uint64_t>(kSimHz);

// ПОПЫТОК НА ВЫБОР ЦЕЛИ ЗДЕСЬ НЕТ, и их отсутствие — следствие замера. Первая
// редакция несла `kWanderTries = 8` по образцу наряда: восемь равномерных
// кандидатов среди всех зон этажа, отбраковка дальних. Замер (этаж 0, 13818
// зон, секунда сима) дал 119 попыток, 952 кандидата и НОЛЬ выборов — доля зон в
// пределах двух рёбер есть десятки из десятков тысяч. Выбор переехал на обход
// графа (`zone_pick_near`), который не промахивается по построению, и число
// попыток вместе с ним потеряло смысл. Число, которому нечего ограничивать,
// есть число без происхождения.

// ДАЛЬНОСТЬ НОГИ ПРОГУЛКИ — В МЕТРАХ, И ЭТО РЕШЕНИЕ ВЛАДЕЛЬЦА 2026-10-12,
// подтверждённое замером: «зоны могут быть какие угодно на каких угодно этажах,
// это специфика исключительно генератора модуля». Значит число ЗОН не выражает
// дальность вовсе — замер дал зону этажа 0 в 8.9 м поперёк, а зону этажа 6 в
// 4.8 м, и один и тот же «предел 4 зоны» означал 36 м там и 19 м здесь. В
// прыжки бюджет переводит бейк, знающий свою разбивку
// ([game/zone_nav.h] `zone_hops_for_metres`).
//
// ВЫВОД БЮДЖЕТА ЖИТЕЛЯ. `kPackEpochTicks` = 15 с — столько пачка держит одну
// цель, и это единственная длительность, которую прогулка называет своей. Нога,
// которую за этот квант не закрыть, у пачкового тела не закрывается НИКОГДА
// (цель перевыбирается эпохой), а у одиночного кончается тем же нулём прибытий,
// который замер назвал дважды. Отсюда 15 с × `kNpcWalkSpeed`.
//
// Выражение, а не литерал: и секунды, и скорость обязаны ПЕРЕЕХАТЬ сами, если
// переедет частота сима или шаг жителя. Литерал «20 м» был бы третьей прозой
// после «5 клеток» и «4 зоны».
//
// До 2026-12-01 здесь стоял литерал `15.0f * 1.35f` при той же клятве «выражение»
// и при шапке [game/guide.h] «все семь выведены» — восьмая копия шага. Нашлась,
// когда шаг стал выводиться законом Фруда (владелец на стенде): нога жителя
// осталась бы 20.25 м.
inline constexpr float kWanderLegMetres =
    15.0f * kWalkSpeedMps; // kPackEpochTicks / kSimHz × шаг ≈ 32.4 м

// МОБ ДАЛЬШЕ ЖИТЕЛЯ — вариант Б решения владельца №2, и выбор между ним и
// вариантом А («один бюджет на всех») решается ЗАМЕРОМ, а не вкусом.
//
// ВЫВОД — два независимых довода, и ТЕПЕРЬ ОНИ СХОДЯТСЯ, чего в версии «в
// зонах» не было:
//   * ТОТ ЖЕ КВАНТ, СВОЯ ЗЕМЛЯ. Медиана `speed_mps` таблицы мобов —
//     2.70 м/с (68 строк `data/mobs.csv`, таблица в СИ с 2026-12-01).
//     15 с × 2.70 = 40.5 м. Прежняя запись «2 × шаг жителя» держалась на
//     СОВПАДЕНИИ чисел (1.35 клетки/с у моба и 1.35 м/с у жителя): при шаге 2.16
//     она дала бы 65 м — ногу, которую моб за квант не закрывает НИКОГДА.
//     Выведено из скорости моба, а не из шага жителя.
//   * НИЖНЯЯ ГРАНЬ, КОТОРОЙ У ЖИТЕЛЯ НЕТ. Прогулка для моба есть способ НАЙТИ
//     добычу, а видит он на `kAggroRadius` = 20 м. Нога не длиннее радиуса
//     взгляда означает, что моб всю жизнь ходит внутри уже видимого.
//     40.5 > 20 — грань соблюдена, и соблюдена НА ЛЮБОМ модуле.
//
// Версия в зонах эту грань ПРОВАЛИЛА, и провал нашёл замер: 4 зоны на этаже 6
// есть 19.2 м, то есть меньше радиуса взгляда. Довод был верен, единицы — нет.
inline constexpr float kMobMedianSpeedMps = 2.7f;  // медиана speed_mps, mobs.csv (СИ)
inline constexpr float kWanderLegMetresMob =
    15.0f * kMobMedianSpeedMps;  // 40.5 м
//
// ВЫБРАН ЗАМЕРОМ 2026-10-12, и это исполнение решения владельца №2 «решить
// замером, а не вкусом». Четыре прогона по 30000 кадров, этаж 6, нормировка НА
// ЗАМЕР, прибытий прогулки на 100 замеров:
//
//   база (решётка)                               0.00
//   вариант Б в ЗОНАХ      (житель 2, моб 4)    12.35   zdist 2.42
//   вариант А в ЗОНАХ      (оба 2)              13.96   zdist 2.51
//   вариант Б в МЕТРАХ     (20.25 / 40.5)       15.52   zdist 2.60   <- ВЗЯТ
//   вариант А в МЕТРАХ     (оба 20.25)          13.76   zdist 3.03
//
// Б выигрывает по ОБОИМ критериям владельца: по прибытиям (+13% к А) и по виду
// толпы — под вариантом А моб всю жизнь ходит внутри уже видимого, потому что
// его нога не длиннее радиуса взгляда. Разница в прибытиях между неидентичными
// прогонами (683 замера против 612) сама по себе доводом быть НЕ МОЖЕТ, и
// решает её не она: решает нижняя грань, которая есть вывод, а не наблюдение.
//
// ЗАМЕР ОПРОВЕРГ ОЖИДАНИЕ, И ЭТО СТОИТ ЗНАТЬ. Я ждал, что нога ДЛИННЕЕ даст
// прибытий МЕНЬШЕ — очевидная монотонность. Вышло наоборот (5 прыжков 15.52
// против 2 прыжков 12.35), и причина в графе: средняя степень зоны на этаже 6
// равна 2.0, то есть граф почти ДЕРЕВО, и случайное блуждание по нему не
// уходит на N прыжков, а ДИФФУНДИРУЕТ — удаляется как корень из N, то и дело
// возвращаясь в исходную зону. Значит число шагов есть мягкий рычаг, а не
// уставка дальности, и имя «предел» обещает больше точности, чем механизм
// даёт. Записано здесь, потому что следующий, кто станет крутить это число,
// обязан знать, что крутит.

// ЗОНА, в которую пачка `pack` идёт на тике `tick`. Чистая, O(1), без
// состояния. Открыта наружу, чтобы тест утверждал СОГЛАСИЕ пачки, а не выводил
// его из того, где тела оказались. Прежде отдавала узел решётки; хеш ТОТ ЖЕ,
// изменился только модуль — число зон вместо `nav::kNodes`.
//
// ПРЕДЕЛА ДАЛЬНОСТИ У ПАЧКИ НЕТ, И ЭТО НЕ УПУЩЕНИЕ, А ЦЕНА КОГЕЗИИ. Предел
// считается ОТ МОЕЙ ЗОНЫ, а члены пачки стоят в разных зонах: взяв его, два
// члена получили бы РАЗНЫЕ цели, и пачка рассыпалась бы — ровно тот баг, от
// которого вся эта функция и держится. Значит пачковое тело за прогон, как
// правило, НЕ ПРИБЫВАЕТ (эпоха 15 с короче дороги до равномерной цели), и
// честный ответ на это — не прятать, а СЧИТАТЬ: `WanderTick::packed` отделяет
// такие тела, иначе прибор врал бы знаменателем.
RoomId pack_target_zone(std::uint8_t pack, std::uint64_t tick,
                        std::uint32_t zones);

// Give every mob and embodied NPC on `layer` a wander target. Call after a floor
// is populated (embody + mob spawn); entities that already have a target keep it.
// The player is skipped — it holds CameraTag and is steered by input.
// МОБУ ОНА НИЧЕГО НЕ ДАЁТ с 2026-11-25: ноги моб получает при рождении в
// `emplace_mob` ([game/mob_spawn.cpp]) — консольный `spawn` этот проход не звал,
// и моб стоял статуей. Здесь остаются жители (их воплощение — свой путь).
//
// НОГА ЗАВОДИТСЯ ЛЕНИВО, И ЭТО СЛЕДСТВИЕ, А НЕ УПРОЩЕНИЕ. Зону цели нельзя
// выкатить до бейка: сколько их на этаже, знает только `ZoneNav`, а бейк в
// полёте на момент заселения (`main.cpp` — «толпа стоит до свапа»). Значит
// первую ногу выбирает ПЕРВЫЙ ПОСЕЩАЮЩИЙ ПРОХОД, а здесь кладётся `kNoRoom` —
// то же правило, которым живёт `PatrolPlan::zoneTo`.
//
// Отсюда и ушёл параметр `seed`: он существовал РОВНО для начального броска
// узла решётки, другого читателя у него не было, а бросок переехал в шаг (там
// он берётся из `id ^ tick`, то есть разный у тел и у волн спавна — ровно то,
// за чем `mob_spawn` подмешивал к семени тик). Мёртвый параметр в этом дереве
// есть дефект, а не запас.
//
// Пачка начального броска не требует и никогда не требовала: её цель —
// производная от (pack, эпоха), и `wander_step` вычисляет её каждый проход.
std::uint32_t wander_init(Registry& reg, LayerId layer);

// One staggered steering pass. Sets horizontal velocity from the baked zone
// fields; gravity and collision are left to physics_step, which runs after.
//
// СТУПЕНЬКУ РАЗРЕШАЕТ ДВЕРЬ, А НЕ ЭТОТ ПРОХОД, и это главное, что изменилось в
// контракте. Прежде здесь стояло правило «агент, которому поле отдало
// ВЕРТИКАЛЬНЫЙ шаг, не идёт никуда»: ходьба не умеет тратить шаг вдоль
// гравитации, лестниц не было, и тело переспрашивало маршрут вместо подъёма —
// то есть толпа ходила только по своему этажу. `zone_walk_dir` смотрит вперёд
// через ступеньки САМА и отдаёт первый шаг В ПЛОСКОСТИ ХОДЬБЫ, поэтому ветки на
// вертикаль у потребителя больше нет; осталась ОДНА — когда ступенька и есть
// выход из зоны, и тогда тело законно стоит (довод дословно у
// `place_errand_step` и `ai_patrol_step`: слепая прямая на цель здесь была
// остатком якоря решётки и стоила §88 нуля прибытий).
// `grid` is read only for the wall-adjacency test, which now serves both
// AiFlag::WallBias and the two behaviours that read the same query with their own
// numbers (DebrisLurker, WallBrace — [mob_behaviour.h]). `wall_query_needed` gates
// it to 5 of the 69 kinds (Тварь, Шовник, Арматура, Бетоноед, Панельник), and only
// for a mob already aggroed and already in its stagger slot — so 4 cell reads for
// roughly 1/8 of those kinds' heads per pass, and zero for the other 64 kinds.
//
// Not applied on the WANDER path, only on the pursuit path, which is a divergence
// from the reference worth knowing: there `monsterMoveMult` scales all monster
// movement. Extending it here would change four kinds' idle pace and would put the
// grid query on every hostile every visit rather than on aggroed ones, so it waits
// for a reason better than symmetry.
// `pool` is read to resolve a body's faction: monsters do not hunt a body they do
// not consider prey ([faction_relations.h] kMobVsFaction). That applies to the
// camera holder and — since monsters now pursue the crowd as well — to every
// resident a hunting monster weighs up. The rate control that keeps this from
// emptying a floor is [hunt.h]; read it before changing what a mob chases.
// ЧТО СДЕЛАЛ ОДИН `wander_step` — словарь `PlaceTick`/`PatrolTick`, чтобы три
// прохода ходьбы были сравнимы одной строкой лога (см. довод у `PatrolTick`).
//
// `considered` считает ПОСЕЩЁННЫХ этим тиком, а не всех в слое: проход ходит
// стаггером (`kWanderPeriod`), и знаменатель, не знающий про стаггер, занижал
// бы долю прибытий ровно в восемь раз. Это тот же класс лжи прибора, за
// который платили в §88 нормировкой на кадры вместо замеров.
struct WanderTick {
    std::uint32_t considered = 0;  // тел, ПОСЕЩЁННЫХ этим тиком (стаггер учтён)
    std::uint32_t walking = 0;     // тел, которым выдана скорость хода
    std::uint32_t arrived = 0;     // целей достигнуто этим тиком
    std::uint32_t repicked = 0;    // новых целей выбрано
    // ИМЕНА СВЕДЕНЫ К СЛОВАРЮ `PatrolTick`/`PlaceTick` (§88/F.2): `stuck`
    // переименован в `unreachable`, добавлены `offnav` и `zdist`. Это не стиль
    // — это условие сравнимости: три прохода ходьбы обязаны отвечать на вопрос
    // «доходит ли ходок» ОДИНАКОВЫМИ именами, иначе перевод третьего нечем
    // сверить с двумя переведёнными.
    std::uint32_t unreachable = 0; // целей брошено: маршрута нет
    std::uint32_t offnav = 0;      // тело вне проходимого множества (нет зоны)
    // СТУПЕНЬКА КОНЧИЛА НОГУ — свой счётчик, а не слагаемое `unreachable`,
    // потому что это ДРУГАЯ причина: маршрут есть, но его первый шаг идёт
    // вдоль гравитации, и ходьба такой шаг потратить не умеет. Сложи их — и
    // прибор перестанет отвечать на вопрос «чего не хватает ходоку»: лечения у
    // этих двух разные (связность графа против подъёма).
    std::uint32_t stepup = 0;
    // НОГА КОНЧИЛАСЬ У КРАЯ — сторож ведения ([game/guide.h] SteerFail::Edge):
    // за шагом обрыв, падение с которого ранит. Отдельный счётчик по тому же
    // доводу, что у ступеньки.
    std::uint32_t edge = 0;
    std::uint32_t chasing = 0;     // тел на прямой погоне (нав не спрашивался)
    // ПАЧКОВЫХ ТЕЛ — отдельно, и это не украшение. У пачки предела дальности
    // нет по построению (довод у `pack_target_zone`), значит её тела прибывают
    // редко, и прибытия, делённые на ВСЕХ ведомых, занижали бы работу
    // одиночного ходока тем сильнее, чем больше на этаже пачек.
    std::uint32_t packed = 0;
    // ПРИБЛИЖАЮТСЯ ЛИ ВООБЩЕ — тот же прибор, которым §88/E отличил «прибытий
    // ноль» от «идут, но медленно». Σ расстояния в ЗОНАХ от тела до его цели,
    // и Σ по ВЕДОМЫМ ОДИНОЧНЫМ телам — ДВА знаменателя, и оба названы замером:
    // тело без хода исказило бы среднее в сторону, которая выглядит успехом, а
    // ПАЧКОВОЕ тело исказило его на самом деле (замер 2026-10-12: zdist 9.47
    // при пределе ноги 2, потому что у пачки предела нет по построению и её
    // цель лежит в 10-30 зонах). Прибор был честен, полон и отвечал на НЕ
    // ЗАДАННЫЙ вопрос — тот же четвёртый класс лжи, что в §87.
    std::uint32_t zoneDistSum = 0;
    std::uint32_t zoneDistBodies = 0;
};

// НАВ ПО ЗОНАМ, И ТОЛЬКО ОН (§88/F.2) — третий и последний потребитель,
// переведённый с решётки 4x4x4. Непостроенный бейк — no-op, как и прежде
// (`fine.flow.empty()` стало `!zones.built()`): толпа стоит до свапа.
WanderTick wander_step(Registry& reg, const MacroGrid& grid, NpcPool& pool,
                       const ZoneNav& zones, LayerId layer, std::uint64_t tick,
                       const GravityField* gravity = nullptr);

} // namespace giga::game
