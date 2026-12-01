// ДЕЯНИЕ — дверь факта в шину (CANON S19.1.1, S33: «наверх — только факт в шину»).
//
// Поступок с потенциальной социальной ценой публикует ПРОИЗВОДИТЕЛЬ — тело, нужда,
// дверь утоления, смерть — а судит его ступень фракций (свидетель, [witness.h]) и
// начисляет опыт `deed_xp_step` ([xp.h]). До 2026-12-01 дверь жила в файле свидетеля,
// и каждый производитель ступени тел включал ступень фракций ради одной упаковки
// события (срез 3 лестницы, `markoaudit/plans/ladder.md` §3). Модуль — класс B
// (шина): знает только шину и таблицу глаголов, ни одной ступени.
//
// Формат события — здесь же, кодер и декодер одной двери: `a` = актор
// (`entt::to_integral`, мир = `kWorldActor` [combat.h]), `b` = жертва (номер записи,
// kInvalidNpc = нет жертвы, `kDeedNotPerson` = не человек), `c` = verb<<24 | cz<<16 |
// cy<<8 | cx (u8 каждая), `d` = цена опыта.
#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/verb_table.h"

namespace giga::game {

// Номер записи — тот же псевдоним, что в [npc_pool.h]: шина несёт ЧИСЛО, тип
// макропопа ей знать незачем (тот же приём, что у [xp.h]).
using NpcId = std::uint32_t;

// Объект деяния — НЕ ЧЕЛОВЕК (моб, тело без записи). Деяние над ним — не
// дипломатия (S19: «смерть монстра — не дипломатия»): свидетель его не судит,
// летопись не подшивает, но опыт за него идёт той же дверью. Своё значение, а
// не kInvalidNpc: «жертвы нет» (облегчение) свидетель судит, «жертва — зверь»
// — нет. `pool.valid` на нём ложно, как на любом не-номере. Равенство
// `kInvalidNpc - 1` сторожит static_assert в witness.cpp (свидетель знает пул).
inline constexpr NpcId kDeedNotPerson = 0xFFFFFFFEu;

// Публикация деяния — глагол продюсера: пакует запись в шину (S19.1.1).
// `actor` — тело или мир (`kWorldActor` из [combat.h] — деяние без
// дипломатии), `victim` — NpcId, kInvalidNpc (жертвы нет) или kDeedNotPerson.
//
// ЦЕНА ОПЫТА (`xp`, verbs-xp О2) едет в деянии: её считает производитель в
// момент акта, потому что только он видит, что акт сдвинул (вид и уровень
// жертвы снимаются с трупа в тот же тик). Читатель один — `deed_xp_step`
// ([game/xp.h]). Без явной цены деяние стоит строку своего глагола
// (`kVerbXp`, колонка `xp` verbs.csv) — новая цена есть правка CSV, не кода.
// Больше 65535 цена не бывает: насыщается (у Творца 12-го уровня 34200).
void deed_publish(EventBus& bus, VerbId verb, Entity actor, NpcId victim,
                  const vec3& pos, std::uint64_t tick, std::uint32_t xp);
inline void deed_publish(EventBus& bus, VerbId verb, Entity actor, NpcId victim,
                         const vec3& pos, std::uint64_t tick) {
    deed_publish(bus, verb, actor, victim, pos, tick, kVerbXp[verb]);
}

// Декодер слова `c` — глагол и макро-клетка места.
inline std::uint8_t deed_verb(std::uint32_t c) {
    return static_cast<std::uint8_t>(c >> 24);
}
inline void deed_cell(std::uint32_t c, int& x, int& y, int& z) {
    x = static_cast<int>(c & 0xFFu);
    y = static_cast<int>((c >> 8) & 0xFFu);
    z = static_cast<int>((c >> 16) & 0xFFu);
}

} // namespace giga::game
