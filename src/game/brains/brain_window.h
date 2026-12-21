#pragma once

#include <bit>
#include <cstdint>

#include "core/math.h"
#include "core/row_law.h"
#include "game/brain_face.h"
#include "game/steer_rank.h"

namespace giga::game {

struct BrainCtx;

struct WordLeg {
    RoomId zone = kNoRoom;
    std::uint8_t cooldown = 0;
    std::uint8_t hops = 0;
};

inline WordLeg leg_of(std::uint32_t word, std::uint32_t zones) {
    WordLeg leg = std::bit_cast<WordLeg>(word);
    if (leg.zone > zones) leg.zone = kNoRoom;
    return leg;
}

inline std::uint32_t leg_word(const WordLeg& leg) { return std::bit_cast<std::uint32_t>(leg); }

enum class GoKind : std::uint8_t {
    Hold,
    Zone,
    Toward,
};

struct BrainGo {
    vec3 toTarget{0.0f, 0.0f, 0.0f};
    vec3 bearing{0.0f, 0.0f, 0.0f};
    float speed = 0.0f;
    RoomId zone = kNoRoom;
    GoKind kind = GoKind::Hold;
};

inline BrainGo go_hold() { return BrainGo{}; }

inline BrainGo go_zone(RoomId zone, float speed) {
    BrainGo g;
    g.kind = GoKind::Zone;
    g.zone = zone;
    g.speed = speed;
    return g;
}

inline BrainGo go_toward(const vec3& toTarget, const vec3& bearing, float speed) {
    BrainGo g;
    g.kind = GoKind::Toward;
    g.toTarget = toTarget;
    g.bearing = bearing;
    g.speed = speed;
    return g;
}

struct BrainGoing {
    std::uint32_t age = 0;
    RoomId quitZone = kNoRoom;
    RoomId stallZone = kNoRoom;
    SteerRank rank = SteerRank::None;
    std::uint8_t quitRanks = 0;
    bool live = false;
    bool stalled = false;
};

bool brain_go(BrainCtx& c, BrainSelf& s, SteerRank rank, const BrainGo& go);

BrainGoing brain_going(const BrainCtx& c, const BrainSelf& s);

void brain_aim(BrainCtx& c, BrainSelf& s, const vec3& point);

bool brain_aimed(const BrainCtx& c, const BrainSelf& s, vec3& point);

RoomId brain_zone_stroll(const BrainCtx& c, const BrainSelf& s, std::uint32_t salt, float metres);

SteerFail brain_zone_reach(const BrainCtx& c, const BrainSelf& s, RoomId target);

}

GIGA_ROW_BYTES(giga::game::WordLeg, 4);
