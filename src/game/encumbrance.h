// Encumbrance — the ONE place carried weight turns into consequences.
//
// ===========================================================================
// WHY THIS IS NOT "A SPEED MULTIPLIER FOR BEING OVER THE LIMIT"
// ===========================================================================
// The tree already contains three universal laws that SHOULD have been reading
// the load and were not, and the honest overload penalty is mostly those laws
// finally seeing it rather than a new rule bolted beside them:
//
//   * `E = m*v^2/2` — [impact.cpp] charges fall damage from the `Mass` component,
//     and a body's Mass was `22*h^2` ([embody.cpp]), the BODY alone. Sixty kilos
//     of loot made a fall hurt exactly as much as none.
//   * `p = m*v` — knockback pushed every body by the same 2.5 m/s ([combat.cpp]),
//     so a loaded liquidator and an empty child flew equally.
//   * the noise field — a footstep published a fixed 6 m radius, and mobs walk at
//     the sound ([investigate.cpp]). What you were carrying never mattered.
//
// Feeding the load into those means weight matters ALWAYS and CONTINUOUSLY, with
// no cliff at the threshold: one more magazine is one more magazine, not nothing
// until a line is crossed and then a penalty. That is what makes it a physical
// property rather than a rule.
//
// On top of that sit the two penalties that need a THRESHOLD to make sense, and
// the threshold is the character's, never a constant: `carry_capacity_g`
// ([rpg.h]) = 64 kg + 4 kg per point of Strength. Strength is what a player
// spends to carry more, so every number here keys off it.
//
//   * SPEED, with a free band. At or under capacity, nothing. Over, the scale is
//     capacity/carried — at double capacity you walk at half pace. Continuous,
//     no cliff at the edge, and it MULTIPLIES into the existing chain beside
//     hunger, exhaustion and status ([needs.h] needs_speed_scale), instead of
//     becoming a second system that fights it.
//   * FATIGUE. Overload burns sleep faster. You can carry it, and the bill comes
//     later — and `sleep < 10` already halves speed on its own ([needs.h]), so
//     the emergent shape is "hauling a full load home is a decision about how
//     long the trip can be", which is exactly what the survival clock exists for.
//
// ===========================================================================
// COST, and why the sweep is staggered
// ===========================================================================
// Carried weight changes only when someone picks something up, which is rare
// against 125 Hz, while summing it is 64 slot reads per body. Visiting the whole
// crowd every tick would be 420 x 64 = 27k reads per tick for an answer that is
// almost always yesterday's. So bodies are visited 1-in-`kEncumbrancePeriod` by
// identity, exactly like `wander_step`'s stagger ([wander.h] kWanderPeriod): the
// same amortised O(n), a stable phase per body, and no scheduling state.
//
// The consequence to know: a body's `Mass` can lag its inventory by up to
// `kEncumbrancePeriod` ticks (~64 ms). Nothing in the tree reads Mass on a
// deadline that tight — impacts happen on landings, not on pickups.
#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga { struct GravityField; }

namespace giga::game {

// Stagger period, in ticks. A power of two so the phase is a mask, and small
// enough that a pickup is reflected inside ~64 ms at kSimHz.
inline constexpr std::uint32_t kEncumbrancePeriod = 8;

// The slowest a fully buried body may walk. Without a floor the scale approaches
// zero as the load grows and a player who over-packs is not slowed but FROZEN,
// which is a soft lock rather than a penalty.
inline constexpr float kEncumbranceMinScale = 0.35f;

// Extra sleep drained per second at exactly double capacity, on top of the
// baseline `kSleepDrainPerSec`. Scales linearly with the overload fraction, so
// 1.5x capacity costs half of it. DATA, retune freely.
inline constexpr float kOverloadSleepDrainPerSec = 0.10f;

// ЦЕНА БЕГА — ВОДА (владелец 2026-12-01: «как в ГигаХруще 1»). Полный бег пьёт
// 0.24 запаса воды в секунду — число ГигаХруща 1 (`PLAYER_SPRINT_WATER_RATE` в
// src/main.ts, шкала нужд там та же, 0..100), сверх базового `kWaterDrainPerSec`.
// Списывает `encumbrance_step` тем же визитом, что усталость перегруза, у ЛЮБОГО
// тела со строкой нужд. ДАТА, крутится свободно.
inline constexpr float kRunWaterPerSec = 0.24f;

// How much louder a full load is. The footstep radius is multiplied by
// 1 + kNoiseLoadGain * (carried / capacity), so an empty body is unchanged and a
// body at its limit is heard 60 % further out. It is keyed on the RATIO and not
// on raw kilogrammes, so a strong character carrying its own larger budget is not
// punished for the strength it paid for.
inline constexpr float kNoiseLoadGain = 0.6f;

// КАДЕНЦИЯ ШАГА — физика, не константа (владелец, 2026-08-17): частота =
// скорость / длина шага, длина шага = kStepStrideOfHeight * рост. Невысокие
// семенят, бегущие частят — одна формула на все тела, ноль таблиц (тот же
// приём, что drag_q у трения). 0.26 калиброван так, что рост 1.75 м на
// ходьбе 2 м/с даёт обкатанные ~224 мс между шагами.
inline constexpr float kStepStrideOfHeight = 0.26f;

// Каденция в тиках из скорости и роста. Клампы: снизу kEncumbrancePeriod —
// период короче визитного стаггера толпы публиковал бы шаг КАЖДЫЙ визит
// (см. `< interval` в encumbrance.cpp); сверху секунда — реже уже не ритм
// шагов, а одиночные скрипы, и модульная фаза почти не находила бы окно.
inline constexpr std::uint32_t kFootstepPeriodMin = 8;    // = kEncumbrancePeriod
inline constexpr std::uint32_t kFootstepPeriodMax = 125;  // 1 с на 125 Гц

inline std::uint32_t footstep_period_ticks(float speedMps,
                                           std::uint16_t heightMm,
                                           float simDt) {
    const float stride =
        kStepStrideOfHeight * static_cast<float>(heightMm) * 0.001f;
    if (speedMps <= 0.01f || simDt <= 0.0f) return kFootstepPeriodMax;
    const float ticks = stride / (speedMps * simDt);
    if (ticks <= static_cast<float>(kFootstepPeriodMin))
        return kFootstepPeriodMin;
    if (ticks >= static_cast<float>(kFootstepPeriodMax))
        return kFootstepPeriodMax;
    return static_cast<std::uint32_t>(ticks);
}

// What one body's load costs it. All three numbers are pure functions of
// (carried, capacity) so they can be unit-tested without a registry.
struct EncumbranceEffect {
    float speedScale = 1.0f;    // multiply into Controller::moveSpeed
    float extraSleepPerSec = 0.0f;
    float noiseMult = 1.0f;     // multiply into a footstep's radius
    bool overloaded = false;
};

// PURE. `capacityG` of 0 is treated as "no budget known" and yields no penalty
// rather than an infinite one — a body with no character sheet must not be
// crushed by a division.
EncumbranceEffect encumbrance_of(std::uint32_t carriedG, std::uint32_t capacityG);

// ОДНА ДВЕРЬ МНОЖИТЕЛЕЙ СВОЕЙ СКОРОСТИ (CANON S30 п.7): нужды × ноша × ловкость
// листа × шаг тела (`walkScale` — рост и живая тяжесть, закон Фруда,
// `body_walk_scale@game/embody.h`) — у ЛЮБОГО тела, не только у носителя камеры. Пишет её
// `encumbrance_step` в `Climb::pace` каждого тела слоя; ведение (`guide_step`)
// и ввод носителя читают одно и то же число. Незасеянная строка нужд (часы не
// пошли, все нули) — темп 1: иначе формула нужд читала бы её как голод, жажду
// и изнеможение сразу (×0.24).
//
// Нюанс, названный, а не залеченный: при перегрузе ноша режет темп здесь и
// второй раз — долю подъёма в физике через живую массу; так было и у игрока.
// Статусы (паутина, споры) сюда не входят — они пока только у носителя
// (РАСХОЖДЕНИЕ S29.4, лечит эпик effects Ш1 тем же швом).
float body_pace(const Needs& needs, const EncumbranceEffect& load,
                const RpgStats& sheet, float walkScale);

// ДОЛЯ БЕГА тела — `Climb::run`, которую читает дверь походки `gait_speed`
// ([game/guide.h]): запас воды строки, 0..1. Незасеянная строка (часы нужд не
// пошли) — 1: жажды у неё нет, как нет и голода в `body_pace`.
float body_run_share(const Needs& needs);

// НАГРУЗКА БЕГА — доля полного бега, которую тело реально бежит: скорость тела
// на опоре, приведённая темпом к норме, от шага (0) до бега (1). Меряется по
// ФИЗИКЕ, а не по замыслу — как шаги: замысел `Climb::drive` физика гасит в
// последнем подшаге, а бегущий на месте (упёрся) воду не тратит, как и в
// ГигаХруще 1, где цена шла только за сдвиг. Нюанс назван: тело, которое на
// опоре несёт отброс быстрее шага, тоже платит.
float run_load(float speed, float pace);

// Перепись темпа живых тел слоя — прибор строки `[темп]` (раз в 10 с сима,
// рядом с `[rpg]`): сколько тел идёт медленнее нормы (нужды, ноша) и быстрее
// (ловкость), самый медленный и средний темп.
struct PaceCensus {
    std::uint32_t bodies = 0;
    std::uint32_t slower = 0;   // темп < 1
    std::uint32_t faster = 0;   // темп > 1
    float slowest = 1.0f;
    float mean = 1.0f;
    std::uint32_t halfRun = 0;  // доля бега < 0.5 — жажда режет бег больше чем вдвое
    float runMean = 1.0f;       // средняя доля бега (запас воды) живых тел
};
PaceCensus pace_census(const Registry& reg, LayerId layer);

// What one sweep did. `playerEffect` is the camera holder's, so the app can fold
// it into the Controller without a second lookup.
struct EncumbranceTick {
    std::uint32_t visited = 0;    // bodies whose turn it was this tick
    std::uint32_t overloaded = 0; // of those, over their own capacity
    std::uint32_t running = 0;    // of those, paid water for running this visit
    std::uint32_t carriedG = 0;   // the camera holder's load
    std::uint32_t capacityG = 0;  // ... and its budget, from its own Strength
    EncumbranceEffect playerEffect;
    bool sawPlayer = false;
};

struct NoiseField;

// One staggered sweep over the embodied bodies on `layer`.
//
// Writes `Mass` (body + load) on every body it visits, and charges the fatigue to
// the pool's `Needs` row. Does NOT touch Velocity or Controller: the speed scale
// is REPORTED, because the app already owns one place where every movement
// multiplier is folded together and a second writer there is how two systems
// start fighting over a body's pace.
//
// With a non-null `noiseField`, crowd bodies it visits also publish a Footstep
// into the noise field — but only MOVING ones (velocity gate): a body parked on
// a chair is not walking, and eff.noiseMult already scales the loud-when-loaded
// half. The camera holder never publishes here; the player's own noise is the
// input bridge's business.
//
// With a non-null `gravity`, the run cost reads the TANGENTIAL speed — the part
// of the velocity across the pull at the body ([world/gravity.h] `at`, isotropy
// law): a body stepping up a stair or landing is not running. Null — the full
// speed (headless stands without a world frame).
//
// Runs anywhere in the tick before movement is resolved. No allocation.
EncumbranceTick encumbrance_step(Registry& reg, NpcPool& pool, LayerId layer,
                                 float dt, std::uint64_t tick,
                                 NoiseField* noiseField = nullptr,
                                 const GravityField* gravity = nullptr);

} // namespace giga::game
