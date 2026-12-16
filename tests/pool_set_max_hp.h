// Тестовый сеттер вычисляемого максимума HP ([npcs.md]: источник один —
// RPG-лист, как MMORPG). Подбирает пару «уровень × Вит», дающую запрошенный
// максимум; возвращает достигнутое значение. Точное попадание не всегда
// возможно (округление потолка) — при промахе вернётся ближайший достижимый
// максимум снизу, тест сверяется с возвратом, а не с запросом.
#pragma once

#include <cstdint>

#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

inline unsigned pool_set_max_hp(NpcPool& pool, NpcId id, unsigned want) {
    RpgStats& r = pool.rpg(id);
    r = RpgStats{}; // чистый лист: уровень 1, Вит 0, без перков
    if (want <= kBaseHp) return kBaseHp;
    unsigned best = kBaseHp;
    for (unsigned lv = 1; lv <= 255; ++lv) {
        const unsigned base = kBaseHp + kHpPerLevel * (lv - 1);
        if (base > want) break;
        const long long vit = static_cast<long long>(want) * 100 /
                                  static_cast<long long>(base) -
                              100;
        for (long long v : {vit, vit + 1}) {
            if (v < 0 || v > 255) continue;
            r.level = static_cast<std::uint8_t>(lv);
            r.attr[static_cast<std::size_t>(Attr::Vit)] =
                static_cast<std::uint8_t>(v);
            const unsigned got = max_hp(r);
            if (got == want) return want;
            if (got < want && got > best) best = got;
        }
    }
    return best;
}

} // namespace giga::game
