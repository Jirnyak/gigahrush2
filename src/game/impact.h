// The universal impact law — E = m*v^2/2, ONE formula for every hard landing.
//
// Physics (L2) reports the collision speed it killed as an `Impact` component
// ([ecs/components.h]) and knows nothing else; THIS system turns that report
// into damage over the entity's `Mass`, through the one damage entry point
// ([combat.h] apply_damage, Kinetic channel), so an impact death goes through
// the same finalizer as every other death.
//
// Owner's law (2026-08-02): mass is THE universal physical context. Fall
// damage, a prop crashing into a body, debris — all the same arithmetic:
//
//     effective v = impact speed - kImpactFreeSpeed   (a jump lands free)
//     damage      = kImpactHpPerJoule * m * v_eff^2 / 2
//
// No per-cause constants, no special cases: a heavier body falling the same
// distance takes proportionally more, exactly like the real formula says.
// Pure game-layer + core: headless-testable.
#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/macro_grid.h" // CellType
#include "game/npc_pool.h"
#include "game/particles.h" // ParticleBurstQueue — the landing bleeds too

namespace giga::game {

// Landings at or below this speed are FREE. The jump arc peaks at 1.27 m and
// lands at ~5 m/s ([ecs/components.h] Jump, [world/gravity.h]); 6.5 leaves
// margin over it plus a step off a 2 m cell (~6.3 m/s), so normal traversal
// never bleeds.
inline constexpr float kImpactFreeSpeed = 6.5f;

// HP per joule of effective kinetic energy. Calibration on a 70 kg body:
// a 5 m drop (v = 9.9, eff 3.4) costs ~20 HP of its 100; a 10 m drop
// (v = 14.0, eff 7.5) costs ~98 — lethal, as a four-storey fall should be.
inline constexpr float kImpactHpPerJoule = 0.05f;

// РАЗБИТИЕ ОБОЛОЧКИ УДАРОМ — ТОТ ЖЕ ЗАКОН, ЧТО У КАРВА (владелец 2026-12-01,
// вариант А; до этого — литералы 4.5/9.0 м/с по черте твёрдости 96 и
// твёрдость 64 для неизвестного материала). Атом оболочки, разогнанный до
// `speed`, несёт удельную энергию ½·ρ·V_атома·v² — в шкале силы карва та же
// цена джоуля, что у урона падения (`kImpactHpPerJoule`): сила и твёрдость —
// шкала энергии ([world/destruct.h] carve_roll). Исход — `carve_roll`: ниже
// предела выносливости (сила·4 < твёрдости) не бьётся никогда, выше — с
// вероятностью сила/твёрдость, с силы = твёрдости — всегда. Масса предмета
// не входит: бочка и бутылка из одного материала бьются при одной скорости.
// Неизвестный материал — `material_hardness` → несокрушим (закон карва).
// Пороги в м/с выводятся: v_мин = √(твёрдость / (2·k·ρ·V)), v_верно = 2·v_мин
// (асфальт 7.9/15.8, грунт 5.1/10.1, стекло 5.0/9.9). Нюанс: физика
// сообщает удар только выше 4 м/с (`rigid.cpp`), оболочка хрупче этого
// порога бьётся с 4 м/с.
std::uint16_t shell_impact_power(CellType shell, float speed);
bool shell_breaks_on_impact(CellType shell, float speed, std::uint32_t roll);

// Consume every Impact report: entities carrying Mass and an HP holder
// (NpcRef / MobRef) take the universal damage; every report is REMOVED either
// way, so the component never accumulates. Returns how many took damage.
// Optional `particles` flows into apply_damage — a hard landing bleeds through
// the same unified-pool writer as a bullet ([particles.h]).
std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles = nullptr);

} // namespace giga::game
