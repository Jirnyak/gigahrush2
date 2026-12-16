#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// A live monster instance. Small and POD: the table row holds everything
// static, so an instance only carries what differs per spawn.
struct MobRef {
    std::uint8_t kind;   // MobKind — index into kMobTable
    std::uint8_t level;  // 1..12; у мобов — тир (floor_mob_tier), у жителей — лист Б2
    std::int16_t hp;     // current, level-scaled
    std::int16_t maxHp;  // level-scaled base
    std::uint8_t pack = 0;   // spawn group, 1..255; 0 = never grouped
};

// pack последним: вызовы MobRef{kind, level, hp, maxHp} полагаются на нулевой хвост
static_assert(offsetof(MobRef, hp) == 2,
              "MobRef{kind,level,hp,maxHp} call sites would shift");

}
