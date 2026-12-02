// Floor rule-set — a floor's *character* as data ([floors.md]).
//
// The vision: each floor is its own module/sub-game — somewhere dense and
// residential/safe, somewhere near-empty and dangerous. That character is NOT
// code branches; it is a small table of weights the seeder (and, later, the mob
// and loot systems) read. A FloorSpec never forks the global tables — it only
// says how much of each thing this floor gets: how many people, how they split
// across factions, how hostile it is, which ages live here.
//
// This is the population/spawn rule-set only. It is deliberately independent of
// which storage layer holds the floor and of the floor's in-game number — those
// are separate identities per [floors.md] (LayerId != ModuleId != floor number).
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/container_kind.h" // ContainerKind — смесь ящиков этажа
#include "game/faction.h"
#include "game/interact_table.h" // InteractId, kNoInteract — полосы устройств вешают интерактор (П4в)
#include "game/light_table.h"    // LightId, kNoLight — полосы устройств вешают свет (П4а)
#include "game/prop_table.h" // PropId — полосы настенных устройств этажа

namespace giga::game {

// МОДУЛЬ ЭТАЖА — одно значение на папку src/game/floors/<имя>/, и ничего
// больше (владелец 2026-11-29: «вырезать все виды — там темы и говно; каждый
// этаж — свой модуль»). Здесь жили четыре АРХЕТИПА — Residential, Commercial,
// Industrial, Derelict — без своей папки: все четыре рисовались генератором
// падика под разными правилами, и именно эта щель («один модуль — много
// видов») дала ветвить облик по виду. Значение без папки не собирается в
// таблицах шва и краснит source_rules (число значений == число папок).
enum class FloorKind : std::uint8_t {
    Padic,   // src/game/floors/padic/   — общага, 4D-фрактал ярусов
    Blame,   // src/game/floors/blame/   — мегаструктура, пустота
    Khrushi, // src/game/floors/khrushi/ — открытый микрорайон
    Count,
};

// СМЕСЬ ЯЩИКОВ ЭТАЖА — данные модуля, как полосы устройств ниже. Здесь была
// ветка общего кода по виду (`pick_kind`: «промышленный и руины — рабочий
// набор с оружейными ящиками, остальное — жилой»); теперь набор пишет строка
// модуля. weight == 0 — пустой слот.
struct CrateBand {
    ContainerKind kind;
    std::uint8_t weight;
};
inline constexpr std::size_t kMaxCrateBands = 4;

// ПОЛОСА УСТРОЙСТВ — политика расстановки как ДАННЫЕ СТРОКИ ЭТАЖА (решение
// владельца 2026-11-07: «политика расстановки в общем коде — дефект, ставит
// МОДУЛЬ»; глобальная сеялка с литералами wsel<7/<11 была ровно таким
// дефектом). Вес per2000 — доля кандидатных клеток из 2000 (та же арифметика
// spatial_hash % 2000, что жила литералом): щиток 7/2000 ≈ 0.35%.
// per2000 == 0 — пустой слот полосы. Механика остаётся агностичными
// примитивами ([game/floor_dress.h] seed_wall_interactables — ВИСИТ на стене;
// seed_floor_standing_devices — СТОИТ на полу спиной к стене) и читает ЭТУ
// таблицу, не ветвится по этажам.
// ПАРА «ПРОП + НАВЕСЫ» (items-as-props П4а–в, 2026-12-01): модель не несёт ни
// света, ни смысла, поэтому полоса называет строку lights.csv и строку
// interactables.csv сама — плафон светит, щиток тёмный, у терминала интерактор.
// УМОЛЧАНИЙ НЕТ (решение владельца 6 «пару ставит модуль, умолчаний нет»,
// подтверждено 2026-12-01): агрегат строки модуля, забывший навес, —
// предупреждение компилятора (-Wmissing-field-initializers), а не тихо тёмная
// лампа или немой станок.
struct DeviceBand {
    PropId prop;            // что ставить — строка props.csv (модель)
    std::uint16_t per2000;  // сколько из 2000 кандидатов достаётся этой полосе
    LightId light;          // строка lights.csv, kNoLight — без света
    InteractId interact;    // строка interactables.csv, kNoInteract — декор
};
inline constexpr std::size_t kMaxDeviceBands = 4;

// A floor's rule-set. POD aggregate: field order matches the catalog rows in
// floor_spec.cpp. Weights are relative/multiplier semantics, never absolutes
// that shadow a global table.
struct FloorSpec {
    FloorKind kind;
    const char* name;            // static label for HUD/debug
    std::uint32_t population;     // how many alife records to seed here
    // Relative weights of the five SOCIETIES (any scale). FIVE, not four: an
    // earlier four-slot version silently folded Wild onto Citizens. «Своих»
    // этаж не заселяет — они не общество ([faction.h] kSocietyCount).
    std::uint8_t factionMix[kSocietyCount];
    float hostility;             // 0..1 monster spawn-weight multiplier (used once mobs land)
    std::uint8_t minAge;         // demographic window: youngest resident...
    std::uint8_t maxAge;         // ...and oldest
    // Устройства ЭТОГО этажа — порядок полос значим (первая полоса забирает
    // младшие остатки хеша; менять порядок = передвинуть устройства).
    DeviceBand wallDevices[kMaxDeviceBands];   // висят на стене (панели)
    // Напольные станции (чистка 2026-11-07, владелец: «станки в мир сейчас»):
    // стоят на полу спиной к стене — верстак/станок/лабстол, раскладка = вид
    // этажа (Industrial точит, Commercial лечит, жилые чинят по мелочи).
    DeviceBand floorDevices[kMaxDeviceBands];
    // ПОТОЛОЧНЫЕ ПЛАФОНЫ — последняя политика, жившая в общем коде (монетка
    // `(score & 1) ? BareBulb : FloodLamp` в seed_ceiling_lights).
    // ДРУГОЙ ЗНАМЕНАТЕЛЬ, И ЭТО НАМЕРЕННО: плотность ламп задаёт решётка
    // блоков pitch×pitch (pitch ВЫВЕДЕН из досягаемости эталонного плафона,
    // lamp_pitch_cells), а эти веса — СМЕСЬ: доля полосы = per2000/Σ per2000,
    // остатка «ничего не ставить» здесь нет по построению — блок-победитель
    // получает лампу всегда. Σ = 2 при весах 1/1 даёт sel = score % 2 ==
    // (score & 1), то есть легаси-монетку бит-в-бит, если первой полосой
    // стоит плафон ЧЁТНОГО остатка.
    DeviceBand ceilingLights[kMaxDeviceBands];
    // Какие ящики родит этаж и в какой доле (`spawn_floor_containers`).
    CrateBand crates[kMaxCrateBands];
};

// Правила этажа модуля `kind`. Строка живёт В ПАПКЕ МОДУЛЯ (k<Имя>Rules в
// манифесте), шов floor_gen.cpp отдаёт её таблицей по kind; ссылка стабильна
// всё время процесса.
const FloorSpec& floor_spec(FloorKind kind);


// ---------------------------------------------------------------------------
// The V-shape spawn math (master_prompt §4, memory `floor-module-architecture`).
//
// Monster COUNT and TIER rise with DEPTH away from the hub and with a per-floor
// DANGER rating; ported VERBATIM from the reference population model
// (`population_profiles.ts` + `procedural_floors.ts`, extracted 2026-07-29). All
// pure functions of the signed floor number + the floor's character (its
// FloorSpec), so a whole stack gets a faithful danger gradient with NO
// hand-authored per-floor table — the universal, data-oriented path.
// ---------------------------------------------------------------------------

// The per-floor LIVE monster budget — this engine's analog of the reference's
// DEFAULT_ACTIVE_ACTOR_SOFT_LIMIT (4096, sized for the whole active region),
// rescaled for a SINGLE live floor's O(n) tick ([performance.md]). Data — retune.
inline constexpr int kMobSoftCap = 384;

// Depth scalar 0..1 for a signed floor number (0 = hub). The reference keys off
// route-z (roof +50 … hub 0 … void −50) at ~2 z per floor, so |floor|/25 ==
// |z|/50 (reference populationDepth01). Drives both share (count) and tier.
float floor_depth01(int floor);

// Danger rating 1..5, ported from the procedural routeDangerScore: a V about the
// hub, ASYMMETRIC — descending (−) is deadlier than ascending (+). Feeds count
// (as a multiplier) and tier (as an additive term + a floor).
int floor_danger(int floor);

// Target LIVE monster count for a floor of character `spec`: the confirmed
// V-shape — kMobSoftCap · share(depth) · dangerTerm · kindMult, where share is
// the reference's stretched-exponential monster share, dangerTerm = 1+0.06·
// (danger−1), and kindMult = 0.7+hostility folds the floor's own character (safe
// Residential sparse → deadly Derelict dense). Clamped to [0, kMobSoftCap].
int floor_mob_count(int floor, const FloorSpec& spec);

// Monster tier/level 1..12 for a floor: clamp(round(1 + 8·depth + 0.55·
// (danger−1)), 1, 12) then floored at `danger` (reference populationLevelForRouteZ
// + the design max(danger, baseLevel)). Scales a mob's base stats through the
// mob_scaled_* helpers ([monsters.md]).
int floor_mob_tier(int floor);

} // namespace giga::game
