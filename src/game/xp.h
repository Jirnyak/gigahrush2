#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"

namespace giga::game {

class EventBus;
class NpcPool;
using NpcId = std::uint32_t;

// Что сделал один проход — для лога и тестов.
struct XpTick {
    std::uint32_t deeds = 0;    // деяний в шине
    std::uint32_t awarded = 0;  // из них начислено актору с листом
    std::uint64_t xp = 0;       // сумма цен (до множителя ИНТЕЛЛЕКТА)
    std::uint32_t levels = 0;   // уровней набрано
};

// Начислить опыт за все деяния шины. Здоровье актора с записью живёт в его
// строке пула, поэтому рост максимума при уровне кладётся туда же.
XpTick deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus);

std::uint32_t deed_xp_preview(const Registry& reg, Entity actor, std::uint32_t baseXp,
                              std::uint64_t tick);

inline constexpr std::size_t kRankTop = 5;
struct RankEntry {
    NpcId id = 0xFFFFFFFFu;     // kInvalidNpc — пустая строка таблицы
    std::uint64_t xp = 0;       // нажитый опыт целиком
    std::int64_t value = 0;     // стоимость сумки, рубли
    std::uint64_t score = 0;    // xp + value
    std::uint8_t level = 0;
};
struct RankCensus {
    std::uint32_t records = 0;          // живых записей пула
    RankEntry top[kRankTop];            // по убыванию счёта
    std::uint32_t place = 0;            // место `who` (1 = первый), 0 — нет
    RankEntry who;                      // запись, о чьём месте спросили
};
RankCensus rank_census(const Registry& reg, const NpcPool& pool, NpcId who);

} // namespace giga::game
