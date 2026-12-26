#include "game/brains/beast/beast.h"

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "world/types.h"

namespace giga::game {

namespace {

// 8 тиков при 125 Гц ≈ 16 решений в секунду: ходоку довольно, а цена — восьмая часть обхода
constexpr std::uint32_t kWanderPeriod = 8;

static_assert(kPerceivePeriod == static_cast<std::uint64_t>(kWanderPeriod),
              "perception and wander must share one stagger schedule");

constexpr float kWanderLegSeconds = 15.0f;

// 16 посещений по kWanderPeriod = 8 при 125 Гц ≈ 1 с
constexpr std::uint8_t kRepathCooldown = 16;

struct Target {
    bool seen = false;
    vec3 bearing{0.0f, 0.0f, 0.0f};
};

Target target_of(const BrainSensed& sen) {
    if (sen.foe) return Target{true, sen.foeBearing};
    if (sen.debt > 0 && sen.hitAge <= static_cast<std::uint32_t>(kWanderLegSeconds * kSimHz))
        return Target{true, sen.debtorBearing};
    return Target{};
}

bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

std::uint32_t cell_word(const vec3& p) {
    return 1u + static_cast<std::uint32_t>(
                    macro_index(wrap_macro(static_cast<int>(std::floor(p.x / kCellSize))),
                                wrap_macro(static_cast<int>(std::floor(p.y / kCellSize))),
                                wrap_macro(static_cast<int>(std::floor(p.z / kCellSize)))));
}

vec3 word_cell_centre(std::uint32_t w) {
    const std::uint32_t i = w - 1u;
    const std::uint32_t d = static_cast<std::uint32_t>(kMacroDim);
    return vec3{(static_cast<float>(i % d) + 0.5f) * kCellSize,
                (static_cast<float>((i / d) % d) + 0.5f) * kCellSize,
                (static_cast<float>(i / (d * d)) + 0.5f) * kCellSize};
}

void sense(BrainCtx& c, BrainSelf& s) {
    const BrainSensed& sen = s.sensed;
    if (sen.age != 0u) return;
    const Target t = target_of(sen);
    claim_do(s.claim, t.seen ? kVerbStrike : kVerbNone, kNoRoom);
    const vec3 pos = s.body.pos;
    const float speed = s.body.speed;
    if (t.seen) {
        brain_aim(c, s, s.body.eye + t.bearing);
        s.words.w[kBeastWordFoeCell] = cell_word(pos + t.bearing);
        s.words.w[kBeastWordFoeTick] = s.tick;
        if (s.body.rooted) return;
        brain_go(c, s, SteerRank::Chase, go_toward(t.bearing, t.bearing, speed));
        return;
    }
    if (sen.hitAge <= static_cast<std::uint32_t>(kPerceivePeriod) && !sen.blind) {
        brain_aim(c, s, sen.hitFrom);
        return;
    }
    if (!(static_cast<float>(sen.heardDb) > kInvestigateDb)) return;
    if (!sen.blind && finite3(sen.heardAt)) brain_aim(c, s, sen.heardAt);
    if (s.body.rooted) return;
    if (sen.heardPathM <= kInvestigateArriveRadius) {
        brain_go(c, s, SteerRank::Noise, go_hold());
        return;
    }
    brain_go(c, s, SteerRank::Noise,
             go_toward(wrap_delta3(pos, sen.heardSource, kWorldExtent),
                       wrap_delta3(pos, sen.heardAt, kWorldExtent), speed));
}

void walk(BrainCtx& c, BrainSelf& s, WordLeg& wt) {
    const vec3 pos = s.body.pos;
    const float speed = s.body.speed;

    if (wt.cooldown > 0) --wt.cooldown;

    const auto stop = [&] { brain_go(c, s, SteerRank::Walk, go_hold()); };

    const RoomId myZone = s.body.zone;
    if (myZone == kNoRoom) {
        stop();
        return;
    }

    const bool arrived = (wt.zone != kNoRoom && myZone == wt.zone);
    if (wt.zone == kNoRoom || arrived) {
        if (wt.cooldown == 0) {
            wt.zone = brain_zone_stroll(c, s, hash_u32(s.lot ^ s.tick), kWanderLegSeconds * speed);
            wt.cooldown = kRepathCooldown;
        }
        stop();
        return;
    }

    const BrainGoing going = brain_going(c, s);

    if (vec3 aimed{0.0f, 0.0f, 0.0f};
        s.claim.what.verb == kVerbStrike &&
        brain_aimed(c, s, static_cast<std::uint32_t>(kPerceivePeriod), aimed)) {
        const vec3 toFoe = wrap_delta3(pos, aimed, kWorldExtent);
        if (brain_go(c, s, SteerRank::Chase, go_toward(toFoe, toFoe, speed))) return;
    }

    if (const std::uint32_t mem = s.words.w[kBeastWordFoeCell];
        mem != 0u && s.tick - s.words.w[kBeastWordFoeTick] <=
                         static_cast<std::uint32_t>(kWanderLegSeconds * kSimHz)) {
        const vec3 toMem = wrap_delta3(pos, word_cell_centre(mem), kWorldExtent);
        if (cell_word(pos) != mem &&
            brain_go(c, s, SteerRank::Chase, go_toward(toMem, toMem, speed)))
            return;
        s.words.w[kBeastWordFoeCell] = 0u;
    }

    const SteerFail fail = brain_zone_reach(c, s, wt.zone);
    if (fail == SteerFail::Edge || fail == SteerFail::NoRoute || fail == SteerFail::StepUp ||
        going_stalled(going, wt.zone)) {
        wt.zone = kNoRoom;
        wt.cooldown = kRepathCooldown;
        stop();
        return;
    }
    if (fail == SteerFail::NoBearing) {
        stop();
        return;
    }
    brain_go(c, s, SteerRank::Walk, go_zone(wt.zone, speed));
}

// Дальность меряет мозг: замах мимо стоит того же темпа, что попавший. Вблизи — касание, иначе выстрел
void strike(BrainCtx& c, BrainSelf& s) {
    if (s.claim.what.verb != kVerbStrike) return;
    vec3 at{0.0f, 0.0f, 0.0f};
    if (!brain_aimed(c, s, static_cast<std::uint32_t>(kPerceivePeriod), at)) return;
    const vec3 to = wrap_delta3(s.body.eye, at, kWorldExtent);
    const float d2 = dot(to, to);
    std::uint8_t shot = 0;
    for (int i = 0; i < kBrainSockets; ++i) {
        const BrainHand h = brain_hand(c, s, i);
        if (!(h.reach > 0.0f) || d2 > h.reach * h.reach) continue;
        // касание — только по свежей точке: по устаревшей оно бьёт мимо идущего и зря платит темп
        if (h.verb == HandVerb::Swing) {
            if (s.sensed.age == 0u) brain_hands(c, s, static_cast<std::uint8_t>(1u << i));
            return;
        }
        if (h.verb == HandVerb::Shoot && shot == 0 && d2 >= h.nearest * h.nearest)
            shot = static_cast<std::uint8_t>(1u << i);
    }
    if (shot != 0) brain_hands(c, s, shot);
}

}

void beast_think(BrainCtx& c, BrainSelf& s) {
    sense(c, s);
    strike(c, s);
    if (s.body.rooted || !s.body.map) return;
    if (brain_going(c, s).live) return;
    if (hash_u32(s.lot) % kWanderPeriod != s.tick % kWanderPeriod) return;
    WordLeg wt = leg_of(s.words.w[kBeastWordWanderLeg], s.body.zones);
    walk(c, s, wt);
    s.words.w[kBeastWordWanderLeg] = leg_word(wt);
}

}
