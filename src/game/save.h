// Save / load — the run stops dying with the process.
//
// Everything the game accumulates today is in RAM and nowhere else: the ledger, the
// contract book, the survival clock, the inventory, and which crates you already
// emptied. Close the window and all of it is gone. That is not a missing feature in
// the same sense a HUD panel is missing — a descent-and-extraction loop whose whole
// state is the run itself — кошелёк, глубина, контракты ([economy.h]) не имеют
// смысла, если счёт пустеет на выходе из окна.
//
// **What is deliberately NOT in here, and why each one is free:**
//
//   * **Geometry.** `generate_floor` is a pure function of (seed, floor number,
//     spec.kind) and clears to air first ([floor_gen.cpp]). Runtime mutation is
//     covered twice over: NON-resident floors carry version 3's CARVE LOG (28 bytes
//     of deterministic op each, replayed on every rebuild), and the RESIDENT floor
//     carries version 4's SNAPSHOT — its exact grid, RLE-encoded (~5 MB measured on
//     floor 0 against 138 MB raw; disk is free at save points, [jirnyak.md] §6),
//     stamped back verbatim on load. State beats history where it matters: the
//     snapshot un-carves post-F5 holes, which no replay could. Doors still reset on
//     load (двери — МОГИЛА 2026-08-28, полотен нет; исторический контекст:
//     cells agreed).
//   * **Monsters.** They are destroyed on unload and re-rolled deterministically per
//     (floor, seed) on entry ([monsters.md]). A monster has no macro existence to
//     persist.
//   * **The NPC pool.** ~950k rows of `NpcPool` are reproduced exactly by
//     `seed_floor_population` from a fixed seed, and the streamer seeds each floor's
//     crowd exactly once ([floor_stream.h]). The one row carrying state nothing can
//     reproduce is the PLAYER's — its clock, its bag, its HP — so that is the row that
//     travels, as `PlayerSnapshot`. If NPC relationships or per-citizen clocks ever
//     start mutating at runtime, that assumption dies and the pool has to join the
//     format: rows `[0, count_)` only, ~47 KB at the measured 1930 live rows across the
//     ten demo floors, not the 0.48 GiB the capacity implies.
//   * **A run seed.** There is not one to save. Every seed in the game is a
//     compile-time literal in `main.cpp` — 1337 for the floor modules, 0xC0FFEE for
//     containers, 0xB0B5EED for mobs, 0x5A303B0D for samosbor, 0xA11FE for nav — so
//     every run builds the identical building. The day a run rolls its own seed, that
//     seed becomes the single most important field in this header, because without it
//     none of the "it regenerates" reasoning above holds.
//
// **No file I/O here, on purpose.** `giga_game` links `giga_core` and nothing
// platform-shaped ([AGENTS.md]), so this file takes and returns a byte buffer and the
// `fopen` lives in `src/app`. That also makes the whole format testable headless: the
// round-trip test never touches a disk.
#pragma once

#include "world/gravity.h" // GravityFrame — кадр пересобираемого трупа (S28)

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/faction_relations.h" // FactionRelations, kRelFactionCount
#include "game/chronicle.h"   // Fact, kFactWire — память мира (v27, S21)
#include "game/equip.h"       // Equipped — the player's recorded decisions
#include "game/interact_table.h" // kNoInteractId — строка интерактора в записи пропа (v11)
#include "game/inventory.h"   // Inventory
#include "game/light_table.h" // kNoLightId — строка света в записи пропа (v10)
#include "game/npc_pool.h"    // Needs
#include "game/craft.h"       // CraftingState, kCraftingWire, craft_write/read
#include "game/economy.h"     // RunLedger — кошелёк и пройденная глубина
#include "game/combat.h"      // PlayerRanged (SAVMAG v8); Corpse (v15 records)
#include "game/container.h"   // Container — the v15 record carries it whole
#include "game/status.h"      // StatusSet (SAVSTAT v9)
#include "game/samosbor.h"    // SamosborState (SAVCLOCK v10)
#include "game/fast_travel.h" // FastTravelState (SAVCLOCK v10)
#include "world/anchor.h"     // SubVoxelAnchor — якорь в записи пропа (v20/F)
#include "world/destruct.h"   // CarveOp, CarveScratch, CarveResult, carve_sphere
#include "world/level_stack.h"  // LayerId, and World via world/world.h

namespace giga::game {

// Referenced only as `T&` parameters below, so a declaration is enough and this file
// does not have to pull in the whole streaming stack ([AGENTS.md] headers minimal).
// `save.cpp` includes game/floor_stream.h, which defines both.
class FloorRegistry;
class FloorStreamer;
class EventBus; // spawn_prop_records публикует PropDetached (закон 3)

// On-disk bytes spell "GH2S". Written little-endian byte by byte, so the four
// leading bytes of a save file are readable in a hex dump on any host.
inline constexpr std::uint32_t kSaveMagic = 0x53324847u;

// Bump this whenever the wire layout changes in ANY way — a field added, a field
// reordered, a meaning changed. `save_read` refuses a version it does not recognise
// rather than guessing, because the alternative is the failure this whole file exists
// to prevent: a load that succeeds and is wrong.
// Version 2: QuestLog added to the payload (quest_log_write / quest_log_read after the
// opened-container list). Version 1 saves are rejected; they predate quest persistence.
// Version 3 carried a carve-op log and version 4 an embedded active-floor snapshot;
// BOTH are gone in version 5, replaced by the MODULAR layout the game actually is:
// geometry lives in per-floor files (floor_file_write/read below, one `floor_<N>.sav`
// per visited floor in the save directory), written when the player LEAVES a floor
// and stamped back whenever a floor is (re)built — an elevator ride and an F9 are
// the same code path. run.sav itself carries only the run: ledger, contracts,
// player, opened crates, quests. Loading touches exactly two files — run.sav and
// the active floor's — and every other floor loads from its own file only when the
// player actually goes there.
// Version 6: THE MACRO WORLD travels too — the whole NpcPool table (verbatim flat
// columns, [npc_pool.h] save_rows), the MacroSim clock/cursors/journeys
// ([macro_sim.h] save_state) and the live FactionRelations matrix. The society you
// return to is the one you left, not a reseed. Restored from the MAIN MENU, before
// anything is embodied, so no body can hold a stale id. Earlier versions are
// rejected, per the standing rule.
// Version 7: the character sheet and the crafting bank travel too — RpgStats
// (level/xp/attrs/psi) and CraftingState (known-recipe bits + material bank +
// tier). F5/F9 no longer drop progression. craft_write/craft_read own the craft
// codec ([craft.h]); the RPG fields are written little-endian field by field.
// Version 8: chambered firearm state and the cumulative kill tally travel too —
// PlayerRanged (mag/weapon/shots/hits + transient cooldowns) and melee kills.
// Ammo already debited into the magazine must not vanish on F9; kills already
// survive death-possession and the elevator. [combat.h] SAVMAG
// Version 9: live status effects travel too — StatusSet (remainMs/intensityE3/alt
// for all six authored statuses). F5 mid-haze must not wipe the timers on F9;
// a loaded body keeps the same move/aim/melee mults it saved under. [status.h]
// SAVSTAT
// Version 10: the two RUN-SCOPED clocks that were being thrown away — SamosborState
// and FastTravelState. Both lived as locals in `main` and appeared nowhere in this
// file, and each loss was silent in its own way:
//   * the samosbor clock is the CENTRAL crisis machine, and saving in an active
//     phase at |z| = 50 then loading put the automaton back in Idle with `count` 0.
//     `count` is what `MobDef::minSamosbor` unlocks against, so the fog roster was
//     reset too. The standard save button cancelled the standard crisis.
//   * the fast-travel unlock set is DISCOVERY — every hub the player found. It was
//     re-found from scratch each session ([problems.md] §43).
// 17 + 32 bytes. Version 9 saves are rejected, per the standing rule; there is no
// migration and the honest reason is that adding one would need a per-version
// reader branch, which is exactly the "load that succeeds and is wrong" this file
// is built to prevent. [samosbor.h] [fast_travel.h] SAVCLOCK
//
// Version 11: Needs grows `hpBank` (+4 on the wire) — the crowd heal bank behind
// the IntentHeal heal bank (умершая комнатная регенерация). Version 10 saves
// are rejected, same standing rule as above.
//
// Version 12: the crafting bank shrinks from nine axes to eight (-4 on the wire)
// — the ninth material was merged into electronics ([craft.h] "The eight axes").
// A v11 bank's nine counts do not map onto eight slots without inventing a rule,
// so version 11 saves are rejected, same standing rule. Note for the archaeologist:
// kSaveFixedWire lands back on 927, the same number v10 had before hpBank — a
// coincidence of two DIFFERENT formats (v10 lacked hpBank and had nine axes),
// not a compatibility.
// Version 13: the inventory cell's u16 count splits into u8 count + u8
// condition ([inventory.h] — wear state, 255 = mint). Zero bytes moved on the
// wire (a slot is 4 B either way), but a v12 reader would fuse count and
// condition into one u16, so version 12 saves are rejected, same standing
// rule. Pool rows carry the same cell and change in the same stroke
// ([npc_pool.cpp] save_rows/load_rows).
// Version 14: the count goes back to u16 — beside condition this time, so the
// slot is 5 B on the wire (+64 per grid) — because the RUBLE landed in
// items.csv and money-as-item needs the honest u16 stack ([inventory.h],
// [item_table.h] kItemRuble). items.csv also grew its row (442 -> 443), so a
// v13 save is doubly dead: the fingerprint gate catches the id shift and the
// version gate catches the width. Pool rows change in the same stroke, again.
// Version 15: the world's containers and corpses travel WHOLE. The opened-key
// list — 6 B per emptied crate, restore-as-empty — is REPLACED by
// ContainerRecord (the full Container POD per crate: contents, wear, kind,
// opened) plus CorpseRecord (a fallen body: position, tint, silhouette, its 8
// loot slots, searched). The search screen made a crate a STORE and a corpse a
// cache ([inventory.md]), so "which boxes are empty" stopped being the state —
// the state is what is IN them, and a partial take or a deposit now survives
// both a floor re-entry and a save. The old mechanism is deleted, not wrapped:
// two writers stamping the same crate is how they disagree. [barter increment A]
// Version 16 / SAVBANK вёз СЧЁТ ПАД-БАНКА — вклад, принципал и накопленный
// процент, пожизненные счётчики, лимит и банду. СНЕСЁН В v26 вместе с банком
// (решение владельца 2026-11-08). Абзац оставлен надгробием, потому что он
// содержал решение, которое легко отпортировать обратно «по умолчанию»:
// `lastInterestTick` НЕ ЕХАЛ сознательно — часы сима стартуют заново каждую
// сессию, и сохранённый тик был бы ложью в новой; загрузчик перезаряжал часы
// текущим тиком, что стоило максимум одного 60-секундного периода процентов за
// перезагрузку и делало save-scumming процентов невозможным. Если проценты
// когда-нибудь вернутся, это решение возвращается с ними.
// v17 (2026-08-21): контейнер несёт канонический Inventory (64 слота, B3
// one-container.md) — решение владельца: миграции нет, старые сейвы
// отклоняются, ящики пересеются.
// v19 (2026-08-27): кольцо BankEntry ledger[24] + entries СНЕСЕНЫ из
// BankAccount (вердикт владельца: write-only история без единого читателя в
// игре, §35-класс) — банк-блок ужат 289 → 45 Б. Стандартное правило: старые
// сейвы отклоняются.
// v20 (2026-08-29, CANON S20.6 инкремент F): секции сущностей —
// ContainerRecord-ряды, трупы, обломки — ПЕРЕЕХАЛИ в floor_<N>.sav v3
// (у состояния этажа ровно один дом: материя И сущности в одном снимке,
// под одним ключом модуля). run.sav несёт только БЕГ: леджер, контракты,
// игрок, прогрессия, часы, банк, квесты, макромир. OpenedContainerKey
// (позиционный ключ, коллизия ~13% Residential) мёртв вместе с матчингом —
// restore не матчит, он спавнит из самодостаточных записей. Header-поле
// containerCount осталось в 64-байтовой шапке и обязано быть 0.
// v22 (2026-08-31, две руки): PlayerRanged = GunHand[2] (свой магазин/
// затвор/кулдаун на руку — акимбо-агностика владельца). Отдельного
// throw-таймера НЕТ: кулдаун руки — «рука занята действием».
// v23 (2026-09-23, снос системы хазарда клеток): формат байт-в-байт ТОТ ЖЕ —
// бамп здесь потому, что поехал СЛОВАРЬ. Из `data/materials.csv` сняты три
// строки (`electric_grate`, `acid_pool`, `fire_cell`) вместе с двумя их
// рыхлыми двойниками, kMatCount 43 -> 38, и все id ниже 16-го сдвинулись.
// `CellType` лежит в снимке этажа МИЛЛИОНАМИ — и в типах клеток, и в
// страницах субвокселей. Старый файл прочитался бы без единой ошибки и
// отрисовал бы мир не теми материалами: стекло стало бы неоном, асфальт
// стеклом. Молчаливая порча вместо честного отказа — ровно то, против чего
// построен весь этот формат (раздел ниже). Этажи перегенерятся один раз.
// v24 (2026-10-12, снос блока перков в пуле): строка макро-таблицы СУЗИЛАСЬ на
// 8 Б — `kPoolRowWire` 385 -> 377 (433 -> 425 с именами, [npc_pool.cpp]).
// Безымянный восьмислотовый блок атрибутов/перков (`kAttrSlots`, колонка
// `attr_`, аксессор `attrs()`) снесён по решению владельца: «перков пока нет и
// не будет до пострелиза, пока они только планы и никакого кода, вес лишний
// вырезаем». Писатель был один — посев, читателей ноль; 8 Б × 2^20 = 8 МиБ
// таблицы и 8 Б в каждой строке сейва.
// БАМП ЗДЕСЬ ОБЯЗАТЕЛЕН И ПО ОТКАЗУ, И ПО ПОРЯДКУ: `load_rows` сверяет длину
// блоба РОВНО (`n != want` -> false), так что v23-сейв отвалился бы и так — но
// отвалился бы НЕ ТАМ, где надо: не честным `BadVersion` на шапке, а «битым
// пулом» после CRC, и диагноз читался бы как порча файла. А при совпадении
// длины (пул на нуле строк) старый файл прочитался бы ЦЕЛИКОМ. Версия — тот
// единственный ответ, который не зависит от того, сколько строк в таблице.
// Макро-блок не миграционный: пул пересеется `seed_floor_population`.
// v25 (2026-11-08): экстракшн-пад снесён («легаси, ядро чистое» — владелец);
// RunLedger ужался до кошелька+глубины (33 -> 13 Б на проводе). Старый
// run.sav отвергается честным BadVersion; «сейвы не щадим».
// v26 (2026-11-08, та же волна, вторая половина): СНЕСЕНЫ ТРИ СЕКЦИИ СРАЗУ —
// книга контрактов (`kBookWire` 79), квест-лог (`kQuestLogWire` 294) и счёт
// пад-банка (`kBankWire` 45). Итого -418 Б: `kSaveFixedWire` 1028 -> 610,
// `save_bytes_for()` 1128 -> 710. Из шапки ушли три поля-алармa — `bookBytes`,
// `questCount`, `questFingerprint`; шапка осталась 64 Б (их места теперь
// резерв, см. `SaveHeader`).
//
// БАМП ЗДЕСЬ ОБЯЗАТЕЛЕН, И ПРИЧИНА НЕ В ДЛИНЕ. Длину v25-сейва этот ридер и
// так отверг бы `SizeMismatch`. Но отказ пришёл бы НЕ ТУДА: `main.cpp` на пути
// загрузки ПРОГЛАТЫВАЕТ отказ `load_rows` и продолжает с пустой таблицей, то
// есть игрок получил бы «успешную» загрузку с пропавшим населением вместо
// честного «сейв от старой сборки». Версия — тот единственный ответ, который
// не зависит ни от длины, ни от того, кто проверяет её выше по стеку.
// v27 (2026-11-08, ЛЕТОПИСЬ — CANON S21): в run.sav приехала ПАМЯТЬ МИРА —
// переменная секция фактов (`Fact` × factCount, 25 Б с провода каждый,
// [game/chronicle.h]). Это первая секция за историю формата, которая едет
// ПОТОМУ ЧТО БЕЗ НЕЁ СНОСЯТ ДРУГИЕ: у квеста и контракта были свои счётчики
// прогресса с капами в сейве ровно потому, что помнить прошлое ядру было
// нечем, и оба снесены в v26 вместе с багом «инвентарь пустеет».
//
// ЕДУТ ТОЛЬКО ФАКТЫ, СВЯЗИ — НЕТ (решение владельца): `Fact::nextInRoom` есть
// хранимая производная, а хранимая производная есть вторая правда — разъехавшись
// с кольцом, она отвечала бы уверенно и неверно. Цепи пересобираются на
// загрузке тем же проходом, которым строились (`Chronicle::load_facts`).
//
// Счётчик занял РЕЗЕРВ шапки на 48 (бывший `questCount`), как и обещал абзац
// при его освобождении в v26: шапка осталась 64 Б, `poolBytes` остался на 56.
// Бамп обязателен и по длине (payload вырос), и по отказу: v26-файл отвалился
// бы `SizeMismatch` после CRC, то есть диагноз читался бы как порча файла, а
// не как «сейв от старой сборки».
// v28 (2026-11-08, ЕДИНАЯ СИСТЕМА ДЕЙСТВИЙ — CANON S22): пять имён одной
// величины сведены в одно поле, и формат это видит дважды. Из руки ушли
// `cooldownMs` и `reloadMs` (16 Б на две руки -> 8), и приехал СНИМОК
// ЗАНЯТОСТИ — три окна по 8 Б (`kActingWire`): что носитель делает, сколько
// осталось и упал ли уже контактный кадр.
//
// Остаток, а НЕ абсолютный тик начала, и это тот же вывод, которым v27
// перебазирует летопись: `simTick` после перезапуска идёт с нуля, и окно,
// начавшееся «на пятисоттысячном тике», осталось бы занятым навсегда — рука
// игрока не стреляла бы до конца сессии.
//
// Бамп обязателен и по длине (610 -> 626 на фиксе), и по СМЫСЛУ: v27-сейв той
// же длины не бывает, но даже совпади она — байты руки читались бы как магазин
// и ствол, то есть игрок получил бы «успешную» загрузку с чужим патроном в
// стволе. Версия — тот единственный ответ, который не зависит от длины.
// v29: `ActWindowSnap::item` едет в секции занятости (`kActingWire` 24 -> 30,
// `kCombatSaveWire` 45 -> 51, `kSaveFixedWire` 626 -> 632), и приложение реально
// снимает/восстанавливает окна `Acting` на F5/F9. Старые v28-сейвы отвергаются
// честным `BadVersion`.
// v30 (2026-11-30, анкета у каждой записи): строка пула несёт лист `RpgStats`
// вместо байта уровня — `kPoolRowWire` 376 -> 386 ([npc_pool.cpp]). Длина блоба
// пула вне фикса, поэтому старый файл отвалился бы по размеру пула — версия
// говорит «сейв от старой сборки» прямо. Сейвы не щадим.
// v31 (2026-11-30, анкета шаг 5): лист носителя камеры больше не едет
// отдельным полем снимка — `kRpgWire` (12 Б) снят, `kSaveFixedWire` 632 -> 620.
// Листы ВСЕХ тел едут строками пула: F5 зовёт `sheets_to_rows` ([embody.h])
// перед `save_rows`, F9 воплощает тела из строк обычным `embody`.
inline constexpr std::uint32_t kSaveVersion = 31u;

// ---------------------------------------------------------------------------
// The silent failure mode this format is built around
// ---------------------------------------------------------------------------
// `ItemId` is a 1-based row index into an alphabetically-sorted `data/items.csv`, and
// `MobKind` is a row index into `data/mobs.csv` ([item_table.h], [mob_table.h]).
// Insert ONE item into the CSV and every saved id above the insertion point now names
// a different object. `Contract::subject` has the same problem twice over: it is an
// `ItemId` for a Fetch job and a `MobKind` for a Hunt job. Nothing about that shift is
// detectable from the payload — the ids are all still in range, the checksum is still
// valid, and the save loads "successfully" while handing the player the wrong gear and
// a contract to hunt the wrong monster.
//
// Two defences, and they are NOT of equal strength:
//
//   1. `itemCount` / `mobKindCount`. **A WEAK CHECK, and it is important to say so.**
//      It catches an insertion or a deletion, which is the common case, and nothing
//      else. Rename a row, or reorder rows, or delete one row and add another in the
//      same edit, and the count is unchanged — the save passes this gate and is
//      silently wrong. It is kept because it is free and because it names WHICH table
//      drifted, which a hash cannot.
//   2. `itemFingerprint` / `mobFingerprint`. **This is the strong check**, and it is
//      why this format does not merely warn about the problem in a comment. Each is an
//      FNV-1a hash over every display name in the table, in table order
//      (`item_table_fingerprint` / `mob_table_fingerprint` below). A name is a row's
//      identity, so the hash moves on insert, delete, rename AND reorder — the three
//      cases the count misses. It deliberately does NOT cover stats: retuning an
//      item's value or spawn weight changes balance, not what id 231 *means*, and
//      rejecting saves over a balance patch would be a worse bug than the one being
//      fixed.
//
// What neither defence gives you is MIGRATION. A rejected save is data the player
// loses. The real fix, when the content tables stop being append-only, is to store
// item ids as their stable CSV `id` string rather than as a row index — at which point
// a reorder becomes a lookup instead of a rejection. That is a change to
// `ItemSlot`/`Contract`, not to this file, so it is named here and not attempted.
std::uint32_t item_table_fingerprint();
std::uint32_t mob_table_fingerprint();

// Why a load was refused. Reported rather than merely returned as `false`, because
// "your save is from an older build" and "your save file is truncated" want different
// words in front of the player, and because a test that only asserts `!ok` cannot tell
// a version rejection from an accidental parse failure.
enum class SaveError : std::uint8_t {
    None = 0,
    TooShort,            // buffer ends before the format does
    BadMagic,            // not a gigahrush2 save at all
    BadVersion,          // a different kSaveVersion wrote it
    ItemCountMismatch,   // data/items.csv changed row count  (the weak check)
    MobCountMismatch,    // data/mobs.csv changed row count    (the weak check)
    ItemTableChanged,    // items.csv identities moved         (the strong check)
    MobTableChanged,     // mobs.csv identities moved          (the strong check)
    LayoutMismatch,      // a serialized struct changed size in this build
    SizeMismatch,        // declared payload length disagrees with its own contents
    BadChecksum,         // payload corrupt
    ModuleChanged,       // floor file v3: kind/seed/genVersion ≠ ключ модуля (S20.6 закон 4)
    Count
};
const char* save_error_text(SaveError e);

// Fixed-size prologue. Every field is here to make one specific wrong load impossible.
//
// `tickHz` is recorded but is NOT a rejection reason, and that distinction is
// deliberate. The tick has already moved once — 120 -> 125, because
// `static_cast<uint16_t>(dt * 1000 + 0.5f)` truncated 8.833 to 8 and stretched every
// authored duration in the game by 4.17% ([core/tick.h]) — so the next move is a
// question of when. Nothing in the CURRENT payload is tick-derived, though: the
// survival clock is per-second floats, contract progress is a count, the ledger is
// roubles. So refusing the load would throw away a perfectly good save over a number
// that does not affect it. The moment a tick count, a cooldown in milliseconds, or a
// samosbor phase enters this format, this field becomes load-bearing and the caller
// must start comparing it — which it can, because it is written down.
//
// v27 ЭТОТ МОМЕНТ НАСТУПИЛ НАПОЛОВИНУ, и половина названа вслух, а не
// подразумевается: `Fact::tick` — СЧЁТ ТИКОВ. Отказом `tickHz` всё равно НЕ
// становится, и вот по какому доводу: летопись отвечает только на
// ОТНОСИТЕЛЬНЫЕ вопросы, а пачку фактов `Chronicle::load_facts`
// ПЕРЕБАЗИРУЕТ на живые часы при каждой загрузке — абсолютный тик из файла не
// доживает до первого запроса. Остаётся перекос ТЕМПА: сейв от 120-герцовой
// сборки отдаёт возрасты на 4.17 % короче в реальном времени. Это тот же
// порядок погрешности, с которым уже едут миллисекундные таймеры статусов и
// самосбора, и он не портит ни один ответ — он слегка меняет, сколько секунд
// мир помнит удар.
struct SaveHeader {
    std::uint32_t magic = 0;              //  0
    std::uint32_t version = 0;            //  4
    std::uint32_t tickHz = 0;             //  8  giga::kSimHz at write time; advisory
    std::uint32_t itemCount = 0;          // 12  kItemCount        (weak)
    std::uint32_t mobKindCount = 0;       // 16  kMobKindCount     (weak)
    std::uint32_t itemFingerprint = 0;    // 20  item name hash    (strong)
    std::uint32_t mobFingerprint = 0;     // 24  mob name hash     (strong)
    std::uint32_t containerCount = 0;     // 28  ContainerRecord rows that follow (v15)
    std::uint16_t ledgerBytes = 0;        // 32  sizeof(RunLedger) in the writing build
    // v26: `bookBytes` (sizeof(ContractBook)) снесён вместе с книгой контрактов.
    std::uint16_t reserved34_ = 0;        // 34  (был bookBytes)
    std::uint16_t needsBytes = 0;         // 36  sizeof(Needs)
    std::uint16_t invBytes = 0;           // 38  sizeof(Inventory)
    std::uint32_t payloadBytes = 0;       // 40
    std::uint32_t payloadCrc = 0;         // 44  CRC-32 of every byte after the header
    // Байты 48-55: здесь стояли `questCount` (слабая проверка) и
    // `questFingerprint` (сильная) — оба снесены в v26 вместе с системой
    // квестов. ПОЛЯ ОСТАВЛЕНЫ РЕЗЕРВОМ, А НЕ ВЫЧЕРКНУТЫ, и это сознательно:
    // `kSaveHeaderWire` = 64 — это ДОГОВОР о смещениях, и `poolBytes` обязан
    // лежать на 56, а `macroBytes` на 60. Сдвинуть их на 48/52 означало бы
    // поменять раскладку шапки там, где ни одна секция того не просила, —
    // вторая правка формата внутри одной версии, за которую потом никто не
    // ответит. Резерв пишется нулями и читается в никуда; первая же новая
    // слабая/сильная проверка займёт это место без бампа шапки.
    //
    // v27: место на 48 ЗАНЯТО, ровно как обещано — `factCount`, сколько фактов
    // летописи несёт хвостовая секция ([game/chronicle.h]). Счётчик в шапке, а
    // не внутри секции, потому что арифметика payload обязана сходиться РОВНО
    // ДО чтения тела: длина, выведенная из самого тела, не защищает ни от чего.
    std::uint32_t factCount = 0;          // 48  (был questCount)
    std::uint32_t reserved52_ = 0;        // 52  (был questFingerprint)
    // Version 6 additions: byte lengths of the pool and macro-sim blobs that ride
    // between the opened-container list and the faction matrix.
    std::uint32_t poolBytes = 0;          // 56
    std::uint32_t macroBytes = 0;         // 60
};

// Wire sizes. These are the ON-DISK footprints, which are deliberately NOT the
// `sizeof`s: every field is written individually in little-endian order, so no padding
// byte and no host byte order ever reaches the file. That is what keeps a save written
// by the MSVC build readable by the Clang build and vice versa, and it is why the
// `*Bytes` header fields above are a drift ALARM rather than a layout description.
inline constexpr std::size_t kSaveHeaderWire = 64;   // 48 v1; +8 v2 quests; +8 v6 pool/macro
inline constexpr std::size_t kLedgerWire = 13;       // v25: 8 + 4 + 1 (банк+глубина; скор пада снесён)
// v26: `kContractWire` (21) и `kBookWire` (3 x 21 + 16 = 79) снесены вместе с
// системой контрактов.
inline constexpr std::size_t kNeedsWire = 37;        // 9 floats + seeded (v11: +hpBank)
// v14: item u16 + count u16 + condition u8 = 5 B per slot; the pad byte stays home.
inline constexpr std::size_t kInventoryWire = static_cast<std::size_t>(kInvSlots) * 5;
inline constexpr std::size_t kPlayerWire =
    kNeedsWire + kInventoryWire + 4 + 4 + 4 + 3 + 4;  // +4: Equipped cells (v13)
// `kRpgWire` (лист носителя камеры, 12 Б, v7) снят в v31: лист едет строкой
// пула (`kRpgRowWire`, [npc_pool.cpp]) у каждой записи, второй дороги нет.
// kCraftingWire (89) is defined in craft.h next to craft_write/craft_read.
// v26: `kQuestLogWire` жил в quest.h и стоил 19 строк x 14 Б + 8 + 5 x 4 = 294 Б;
// снесён вместе с файлом.
// Version 8 / SAVMAG: PlayerRanged field-by-field (NOT sizeof — host padding)
// + presence flag + cumulative melee kills. Cooldowns ride so a mid-reload F5
// does not free-fire on F9; hasRanged keeps lazy-attach honest (elevator rule).
// v21 (две руки): GunHand поле-за-полем на КАЖДУЮ руку (cd, reload, mag,
// weapon = 8 Б × 2) + shots/hits + throwCooldownMs (бросок — свой таймер,
// руки независимы). 16 → 26.
// v28 (S22): из руки ушли `cooldownMs` и `reloadMs` — занятость руки едет
// снимком окон (`kActingWire`), а не двумя таймерами в руке. 24 -> 16.
inline constexpr std::size_t kRangedWire =
    2 * (2 + 2) + 4 + 4;  // hand[2] = mag + weapon; + shots, hits = 16
static_assert(kRangedWire == 16);
inline constexpr std::size_t kCombatSaveWire =
    1 + kRangedWire + 4 + kActingWire;  // hasRanged + ranged + kills + занятость
static_assert(kCombatSaveWire == 51);
// Version 9 / SAVSTAT: StatusSet field-by-field (NOT sizeof — host padding).
// 6 x u32 remainMs + 6 x u16 intensityE3 + 6 x u8 alt = 24+12+6 = 42.
inline constexpr std::size_t kStatusWire =
    kStatusCount * 4 + kStatusCount * 2 + kStatusCount * 1;  // 42
static_assert(kStatusWire == 42);
// Version 10 / SAVCLOCK: SamosborState field-by-field (NOT sizeof — the struct has
// three tail padding bytes after `sealed`, and writing them would put uninitialised
// host padding into a file that a CRC then blesses).
inline constexpr std::size_t kSamosborWire =
    4 + 4 + 4 + 2 + 1 + 1 + 1;  // phaseMs, phaseTotalMs, activeMs, count, phase, variant, sealed
static_assert(kSamosborWire == 17);
// Version 10 / SAVCLOCK: the fast-travel unlock bitset, raw. Dense bytes with no
// multi-byte field, so the field-by-field rule has nothing to protect here — see the
// note beside FastTravelState::raw() in [fast_travel.h].
inline constexpr std::size_t kFastTravelWire = 32;
// v26: `kBankWire` (5 x i64 + creditLimit + band = 45) снесён вместе со счётом
// пад-банка. Кошелёк жив и едет в `kLedgerWire`.
// Записи трупов/обломков живут в floor_<N>.sav v3 (v20); ширины прежние.
// A corpse row is 2 (floor) + 3 x 12 (pos / colour / half-extents, f32) +
// 2 (mobKind / searched) + 7 (вид: пол, возраст, фракция, зерно u32 — v14)
// + 64 slots x 5 B = 367. `deathTick` deliberately does
// NOT travel: nothing in src/ reads it back (grep 2026-08-17 — one write, zero
// reads), and serializing a column with no consumer is [problems.md] §35's class.
// B3 (v17): держатель канонический — 64 ItemSlot вместо 4 POD-троек.
inline constexpr std::size_t kCorpseRecWire = 2 + 36 + 2 + 7 + 64 * 5; // 367 (v14: входы вида)
// v18: сорванный проп — 2 (floor) + 3 × 12 (pos/half/colour) + 3 × 4 (масса и
// контактная пара) + 1 (флаг сферы) = 51.
inline constexpr std::size_t kDebrisRecWire = 2 + 36 + 12 + 1;        // 51
inline constexpr std::size_t kSaveFixedWire =
    kLedgerWire + kPlayerWire + kCraftingWire +
    kCombatSaveWire + kStatusWire + kSamosborWire + kFastTravelWire;
// Слагаемые НАЗВАНЫ ЧИСЛАМИ, потому что эту сумму пересчитывали руками и
// ошиблись бы молча: 13 (кошелёк) + 376 (игрок: 37 нужд + 320 сумки + 19) + 12
// (лист) + 89 (крафт) + 29 (бой) + 42 (статусы) + 17 (самосбор) + 32 (решётка
// быстрого хода) = 610. v26 снял 418: книга 79 + квест-лог 294 + банк 45.
// v28 (S22): бой 29 -> 45. Минус 8 из руки (два таймера × две руки), плюс 24 —
// снимок занятости (три окна по 8 Б). Итого 610 + 16 = 626.
// v29 (S22): `kActingWire` 24 -> 30 (+2 B item × 3 слота), 626 -> 632.
// v31 (анкета шаг 5): лист (12) уехал в строку пула, 632 -> 620.
static_assert(kSaveFixedWire == 620,
              "kSaveFixedWire поехал — сверь слагаемые выше и бампни "
              "kSaveVersion в той же правке");

// Sanity ceiling on the container/corpse record lists, so a corrupt header cannot
// ask for a huge allocation before the checksum has had a chance to reject it. 64
// crates per floor ([main.cpp] refresh_floor_containers cap) x 255 floor labels is
// 16,320; this is four times that, and corpses share the same ceiling — a floor
// that accumulates 65k persistent bodies has a different problem than its save.
inline constexpr std::uint32_t kMaxFloorRecords = 65536u;
// Ceilings for the v6 blobs, again before the CRC has vouched: the pool's honest
// worst case is 2^20 rows x 386 B wire (434 with names, [npc_pool.cpp]
// kPoolRowWire — v14's 5 B slots put it there, v24 took the 8 B perk block back
// out, v30 widened the level byte into the 11 B sheet) ≈ 455 MB; macro state is
// a fraction of that. 512 MiB still clears it, with ~15% headroom.
inline constexpr std::uint32_t kMaxPoolBytes = 512u * 1024u * 1024u;
inline constexpr std::uint32_t kMaxMacroBytes = 64u * 1024u * 1024u;
// The faction matrix rides fixed-size: 36 signed bytes ([faction_relations.h]).
inline constexpr std::size_t kFactionWire =
    kRelFactionCount * kRelFactionCount;

// Ceiling on a floor file's snapshot blob before its checksum has vouched for the
// header.
//
// WAS 256 MiB, and that number was derived from the WRONG worst case. It counted
// mask runs and type runs — "a checkerboard floor: 2 M mask-state runs (5 B each)
// + 2 M mixed masks (64 B each) + full type runs, ~150 MB" — and never counted the
// term that actually dominates: the `sub_material` PAGES. A pristine padic floor
// carries 689,958 pages x 1 KiB = 706 MB, so a MEASURED, never-shot-at floor wrote
// a 772.0 MB file that this reader refused on sight (2026-08-06).
//
// The consequence was not a slow save, it was NO save: `floor_file_write` has no
// size guard, so every `floor_<N>.sav` the game produced was unreadable by its own
// reader, and every carve, every door state and every sub-material edit was lost on
// revisit while 736 MiB of disk was burned per floor per save. [problems.md] §37.
//
// 1 GiB restores the property the number is FOR — a corrupt header asking for
// gigabytes is still refused, `blobBytes` still fits a uint32 with 4x slack — while
// admitting the real measured payload with ~39% headroom.
//
// The size that forced this ceiling up has since been dealt with at its real
// cause — the ENCODING, not the model: v2 run-length-encodes sub-material pages
// and a pristine floor went 736 -> 125 MB. The cap stays at 1 GiB because it
// costs nothing and a heavily destroyed floor legitimately grows.
//
// Two tempting "fixes" were considered and REJECTED, recorded so they are not
// revived: (a) promoting common sub-voxel mixes to CellTypes — hardcodes a finite
// set of combinations into an infinite space and dies at the first chipped
// surface; (b) storing only the DELTA from a regenerated floor — makes the
// generator a permanent part of the save format, so any generator change silently
// decodes every existing save into a subtly different floor.
inline constexpr std::uint32_t kMaxSnapBytes = 1024u * 1024u * 1024u;

// Exact byte count `save_write` will produce for the given section sizes.
// v20: секций сущностей в run.sav больше нет — они в floor_<N>.sav v3.
// v27: + летопись, factCount × kFactWire ([game/chronicle.h]).
inline constexpr std::size_t save_bytes_for(std::size_t poolBytes = 0,
                                            std::size_t macroBytes = 0,
                                            std::size_t factCount = 0) {
    return kSaveHeaderWire + kSaveFixedWire + kFactionWire + poolBytes +
           macroBytes + factCount * kFactWire;
}

// ---------------------------------------------------------------------------
// Записи трупов и обломков (v15/v18; с v20 живут в floor_<N>.sav v3)
// ---------------------------------------------------------------------------
// OpenedContainerKey и ContainerRecord МЕРТВЫ (v20/F): позиционный ключ
// (floor, клетка) коллидировал на ~13% Residential-этажей по собственной
// честной оценке, а матчинг «пересеять и проштамповать» умер вместе с
// пересевом — restore не сеет, ящик-проп едет PropRecord-ом с инвентарём
// внутри ([FloorEntityState] выше).

// One fallen body. Everything `finalize_deaths` derived from the live body at
// the moment of death — the flattened AABB, the darkened tint, the exact resting
// position — is recorded rather than re-derived, because the body it was derived
// FROM no longer exists on a revisit. `deathTick` does not travel (no reader).
// v18: СОРВАННЫЙ ПРОП — сбитая лампа, упавший щиток, брошенный стендовый мяч
// (решение владельца 2026-08-21: «сейвить позицию» — обломок часть мира, а не
// мусор кадра). Поза НЕ сейвится, как у трупа: тело пересобирается и ложится
// заново физикой. Форма — сфера или бокс, как её вывел детач; контактные
// параметры уже сведены из материала при отрыве, поэтому едут числами, а не
// ссылкой на строку таблицы, которая может переехать ([save.h] о сдвиге ids).
struct DebrisRecord {
    std::int16_t floor = 0;
    vec3 pos{};
    vec3 half{};   // габарит бокса; у сферы — все три равны радиусу
    vec3 colour{};
    float massKg = 1.0f;
    float restitution = 0.3f;
    float friction = 0.5f;
    std::uint8_t sphere = 0; // 1 — тело-сфера (нет ContactForm)
};

struct CorpseRecord {
    std::int16_t floor = 0;      // signed floor label, same convention as the key
    vec3 pos{};                  // exact resting position, not a cell
    vec3 colour{};               // the darkened body tint finalize computed
    vec3 half{};                 // the flattened silhouette
    std::uint8_t mobKind = 0xFF; // MobKind, or 0xFF for an NPC's body
    std::uint8_t searched = 0;
    // v14 (И5в+г): ВХОДЫ вида тела (`Appearance`) — пол, возраст, фракция,
    // зерно; вид пересчитывается `appearance_of` при загрузке (новая таблица
    // вида — новый вид, без миграций). lookSex 0 — вида нет (моб). v13 вёз
    // один силуэт — наряда и палитры по нему не восстановить.
    std::uint8_t lookSex = 0;
    std::uint8_t lookAge = 0;
    std::uint8_t lookFaction = 0;
    std::uint32_t lookSeed = 0;
    // C (v17): лут трупа — канонический Inventory (Container-компонент);
    // спилл сумки может занять больше восьми роллов, запись несёт все 64.
    // half сохраняется как есть (труп больше не плющится: RagdollRoll).
    Inventory inv{};
};

// ---------------------------------------------------------------------------
// v20 / floor file v3 — СУЩНОСТИ ЭТАЖА В СНИМКЕ (CANON S20.6, инкремент F)
// ---------------------------------------------------------------------------
// Этаж помнит ВСЁ накопленное: материю И сущности. Записи самодостаточные
// POD-ы — идентичность сущности снимка есть сама её запись; ни entt-хэндла
// (переиспользуется), ни позиционного ключа (OpenedContainerKey коллидировал
// на ~13% Residential-этажей и умер вместе с матчингом: restore не сеет и не
// матчит, он СПАВНИТ из записей). Ссылок между записями нет по построению:
// линки и CarriedBy транзиентны (жнец связей, E-1), антураж — чистая функция
// грида (перебейк), DoorRef кнопки — индекс закона door_declare, валидный под
// той же версией генерации модуля (закон 4 гейтит снимок целиком).

// Один проп этажа — строка props.csv + якорь + изменяемое состояние.
// Ящик — это проп (S14.1): его инвентарь едет флагом kPropRecHasContainer.
// Сорванный проп (kPropRecDetached) сохраняет ИДЕНТИЧНОСТЬ — прежний
// DebrisRecord возвращал сбитую лампу серым ящиком без строки и света;
// теперь запись без якоря пересобирает проп и кладёт его физикой заново.
inline constexpr std::uint8_t kPropRecDetached = 1u << 0;
inline constexpr std::uint8_t kPropRecInactive = 1u << 1; // Interactable.active == false
inline constexpr std::uint8_t kPropRecHasContainer = 1u << 2;

struct PropRecord {
    std::uint16_t propId = 0;   // строка props.csv (PropId)
    std::uint8_t flags = 0;     // kPropRec*
    vec3 pos{};
    // ОРИЕНТАЦИЯ ВЕЩИ (v15, 2026-12-01): у якорной статики — `PropMesh::q`, у
    // сорванной — поворот тела солвера (v4: без него упавший проп вставал
    // стоймя). Поле `yaw` записи снято вместе со скаляром в PropMesh.
    quat q{};
    std::uint8_t animPhase = 0;
    std::uint8_t meshFlags = 0; // PropMesh.flags как есть (мерцание и пр.)
    SubVoxelAnchor anchor{};    // осмыслен только без kPropRecDetached
    std::uint32_t doorGroup = 0xFFFFFFFFu; // DoorRef (kNoPortal = нет)
    std::uint16_t lightId = kNoLightId;    // строка lights.csv (v10, kNoLightId = нет)
    std::uint16_t interactId = kNoInteractId; // строка interactables.csv (v11, kNoInteractId = нет)
    Container box{};            // осмыслен только под kPropRecHasContainer
};

// Лут на полу — раньше терялся целиком (unload подметал Pickup без записи).
struct PickupRecord {
    std::uint16_t item = 0;      // ItemId
    std::uint16_t count = 0;
    std::uint8_t condition = 255;
    vec3 pos{};
};

// Все сущности одного этажа, как их несёт floor_<N>.sav v3. Собирается
// gather_floor_entities на выходе с этажа, применяется spawn_*_records на
// restore-ветке. Секции контейнеров/трупов/обломков в run.sav мертвы с v20 —
// у состояния этажа ровно один дом.
// ---------------------------------------------------------------------------
// RoomDelta (6 Б) — разреженная дельта мутации состояния комнаты (floor v8)
// ---------------------------------------------------------------------------
struct RoomDelta {
    std::uint16_t roomId = 0; // 1-based RoomId
    std::int16_t rep = 0;     // репутация/отношение к игроку
    std::uint16_t owner = 0;  // текущий владелец (если изменился или != base)
};
static_assert(sizeof(RoomDelta) == 6 && alignof(RoomDelta) == 2 &&
              std::is_trivially_copyable_v<RoomDelta>);

struct FloorEntityState {
    std::vector<PropRecord> props;
    std::vector<CorpseRecord> corpses;
    std::vector<PickupRecord> pickups;
    std::vector<DebrisRecord> debris; // тела БЕЗ PropOf (мяч стенда и т.п.)
    // Обесточка: ключи разрушенных щитков ЭТОГО этажа ([combat.h] cell_key).
    // PowerGridState чистится на каждом прибытии (бесэтажные ключи гасили те
    // же клетки на всех этажах — межэтажный дефект умер этой же правкой) и
    // восстанавливается отсюда на restore.
    std::vector<std::uint64_t> powerKeys;
    // Дельты комнат (v8, S18): только комнаты с rep != 0 || owner != baseOwner.
    std::vector<RoomDelta> roomDeltas;
};

// Проводные ширины записей. Якорь: клетка 3×u8 (макро-координаты — байты по
// построению) + субвоксель 3×u8 + грань u8 = 7.
inline constexpr std::size_t kPropRecWire =
    2 + 1 + 12 + 16 + 1 + 1 + 7 + 4 + 2 + 2;              // 48: +2 lightId (v10), +2 interactId (v11), −4 yaw (v15)
inline constexpr std::size_t kPropRecContainerWire = 1 + 1 + 64 * 5; // 322
inline constexpr std::size_t kPickupRecWire = 2 + 2 + 1 + 12;        // 17

// Ключ модуля, которому обязан отвечать снимок (закон 4): kind И seed И
// версия генерации. Любое несовпадение = «модуль изменился» → снимок
// инвалидируется целиком, этаж перегенерируется девственным.
struct FloorModuleKey {
    std::uint8_t kind = 0;        // FloorKind
    std::uint32_t seed = 0;       // сид модуля (FloorModule.seed)
    std::uint32_t genVersion = 0; // module_gen_version(kind)
};

// ---------------------------------------------------------------------------
// Per-floor state files — the modular half of the save
// ---------------------------------------------------------------------------
// One `floor_<N>.sav` per visited floor, in the app's save directory. Written when
// the player LEAVES a floor (a floor transition is a load screen, so disk I/O is
// sanctioned there, [jirnyak.md] §6) and on a manual save for the resident floor;
// stamped over the freshly generated geometry whenever that floor is built again —
// an elevator revisit and an F9 arrival are the same code path, and a floor whose
// file does not exist simply generates pristine. run.sav never carries geometry.
//
// Wire: u32 magic "GH2F" | u32 version | u32 blobBytes | u32 crc32(blob) | blob,
// where blob is exactly what snapshot_floor() produces (it embeds the floor number).
inline constexpr std::uint32_t kFloorMagic = 0x46324847u; // 'G','H','2','F'
// v2 (2026-08-06): sub-material PAGES are run-length encoded instead of raw.
// A page is 512 materials and almost never 512 distinct ones, so the raw form
// spent 1024 B on what usually needs a dozen. Nothing about the material model
// changed — a page may still hold any mix of atoms, it just encodes cheaply.
// v3 (2026-08-29, S20.6 инкремент F): снимок несёт СУЩНОСТИ (FloorEntityState
// выше) и КЛЮЧ МОДУЛЯ (kind+seed+genVersion). Раскладка blob:
//   i32 floor | u8 kind | u32 seed | u32 genVersion
//   | u32 nProps; props | u32 nCorpses; corpses | u32 nPickups; pickups
//   | u32 nDebris; debris | u32 nPowerKeys; u64 keys
//   | геометрия (тот же кодек, что v2, до конца blob)
// Сущности ПЕРЕД геометрией: их ширины — арифметика счётчиков, геометрия
// самоограничена хвостом. v2-файлы отклоняются целиком (честная инвалидация
// вместо миграции — стандартное правило).
// v3 -> v4 (2026-08-31): PropRecord несёт q лежащего тела («в сейв пишем всё
// честно — снимок этажа», решение владельца). Старые файлы отвергаются
// целиком (S20.6 закон 4) — этаж перегенерируется.
// v4 -> v5 (2026-09-05): секция roomReps — репутация комнат переживает
// выгрузку этажа (S13.6 + S20.6, решение владельца). То же правило
// инвалидации: старый файл отвергается целиком.
// v5 -> v6 (2026-09-23): СЛОВАРЬ МАТЕРИАЛОВ, а не формат. Снос системы
// хазарда клеток снял три строки `data/materials.csv` и двух их рыхлых
// двойников, kMatCount 43 -> 38, id ниже 16-го сдвинулись на три. Этот файл
// несёт `CellType` миллионами — типы клеток И страницы субвокселей, — и
// старый снимок прочитался бы БЕЗ ЕДИНОЙ ОШИБКИ, просто нарисовав мир не
// теми материалами. Тихая порча вместо честного отказа — худший исход из
// возможных, поэтому бамп обязателен даже при неизменном байтовом формате.
// То же правило инвалидации (S20.6 закон 4): этаж перегенерируется.
// v6 -> v7 (2026-11-26, инкремент E — matwej.md §17.4, §21 E): ДЕЛЬТА ГЕОМЕТРИИ
// вместо 158 МиБ RLE-слепка. При валидном FloorModuleKey (или явно переданном
// baseline) геометрия хранится как расхождение относительно детерминированного
// `generate_floor(floor, spec(kind), seed)` (types, masks, sub_material только
// для изменённых клеток, плюс опциональная секция пятен `stain`). Нетронутый
// этаж весит десятки байт / единицы КиБ вместо 158 МиБ. Без ключа/базы (или
// в тестах с кастомным миром без базы) используется полный RLE-снимок mode=0.
// Старые v6-файлы отклоняются целиком (BadVersion) — этаж перегенерируется.
// v7 -> v8 (2026-11-28, инкремент C): репутация комнат — RoomDelta (6 Б:
// roomId, rep, owner) вместо u16 на комнату.
// v8 -> v9 (2026-12-01): СЛОВАРЬ МАТЕРИАЛОВ, как v5 -> v6 — строки acid,
// smoke, blood, fire, fuel сдвинули рыхлых двойников на пять (kMatCount
// 38 -> 43; огонь и топливо — тем же заходом, до выхода v9). Правило владельца: каждая
// версия игры — новые сейвы, миграций нет; бамп — вся цена новой строки
// materials.csv. Принимается ТОЛЬКО своя версия (чтение v7 снято).
// v9 -> v10 (2026-12-01, CANON S32 П4а): PropRecord несёт строку света lightId
// (`data/lights.csv`, +2 Б на запись: 48 -> 50) — свет больше не зашит в строке
// модели props.csv. Старые v9-файлы отклоняются честно (BadVersion).
// v10 -> v11 (2026-12-01, CANON S32 П4б/П4в): PropRecord несёт строку смысла
// interactId (`data/interactables.csv`, +2 Б на запись: 50 -> 52) — restore
// возвращает пару «модель + навес», а не выводит смысл из props.csv.
// v11 -> v12 (2026-12-01, «всё — материя», d46af32e marko1olo): СЛОВАРЬ
// МАТЕРИАЛОВ, как v5 -> v6 и v8 -> v9 — строка tnt (id 28) сдвинула рыхлых
// двойников на один и дала своего (kMatCount 43 -> 45): v11-файл прочитался бы
// без ошибки с рыхлым бетоном, ставшим тротилом. Байтовый формат не менялся.
// v12 -> v13 (2026-12-01, линия Б, И5б-3): CorpseRecord несёт силуэт вида тела
// (+1 Б на запись) — восстановленный труп лежит частями своей модели, а не
// примитивами плана; вид живого — функция записи, но строки записи у трупа в
// сейве нет, поэтому силуэт едет байтом. Старые v12 отклоняются (BadVersion).
// v13 -> v14 (2026-12-01, линия Б, И5в+г): вместо силуэта CorpseRecord несёт
// ВХОДЫ вида (пол, возраст, фракция, зерно; +6 Б, 361 -> 367) — труп после
// загрузки лежит в том же наряде, с той же причёской и палитрой.
// v14 -> v15 (2026-12-01, сессия стенда, согласие линии А): ориентация пропа —
// кватернион (`PropMesh::q`, «модуль = редактор»); PropRecord теряет `yaw`
// (−4 Б), статика едет полем `q`. v14 прочитался бы со сдвигом полей —
// отклоняется (BadVersion).
inline constexpr std::uint32_t kFloorFileVersion = 15u;
inline constexpr std::size_t kFloorHeaderWire = 16;

// Encode the World + сущности этажа into a complete floor file
// (header + CRC + blob). `ents` может быть null — пустые секции; `key` —
// ключ модуля от вызывающего (он один знает сид модуля), null = нулевой
// ключ (полный снимок без дельты, читается без генерации базы).
// `baseline` (опционально) — готовый базовый мир для дельта-сравнения; если
// nullptr при валидном `key`, базовый мир воспроизводится из (kind, floor, seed).
void floor_file_write(const World& w, int floorNumber,
                      std::vector<std::uint8_t>& out,
                      const FloorEntityState* ents = nullptr,
                      const FloorModuleKey* key = nullptr,
                      const World* baseline = nullptr);

// Validate a floor file and stamp it onto `w`. False on any rejection (magic,
// version, size, CRC, malformed blob) — the caller keeps the generated floor and,
// where it can, says so out loud. `floorOut` reports the floor the blob claims.
// `expect` — ключ модуля (закон 4): несовпадение kind/seed/genVersion =
// SaveError::ModuleChanged, мир не тронут. null = не проверять (тестовый путь).
// `entsOut` получает секции сущностей (очищается первым делом).
bool floor_file_read(const std::uint8_t* bytes, std::size_t n, World& w,
                     std::int32_t* floorOut = nullptr, SaveError* err = nullptr,
                     const FloorModuleKey* expect = nullptr,
                     FloorEntityState* entsOut = nullptr);

// ---------------------------------------------------------------------------
// What travels
// ---------------------------------------------------------------------------

// The player's row, lifted out of the pool.
//
// `Needs` lives in the pool row rather than on the entity for a reason that matters
// here too: the elevator's `fold_back` -> `embody_as_player` DESTROYS the player's body
// and builds a new one ([embody.h]), so the clock is attached to the record, not to the
// body. On load there is no body yet at all, which is the same situation one step
// further — so the snapshot restores into `pool.needs(id)` / `pool.inventory(id)`, and
// embodiment happens afterwards and reads what is already there.
struct PlayerSnapshot {
    Needs clock{};              // the survival clock; canonical in the pool row
    Inventory inv{};            // 64 slots, 256 B
    std::int32_t hp = 0;        // also pool-row state, also unreproducible
    std::int32_t maxHp = 0;
    // The SIGNED floor the player stood on. Saved separately and explicitly because
    // there is no way to recover it from anything else: `NpcPool::floor()` is the
    // SEEDING label and is never updated by travel (see the correction above), and
    // `LayerId` is a recycled storage slot that means nothing across a restart.
    std::int32_t floorNumber = 0;
    // The macro cell within that floor, by the same truncate-and-wrap `macro_cell_of`
    // below performs. Written by the save side from the live `Transform`, consumed by
    // `place_body_at_cell` on the way back in — one convention, stated once.
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
    std::uint8_t pad_ = 0;
    // The player's equip DECISIONS ([equip.h]). Snapshotted because the player
    // decides by HAND — losing the choice on F9 would make the load re-decide
    // for them, which is exactly the auto-equip this tree refuses to have.
    // NPC bodies deliberately do not save theirs: ai_equip_step re-decides
    // within seconds, and a re-decision by the same scorer is the same choice.
    Equipped eq{};
};

// One run, complete. Assembled by the caller, because every piece of it lives somewhere
// different and this file must not go hunting for singletons — "the player is not
// special" ([AGENTS.md]) means there is no player global to hunt for.
struct SaveState {
    RunLedger ledger{};
    // v26: `ContractBook book` снесена вместе с системой контрактов.
    PlayerSnapshot player{};
    // v31: поле `RpgStats rpg` (лист носителя камеры, v7) снесено — лист
    // едет строкой пула у каждой записи ([embody.h] `sheets_to_rows`).
    // Version 7: crafting bank + known-recipe bits + tier ([craft.h]). Run state
    // beside the ledger in main; craft_write/craft_read own the 93-byte codec.
    CraftingState craft{};
    // Version 8 / SAVMAG: chambered firearm + kill tally. hasRanged mirrors the
    // elevator's lazy-attach rule — do not invent PlayerRanged on a body that
    // never fired. kills is the cumulative melee tally (local `kills` in main).
    std::uint8_t hasRanged = 0;
    PlayerRanged ranged{};
    std::uint32_t kills = 0;
    // v28 / S22: ЧЕМ ИГРОК ЗАНЯТ. Снимок трёх окон ОСТАТКОМ — абсолютный тик в
    // файле врёт после перезапуска ([game/action.h] acting_snap). Прежде в
    // сейве ехали `cooldownMs`/`reloadMs` обеих рук «чтобы F5 посреди
    // перезарядки не стрелял даром на F9»; это обещание сохранено и РАСШИРЕНО:
    // замах тела теперь тоже переживает загрузку, а он не переживал.
    ActingSnap acting{};
    // Version 9 / SAVSTAT: live status effects. Local `playerStatus` in main —
    // not an ECS component — so capture/restore is a direct assignment.
    StatusSet status{};
    // Version 10 / SAVCLOCK: the two run-scoped clocks. Both are locals in main and
    // both were previously re-armed from scratch on load — the samosbor automaton by
    // `samosbor_new_game` on the F9 path, the unlock set by never being written at
    // all. Defaults are the zeroed PODs, which is exactly "new run, nothing
    // discovered", so a SaveState built by hand still means something sane.
    SamosborState samosbor{};
    FastTravelState fastTravel{};
    // v26: `BankAccount bank` и `QuestLog quests` снесены вместе со своими
    // системами. Кошелёк (`banked`) по-прежнему едет в `ledger` — он и был тем,
    // что владелец объявил ядром; квест-лог источника правды не имел вовсе.
    // v20: списки контейнеров/трупов/обломков МЕРТВЫ — сущности этажа живут
    // в его собственном floor_<N>.sav v3 под ключом модуля (S20.6): у
    // состояния этажа ровно один дом, и полуслияние невозможно по построению.
    // Version 6: the macro world. poolBlob is NpcPool::save_rows' verbatim table,
    // macroBlob is MacroSim::save_state, and factions is the LIVE relations
    // matrix (36 POD bytes). Restored at the earliest possible point — from the
    // MAIN MENU, before anything is embodied — so no body can hold a stale id.
    std::vector<std::uint8_t> poolBlob;
    std::vector<std::uint8_t> macroBlob;
    FactionRelations factions = kBaseFactionMatrix;
    // v27: ПАМЯТЬ МИРА (CANON S21). Живые факты летописи от СТАРОГО к
    // СВЕЖЕМУ — `Chronicle::save_facts` отдаёт их именно в этом порядке, и
    // `load_facts` на него опирается, пересобирая цепи. Связи (`nextInRoom`)
    // на провод не идут: пересборка дешевле второй правды.
    std::vector<Fact> facts;
};

// ---------------------------------------------------------------------------
// The active-floor snapshot — state, not history
// ---------------------------------------------------------------------------
// Encode the World's grid into `out` (cleared first): floor number, mode
// (0 = full RLE snapshot, 1 = delta against `*baseline`), cell data (types,
// masks, sub_material pages) and non-empty stain pages. When `baseline` is
// nullptr, emits a self-contained full snapshot; when `baseline != nullptr`,
// emits only cells that differ from `*baseline` (ignoring S16.9 uniform-page
// representation differences). Returns the encoded size.
std::size_t snapshot_floor(const World& w, int floorNumber,
                           std::vector<std::uint8_t>& out,
                           const World* baseline = nullptr);

// Stamp a snapshot (full or delta) back onto `w`, replacing types, masks,
// sub_material and stain pages. Validates the entire blob before touching `w`:
// on false, `w` is untouched. For delta blobs (mode == 1), `baseline` must be
// non-null (may alias `&w`, in which case deltas patch `w` in-place).
// `floorOut` (optional) receives the floor number the snapshot claims.
bool apply_floor_snapshot(World& w, const std::uint8_t* bytes, std::size_t n,
                          std::int32_t* floorOut = nullptr,
                          const World* baseline = nullptr);

// Serialize. `out` is cleared first and ends up exactly `save_bytes_for(opened.size())`
// long. Cannot fail: there is no allocation to check and nothing to validate.
void save_write(const SaveState& st, std::vector<std::uint8_t>& out);

// Parse. Returns false and leaves `st` COMPLETELY untouched on any rejection — a
// half-applied load would be worse than no load, because it would put the game into a
// state no run has ever been in. `err` and `hdrOut` are optional; `hdrOut` is filled
// whenever the header itself parsed, even on rejection, so a caller can report
// "written by version 3, tick 120" for a save it just refused.
bool save_read(const std::uint8_t* bytes, std::size_t n, SaveState& st,
               SaveError* err = nullptr, SaveHeader* hdrOut = nullptr);

// ---------------------------------------------------------------------------
// Corpse / debris records <-> registry (v15/v18; кормятся из floor-файла v20)
// ---------------------------------------------------------------------------
// refresh_floor_records и apply_container_records МЕРТВЫ (v20/F): сборщик —
// gather_floor_entities ниже, применение — spawn_*_records; матчинга нет.

// Rebuild the floor's corpses from records: DESTROYS every Corpse entity on
// `layer` first (an F9 onto the same floor would otherwise duplicate every
// body), then spawns one entity per matching record — Transform, flattened
// AABB, darkened Renderable, the Corpse slots and the Interactable, exactly the
// shape `finalize_deaths` leaves behind. No Mass and no Velocity: a recorded
// corpse is at rest by definition. Returns how many were spawned.
//
// `gf` — фрейм гравитации этажа: труп собирается в кадре тела (CANON S28.3),
// той же сборкой, что при смерти. Взгляда у записи нет — перёд по `tanA`.
std::size_t spawn_corpse_records(Registry& reg, LayerId layer, int floorNumber,
                                 const CorpseRecord* recs, std::size_t n,
                                 const GravityFrame& gf);

// v18: пересоздать сорванные пропы этажа из записей. Сначала УНИЧТОЖАЕТ живые
// обломки слоя (F9 на тот же этаж иначе удвоил бы их), потом собирает тела
// ядра тем же rigid_attach_*, что детач; поза не восстанавливается — тело
// ложится заново (решение владельца, как у трупа). Возвращает число созданных.
std::size_t spawn_debris_records(Registry& reg, LayerId layer, int floorNumber,
                                 const DebrisRecord* recs, std::size_t n);

// ---------------------------------------------------------------------------
// Сущности этажа ↔ снимок (S20.6 инкремент F)
// ---------------------------------------------------------------------------

// Собрать ВСЕ сущности слоя в записи снимка (out очищается): пропы (статик и
// сорванные, с якорями, инвентарём ящиков, DoorRef), трупы, лут на полу,
// обломки без строки, ключи обесточки (`power` может быть null). Зовётся на
// выходе с этажа — единственный писатель секций сущностей floor-файла.
// НЕСОМЫЙ (CarriedBy) проп записывается ЭТИМ этажом в позиции рук — игрок
// приезжает с пустыми руками, вещь ждёт на старом этаже (линки транзиентны
// по решению владельца; лучше прежней немой потери, зафиксировано аудитом F).
// Заряды в полёте (Charge/ChargeArmed вне пропа) — транзиент боя, не едут.
struct FloorRooms; // game/room.h — репутация комнат едет секцией снимка
std::size_t gather_floor_entities(Registry& reg, LayerId layer, int floorNumber,
                                  FloorEntityState& out,
                                  const PowerGridState* power = nullptr,
                                  const FloorRooms* rooms = nullptr);

// Пересоздать пропы этажа из записей. Destroy-first по PropOf на слое
// (идемпотентность F9). Каждая запись рождает проп ЧЕРЕЗ таблицу
// (spawn_prop_from_id, гейт якоря выключен — судьбу решает проба ниже),
// возвращает состояние (active, инвентарь, DoorRef) и завершается ЯКОРНОЙ
// ПРОБОЙ (закон 3): запись detached ИЛИ якорь, мёртвый в восстановленной
// материи, → честный prop_detach — несовместимость снимков невозможна как
// состояние. Возвращает число созданных сущностей.
std::size_t spawn_prop_records(Registry& reg, const World& world, LayerId layer,
                               const PropRecord* recs, std::size_t n,
                               EventBus& bus);

// Пересоздать лут на полу. Destroy-first по Pickup на слое.
std::size_t spawn_pickup_records(Registry& reg, LayerId layer,
                                 const PickupRecord* recs, std::size_t n);

// Восстановить обесточку этажа из ключей снимка: чистый POD-штамп — сброс
// внутри НЕ делается, вызывающий обязан начать с PowerGridState{} (правило
// «чистить на каждом прибытии», см. FloorEntityState::powerKeys).
void restore_power_keys(PowerGridState& power, const std::uint64_t* keys,
                        std::size_t n);

// Вернуть комнатам накопленную репутацию из снимка — по индексу объявления
// (порядок rooms_declare детерминирован, S12.1). Зовётся ПОСЛЕ rooms_declare
// текущего прибытия; лишний хвост секции (модуль перенарезал комнаты)
// молча отбрасывается — декларация главнее накопленного.
void restore_room_reps(FloorRooms& rooms, const std::int16_t* reps,
                       std::size_t n);
void restore_room_deltas(FloorRooms& rooms, std::span<const RoomDelta> deltas);

// ---------------------------------------------------------------------------
// Coming back to where you stood
// ---------------------------------------------------------------------------
// The format has carried `floorNumber` + cx/cy/cz since v1 and the game did nothing
// with either: a load restored the RUN and left the body standing where it already was,
// reporting "loaded N rub (saved on floor -26, you are on 0)". Everything below is what
// the app shell needs to close that gap, split into two halves that fail independently.
//
//   * TRAVEL — `travel_to_saved_floor` drives the EXISTING elevator path
//     (`FloorStreamer::travel`) once per labelled floor until it arrives. It is a
//     driver, not a second travel path: nothing here generates a floor, embodies a
//     crowd or touches a `LayerId`. That matters because the streamer's bookkeeping
//     (adopting the freshly-embodied player body into the destination module, then
//     `keep_only` folding the departed crowd back) is easy to get subtly wrong and
//     already correct in one place.
//   * PLACEMENT — `place_body_at_cell` puts the body in the saved cell, or in the
//     nearest cell it actually fits in, or refuses. See the soft-lock note there.
//
// **THE ORDERING CONSTRAINT IS DEAD.** The async bake worker used to hold a raw
// pointer into the live `MacroGrid`, so a travelling load during a bake could free
// the very grid the worker was reading, and this file demanded "check `nav.baking()`
// and retry next frame". The RebakeScheduler's worker owns a snapshot of two 256 KiB
// walkability bitsets and nothing else ([game/rebake.h]): a load or a multi-hop
// travel during a bake simply CANCELS it (node-granular, tens of ms — inside
// `start_fresh`) and proceeds. «По сути новая игра» — решение владельца.
//
// Then the arrival sequence, in this order and for these reasons:
//   1. `refresh_floor_containers` — the destination floor has no crates until the app
//      spawns them, and they must exist before step 2 can re-open any.
//   2. `apply_container_records` + `spawn_corpse_records` — with the loaded
//      record lists.
//   3. `refresh_floor_mobs` — a streamed-in floor has no monsters either.
//   4. `door_build` — AFTER generation, BEFORE the bake, because it leaves every door
//      Open so the walkability bitsets built at the top of `begin_floor_nav` carry the
//      all-open geometry the bake must assume ([door.h]).
//   5. `begin_floor_nav` — snapshots those bitsets; no freeze to arm or disarm.
//   6. placement — last, and independent of all of the above: it reads solidity and
//      writes one `Transform`. Doing it before `door_build` would still be correct
//      today (door frames are recolours, not solidity changes) but would silently stop
//      being correct the day a door is built Shut.

// The arrival storey an elevator ride drops the player on: the geometry module's
// ground standing cell (air with a solid floor below — [floor_gen.h]
// floor_ground_z; floor_gen.cpp static_asserts the two stay equal). Named here
// because `main.cpp` passes it at both of its travel sites and a load is the
// third — three spellings of one number is how it drifts.
inline constexpr std::uint8_t kArrivalCoord = 3;

// Hop ceiling for the loop below. Equal to FloorRegistry's kFloorSlots (255 labels), so
// even a pathological stack cannot spin: every hop crosses at least one label and no
// label is visited twice. `save.cpp` static_asserts this against the real constant.
inline constexpr int kMaxLoadHops = 255;

// Where driving the elevator to a saved floor ended up.
//
// `moved` and `arrived` are separate on purpose, and the caller must honour the
// difference: a load that crossed three floors and then hit the end of the stack has
// `moved == true, arrived == false`, and the floor it is standing on still needs its
// crates, its monsters, its doors and its nav bake — an intermediate hop gets none of
// those. Treating "did not arrive" as "nothing happened" would leave the player on a
// live floor with no monsters and no navigation.
struct LoadTravel {
    int floor = 0;                // where the player actually ended up
    Entity player = entt::null;   // the CURRENT player entity: a ride rebuilds the body
    LayerId layer = kInvalidLayer;
    std::uint8_t hops = 0;        // labelled floors crossed
    bool moved = false;           // the floor changed, so the caller must re-arm it
    bool arrived = false;         // ...and it is the floor the save named
};

// Ride from `fromFloor` to `targetFloor`, one labelled floor per hop, through
// `FloorStreamer::travel`. No-op (arrived, zero hops) when already there.
//
// Refuses without touching anything when `targetFloor` maps to no registered module —
// a save from a build whose stack had a floor this one does not — and when `player`
// carries no `NpcRef`. That second guard is not paranoia: `travel` forwards the player's
// record id to `ensure_loaded`, and with `kInvalidNpc` that call DESIGNATES A NEW PLAYER
// on the destination floor, i.e. a second camera holder.
//
// Rides one labelled floor at a time rather than jumping, because `next_labelled_floor`
// is what makes a sparse stack legal ({0,1,2,-8,-26,-50,14,30} is a valid building) and
// the destination of a ride has to be a floor the streamer has actually loaded.
LoadTravel travel_to_saved_floor(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                                 NpcPool& pool, FloorStreamer& streamer, Entity player,
                                 int fromFloor, int targetFloor,
                                 std::uint8_t arrivalCoord = kArrivalCoord);

// ---------------------------------------------------------------------------
// Placement — a body in solid geometry never moves again
// ---------------------------------------------------------------------------
// `physics_step` resolves a swept AABB by backing out of the overlap, so a body that is
// ALREADY inside solid has nowhere to back out to: `sweep_axis` binary-searches to zero
// on all three axes and zeroes all three velocity components, every tick, forever. Fly
// mode does not help — `controller_step` writes velocity and physics still collides
// ([controller.cpp], [physics.cpp]). This is the same failure `door_set` refuses to
// cause when it will not shut a door on a body ([door.h]), and it is a soft-lock rather
// than a squeeze: nothing in the tree can free the player again.
//
// **The saved cell is not the dangerous case, and this is worth being exact about.**
// `generate_floor` is a pure function of (seed, number, kind) and clears to air first,
// so the same build rebuilds the floor bit-for-bit and a cell the player stood in comes
// back air. What is dangerous is the ARRIVAL cell of an elevator ride, which is
// `(cx, cy)` from the floor you LEFT and `z = kArrivalCoord`: the wall lattices of two floor
// kinds do not align (strides 8 / 16 / 32), so the arrival column is frequently inside
// a full-height wall. Counted from the generator's own table for the densest case,
// Residential: 128^2 - 112^2 = 3840 of 16384 columns (23.4%) sit on a wall line, and at
// cell z=2 the generator carves back only the 512 doorway columns and ~208 lattice-lobby
// columns while ADDING 64 elevator posts — so on the order of 3200 columns, about ONE
// ARRIVAL IN FIVE, is solid. Both of `main.cpp`'s travel sites can already do this
// today; the load path is simply the third caller that must not.
//
// The other live case is a save written by an EARLIER build: geometry is not
// fingerprinted (only the item and mob tables are), so retuning a `kGeom` row or a seed
// constant moves walls under a valid save. That one no purity argument covers.

// Search radius, in macro cells, when the requested cell is unusable. 8 cells = 16 m is
// one Residential room pitch ([floor_gen.cpp] stride 8), i.e. "somewhere in this room or
// the next one" rather than "somewhere on this floor". Bounded because an unbounded
// search would happily relocate the player across the building, and being wrong about
// WHERE you woke up is worse than being told the load could not place you.
inline constexpr int kPlaceRadius = 8;

// Hard ceiling on the radius a caller may ask for. (2*24+1)^3 = 117,649 candidate cells
// is already 24x the default's 4,913; past that the "nearest" cell stops being anywhere
// near you and the cost stops being free.
inline constexpr int kPlaceRadiusMax = 24;

// Where a body may actually stand, and how far that is from where it was asked to.
struct PlacedCell {
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
    std::uint8_t rings = 0;   // Chebyshev distance in cells from the requested cell
    bool ok = false;          // false: no cell in the neighbourhood fits a body at all
    bool moved = false;       // the requested cell was solid; this is a substitute
    bool supported = false;   // something solid under the feet (see below)
};

// The macro cell a body at `pos` occupies: truncate, then wrap. `pos` is expected to be
// already normalized into [0, kWorldExtent) — `physics_step` does that every step — so
// the truncation never sees a negative. Shared by `container_key` and by the save side's
// `PlayerSnapshot`, which is the point: two spellings of this would put a restored body
// one cell from where it was saved.
void macro_cell_of(const vec3& pos, std::uint8_t& cx, std::uint8_t& cy,
                   std::uint8_t& cz);

// The world-space centre of a macro cell — exactly where `embody` places a body standing
// in it ([embody.cpp]), so a placed body and an embodied one are in the same place.
vec3 macro_cell_centre(std::uint8_t cx, std::uint8_t cy, std::uint8_t cz);

// The nearest cell a body of half-extents `half` fits in, starting at (cx, cy, cz).
//
// Three outcomes, and the third is the one the caller must not ignore:
//
//   1. the requested cell fits -> it is returned unchanged (`rings == 0`,
//      `moved == false`). Support is REPORTED but not required here: a player who saved
//      mid-jump or in fly mode was legitimately in mid-air, and relocating them to the
//      nearest floor would be a 16 m teleport to fix a non-problem. Physics simply drops
//      them, which is what would have happened anyway.
//   2. it does not fit -> the nearest cell that does, preferring one with a floor under
//      it, is returned with `moved == true`. Ties break on the smallest ring, then the
//      smallest vertical displacement (crossing a storey is a longer walk back than
//      stepping sideways — a Residential storey is 4 cells), then the smallest planar
//      distance. Deterministic, so two runs of the same load place you identically.
//   3. NOTHING in the neighbourhood fits -> `ok == false` and the requested cell is
//      returned UNCHANGED. That is deliberate: there is no safe cell to invent, so the
//      helper reports failure loudly instead of handing back a cell inside a wall that
//      a caller would then teleport a body into. A caller that ignores `ok` reproduces
//      the exact soft-lock this function exists to prevent, which is why the returned
//      cell is the input rather than a plausible-looking substitute.
//
// "Fits" is `aabb_overlaps_solid` at the cell centre — the SAME predicate `physics_step`
// resolves against, not a cheaper cell-type or mask-is-full test. That is what makes the
// answer exact for any stature: the seeder's tallest adult is 1.87 m in a 2 m cell
// ([population.cpp] height_for_age, 1750 +- 120 mm), which fits inside one cell with
// 6.5 cm to spare, but the clamp allows 2.2 m and a mask test would quietly get that
// body wrong. "Supported" is the same predicate on a one-voxel-thick slab directly under
// the feet, which is why a cell over a collapsed Derelict slab (12% of them are missing)
// is passed over in favour of one with a floor.
PlacedCell find_standable_cell(const World& world, const vec3& half, std::uint8_t cx,
                               std::uint8_t cy, std::uint8_t cz,
                               int radius = kPlaceRadius);


// Move `body` to (cx, cy, cz) or to the nearest cell it fits in, and stop it dead.
//
// On failure (`!ok`) the body is NOT moved at all — the caller keeps a body wherever it
// already was, which may be wrong but is at least somewhere physics has already
// accepted. Uses the body's own `AABB`, falling back to the 0.4 m cube `physics_step`
// itself assumes for an entity without one, so the test can never be more permissive
// than the solver.
//
// Zeroing `Velocity` is not tidiness: a load can land while the body is falling, and
// physics resolves the next step from the NEW position — a carried-over 30 m/s would
// drive it straight through the floor it was just placed on. Nothing else is written:
// `fold_back` re-derives the cold row's cell from this transform ([embody.cpp]) and the
// save side reads the transform too, so the pool row cannot drift from the body.
PlacedCell place_body_at_cell(Registry& reg, const World& world, Entity body,
                              std::uint8_t cx, std::uint8_t cy, std::uint8_t cz,
                              int radius = kPlaceRadius);

// Same, for a body that is already somewhere: resolve the cell it is standing in. This
// is what an elevator arrival needs — `ride_elevator` keeps x/y from the floor you left
// and sets z = arrivalCoord, which is the ~1-in-5 wall case measured above.
PlacedCell place_body_safely(Registry& reg, const World& world, Entity body,
                             int radius = kPlaceRadius);

// Write the snapshot's unreproducible state back into a pool row.
//
// The ROW, not the body, and that is the whole reason this is one call: `needs_step`
// reads the clock from the row rather than from the entity precisely so it survives the
// body swap an elevator ride performs ([needs.h]), and hp/inventory are canonical there
// too ([embody.h]). So it does not matter whether the body has been rebuilt yet — nothing
// this writes is read by `embody`, which only reads stature, and stature is not in the
// save.
//
// **What the caller must do after it: `sync_armour(reg, pool, player)`.** The restored
// inventory changes what the body is wearing, and `Armour` is a component copied off the
// equipped item — `combat.h` says in as many words "call after anything that changes the
// inventory". A load is the largest inventory change there is, and the load path did not
// do this before, so a restored run kept the vest it was wearing at the moment of the
// keypress.
//
// `maxHp` is restored only when the save carries a positive one. A v1 save written by a
// live player always does, but a default-constructed `SaveState` carries 0, and writing
// 0 into the row would make `entity_health` report 0/0 and every heal a no-op — worse
// than leaving the record's own maximum alone. Both values are clamped into the row's
// `std::int16_t`, which is narrower than the wire's `std::int32_t`.
void apply_player_snapshot(NpcPool& pool, NpcId id, const PlayerSnapshot& snap);

} // namespace giga::game
