#include "game/brains/resident_brain.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "core/calendar.h"
#include "core/math.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/combat.h"
#include "game/demand.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/item_table.h"
#include "game/look.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/perceive.h"
#include "game/ranged_pick.h"
#include "game/room.h"
#include "game/rpg.h"
#include "game/serve.h"
#include "game/settle.h"
#include "game/verb_table.h"
#include "game/weapon_table.h"
#include "game/zone_nav.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr std::uint8_t kAlarmNoiseDb = 85u;

// 900 с × 125 Гц × 365 / 2^22 = 9,79 суток: обида гаснет на 10-й границе суток, живёт 9–10 суток
constexpr std::uint64_t kGrudgeDaysWide =
    calendar_day(static_cast<std::uint64_t>(kVerbMemTtlS[kVerbCombat]) *
                 static_cast<std::uint64_t>(kSimHz)) +
    1u;
static_assert(kGrudgeDaysWide <= 255u, "срок обиды — байт слота отношений записи");
constexpr std::uint8_t kGrudgeDays = static_cast<std::uint8_t>(kGrudgeDaysWide);

constexpr VerbId kDecisionVerbs[] = {
    kVerbSafety, kVerbCombat, kVerbFlee, kVerbToilet, kVerbDrink, kVerbEat,
    kVerbSleep,  kVerbWork,   kVerbHeal,  kVerbSocial, kVerbPatrol, kVerbWander,
};
constexpr std::size_t kDecisionVerbCount = sizeof(kDecisionVerbs);

constexpr std::uint32_t kFnvPrime = 16777619u;    // FNV-1a 32
constexpr std::uint32_t kHashGolden = 0x9e3779b9u;

// 7 — отгружаемый порог FSM эталона, не дефолт 8: на 8 выбор расходится на границе гистерезиса
constexpr float kSwitchMargin = 7.0f;
constexpr float kRethinkBaseSec = 1.5f;
constexpr float kRethinkSpreadSec = 2.5f; // + rand01*spread -> [1.5, 4.0]
constexpr float kStickBase = 5.0f;
constexpr float kStickCap = 7.0f;
constexpr float kStickPerSec = 0.18f;
constexpr const char* kRethinkChannel = "utility_rethink";
constexpr const char* kPlaceRepickChannel = "place_repick";

constexpr float kErrandSpeed = kWalkSpeedMps;

constexpr std::uint32_t kPatrolSalt = 0x70617472u; // "patr"

// Нога ≈45 с хода в метрах, а не в зонах: размер зоны задаёт генератор модуля
constexpr float kPatrolLegMetres = 45.0f * kWalkSpeedMps; // ≈138 м

// 64 тика при 125 Гц ≈ 0.5 с: отказ не виден в кадре, а тело после карва не стоит заметно
constexpr std::uint8_t kPatrolRepickCooldown = 64;

constexpr std::int32_t kPlacePathCostPerCell = 1;

// Лишнее тело стоит как путь в один бин: kPlacePathCostPerCell (1) × 8 клеток
constexpr std::int32_t kRoomCrowdCostPerExtra = kRoomBinEdge;

// 8 тиков при 125 Гц ≈ 16 решений в секунду: ходоку довольно, а цена — восьмая часть обхода
constexpr std::uint32_t kWanderPeriod = 8;

static_assert(kPerceivePeriod == static_cast<std::uint64_t>(kWanderPeriod),
              "perception and wander must share one stagger schedule");

constexpr float kWanderLegMetres = 15.0f * kWalkSpeedMps; // 15 с × шаг ≈ 45.9 м

// 16 посещений по kWanderPeriod = 8 при 125 Гц ≈ 1 с
constexpr std::uint8_t kRepathCooldown = 16;

// 250 тиков = 2 с при kSimHz 125; сдвиг по id — толпа не решает в один тик
constexpr std::uint64_t kEquipDecideTicks = 250;

constexpr float kReloadRetreatEnter = 2.4f;
constexpr float kReloadRetreatExit = 3.2f;
constexpr float kBurstKiteEnter = 3.0f;
constexpr float kBurstKiteExit = 4.0f;
constexpr float kLowHpKiteEnter = 6.0f;
constexpr float kLowHpFrac = 0.25f;
constexpr float kAimTelegraphSec = 0.28f;
constexpr float kAimCosThreshold = 0.90f;
constexpr std::uint32_t kManeuverCommitTicks = 25u;

constexpr std::uint32_t kModeNone = 0u;
constexpr std::uint32_t kModeBackpedal = 1u;
constexpr std::uint32_t kModeSidestep = 2u;

std::uint32_t channel_seed(std::uint32_t idSeed, const char* channel) {
    std::uint32_t h = idSeed ^ kHashGolden;
    for (; *channel != '\0'; ++channel) {
        h ^= static_cast<std::uint32_t>(static_cast<unsigned char>(*channel));
        h *= kFnvPrime;
    }
    return hash_u32(h);
}

std::uint32_t identity_seed(std::uint32_t npcId) { return hash_u32(0xa11fe000u ^ npcId); }

float jitter_signed(std::uint32_t channelSeed, float amp) {
    return (rand01(channelSeed) * 2.0f - 1.0f) * amp;
}

struct Perception {
    std::uint32_t idSeed = 0;
    BrainId brainId = 0;
    float hp = 0.0f;
    float maxHp = 0.0f;

    std::uint8_t currentVerb = kVerbNone;
    float stickinessAmount = 0.0f;

    float visibleHostiles = 0.0f;
    float threatDistance = -1.0f;
    float hostilePower = 0.0f;
    float allyPower = 0.0f;
    bool strongerHostile = false;
    bool armed = false;
    float monster = 0.0f;
    float gunfire = 0.0f;
};

float stickiness_amount(float stateTimer) {
    const float grown = stateTimer * kStickPerSec;
    return kStickBase + (grown < kStickCap ? grown : kStickCap);
}

std::uint8_t select_verb(const float scores[kVerbCount], std::uint8_t current) {
    std::uint8_t best = 0;
    for (std::uint8_t i = 1; i < kVerbCount; ++i) {
        if (scores[i] > scores[best]) best = i;
    }
    if (current >= kVerbCount) return best;
    if (best == current) return current;
    if (scores[best] > scores[current] + kSwitchMargin) return best;
    return current;
}

bool errand_verb(VerbId v) {
    if (v >= kVerbCount) return true;
    const VerbSteer vs = kVerbSteer[v];
    return vs != VerbSteer::Away && vs != VerbSteer::Pursue && vs != VerbSteer::ToZone;
}

bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float clamp_score(float s) {
    if (s != s) return 0.0f;
    return s < 0.0f ? 0.0f : (s > 100.0f ? 100.0f : s);
}

float unitish(float v) {
    if (v != v) return 0.0f;
    const float a = v < 0.0f ? -v : v;
    if (a <= 1.0f) return giga::clamp01(v);
    if (a <= 100.0f) return giga::clamp01(v / 100.0f);
    return giga::clamp01(v / 255.0f);
}

float compute_threat_pressure(const Perception& p) {
    float m = unitish(p.monster);
    m = std::max(m, unitish(p.gunfire) * 0.75f);
    m = std::max(m, giga::clamp01(p.visibleHostiles / 3.0f) * 0.85f);
    m = std::max(m, p.threatDistance < 0.0f
                    ? 0.0f
                    : giga::clamp01((16.0f - p.threatDistance) / 16.0f));
    return giga::clamp01(m);
}

float npc_combat_power(float hp, float maxHp, bool hasRanged, bool hasMelee) noexcept {
    const float hp01 = maxHp > 0.0f ? giga::clamp01(hp / maxHp) : 0.0f;
    const float weaponFactor = hasRanged ? 1.6f : (hasMelee ? 1.2f : 0.6f);
    return hp01 * weaponFactor;
}

float foe_combat_power(const Registry& reg, NpcPool& pool, Entity foeEnt) noexcept {
    if (const NpcRef* nr = reg.try_get<const NpcRef>(foeEnt)) {
        if (!pool.valid(nr->id) || !pool.alive(nr->id)) return 0.0f;
        const Equipped* feq = reg.try_get<const Equipped>(foeEnt);
        const Inventory& finv = pool.inventory(nr->id);
        return npc_combat_power(static_cast<float>(pool.hp(nr->id)),
                                static_cast<float>(pool.max_hp(nr->id)),
                                loaded_gun(finv, feq) != kInvalidItem,
                                equipped_melee(finv, feq) != kInvalidItem);
    }
    if (const MobRef* mr = reg.try_get<const MobRef>(foeEnt)) {
        const float hp01 = mr->maxHp > 0
                               ? giga::clamp01(static_cast<float>(mr->hp) /
                                               static_cast<float>(mr->maxHp))
                               : 0.0f;
        if (static_cast<std::size_t>(mr->kind) >= kMobKindCount)
            return hp01 * 1.2f;
        const MobDef& def = mob_def(static_cast<MobKind>(mr->kind));
        const bool isRanged =
            has_flag(def.aiFlags, AiFlag::Ranged) || def.shotRangeMm > 0;
        const float weaponFactor = isRanged ? 1.6f : (def.dmg > 0 ? 1.2f : 0.6f);
        return hp01 * weaponFactor;
    }
    return 0.0f;
}

vec3 body_eye_at(const Registry& reg, Entity e, const vec3& pos, const GravityFrame& gf) {
    const AABB* box = reg.try_get<const AABB>(e);
    return box != nullptr ? body_eye(pos, box->half, gf) : pos;
}

bool friendly_in_line_of_fire(const Registry& reg, const NpcPool& pool, LayerId layer,
                              Entity shooter, NpcId shooterId, Entity foe,
                              const vec3& eye, const vec3& dirEye, float eyeDist,
                              const GravityFrame& gf, vec3& outSideDir) {
    constexpr float kFriendlyFireRadius = 0.72f;
    const std::uint16_t myFaction = pool.faction(shooterId);
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto other : view) {
        if (other == shooter || other == foe) continue;
        if (reg.any_of<Dead, Corpse>(other)) continue;
        const Transform& ot = view.get<const Transform>(other);
        if (ot.layer != layer) continue;
        const NpcId otherId = view.get<const NpcRef>(other).id;
        if (!pool.valid(otherId) || !pool.alive(otherId)) continue;
        if (pool.faction(otherId) != myFaction) continue;
        const vec3 otherPts[2] = {ot.pos, body_eye_at(reg, other, ot.pos, gf)};
        vec3 hitPerp{0.0f, 0.0f, 0.0f};
        bool blocked = false;
        for (const vec3& op : otherPts) {
            const vec3 rel = wrap_delta3(eye, op, kWorldExtent);
            const float proj = dot(rel, dirEye);
            if (!(proj > 0.30f && proj < eyeDist - 0.30f)) continue;
            const vec3 perp = rel - dirEye * proj;
            if (dot(perp, perp) < kFriendlyFireRadius * kFriendlyFireRadius) {
                hitPerp = perp;
                blocked = true;
                break;
            }
        }
        if (!blocked) continue;
        const vec3 tanFwd = steer_tangent(gf, dirEye.x, dirEye.y, dirEye.z);
        const float fLen = length(tanFwd);
        vec3 up{0.0f, 0.0f, 0.0f};
        if (gf.axis == 0) up.x = static_cast<float>(gf.upSign);
        else if (gf.axis == 1) up.y = static_cast<float>(gf.upSign);
        else up.z = static_cast<float>(gf.upSign);
        vec3 side = fLen > 1e-4f ? cross(up, tanFwd * (1.0f / fLen)) : vec3{0.0f, 0.0f, 0.0f};
        if (dot(side, hitPerp) > 0.0f) side = side * -1.0f;
        const float sLen = length(side);
        outSideDir = sLen > 1e-4f ? side * (1.0f / sLen) : vec3{0.0f, 0.0f, 0.0f};
        return true;
    }
    return false;
}

void score_verbs(const Perception& p, const Needs& needs, float out[kVerbCount]) {
    const BrainTraits& tr = brain_traits(p.brainId);

    for (std::size_t v = 0; v < kVerbCount; ++v) out[v] = -1.0f;

    const float threat = compute_threat_pressure(p);
    const float hpP = needs_health_pressure(p.hp, p.maxHp);
    const float toiletP = std::max(needs_high_pressure(kVerbToilet, needs.pee),
                                   needs_high_pressure(kVerbToilet, needs.poo));
    const float drinkP = needs_low_pressure(kVerbDrink, needs.water);
    const float eatP = needs_low_pressure(kVerbEat, needs.food);
    const float sleepP = needs_low_pressure(kVerbSleep, needs.sleep);
    const float urgent = std::max(std::max(std::max(toiletP, drinkP), std::max(eatP, sleepP)), hpP);

    const float vhp = giga::clamp01(p.visibleHostiles / 4.0f);
    const float ctp = p.threatDistance < 0.0f
                          ? 0.0f
                          : giga::clamp01((18.0f - p.threatDistance) / 18.0f);
    const bool stronger =
        p.strongerHostile || (p.hostilePower > p.allyPower + 0.15f);

    const auto stick = [&](std::uint8_t intent) -> float {
        return p.currentVerb == intent ? p.stickinessAmount : 0.0f;
    };

    constexpr float kWorkDriveW = 18.0f;
    constexpr float kPatrolDutyW = 18.0f;
    const auto baseW = [](VerbId v) { return static_cast<float>(kVerbBaseW[v]); };
    const auto urgentW = [](VerbId v) { return static_cast<float>(kVerbUrgentW[v]); };
    const auto threatW = [](VerbId v) { return static_cast<float>(kVerbThreatW[v]); };

    out[kVerbSafety] = clamp_score(
        threat * 44.0f + stick(kVerbSafety));

    out[kVerbCombat] = clamp_score(
        vhp * 34.0f + ctp * 12.0f + (p.armed ? 18.0f : -16.0f) +
        tr.risk * 22.0f + tr.duty * 10.0f - hpP * 30.0f - tr.panic * 12.0f -
        (stronger ? 14.0f : 0.0f) + stick(kVerbCombat));

    out[kVerbFlee] = clamp_score(
        vhp * 24.0f + threat * 42.0f + unitish(p.monster) * 24.0f +
        hpP * 32.0f + (stronger ? 18.0f : 0.0f) +
        (1.0f - tr.risk) * 15.0f + tr.panic * 18.0f +
        -(p.armed ? 5.0f : 0.0f) + stick(kVerbFlee));

    out[kVerbToilet] =
        clamp_score(toiletP * baseW(kVerbToilet) + stick(kVerbToilet) -
                    threatW(kVerbToilet) * threat);

    out[kVerbDrink] =
        clamp_score(drinkP * baseW(kVerbDrink) + stick(kVerbDrink) -
                    threatW(kVerbDrink) * threat);

    out[kVerbEat] = clamp_score(eatP * baseW(kVerbEat) + stick(kVerbEat) -
                                 threatW(kVerbEat) * threat);

    out[kVerbSleep] = clamp_score(
        sleepP * baseW(kVerbSleep) + stick(kVerbSleep) - threatW(kVerbSleep) * threat);

    out[kVerbWork] = clamp_score(
        tr.duty * baseW(kVerbWork) + tr.driveWork * kWorkDriveW +
        stick(kVerbWork) - urgentW(kVerbWork) * urgent - threatW(kVerbWork) * threat);

    out[kVerbHeal] = clamp_score(
        hpP * baseW(kVerbHeal) +
        stick(kVerbHeal) - threatW(kVerbHeal) * threat);

    out[kVerbSocial] = clamp_score(
        tr.sociability * baseW(kVerbSocial) +
        stick(kVerbSocial) - urgentW(kVerbSocial) * urgent - threatW(kVerbSocial) * threat);

    out[kVerbPatrol] = clamp_score(
        tr.drivePatrol * baseW(kVerbPatrol) + tr.duty * kPatrolDutyW -
        threatW(kVerbPatrol) * threat +
        stick(kVerbPatrol) - urgentW(kVerbPatrol) * urgent);

    const float wanderJitter =
        jitter_signed(channel_seed(p.idSeed, "wander_score"), 3.0f);
    out[kVerbWander] = clamp_score(
        baseW(kVerbWander) + wanderJitter +
        stick(kVerbWander) - urgentW(kVerbWander) * urgent -
        threatW(kVerbWander) * threat);

    for (std::size_t d = 0; d < kDecisionVerbCount; ++d) {
        const VerbId v = kDecisionVerbs[d];
        out[v] = clamp_score(
            out[v] +
            jitter_signed(channel_seed(p.idSeed, kVerbScoreChannel[v]), 2.5f));
    }
}

void sense(BrainCtx& c, BrainSelf& s) {
    Registry& reg = c.reg;
    const Entity e = s.e;
    const std::uint32_t stamp = static_cast<std::uint32_t>(c.tick);
    const Senses* sen = reg.try_get<const Senses>(e);
    if (sen == nullptr || sen->tick != stamp) return;
    const vec3 pos = reg.get<const Transform>(e).pos;
    if (sen->foe != entt::null) {
        aim_claim(reg, e, body_eye_at(reg, e, pos, c.gf) + sen->foeBearing, stamp);
        Target chase;
        if (steer_pursue(reg, e, &c.zones, c.gf, c.ground, pos, sen->foeBearing,
                         sen->foeBearing, kWalkSpeedMps, SteerRank::Chase, chase))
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
    if (sen->heardPathM <= kInvestigateArriveRadius) {
        steer_claim(reg, e, c.tick, SteerRank::Noise, target_hold());
        return;
    }
    Target heard;
    if (steer_pursue(reg, e, &c.zones, c.gf, c.ground, pos,
                     wrap_delta3(pos, sen->heardSource, kWorldExtent),
                     wrap_delta3(pos, sen->heardAt, kWorldExtent), kWalkSpeedMps,
                     SteerRank::Noise, heard))
        steer_claim(reg, e, c.tick, SteerRank::Noise, heard);
}

void flee(BrainCtx& c, BrainSelf& s, const Transform& tr, RoomId myZone,
          const Senses* senNow) {
    Registry& reg = c.reg;
    const Entity e = s.e;
    const std::uint32_t stamp = static_cast<std::uint32_t>(c.tick);
    const VerbId verb = s.claim.what.verb;

    vec3 dir{0.0f, 0.0f, 0.0f};
    bool owned = false;
    if (senNow != nullptr && senNow->foe != entt::null && reg.valid(senNow->foe) &&
        !reg.any_of<Dead, Corpse>(senNow->foe)) {
        if (const Transform* ft = reg.try_get<const Transform>(senNow->foe);
            ft != nullptr && ft->layer == c.layer && finite3(ft->pos)) {
            const vec3 fromFoe = wrap_delta3(ft->pos, tr.pos, kWorldExtent);
            const vec3 away = steer_tangent(c.gf, fromFoe.x, fromFoe.y, fromFoe.z);
            const float d2 = dot(away, away);
            if (d2 > 1e-8f) {
                dir = away * (1.0f / std::sqrt(d2));
                owned = true;
            }
        }
    }
    if (!owned) {
        if (const Aim* aim = reg.try_get<const Aim>(e);
            aim != nullptr && finite3(aim->point) &&
            stamp - aim->tick <= static_cast<std::uint32_t>(kSimHz) * 3u) {
            const vec3 fromNoise = wrap_delta3(aim->point, tr.pos, kWorldExtent);
            const vec3 away = steer_tangent(c.gf, fromNoise.x, fromNoise.y, fromNoise.z);
            const float d2 = dot(away, away);
            dir = d2 > 1e-8f ? away * (1.0f / std::sqrt(d2))
                             : look_birth_dir(c.gf, identity_seed(s.id));
            owned = true;
        }
    }

    RoomId fleeExit = kNoRoom;
    if (owned && steer_quit(reg, e, SteerRank::Flee, myZone)) {
        fleeExit = steer_exit_toward(reg, e, c.zones, c.gf, c.ground, tr.pos, myZone, dir);
        if (fleeExit == kNoRoom) owned = false;
    }
    if (!owned) return;

    const float speed = (verb == kVerbFlee || verb == kVerbSafety) ? kRunSpeedMps
                                                                   : kWalkSpeedMps;
    steer_claim(reg, e, c.tick, SteerRank::Flee,
                fleeExit != kNoRoom ? target_zone(fleeExit, speed) : target_dir(dir, speed));
}

void rethink(BrainCtx& c, BrainSelf& s) {
    Registry& reg = c.reg;
    NpcPool& pool = c.pool;
    const Entity e = s.e;
    const NpcId id = s.id;
    if (reg.all_of<Dead>(e)) return;
    const Transform& tr = reg.get<const Transform>(e);
    Claim& claim = s.claim;
    BrainWords& words = s.words;
    const std::uint64_t tick = c.tick;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    const double now = c.now;
    const std::uint32_t idSeed = identity_seed(id);

    const int cx = wrap_macro(static_cast<int>(std::floor(tr.pos.x / kCellSize)));
    const int cy = wrap_macro(static_cast<int>(std::floor(tr.pos.y / kCellSize)));
    const int cz = wrap_macro(static_cast<int>(std::floor(tr.pos.z / kCellSize)));

    const std::int16_t hpNow = pool.hp(id);
    if (hpNow < static_cast<std::int16_t>(words.w[kResidentWordLastHp])) {
        if (const Offence* off = reg.try_get<const Offence>(e);
            off != nullptr && off->tick != kNoTick &&
            tick >= off->tick && tick - off->tick <= kPerceivePeriod * 2u &&
            reg.valid(off->who)) {
            if (const NpcRef* onr = reg.try_get<const NpcRef>(off->who);
                onr != nullptr && pool.valid(onr->id) && onr->id != id) {
                (void)pool.set_relation(id, onr->id, kRelHostile, RelKind::None, kGrudgeDays);
                (void)pool.set_relation(onr->id, id, kRelHostile, RelKind::None, kGrudgeDays);
            }
        }
    }
    words.w[kResidentWordLastHp] = static_cast<std::uint16_t>(hpNow);

    const Senses* senNow = reg.try_get<const Senses>(e);
    const bool alarmHeard =
        senNow != nullptr && senNow->heardDb >= kAlarmNoiseDb &&
        stamp - senNow->tick <= static_cast<std::uint32_t>(kPerceivePeriod * 2u);
    bool wantReplan =
        now >= static_cast<double>(word_f32(words, kResidentWordNextDecision));
    if (!wantReplan && claim.what.verb != kVerbCombat &&
        claim.what.verb != kVerbFlee && claim.what.verb != kVerbSafety) {
        if (senNow != nullptr && senNow->foe != entt::null && reg.valid(senNow->foe) &&
            !reg.any_of<Dead, Corpse>(senNow->foe))
            wantReplan = true;
        else if (alarmHeard)
            wantReplan = true;
        else if (const Offence* off = reg.try_get<const Offence>(e);
                 off != nullptr && tick >= off->tick &&
                 tick - off->tick <= kPerceivePeriod * 2u)
            wantReplan = true;
    }
    if (wantReplan) {
        Perception p;
        p.idSeed = idSeed;
        p.brainId = s.brain;
        p.hp = static_cast<float>(hpNow);
        p.maxHp = static_cast<float>(pool.max_hp(id));
        const Equipped* eq = reg.try_get<const Equipped>(e);
        const Inventory& inv = pool.inventory(id);
        const bool selfRanged = loaded_gun(inv, eq) != kInvalidItem;
        const bool selfMelee = (equipped_melee(inv, eq) != kInvalidItem);
        p.armed = selfRanged || selfMelee;
        Entity foeEnt = entt::null;
        if (senNow != nullptr) {
            p.visibleHostiles = static_cast<float>(senNow->visible);
            p.threatDistance = senNow->foeDist;
            if (senNow->heardDb > 0u)
                p.gunfire = giga::clamp01((static_cast<float>(senNow->heardDb) - kInvestigateDb) /
                                          (kPainDb - kInvestigateDb));
            if (senNow->foe != entt::null && reg.valid(senNow->foe) &&
                !reg.any_of<Dead, Corpse>(senNow->foe)) {
                foeEnt = senNow->foe;
                if (reg.all_of<MobRef>(foeEnt))
                    p.monster = 1.0f;
            } else if (alarmHeard) {
                if (const Aim* aim = reg.try_get<const Aim>(e);
                    aim != nullptr &&
                    stamp - aim->tick <= static_cast<std::uint32_t>(kPerceivePeriod * 2u) &&
                    finite3(aim->point)) {
                    p.threatDistance =
                        length(wrap_delta3(tr.pos, aim->point, kWorldExtent));
                }
            }
        }
        if (foeEnt != entt::null) {
            const float foePow = foe_combat_power(reg, pool, foeEnt);
            if (foePow > 0.0f) {
                p.hostilePower = foePow;
                p.allyPower = npc_combat_power(p.hp, p.maxHp, selfRanged, selfMelee);
                p.strongerHostile = (p.hostilePower > p.allyPower * 1.25f);
            }
        }
        p.currentVerb = claim.what.verb;
        p.stickinessAmount =
            stickiness_amount(word_f32(words, kResidentWordStateTimer));

        const Needs needs = needs_row_for(pool, id);
        float scores[kVerbCount];
        score_verbs(p, needs, scores);

        const std::uint8_t next = select_verb(scores, claim.what.verb);
        if (next != claim.what.verb) {
            claim_say(claim, next, errand_verb(next) ? claim_zone(claim) : kNoRoom);
            word_f32_set(words, kResidentWordStateTimer, 0.0f);
        }
        word_f32_set(words, kResidentWordNextDecision, static_cast<float>(
            now + static_cast<double>(kRethinkBaseSec) +
            static_cast<double>(rand01(channel_seed(idSeed, kRethinkChannel))) *
                static_cast<double>(kRethinkSpreadSec)));
    }
    word_f32_set(words, kResidentWordStateTimer,
                 word_f32(words, kResidentWordStateTimer) + c.dt);

    if (claim.what.verb >= kVerbCount || kVerbSteer[claim.what.verb] != VerbSteer::Away)
        return;
    flee(c, s, tr, zone_of_body(c.zones, cx, cy, cz), senNow);
}

void equip(BrainCtx& c, BrainSelf& s) {
    Registry& reg = c.reg;
    const NpcPool& pool = c.pool;
    const Entity e = s.e;
    const NpcId id = s.id;
    const std::uint64_t tick = c.tick;
    const VerbId verb = s.claim.what.verb;
    const bool inCombat = verb < kVerbCount && kVerbSteer[verb] == VerbSteer::Pursue;
    bool urgentEquip = false;
    if (inCombat) {
        const Inventory& invCheck = pool.inventory(id);
        const Equipped* eqCheck = reg.try_get<const Equipped>(e);
        const bool emptyGun = eqCheck != nullptr &&
                              equipped_ranged(invCheck, eqCheck) != kInvalidItem &&
                              loaded_gun(invCheck, eqCheck) == kInvalidItem;
        const bool bareHand = eqCheck == nullptr ||
                              equipped_hand(invCheck, *eqCheck, false) == kInvalidItem;
        urgentEquip = emptyGun || (bareHand && loaded_gun(invCheck, nullptr) != kInvalidItem);
    }
    if (!urgentEquip && (tick + id * 37ull) % kEquipDecideTicks != 0) return;

    const Inventory& inv = pool.inventory(id);
    Equipped& eq = reg.get_or_emplace<Equipped>(e);

    int bestIdx = -1;
    bool bestIsGun = false;
    float bestScore = 0.0f;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& sl = inv.slots[i];
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item)) continue;
        if (const RangedDef* rd = ranged_for_item(sl.item)) {
            if (ranged_is_thrown(sl.item)) continue;
            if (!gun_loaded(inv, sl.item)) continue;
            const float score = ranged_dps(*rd);
            if (!bestIsGun || score > bestScore) {
                bestIdx = i; bestScore = score; bestIsGun = true;
            }
        } else if (const MeleeDef* md = melee_for_item(sl.item)) {
            if (bestIsGun) continue;
            if (static_cast<float>(md->dmg) > bestScore) {
                bestIdx = i; bestScore = static_cast<float>(md->dmg);
            }
        }
    }
    if (bestIdx >= 0)
        equip_hand(inv, eq, static_cast<std::uint8_t>(bestIdx), false);
    else
        unequip_slot(eq, hand_slot(false));

    int bestArm = -1;
    int bestSum = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& sl = inv.slots[i];
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item)) continue;
        const ItemDef& d = item_def(sl.item);
        if (d.equipRole != FormRole::Rigid) continue;
        int sum = 0;
        for (std::size_t ch = 0; ch < kItemResistChannels; ++ch) sum += d.resist[ch];
        if (sum > bestSum) { bestSum = sum; bestArm = i; }
    }
    if (bestArm >= 0)
        equip_item(inv, eq, static_cast<std::uint8_t>(bestArm));
    else
        unequip_slot(eq, kTorsoSlot);

    int bestThr = -1;
    float bestThrScore = 0.0f;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& sl = inv.slots[i];
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item)) continue;
        const RangedDef* rd = ranged_for_item(sl.item);
        if (!rd || !ranged_is_thrown(sl.item) || !ranged_is_explosive(*rd)) continue;
        const float sc = static_cast<float>(rd->dmg) + 1.0f;
        if (bestThr < 0 || sc > bestThrScore) {
            bestThr = i;
            bestThrScore = sc;
        }
    }
    if (bestThr >= 0)
        equip_hand(inv, eq, static_cast<std::uint8_t>(bestThr), true);
    else
        unequip_slot(eq, hand_slot(true));

    sync_armour(reg, pool, e);
}

struct FightSense {
    vec3 pos{0.0f, 0.0f, 0.0f};
    vec3 eye{0.0f, 0.0f, 0.0f};
    vec3 lookDir{1.0f, 0.0f, 0.0f};
    vec3 foePos{0.0f, 0.0f, 0.0f};
    vec3 foeEye{0.0f, 0.0f, 0.0f};
    vec3 friendlyAvoidDir{0.0f, 0.0f, 0.0f};
    float stateTimer = 0.0f;
    float meleeReach = 0.0f;
    float hpFrac = 1.0f;
    RoomId myZone = kNoRoom;
    std::uint8_t gunSockets = 0;
    std::uint8_t readyGunSockets = 0;
    std::uint8_t meleeSockets = 0;
    bool hasLook = false;
    bool reloading = false;
    bool rapidGunInBurst = false;
    bool losBlocked = false;
    bool friendlyBlockingFire = false;
};

bool should_backpedal(const BrainWords& words, std::uint32_t nowTick,
                      float dist2, float enterDist, float exitDist) {
    const bool committed = words.w[kResidentWordManeuver] == kModeBackpedal &&
                           words.w[kResidentWordManeuverUntil] > nowTick;
    const float limit = committed ? exitDist : enterDist;
    return dist2 <= limit * limit;
}

Target backpedal_target(const GravityFrame& gf, const vec3& toFoe,
                        BrainWords& words, std::uint32_t nowTick) {
    const vec3 back = steer_tangent(gf, -toFoe.x, -toFoe.y, -toFoe.z);
    const float bLen = length(back);
    if (bLen > 1e-4f) {
        words.w[kResidentWordManeuver] = kModeBackpedal;
        words.w[kResidentWordManeuverUntil] = nowTick + kManeuverCommitTicks;
        return target_dir(back * (1.0f / bLen), kWalkSpeedMps);
    }
    return target_hold();
}

void fight_claim(BrainCtx& c, Entity e, const Target& move, std::uint8_t trigger) {
    if (!steer_claim(c.reg, e, c.tick, SteerRank::Fight, move)) return;
    if (trigger != 0u) hand_trigger(c.reg, e, c.tick, trigger);
}

void fight_tactic(BrainCtx& c, BrainSelf& s, const FightSense& f) {
    Registry& reg = c.reg;
    const Entity e = s.e;
    BrainWords& words = s.words;
    const vec3 toFoe = wrap_delta3(f.pos, f.foePos, kWorldExtent);
    const std::uint32_t nowTick = static_cast<std::uint32_t>(c.tick);

    if (f.gunSockets != 0u) {
        const float dist2 = dot(toFoe, toFoe);
        const bool criticalHp = f.hpFrac < kLowHpFrac;
        if (f.readyGunSockets == 0u && f.reloading) {
            const float enterD = criticalHp ? kLowHpKiteEnter : kReloadRetreatEnter;
            const float exitD = criticalHp ? (kLowHpKiteEnter + 1.0f) : kReloadRetreatExit;
            Target reloadMove = target_hold();
            if (should_backpedal(words, nowTick, dist2, enterD, exitD))
                reloadMove = backpedal_target(c.gf, toFoe, words, nowTick);
            else
                words.w[kResidentWordManeuver] = kModeNone;
            fight_claim(c, e, reloadMove, 0u);
            return;
        }
        if (f.losBlocked) {
            words.w[kResidentWordManeuver] = kModeNone;
            Target walk = target_hold();
            const bool pursued = steer_pursue(reg, e, &c.zones, c.gf, c.ground, f.pos, toFoe,
                                              toFoe, kRunSpeedMps, SteerRank::Fight, walk);
            if (!pursued && steer_quit(reg, e, SteerRank::Fight, f.myZone)) return;
            fight_claim(c, e, walk, 0u);
            return;
        }
        const vec3 toFoeEye = wrap_delta3(f.eye, f.foeEye, kWorldExtent);
        const float eyeDist = length(toFoeEye);
        if (eyeDist > 0.35f) {
            if (f.friendlyBlockingFire ||
                (words.w[kResidentWordManeuver] == kModeSidestep &&
                 words.w[kResidentWordManeuverUntil] > nowTick)) {
                const bool haveSide = dot(f.friendlyAvoidDir, f.friendlyAvoidDir) > 1e-4f;
                if (f.friendlyBlockingFire && haveSide) {
                    words.w[kResidentWordManeuver] = kModeSidestep;
                    words.w[kResidentWordManeuverUntil] = nowTick + kManeuverCommitTicks;
                }
                fight_claim(c, e,
                            haveSide ? target_dir(f.friendlyAvoidDir, kWalkSpeedMps)
                                     : target_hold(),
                            0u);
                return;
            }
            if (f.hasLook &&
                !looking_at(f.lookDir, toFoeEye.x, toFoeEye.y, toFoeEye.z, kAimCosThreshold)) {
                fight_claim(c, e, target_hold(), 0u);
                return;
            }
        }
        if (f.stateTimer < kAimTelegraphSec) {
            Target prepMove = target_hold();
            if (criticalHp && should_backpedal(words, nowTick, dist2, kLowHpKiteEnter,
                                               kLowHpKiteEnter + 1.0f))
                prepMove = backpedal_target(c.gf, toFoe, words, nowTick);
            fight_claim(c, e, prepMove, 0u);
            return;
        }
        if (f.rapidGunInBurst) {
            const float enterD = criticalHp ? kLowHpKiteEnter : kBurstKiteEnter;
            const float exitD = criticalHp ? (kLowHpKiteEnter + 1.0f) : kBurstKiteExit;
            Target pauseMove = target_hold();
            if (should_backpedal(words, nowTick, dist2, enterD, exitD))
                pauseMove = backpedal_target(c.gf, toFoe, words, nowTick);
            else
                words.w[kResidentWordManeuver] = kModeNone;
            fight_claim(c, e, pauseMove, 0u);
            return;
        }
        words.w[kResidentWordManeuver] = kModeNone;
        fight_claim(c, e, target_hold(), f.readyGunSockets);
        return;
    }

    if (f.meleeSockets == 0u) return;

    if (dot(toFoe, toFoe) > f.meleeReach * f.meleeReach) {
        Target walk = target_hold();
        const bool pursued = steer_pursue(reg, e, &c.zones, c.gf, c.ground, f.pos, toFoe,
                                          toFoe, kRunSpeedMps, SteerRank::Fight, walk);
        if (!pursued && steer_quit(reg, e, SteerRank::Fight, f.myZone)) return;
        fight_claim(c, e, walk, 0u);
        return;
    }

    fight_claim(c, e, target_hold(), f.meleeSockets);
}

void fight(BrainCtx& c, BrainSelf& s) {
    Registry& reg = c.reg;
    NpcPool& pool = c.pool;
    const Entity e = s.e;
    const NpcId id = s.id;
    const std::uint64_t tick = c.tick;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    const Senses* sen = reg.try_get<const Senses>(e);
    const Aim* aim = reg.try_get<const Aim>(e);
    const Equipped* eqp = reg.try_get<const Equipped>(e);
    if (sen == nullptr || aim == nullptr || eqp == nullptr) return;
    const VerbId verb = s.claim.what.verb;
    if (verb >= kVerbCount || kVerbSteer[verb] != VerbSteer::Pursue) return;
    const Entity foe = sen->foe;
    if (foe == entt::null || !reg.valid(foe) || reg.any_of<Dead, Corpse>(foe)) return;
    if (stamp - aim->tick >= kAimFreshTicks) return;
    if (!pool.alive(id)) return;
    const Transform* ft = reg.try_get<const Transform>(foe);
    if (ft == nullptr || ft->layer != c.layer) return;

    const Inventory& inv = pool.inventory(id);
    const Equipped& eq = *eqp;
    const vec3 pos = reg.get<const Transform>(e).pos;

    FightSense f;
    const float stateTimer = word_f32(s.words, kResidentWordStateTimer);
    f.pos = pos;
    f.eye = body_eye_at(reg, e, pos, c.gf);
    f.foePos = ft->pos;
    f.foeEye = body_eye_at(reg, foe, ft->pos, c.gf);
    f.stateTimer = stateTimer;
    const float maxHp = static_cast<float>(pool.max_hp(id));
    f.hpFrac = maxHp > 0.0f ? giga::clamp01(static_cast<float>(pool.hp(id)) / maxHp) : 1.0f;
    f.myZone = zone_of_body(c.zones, cell_of_metres(pos.x), cell_of_metres(pos.y),
                            cell_of_metres(pos.z));
    if (const Look* lk = reg.try_get<const Look>(e)) {
        f.lookDir = lk->dir;
        f.hasLook = true;
    }

    const Acting* act = reg.try_get<const Acting>(e);
    for (int h = 0; h < 2; ++h) {
        const ItemId it = equipped_hand(inv, eq, h == 1);
        const HandVerb hv = hand_verb(it);
        if (hv == HandVerb::Shoot && gun_loaded(inv, it)) {
            f.gunSockets = static_cast<std::uint8_t>(f.gunSockets | (1u << h));
            const ActSlot hs = h == 1 ? ActSlot::HandR : ActSlot::HandL;
            if (act != nullptr && acting_what(*act, hs, tick) == kActReload) {
                f.reloading = true;
            } else {
                f.readyGunSockets = static_cast<std::uint8_t>(f.readyGunSockets | (1u << h));
                const RangedDef* rd = ranged_for_item(it);
                if (rd != nullptr && rd->cooldownMs <= 160u && stateTimer >= 0.28f) {
                    const float phase = std::fmod(stateTimer - 0.28f, 0.93f);
                    if (phase >= 0.55f) f.rapidGunInBurst = true;
                }
            }
        } else if (hv == HandVerb::Swing) {
            f.meleeSockets = static_cast<std::uint8_t>(f.meleeSockets | (1u << h));
            f.meleeReach = std::max(f.meleeReach, melee_reach(hand_melee(&inv, &eq, h == 1)));
        }
    }

    if (f.gunSockets != 0u) {
        const vec3 toFoeEye = wrap_delta3(f.eye, f.foeEye, kWorldExtent);
        const float eyeDist = length(toFoeEye);
        f.losBlocked = eyeDist > 0.25f && sight_blocked(c.grid, f.eye, f.eye + toFoeEye);
        if (!f.losBlocked && eyeDist > 0.35f) {
            const vec3 dirEye = toFoeEye * (1.0f / eyeDist);
            f.friendlyBlockingFire = friendly_in_line_of_fire(
                reg, pool, c.layer, e, id, foe, f.eye, dirEye, eyeDist, c.gf,
                f.friendlyAvoidDir);
        }
    }

    fight_tactic(c, s, f);
}

void patrol(BrainCtx& c, BrainSelf& s) {
    const ZoneNav& zones = c.zones;
    if (!zones.built()) return;
    Registry& reg = c.reg;
    const Entity e = s.e;
    const std::uint64_t tick = c.tick;
    const VerbId verb = s.claim.what.verb;
    if (verb >= kVerbCount || kVerbSteer[verb] != VerbSteer::ToZone) return;
    if (steer_claimed_by_stronger(reg, e, SteerRank::Patrol, tick)) return;
    const Transform& tr = reg.get<const Transform>(e);

    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    if (const Senses* sen = reg.try_get<const Senses>(e);
        sen != nullptr && sen->foe == entt::null &&
        sen->heardDb >= kAlarmNoiseDb &&
        stamp - sen->tick <= static_cast<std::uint32_t>(kPerceivePeriod)) {
        if (const Aim* aim = reg.try_get<const Aim>(e);
            aim != nullptr && stamp - aim->tick < kAimFreshTicks && finite3(aim->point)) {
            const vec3 toSound = wrap_delta3(tr.pos, aim->point, kWorldExtent);
            const float d2 = dot(toSound, toSound);
            Target inspect = target_hold();
            if (d2 > kInvestigateArriveRadius * kInvestigateArriveRadius) {
                (void)steer_pursue(reg, e, &zones, c.gf, c.ground, tr.pos, toSound, toSound,
                                   kErrandSpeed, SteerRank::Patrol, inspect);
            }
            steer_claim(reg, e, tick, SteerRank::Patrol, inspect);
            return;
        }
    }

    const int cx = wrap_macro(static_cast<int>(std::floor(tr.pos.x / kCellSize)));
    const int cy = wrap_macro(static_cast<int>(std::floor(tr.pos.y / kCellSize)));
    const int cz = wrap_macro(static_cast<int>(std::floor(tr.pos.z / kCellSize)));

    std::uint32_t& legWord = s.words.w[kResidentWordPatrolLeg];
    WordLeg plan = leg_of(legWord, zones);

    const RoomId myZone = zone_of_body(zones, cx, cy, cz);
    if (myZone == kNoRoom) return;

    if (plan.cooldown > 0) --plan.cooldown;

    const bool hadLeg = plan.zone != kNoRoom;
    if (!hadLeg || myZone == plan.zone) {
        if (plan.cooldown > 0) {
            legWord = leg_word(plan);
            return;
        }
        ++plan.hops;
        const RoomId pick =
            zone_pick_near(zones, myZone, hash3(identity_seed(s.id), plan.hops, kPatrolSalt),
                           zone_hops_for_metres(zones.part, kPatrolLegMetres));
        if (pick == kNoRoom) {
            plan.cooldown = kPatrolRepickCooldown;
            legWord = leg_word(plan);
            return;
        }
        plan.zone = pick;
    }
    legWord = leg_word(plan);

    const AABB* box = reg.try_get<const AABB>(e);
    const SteerStep st = steer_to_zone(
        zones, c.gf, c.ground, tr.pos, box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f},
        cx, cy, cz, myZone, plan.zone, steer_climbs(reg, e));
    if (st.fail == SteerFail::NoRoute || st.fail == SteerFail::Edge ||
        st.fail == SteerFail::StepUp || steer_stalled(reg, e, plan.zone)) {
        plan.zone = kNoRoom;
        plan.cooldown = kPatrolRepickCooldown;
        legWord = leg_word(plan);
        return;
    }
    steer_claim(reg, e, tick, SteerRank::Patrol,
                st.fail == SteerFail::NoBearing ? target_hold()
                                                : target_zone(plan.zone, kErrandSpeed));
}

// Накопитель i64: спрос (до 1000) × предложение i32 переполняет i32 уже одним слагаемым
std::int32_t dot_e3(const DemandE3 demand[kVerbCount], const std::int32_t* v) {
    std::int64_t acc = 0;
    for (std::size_t i = 0; i < kVerbCount; ++i)
        acc += static_cast<std::int64_t>(demand[i]) * static_cast<std::int64_t>(v[i]);
    return static_cast<std::int32_t>(acc / kDemandFull);
}

int cell_dist_l1(int ax, int ay, int az, int bx, int by, int bz) {
    return std::abs(wrap_delta(ax, bx, kMacroDim)) +
           std::abs(wrap_delta(ay, by, kMacroDim)) +
           std::abs(wrap_delta(az, bz, kMacroDim));
}

std::int32_t place_interest_adj(std::span<const std::int16_t, kVerbCount> decl,
                                std::span<const std::int32_t, kVerbCount> sup,
                                const DemandE3 demand[kVerbCount]) {
    std::int64_t acc = 0;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        const std::int64_t offer =
            static_cast<std::int64_t>(decl[v]) + static_cast<std::int64_t>(sup[v]);
        acc += static_cast<std::int64_t>(demand[v]) * offer;
    }
    return static_cast<std::int32_t>(acc / kDemandFull);
}

int place_target_cell(const FloorRooms& fr, RoomId id, int cx, int cy, int cz,
                      int& tx, int& ty, int& tz) {
    if (id == kNoRoom || id > fr.features.size()) return -1;
    const RoomFeature& f = fr.features[id - 1];
    if (f.boxCount == 0) return -1;
    const bool useAnchors =
        !fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size();
    int best = -1;
    for (std::uint32_t b = 0; b < f.boxCount; ++b) {
        const std::size_t bi = static_cast<std::size_t>(f.boxFirst) + b;
        if (bi >= fr.boxes.size()) break;
        int ox = 0, oy = 0, oz = 0;
        if (useAnchors) {
            const RoomTargetAnchor& anc = fr.boxAnchors[bi];
            if (!anc.valid) continue;
            ox = anc.cx;
            oy = anc.cy;
            oz = anc.cz;
        } else {
            const RoomBox& box = fr.boxes[bi];
            ox = wrap_macro(box.x + box.sx / 2);
            oy = wrap_macro(box.y + box.sy / 2);
            oz = wrap_macro(box.z + box.sz / 2);
        }
        const int d = cell_dist_l1(cx, cy, cz, ox, oy, oz);
        if (best < 0 || d < best) {
            best = d;
            tx = ox;
            ty = oy;
            tz = oz;
        }
    }
    return best;
}

int errand_target_cell(FloorRooms& fr, RoomId roomId, const ZoneNav& zones,
                       const MacroGrid& grid, const GravityField* gravity,
                       int cx, int cy, int cz, int& tx, int& ty, int& tz) {
    if (roomId == kNoRoom || roomId > fr.features.size()) return -1;
    const int fallback = place_target_cell(fr, roomId, cx, cy, cz, tx, ty, tz);
    const GravityRegime reg =
        gravity != nullptr ? gravity->regime : GravityRegime::NegZ;
    auto cell_ok = [&](int ox, int oy, int oz, bool needZone) {
        if (room_at(fr, ox, oy, oz) != roomId) return false;
        if (grid.mask(ox, oy, oz).full()) return false;
        if (!cell_standable_on_grid(grid, reg, ox, oy, oz)) return false;
        if (needZone && zones.part.built() && zones.part.cell(ox, oy, oz) != roomId)
            return false;
        return true;
    };
    const bool hasZones = zones.part.built();
    if (fallback >= 0 && cell_ok(tx, ty, tz, hasZones)) return fallback;

    const RoomFeature& rf = fr.features[roomId - 1];
    int bestDist = -1;
    int bx = tx, by = ty, bz = tz;
    std::size_t bestBi = fr.boxes.size();
    for (int pass = 0; pass < 2 && bestDist < 0; ++pass) {
        const bool needZone = (pass == 0);
        if (needZone && !hasZones) continue;
        for (std::uint32_t b = 0; b < rf.boxCount; ++b) {
            const std::size_t bi = static_cast<std::size_t>(rf.boxFirst) + b;
            if (bi >= fr.boxes.size()) break;
            const RoomBox& box = fr.boxes[bi];
            for (int dz = 0; dz < box.sz; ++dz)
                for (int dy = 0; dy < box.sy; ++dy)
                    for (int dx = 0; dx < box.sx; ++dx) {
                        const int ox = wrap_macro(box.x + dx);
                        const int oy = wrap_macro(box.y + dy);
                        const int oz = wrap_macro(box.z + dz);
                        if (!cell_ok(ox, oy, oz, needZone)) continue;
                        const int d = cell_dist_l1(cx, cy, cz, ox, oy, oz);
                        if (bestDist < 0 || d < bestDist) {
                            bestDist = d;
                            bx = ox;
                            by = oy;
                            bz = oz;
                            bestBi = bi;
                        }
                    }
        }
    }
    if (bestDist >= 0) {
        tx = bx;
        ty = by;
        tz = bz;
        if (!fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size() &&
            bestBi < fr.boxAnchors.size()) {
            RoomTargetAnchor& a = fr.boxAnchors[bestBi];
            a.cx = static_cast<std::uint8_t>(bx);
            a.cy = static_cast<std::uint8_t>(by);
            a.cz = static_cast<std::uint8_t>(bz);
            a.valid = 1u;
            const GravityFrame gf = regime_frame(reg);
            if (gf.pull) {
                const CellStep step = regime_down(reg);
                const SurfaceFace sf = surface_face_at(
                    grid, wrap_macro(bx + step.x), wrap_macro(by + step.y),
                    wrap_macro(bz + step.z), anchor_face_pack(gf.axis, gf.upSign));
                if (sf.columns > 0) a.support = anchor_from_surface(sf);
            }
        }
        return bestDist;
    }
    if (!fr.boxAnchors.empty() && fr.boxAnchors.size() == fr.boxes.size()) {
        for (std::uint32_t b = 0; b < rf.boxCount; ++b) {
            const std::size_t bi = static_cast<std::size_t>(rf.boxFirst) + b;
            if (bi >= fr.boxAnchors.size()) break;
            fr.boxAnchors[bi].valid = 0;
        }
    }
    return -1;
}

std::int32_t place_crowd_cost(const FloorRooms& fr, RoomId id, int cx, int cy, int cz) {
    if (id == kNoRoom || id > fr.records.size()) return 0;
    const std::uint16_t occ = room_occupants(fr, id);
    if (occ == 0) return 0;
    const bool isHere = room_at(fr, cx, cy, cz) == id;
    const std::uint32_t others =
        isHere ? static_cast<std::uint32_t>(occ - 1u) : static_cast<std::uint32_t>(occ);
    const std::uint32_t cap = fr.room_capacity(id);
    if (cap == 0 || others < cap) return 0;
    const std::uint32_t excess = (others - cap) + 1u;
    return static_cast<std::int32_t>(excess) * kRoomCrowdCostPerExtra;
}

std::int32_t place_cost(const FloorRooms& fr, RoomId id, int cx, int cy, int cz) {
    int tx = 0, ty = 0, tz = 0;
    const int cells = place_target_cell(fr, id, cx, cy, cz, tx, ty, tz);
    if (cells < 0) return 0;
    return cells * kPlacePathCostPerCell + place_crowd_cost(fr, id, cx, cy, cz);
}

RoomId place_pick(const FloorRooms& fr, const DemandE3 demand[kVerbCount],
                  int cx, int cy, int cz, const std::int32_t* carried) {
    RoomId room = kNoRoom;
    if (fr.empty() || fr.bins.empty() || fr.binCeil.empty()) return room;

    std::int32_t best = carried != nullptr ? dot_e3(demand, carried) : 0;
    std::int32_t bestCost = 0;
    const RoomId hereId = room_at(fr, cx, cy, cz);
    if (hereId != kNoRoom && hereId <= fr.features.size()) {
        const std::int32_t hereNet =
            place_interest_adj(fr.room_declared(hereId), fr.room_supply(hereId), demand) -
            place_crowd_cost(fr, hereId, cx, cy, cz);
        if (hereNet > 0) best += hereNet;
    }

    const std::int32_t top = dot_e3(demand, fr.maxOffer);
    if (top <= best) return room;

    const int bx = cx >> kRoomBinShift;
    const int by = cy >> kRoomBinShift;
    const int bz = cz >> kRoomBinShift;

    for (int r = 0; r <= kRoomBinDim / 2; ++r) {
        const std::int32_t lower =
            r > 1 ? static_cast<std::int32_t>(r - 1) * kRoomBinEdge : 0;
        if (top - lower <= best) break;

        for (int dz = -r; dz <= r; ++dz)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::abs(dx) != r && std::abs(dy) != r && std::abs(dz) != r)
                        continue;
                    const std::size_t bi = room_bin_index(bx + dx, by + dy, bz + dz);
                    const std::int32_t ceilBound =
                        dot_e3(demand, &fr.binCeil[bi * kVerbCount]);
                    if (ceilBound - lower <= best) continue;
                    for (const RoomId id : fr.bins[bi]) {
                        if (id == kNoRoom || id > fr.features.size()) continue;
                        if (!fr.boxAnchors.empty() &&
                            fr.boxAnchors.size() == fr.boxes.size()) {
                            int ax = 0, ay = 0, az = 0;
                            if (place_target_cell(fr, id, cx, cy, cz, ax, ay, az) < 0)
                                continue;
                        }
                        const std::int32_t cost = place_cost(fr, id, cx, cy, cz);
                        const std::int32_t score =
                            place_interest_adj(fr.room_declared(id), fr.room_supply(id),
                                               demand) -
                            cost;
                        const bool better =
                            score > best ||
                            (score == best && room != kNoRoom && cost < bestCost) ||
                            (score == best && room != kNoRoom && cost == bestCost &&
                             id < room);
                        if (!better) continue;
                        best = score;
                        bestCost = cost;
                        room = id;
                    }
                }
    }
    return room;
}

void errand(BrainCtx& c, BrainSelf& s) {
    const ZoneNav& zones = c.zones;
    FloorRooms& fr = c.rooms;
    if (!zones.built()) return;
    if (fr.roomAt.empty() || fr.empty()) return;
    Registry& reg = c.reg;
    NpcPool& pool = c.pool;
    const Entity e = s.e;
    const NpcId id = s.id;
    const std::uint64_t tick = c.tick;
    const double now = c.now;
    if (steer_claimed_by_stronger(reg, e, SteerRank::Errand, tick)) return;
    Claim& claim = s.claim;
    if (!errand_verb(claim.what.verb)) return;
    const Transform& tr = reg.get<const Transform>(e);
    BrainWords& words = s.words;

    const auto hold_still = [&] {
        steer_claim(reg, e, tick, SteerRank::Errand, target_hold());
    };
    RoomId room = claim_zone(claim);
    const auto set_room = [&](RoomId to) {
        room = to;
        claim_say(claim, claim.what.verb, to);
    };
    const auto set_next_pick = [&words](float at) {
        word_f32_set(words, kResidentWordNextPick, at);
    };

    const int cx = cell_of_metres(tr.pos.x);
    const int cy = cell_of_metres(tr.pos.y);
    const int cz = cell_of_metres(tr.pos.z);

    const std::uint32_t idSeed = identity_seed(id);
    const auto stagger = [&] {
        return static_cast<float>(
            now + static_cast<double>(kRethinkBaseSec) +
            static_cast<double>(rand01(channel_seed(idSeed, kPlaceRepickChannel))) *
                static_cast<double>(kRethinkSpreadSec));
    };

    bool goalValid = (room != kNoRoom && room <= fr.features.size());
    if (room != kNoRoom && !goalValid) set_room(kNoRoom);

    int tx = 0, ty = 0, tz = 0;
    if (room != kNoRoom && goalValid) {
        const bool haveTarget = errand_target_cell(fr, room, zones, c.grid, c.gravity,
                                                   cx, cy, cz, tx, ty, tz) >= 0;
        if (room_at(fr, cx, cy, cz) == room) {
            set_room(kNoRoom);
            set_next_pick(stagger());
            goalValid = false;
        } else if (!haveTarget) {
            room_occupant_add(fr, room, -1);
            set_room(kNoRoom);
            set_next_pick(stagger());
            return;
        }
    }

    if (room == kNoRoom) {
        if (serve_holding(reg, e, tick)) {
            hold_still();
            return;
        }
        if (now >= static_cast<double>(word_f32(words, kResidentWordNextPick))) {
            const Needs row = needs_row_for(pool, id);
            DemandE3 demand[kVerbCount];
            body_demand(row, static_cast<float>(pool.hp(id)),
                        static_cast<float>(pool.max_hp(id)), demand);
            std::int32_t carried[kVerbCount];
            carried_offer(pool.inventory(id), carried);
            const RoomId pick = place_pick(fr, demand, cx, cy, cz, carried);
            set_next_pick(stagger());
            if (pick != kNoRoom) {
                set_room(pick);
                goalValid = (room <= fr.features.size());
                if (pick != room_at(fr, cx, cy, cz)) room_occupant_add(fr, pick, +1);
            }
        }
        if (room == kNoRoom) {
            if (serve_begin(ServeCtx{reg, pool, fr, &c.bus, tick}, e, id, tr.pos, c.serve))
                hold_still();
            return;
        }
    }
    if (!goalValid) return;

    const RoomId myZone = zone_of_body(zones, cx, cy, cz);
    if (myZone == kNoRoom) return;
    const AABB* box = reg.try_get<const AABB>(e);
    const vec3 half = box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
    const SteerStep st = steer_to_zone(zones, c.gf, c.ground, tr.pos, half, cx, cy, cz,
                                       myZone, room, steer_climbs(reg, e));
    if (st.fail == SteerFail::NoRoute || st.fail == SteerFail::Edge ||
        st.fail == SteerFail::StepUp || steer_stalled(reg, e, room)) {
        if (room != room_at(fr, cx, cy, cz)) room_occupant_add(fr, room, -1);
        set_room(kNoRoom);
        set_next_pick(stagger());
        return;
    }
    if (st.fail == SteerFail::NoBearing) return;

    steer_claim(reg, e, tick, SteerRank::Errand, target_zone(room, kErrandSpeed));
}

void wander_walk(BrainCtx& c, Entity e, const Transform& tr, WordLeg& wt) {
    const ZoneNav& zones = c.zones;
    Registry& reg = c.reg;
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
                                     zone_hops_for_metres(zones.part, kWanderLegMetres));
            wt.cooldown = kRepathCooldown;
        }
        stop();
        return;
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
    steer_claim(reg, e, tick, SteerRank::Walk, target_zone(wt.zone, kWalkSpeedMps));
}

void wander(BrainCtx& c, BrainSelf& s) {
    if (!c.zones.built()) return;
    const Entity e = s.e;
    if (steer_claimed_by_stronger(c.reg, e, SteerRank::Walk, c.tick)) return;
    const std::uint32_t id = static_cast<std::uint32_t>(entt::to_integral(e));
    if (hash_u32(id) % kWanderPeriod != static_cast<std::uint32_t>(c.tick % kWanderPeriod))
        return;
    WordLeg wt = leg_of(s.words.w[kResidentWordWanderLeg], c.zones);
    wander_walk(c, e, c.reg.get<const Transform>(e), wt);
    s.words.w[kResidentWordWanderLeg] = leg_word(wt);
}

} // namespace

void resident_think(BrainCtx& c, BrainSelf& s) {
    if (!c.pool.valid(s.id)) return;
    sense(c, s);
    rethink(c, s);
    equip(c, s);
    fight(c, s);
    patrol(c, s);
    errand(c, s);
    wander(c, s);
}

} // namespace giga::game
