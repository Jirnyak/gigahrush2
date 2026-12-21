#include "game/brains/beast/beast.h"

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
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

void sense(BrainCtx& c, BrainSelf& s, const MobRef& mr, bool immobile) {
    Registry& reg = c.reg;
    const Entity e = s.e;
    const std::uint32_t stamp = static_cast<std::uint32_t>(c.tick);
    const Senses* sen = reg.try_get<const Senses>(e);
    if (sen == nullptr || sen->tick != stamp) return;
    claim_do(s.claim, sen->foe != entt::null ? kVerbCombat : kVerbNone, kNoRoom);
    const vec3 pos = reg.get<const Transform>(e).pos;
    const float speed = static_cast<float>(kMobTable[mr.kind].speedMmps) * 0.001f;
    if (sen->foe != entt::null) {
        const AABB* box = reg.try_get<const AABB>(e);
        const vec3 eye = box != nullptr ? body_eye(pos, box->half, c.gf) : pos;
        aim_claim(reg, e, eye + sen->foeBearing, stamp);
        s.words.w[kBeastWordFoeCell] = cell_word(pos + sen->foeBearing);
        s.words.w[kBeastWordFoeTick] = stamp;
        if (immobile) return;
        Target chase;
        if (steer_pursue(reg, e, &c.zones, c.gf, c.ground, pos, sen->foeBearing,
                         sen->foeBearing, speed, SteerRank::Chase, chase))
            steer_claim(reg, e, c.tick, SteerRank::Chase, chase);
        return;
    }
    if (const Offence* off = reg.try_get<const Offence>(e);
        off != nullptr && sen->blind == 0u && c.tick - off->tick <= kPerceivePeriod) {
        aim_claim(reg, e, off->from, stamp);
        return;
    }
    if (!(static_cast<float>(sen->heardDb) > kInvestigateDb)) return;
    const Steer* prevSteer = reg.try_get<const Steer>(e);
    const bool fleeing = prevSteer != nullptr && prevSteer->rank == SteerRank::Flee &&
                         stamp - prevSteer->tick <= static_cast<std::uint32_t>(kPerceivePeriod);
    if (sen->blind == 0u && !fleeing && finite3(sen->heardAt))
        aim_claim(reg, e, sen->heardAt, stamp);
    if (immobile) return;
    if (sen->heardPathM <= kInvestigateArriveRadius) {
        steer_claim(reg, e, c.tick, SteerRank::Noise, target_hold());
        return;
    }
    Target heard;
    if (steer_pursue(reg, e, &c.zones, c.gf, c.ground, pos,
                     wrap_delta3(pos, sen->heardSource, kWorldExtent),
                     wrap_delta3(pos, sen->heardAt, kWorldExtent), speed,
                     SteerRank::Noise, heard))
        steer_claim(reg, e, c.tick, SteerRank::Noise, heard);
}

void walk(BrainCtx& c, BrainSelf& s, const MobRef& mr, const Transform& tr, WordLeg& wt) {
    const Entity e = s.e;
    Registry& reg = c.reg;
    const ZoneNav& zones = c.zones;
    const std::uint64_t tick = c.tick;
    const std::uint32_t id = static_cast<std::uint32_t>(entt::to_integral(e));

    const int cx = wrap_macro(static_cast<int>(std::floor(tr.pos.x / kCellSize)));
    const int cy = wrap_macro(static_cast<int>(std::floor(tr.pos.y / kCellSize)));
    const int cz = wrap_macro(static_cast<int>(std::floor(tr.pos.z / kCellSize)));

    if (wt.cooldown > 0) --wt.cooldown;

    const auto stop = [&] {
        steer_claim(reg, e, tick, SteerRank::Walk, target_hold());
    };

    const RoomId myZone = zone_of_body(zones, cx, cy, cz);
    if (myZone == kNoRoom) {
        stop();
        return;
    }

    const bool arrived = (wt.zone != kNoRoom && myZone == wt.zone);
    if (wt.zone == kNoRoom || arrived) {
        if (wt.cooldown == 0) {
            wt.zone = zone_pick_near(zones, myZone,
                                     hash_u32(id ^ static_cast<std::uint32_t>(tick)),
                                     zone_hops_for_metres(
                                         zones.part,
                                         kWanderLegSeconds *
                                             static_cast<float>(kMobTable[mr.kind].speedMmps) *
                                             0.001f));
            wt.cooldown = kRepathCooldown;
        }
        stop();
        return;
    }

    const float speed = static_cast<float>(kMobTable[mr.kind].speedMmps) * 0.001f;

    if (const Aim* aim = reg.try_get<const Aim>(e);
        aim != nullptr && s.claim.what.verb == kVerbCombat &&
        static_cast<std::uint32_t>(tick) - aim->tick <= kAimFreshTicks) {
        if (!steer_quit(reg, e, SteerRank::Chase, myZone)) {
            const vec3 toFoe = wrap_delta3(tr.pos, aim->point, kWorldExtent);
            Target chase = target_hold();
            if (steer_pursue(reg, e, &zones, c.gf, c.ground, tr.pos, toFoe, toFoe, speed,
                             SteerRank::Chase, chase)) {
                steer_claim(reg, e, tick, SteerRank::Chase, chase);
                return;
            }
        }
    }

    if (const std::uint32_t mem = s.words.w[kBeastWordFoeCell];
        mem != 0u && static_cast<std::uint32_t>(tick) - s.words.w[kBeastWordFoeTick] <=
                         static_cast<std::uint32_t>(kWanderLegSeconds * kSimHz)) {
        const vec3 toMem = wrap_delta3(tr.pos, word_cell_centre(mem), kWorldExtent);
        Target search = target_hold();
        if (cell_word(tr.pos) != mem &&
            steer_pursue(reg, e, &zones, c.gf, c.ground, tr.pos, toMem, toMem, speed,
                         SteerRank::Chase, search)) {
            steer_claim(reg, e, tick, SteerRank::Chase, search);
            return;
        }
        s.words.w[kBeastWordFoeCell] = 0u;
    }

    const AABB* box = reg.try_get<const AABB>(e);
    const vec3 half = box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
    const SteerStep st = steer_to_zone(zones, c.gf, c.ground, tr.pos, half, cx, cy, cz,
                                       myZone, wt.zone, steer_climbs(reg, e));
    if (st.fail == SteerFail::Edge || st.fail == SteerFail::NoRoute ||
        st.fail == SteerFail::StepUp || steer_stalled(reg, e, wt.zone)) {
        wt.zone = kNoRoom;
        wt.cooldown = kRepathCooldown;
        stop();
        return;
    }
    if (st.fail == SteerFail::NoBearing) {
        stop();
        return;
    }
    steer_claim(reg, e, tick, SteerRank::Walk, target_zone(wt.zone, speed));
}

} // namespace

void beast_think(BrainCtx& c, BrainSelf& s) {
    Registry& reg = c.reg;
    const Entity e = s.e;
    const MobRef* mr = reg.try_get<const MobRef>(e);
    if (mr == nullptr) return;
    const bool immobile = static_cast<std::size_t>(mr->kind) < kMobKindCount &&
                          has_flag(kMobTable[mr->kind].aiFlags, AiFlag::Immobile);
    sense(c, s, *mr, immobile);
    if (immobile || !c.zones.built()) return;
    if (steer_claimed_by_stronger(reg, e, SteerRank::Walk, c.tick)) return;
    const std::uint32_t id = static_cast<std::uint32_t>(entt::to_integral(e));
    if (hash_u32(id) % kWanderPeriod != static_cast<std::uint32_t>(c.tick % kWanderPeriod))
        return;
    const Transform& tr = reg.get<const Transform>(e);
    WordLeg wt = leg_of(s.words.w[kBeastWordWanderLeg], c.zones);
    walk(c, s, *mr, tr, wt);
    s.words.w[kBeastWordWanderLeg] = leg_word(wt);
}

} // namespace giga::game
