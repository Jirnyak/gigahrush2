#pragma once

#include <cstdint>

#include "core/math.h"
#include "core/row_law.h"
#include "ecs/registry.h"
#include "game/brain_table.h"
#include "game/brain_words.h"
#include "game/object_ref.h"
#include "game/player_command.h"

namespace giga::game {

inline constexpr std::uint64_t kPerceivePeriod = 8;

// louder than normal speech at 1 m (about 60 dBA) draws a look
inline constexpr float kInvestigateDb = 60.0f;

// threshold of pain: the loudest sound a body still reads as a measure of threat
inline constexpr float kPainDb = 120.0f;

// Ближе — стоять у звука: без радиуса тело перелетает точку и качается через неё
inline constexpr float kInvestigateArriveRadius = 1.5f;

inline constexpr std::uint32_t kBrainNever = 0xFFFFFFFFu;

struct Claim {
    Deed what{};
    Deed say{};
    Deed act{};
};

inline RoomId claim_zone(const Claim& c) {
    return c.what.object.kind == ObjectKind::Zone ? static_cast<RoomId>(c.what.object.id)
                                                  : kNoRoom;
}

inline void claim_do(Claim& c, VerbId verb, RoomId zone, std::uint32_t amount = 0) {
    c.what = Deed{zone == kNoRoom ? ObjectRef{} : ObjectRef{ObjectKind::Zone, {}, 0, zone},
                  amount, verb};
}

inline void claim_utter(Claim& c, const Deed& phrase) { c.say = phrase; }

inline void claim_act(Claim& c, const Deed& deed) { c.act = deed; }

struct BrainBody {
    vec3 pos{0.0f, 0.0f, 0.0f};
    vec3 eye{0.0f, 0.0f, 0.0f};
    vec3 half{0.0f, 0.0f, 0.0f};
    float speed = 0.0f;
    float run = 0.0f;
    float reach = 0.0f;
    float health = 1.0f;
    std::uint32_t zones = 0;
    std::uint32_t rooms = 0;
    RoomId zone = kNoRoom;
    RoomId room = kNoRoom;
    std::uint8_t tier = 0;
    bool map = false;
    bool rooted = false;
};

struct BrainSensed {
    vec3 foeBearing{0.0f, 0.0f, 0.0f};
    vec3 heardAt{0.0f, 0.0f, 0.0f};
    vec3 heardSource{0.0f, 0.0f, 0.0f};
    vec3 hitFrom{0.0f, 0.0f, 0.0f};
    vec3 debtorBearing{0.0f, 0.0f, 0.0f};
    Deed said{};
    ObjectRef saidBy{};
    float foeDist = -1.0f;
    // страх перед стороной врага, 0..1: число строки фракции
    float foeDread = 0.0f;
    float heardPathM = 0.0f;
    float debtorDist = -1.0f;
    std::int32_t debt = 0;
    std::uint32_t age = kBrainNever;
    std::uint32_t hitAge = kBrainNever;
    std::uint32_t foeValue = 0;
    std::uint8_t foeTier = 0;
    std::uint8_t heardDb = 0;
    std::uint8_t foes = 0;
    bool foe = false;
    bool blind = false;
    bool saidFoe = false;
};

struct BrainSelf {
    Entity e;
    NpcId id;
    BrainId brain;
    Claim& claim;
    BrainWords& words;
    const PlayerCommand* command = nullptr;
    BrainBody body{};
    BrainSensed sensed{};
    double now = 0.0;
    std::uint32_t tick = 0;
    std::uint32_t lot = 0;
};

}

GIGA_ROW_BYTES(giga::game::Claim, 48);
