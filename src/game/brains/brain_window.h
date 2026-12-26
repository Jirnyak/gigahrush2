#pragma once

#include <bit>
#include <cstdint>

#include "core/math.h"
#include "core/row_law.h"
#include "game/brain_face.h"
#include "game/equip.h"
#include "game/interact_table.h"
#include "game/ranged_table.h"
#include "game/steer_rank.h"
#include "game/weapon_table.h"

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
    Along,
    Away,
    Thrust,
};

struct BrainGo {
    vec3 toTarget{0.0f, 0.0f, 0.0f};
    vec3 bearing{0.0f, 0.0f, 0.0f};
    vec3 from{0.0f, 0.0f, 0.0f};
    float speed = 0.0f;
    std::uint32_t lot = 0;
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

inline BrainGo go_along(const vec3& bearing, float speed) {
    BrainGo g;
    g.kind = GoKind::Along;
    g.bearing = bearing;
    g.speed = speed;
    return g;
}

inline BrainGo go_away(const vec3& from, float speed, std::uint32_t lot) {
    BrainGo g;
    g.kind = GoKind::Away;
    g.from = from;
    g.speed = speed;
    g.lot = lot;
    return g;
}

// Замысел как есть: вдоль опоры — ход, вдоль «вверх» — прыжок, подъём и спуск; край не сторожится
inline BrainGo go_thrust(const vec3& wish, float speed) {
    BrainGo g;
    g.kind = GoKind::Thrust;
    g.bearing = wish;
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

inline bool going_quit(const BrainGoing& g, SteerRank rank, RoomId here) {
    return (g.quitRanks & (1u << static_cast<unsigned>(rank))) != 0 && g.quitZone == here;
}

inline bool going_stalled(const BrainGoing& g, RoomId zone) {
    return g.stalled && g.stallZone == zone && zone != kNoRoom;
}

inline constexpr std::uint8_t kBagNone = 0xFFu;

struct BrainBag {
    ItemId item = kInvalidItem;
    std::uint16_t count = 0;
    EquipSlot worn = EquipSlot::None;
    std::uint16_t charge = 0;
    std::uint16_t limit = 0;
    bool spare = false;
    bool hurts = false;
};

// гнёзда действий: три у строки твари, из них первые два — руки тела с сумкой
inline constexpr int kBrainSockets = 3;

struct BrainHand {
    ItemId item = kInvalidItem;
    float reach = 0.0f;
    float nearest = 0.0f;
    HandVerb verb = HandVerb::Swing;
    std::uint8_t cell = kBagNone;
    std::uint16_t charge = 0;
    std::uint16_t limit = 0;
    bool spare = false;
    bool busy = false;
    bool reloading = false;
};

// Надеть вещь ячейки сумки в гнездо тела; kBagNone освобождает гнездо — слова «снять» нет
inline Deed deed_wear(std::uint8_t cell, EquipSlot slot) {
    Deed d;
    if (cell != kBagNone) d.object = bag_ref(cell);
    d.verb = kVerbWear;
    d.slot = static_cast<std::uint8_t>(slot);
    return d;
}

// Довести вещь ячейки сумки до полного тем, что называет её строка: патроны, батарейка, фильтр
inline Deed deed_fill(std::uint8_t cell) {
    Deed d;
    d.object = bag_ref(cell);
    d.verb = kVerbFill;
    return d;
}

// Утолить нужду своей вещью из ячейки сумки; kBagNone — у места, где стоит тело
inline Deed deed_serve(VerbId verb, std::uint8_t cell = kBagNone) {
    Deed d;
    if (cell != kBagNone) d.object = bag_ref(cell);
    d.verb = verb;
    return d;
}

// Утолить нужду у названного навеса
inline Deed deed_serve_at(VerbId verb, std::uint32_t object) {
    Deed d;
    d.object = ObjectRef{ObjectKind::Interactor, {}, 0, object};
    d.verb = verb;
    return d;
}

struct BrainNear {
    vec3 to{0.0f, 0.0f, 0.0f};
    float dist = -1.0f;
    std::uint32_t object = 0;
    RoomId zone = kNoRoom;
};

enum class Lane : std::uint8_t {
    Clear,
    Wall,
    Friend,
};

struct BrainLane {
    vec3 aside{0.0f, 0.0f, 0.0f};
    Lane what = Lane::Clear;
};

float brain_need(const BrainCtx& c, const BrainSelf& s, VerbId verb);

BrainBag brain_bag(const BrainCtx& c, const BrainSelf& s, int slot);

BrainHand brain_hand(const BrainCtx& c, const BrainSelf& s, int socket);

VerbId brain_serving(const BrainCtx& c, const BrainSelf& s);

BrainGoing brain_going(const BrainCtx& c, const BrainSelf& s);

bool brain_aimed(const BrainCtx& c, const BrainSelf& s, std::uint32_t fresh, vec3& point);

bool brain_looking(const BrainCtx& c, const BrainSelf& s, const vec3& toPoint, float cosHalf);

BrainLane brain_lane(const BrainCtx& c, const BrainSelf& s, const vec3& toPoint);

RoomId brain_zone_stroll(const BrainCtx& c, const BrainSelf& s, std::uint32_t salt, float metres);

SteerFail brain_zone_reach(const BrainCtx& c, const BrainSelf& s, RoomId target);

// Объекты рядом: навесы строки row не дальше metres от глаза, от ближнего; ответ — сколько легло в out
int brain_near(const BrainCtx& c, const BrainSelf& s, InteractId row, float metres,
               BrainNear* out, int cap);

bool brain_go(BrainCtx& c, BrainSelf& s, SteerRank rank, const BrainGo& go);

void brain_aim(BrainCtx& c, BrainSelf& s, const vec3& point, bool ready = true);

void brain_hands(BrainCtx& c, BrainSelf& s, std::uint8_t sockets);

}

GIGA_ROW_BYTES(giga::game::WordLeg, 4);
