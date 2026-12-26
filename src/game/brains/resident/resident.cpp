#include "game/brains/resident/resident.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr std::uint8_t kAlarmNoiseDb = 85u;

enum Task : std::uint32_t {
    kTaskNone = 0,
    kTaskSleep,
    kTaskEat,
    kTaskDrink,
    kTaskRelief,
    kTaskWork,
    kTaskHeal,
    kTaskSocial,
    kTaskPatrol,
    kTaskWander,
    kTaskFight,
    kTaskFlee,
    kTaskCount
};

struct TaskRow {
    VerbId need;
    std::size_t weights;
    const char* channel;
};

constexpr TaskRow kTasks[kTaskCount] = {
    {kVerbNone, kBrainTasks, ""},
    {kVerbSleep, kBrainTaskSleep, "score:sleep"},
    {kVerbEat, kBrainTaskEat, "score:eat"},
    {kVerbDrink, kBrainTaskDrink, "score:drink"},
    {kVerbToilet, kBrainTaskRelief, "score:toilet"},
    {kVerbWork, kBrainTaskWork, "score:work"},
    {kVerbHeal, kBrainTaskHeal, "score:heal"},
    {kVerbSocial, kBrainTaskSocial, "score:social"},
    {kVerbNone, kBrainTaskPatrol, "score:patrol"},
    {kVerbNone, kBrainTaskWander, "score:wander"},
    {kVerbNone, kBrainTasks, "score:combat"},
    {kVerbNone, kBrainTasks, "score:flee"},
};

constexpr VerbId kNeedVerbs[] = {kVerbSleep, kVerbEat, kVerbDrink, kVerbToilet, kVerbHeal};

// 64 м — четверть тора: дальше место нужды не ищут, тело дойдёт до него прогулкой
constexpr float kPlaceSeekM = 64.0f;
constexpr int kPlaceTries = 3;

// 3 с при 125 Гц: столько мозг помнит клетку врага, которого перестал видеть
constexpr std::uint32_t kFoeMemoryTicks = static_cast<std::uint32_t>(kSimHz) * 3u;

struct Target {
    bool seen = false;
    vec3 bearing{0.0f, 0.0f, 0.0f};
    float dist = -1.0f;
};

Target target_of(const BrainSensed& sen) {
    if (sen.foe) return Target{true, sen.foeBearing, sen.foeDist};
    if (sen.debt > 0 && sen.hitAge <= kFoeMemoryTicks)
        return Target{true, sen.debtorBearing, sen.debtorDist};
    return Target{};
}

// FNV-1a 32
constexpr std::uint32_t kFnvPrime = 16777619u;
constexpr std::uint32_t kHashGolden = 0x9e3779b9u;

// 7 — отгружаемый порог FSM эталона, не дефолт 8: на 8 выбор расходится на границе гистерезиса
constexpr float kSwitchMargin = 7.0f;
constexpr float kRethinkBaseSec = 1.5f;
// + rand01*spread -> [1.5, 4.0]
constexpr float kRethinkSpreadSec = 2.5f;
constexpr float kSayEverySec = 20.0f;
constexpr float kStickBase = 5.0f;
constexpr float kStickCap = 7.0f;
constexpr float kStickPerSec = 0.18f;
constexpr const char* kRethinkChannel = "utility_rethink";
constexpr const char* kPlaceRepickChannel = "place_repick";

// "patr"
constexpr std::uint32_t kPatrolSalt = 0x70617472u;

// Нога — 45 с хода, а не число зон: размер зоны задаёт генератор модуля
constexpr float kPatrolLegSeconds = 45.0f;

// 64 тика при 125 Гц ≈ 0.5 с: отказ не виден в кадре, а тело после карва не стоит заметно
constexpr std::uint8_t kPatrolRepickCooldown = 64;

// 8 тиков при 125 Гц ≈ 16 решений в секунду: ходоку довольно, а цена — восьмая часть обхода
constexpr std::uint32_t kWanderPeriod = 8;

static_assert(kPerceivePeriod == static_cast<std::uint64_t>(kWanderPeriod),
              "perception and wander must share one stagger schedule");

// 15 с хода: на шаге жителя ≈ 45.9 м
constexpr float kWanderLegSeconds = 15.0f;

// 16 посещений по kWanderPeriod = 8 при 125 Гц ≈ 1 с
constexpr std::uint8_t kRepathCooldown = 16;

// 16 × 8 = 128 тиков ≈ 1 с: длиннее шага вреда среды (32), короче шага голода на пустых шкалах (525)
constexpr std::uint32_t kHarmQuietTicks = 16u * static_cast<std::uint32_t>(kPerceivePeriod);

// 250 тиков = 2 с при kSimHz 125; сдвиг по id — толпа не решает в один тик
constexpr std::uint64_t kEquipDecideTicks = 250;

constexpr float kReloadRetreatEnter = 2.4f;
constexpr float kReloadRetreatExit = 3.2f;
constexpr float kBurstKiteEnter = 3.0f;
constexpr float kBurstKiteExit = 4.0f;
constexpr float kLowHpKiteEnter = 6.0f;
constexpr float kLowHpFrac = 0.25f;
constexpr float kAimTelegraphSec = 0.28f;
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
    float healP = 0.0f;
    float toiletP = 0.0f;
    float drinkP = 0.0f;
    float eatP = 0.0f;
    float sleepP = 0.0f;

    std::uint32_t currentTask = kTaskNone;
    float stickinessAmount = 0.0f;

    float visibleHostiles = 0.0f;
    float threatDistance = -1.0f;
    bool strongerHostile = false;
    bool armed = false;
    bool foeKnown = false;
    float monster = 0.0f;
    float gunfire = 0.0f;
};

float stickiness_amount(float stateTimer) {
    const float grown = stateTimer * kStickPerSec;
    return kStickBase + (grown < kStickCap ? grown : kStickCap);
}

std::uint32_t select_task(const float scores[kTaskCount], std::uint32_t current) {
    std::uint32_t best = kTaskNone + 1u;
    for (std::uint32_t i = best + 1u; i < kTaskCount; ++i) {
        if (scores[i] > scores[best]) best = i;
    }
    if (current == kTaskNone || current >= kTaskCount) return best;
    if (best == current) return current;
    if (scores[best] > scores[current] + kSwitchMargin) return best;
    return current;
}

bool errand_task(std::uint32_t task) {
    return task != kTaskFlee && task != kTaskFight && task != kTaskPatrol;
}

void claim_task(Claim& claim, std::uint32_t task, RoomId zone) {
    if (task == kTaskFlee)
        claim_do(claim, kVerbGo, kNoRoom, 0);
    else if (task == kTaskFight)
        claim_do(claim, kVerbStrike, kNoRoom, 0);
    else if (task < kTaskCount && kTasks[task].need < kVerbCount)
        claim_do(claim, kTasks[task].need, zone, 0);
    else
        claim_do(claim, kVerbGo, zone, 1);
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

void score_tasks(const Perception& p, float out[kTaskCount]) {
    const BrainTraits& tr = brain_traits(p.brainId);

    for (std::size_t t = 0; t < kTaskCount; ++t) out[t] = -1.0f;

    const float threat = compute_threat_pressure(p);
    const float hpP = p.healP;
    const float toiletP = p.toiletP;
    const float drinkP = p.drinkP;
    const float eatP = p.eatP;
    const float sleepP = p.sleepP;
    const float urgent = std::max(std::max(std::max(toiletP, drinkP), std::max(eatP, sleepP)), hpP);

    const float vhp = giga::clamp01(p.visibleHostiles / 4.0f);
    const float ctp = p.threatDistance < 0.0f
                          ? 0.0f
                          : giga::clamp01((18.0f - p.threatDistance) / 18.0f);
    const bool stronger = p.strongerHostile;

    const auto stick = [&](std::uint32_t task) -> float {
        return p.currentTask == task ? p.stickinessAmount : 0.0f;
    };

    constexpr float kWorkDriveW = 18.0f;
    constexpr float kPatrolDutyW = 18.0f;
    const auto baseW = [&](std::uint32_t t) { return tr.task[kTasks[t].weights].base; };
    const auto urgentW = [&](std::uint32_t t) { return tr.task[kTasks[t].weights].urgent; };
    const auto threatW = [&](std::uint32_t t) { return tr.task[kTasks[t].weights].threat; };

    // без врага боя нет: оружие в руке само даёт бою очки, и вооружённый стоял бы в бою вечно
    if (p.foeKnown)
        out[kTaskFight] = clamp_score(
            vhp * 34.0f + ctp * 12.0f + (p.armed ? 18.0f : -16.0f) +
            tr.risk * 22.0f + tr.duty * 10.0f - hpP * 30.0f - tr.panic * 12.0f -
            (stronger ? 14.0f : 0.0f) + stick(kTaskFight));

    out[kTaskFlee] = clamp_score(
        vhp * 24.0f + threat * 42.0f + unitish(p.monster) * 24.0f +
        hpP * 32.0f + (stronger ? 18.0f : 0.0f) +
        (1.0f - tr.risk) * 15.0f + tr.panic * 18.0f +
        -(p.armed ? 5.0f : 0.0f) + stick(kTaskFlee));

    out[kTaskRelief] =
        clamp_score(toiletP * baseW(kTaskRelief) + stick(kTaskRelief) -
                    threatW(kTaskRelief) * threat);

    out[kTaskDrink] =
        clamp_score(drinkP * baseW(kTaskDrink) + stick(kTaskDrink) -
                    threatW(kTaskDrink) * threat);

    out[kTaskEat] = clamp_score(eatP * baseW(kTaskEat) + stick(kTaskEat) -
                                threatW(kTaskEat) * threat);

    out[kTaskSleep] = clamp_score(
        sleepP * baseW(kTaskSleep) + stick(kTaskSleep) - threatW(kTaskSleep) * threat);

    out[kTaskWork] = clamp_score(
        tr.duty * baseW(kTaskWork) + tr.driveWork * kWorkDriveW +
        stick(kTaskWork) - urgentW(kTaskWork) * urgent - threatW(kTaskWork) * threat);

    out[kTaskHeal] = clamp_score(
        hpP * baseW(kTaskHeal) +
        stick(kTaskHeal) - threatW(kTaskHeal) * threat);

    out[kTaskSocial] = clamp_score(
        tr.sociability * baseW(kTaskSocial) +
        stick(kTaskSocial) - urgentW(kTaskSocial) * urgent - threatW(kTaskSocial) * threat);

    out[kTaskPatrol] = clamp_score(
        tr.drivePatrol * baseW(kTaskPatrol) + tr.duty * kPatrolDutyW -
        threatW(kTaskPatrol) * threat +
        stick(kTaskPatrol) - urgentW(kTaskPatrol) * urgent);

    const float wanderJitter =
        jitter_signed(channel_seed(p.idSeed, "wander_score"), 3.0f);
    out[kTaskWander] = clamp_score(
        baseW(kTaskWander) + wanderJitter +
        stick(kTaskWander) - urgentW(kTaskWander) * urgent -
        threatW(kTaskWander) * threat);

    for (std::uint32_t t = kTaskNone + 1u; t < kTaskCount; ++t) {
        if (out[t] < 0.0f) continue;
        out[t] = clamp_score(
            out[t] + jitter_signed(channel_seed(p.idSeed, kTasks[t].channel), 2.5f));
    }
}

bool gun_ready(const BrainHand& h) {
    return h.verb == HandVerb::Shoot && (h.charge > 0 || h.spare);
}

bool bag_ready(const BrainBag& b) { return b.limit == 0 || b.charge > 0 || b.spare; }

bool bag_gun_ready(const BrainCtx& c, const BrainSelf& s) {
    bool loaded = false;
    float bestDps = 0.0f;
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag b = brain_bag(c, s, i);
        if (!item_valid(b.item) || b.count == 0) continue;
        const RangedDef* d = ranged_for_item(b.item);
        if (d == nullptr || ranged_is_thrown(b.item)) continue;
        const float dps = ranged_dps(*d);
        if (dps > bestDps || (dps == bestDps && bag_ready(b))) {
            bestDps = dps;
            loaded = bag_ready(b);
        }
    }
    return loaded;
}

bool bag_melee_ready(const BrainCtx& c, const BrainSelf& s) {
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag b = brain_bag(c, s, i);
        if (b.item == kInvalidItem || b.count == 0 || !bag_ready(b)) continue;
        const MeleeDef* md = melee_for_item(b.item);
        if (md == nullptr) continue;
        const float v = static_cast<float>(md->speedDmps);
        if (static_cast<float>(item_def(b.item).massG) * v * v > 0.0f) return true;
    }
    return false;
}

void sense(BrainCtx& c, BrainSelf& s) {
    const BrainSensed& sen = s.sensed;
    if (sen.age != 0u) return;
    const vec3 pos = s.body.pos;
    const float speed = s.body.speed;
    if (const Target t = target_of(sen); t.seen) {
        brain_aim(c, s, s.body.eye + t.bearing);
        const vec3 foeAt = wrap_pos(pos + t.bearing, kWorldExtent);
        s.words.w[kResidentWordFoeCell] =
            1u + static_cast<std::uint32_t>(macro_index(cell_of_metres(foeAt.x),
                                                        cell_of_metres(foeAt.y),
                                                        cell_of_metres(foeAt.z)));
        s.words.w[kResidentWordFoeTick] = s.tick;
        brain_go(c, s, SteerRank::Chase, go_toward(t.bearing, t.bearing, speed));
        return;
    }
    if (!sen.blind && sen.hitAge <= static_cast<std::uint32_t>(kPerceivePeriod)) {
        brain_aim(c, s, sen.hitFrom);
        return;
    }
    if (!(static_cast<float>(sen.heardDb) > kInvestigateDb)) return;
    const BrainGoing was = brain_going(c, s);
    const bool fleeing = was.rank == SteerRank::Flee &&
                         was.age <= static_cast<std::uint32_t>(kPerceivePeriod);
    if (!sen.blind && !fleeing && finite3(sen.heardAt)) brain_aim(c, s, sen.heardAt);
    if (sen.heardPathM <= kInvestigateArriveRadius) {
        brain_go(c, s, SteerRank::Noise, go_hold());
        return;
    }
    brain_go(c, s, SteerRank::Noise,
             go_toward(wrap_delta3(pos, sen.heardSource, kWorldExtent),
                       wrap_delta3(pos, sen.heardAt, kWorldExtent), speed));
}

void flee(BrainCtx& c, BrainSelf& s) {
    vec3 threat{0.0f, 0.0f, 0.0f};
    bool threatKnown = false;
    if (const std::uint32_t mem = s.words.w[kResidentWordFoeCell];
        mem != 0u && s.tick - s.words.w[kResidentWordFoeTick] <= kFoeMemoryTicks) {
        const std::uint32_t i = mem - 1u;
        const std::uint32_t d = static_cast<std::uint32_t>(kMacroDim);
        threat = vec3{(static_cast<float>(i % d) + 0.5f) * kCellSize,
                      (static_cast<float>((i / d) % d) + 0.5f) * kCellSize,
                      (static_cast<float>(i / (d * d)) + 0.5f) * kCellSize};
        threatKnown = true;
    } else if (vec3 aimed{0.0f, 0.0f, 0.0f};
               brain_aimed(c, s, kFoeMemoryTicks, aimed) && finite3(aimed)) {
        threat = aimed;
        threatKnown = true;
    }
    if (!threatKnown) return;

    brain_go(c, s, SteerRank::Flee, go_away(threat, s.body.run, identity_seed(s.id)));
}

void rethink(BrainCtx& c, BrainSelf& s) {
    Claim& claim = s.claim;
    BrainWords& words = s.words;
    const BrainSensed& sen = s.sensed;
    const double now = s.now;
    const std::uint32_t idSeed = identity_seed(s.id);

    const bool alarmHeard = sen.heardDb >= kAlarmNoiseDb &&
                            sen.age <= static_cast<std::uint32_t>(kPerceivePeriod * 2u);
    const std::uint32_t task = words.w[kResidentWordTask];
    bool wantReplan =
        now >= static_cast<double>(word_f32(words, kResidentWordNextDecision));
    if (!wantReplan && task != kTaskFight && task != kTaskFlee) {
        wantReplan = sen.foe || alarmHeard ||
                     sen.hitAge <= static_cast<std::uint32_t>(kPerceivePeriod * 2u);
    }
    if (wantReplan) {
        Perception p;
        p.idSeed = idSeed;
        p.brainId = s.brain;
        const BrainHand hand[2] = {brain_hand(c, s, false), brain_hand(c, s, true)};
        const bool selfRanged =
            gun_ready(hand[0]) || gun_ready(hand[1]) || bag_gun_ready(c, s);
        p.armed = selfRanged || bag_melee_ready(c, s);
        const Target t = target_of(sen);
        p.foeKnown = t.seen || (words.w[kResidentWordFoeCell] != 0u &&
                                s.tick - words.w[kResidentWordFoeTick] <= kFoeMemoryTicks);
        p.visibleHostiles = sen.foe ? static_cast<float>(sen.foes) : t.seen ? 1.0f : 0.0f;
        p.threatDistance = t.dist;
        if (sen.heardDb > 0u)
            p.gunfire = giga::clamp01((static_cast<float>(sen.heardDb) - kInvestigateDb) /
                                      (kPainDb - kInvestigateDb));
        if (sen.foe) {
            p.monster = sen.foeDread;
            p.strongerHostile = sen.foeTier > s.body.tier;
        } else if (alarmHeard) {
            if (vec3 aimed{0.0f, 0.0f, 0.0f};
                brain_aimed(c, s, static_cast<std::uint32_t>(kPerceivePeriod * 2u), aimed) &&
                finite3(aimed))
                p.threatDistance = length(wrap_delta3(s.body.pos, aimed, kWorldExtent));
        }
        p.currentTask = task;
        p.stickinessAmount =
            stickiness_amount(word_f32(words, kResidentWordStateTimer));

        p.healP = brain_need(c, s, kVerbHeal);
        p.toiletP = brain_need(c, s, kVerbToilet);
        p.drinkP = brain_need(c, s, kVerbDrink);
        p.eatP = brain_need(c, s, kVerbEat);
        p.sleepP = brain_need(c, s, kVerbSleep);
        float scores[kTaskCount];
        score_tasks(p, scores);

        const std::uint32_t next = select_task(scores, task);
        if (next != task) {
            words.w[kResidentWordTask] = next;
            claim_task(claim, next, errand_task(next) ? claim_zone(claim) : kNoRoom);
            word_f32_set(words, kResidentWordStateTimer, 0.0f);
        }
        word_f32_set(words, kResidentWordNextDecision, static_cast<float>(
            now + static_cast<double>(kRethinkBaseSec) +
            static_cast<double>(rand01(channel_seed(idSeed, kRethinkChannel))) *
                static_cast<double>(kRethinkSpreadSec)));
    }
    word_f32_set(words, kResidentWordStateTimer,
                 word_f32(words, kResidentWordStateTimer) + kSimDt);

    if (words.w[kResidentWordTask] != kTaskFlee) return;
    flee(c, s);
}

struct WordKit {
    std::uint8_t left = kBagNone;
    std::uint8_t body = kBagNone;
    std::uint8_t right = kBagNone;
    std::uint8_t decided = 0;
};
static_assert(sizeof(WordKit) == sizeof(std::uint32_t), "задуманный набор — одно слово памяти мозга");

inline constexpr std::uint8_t kKitDecided = 1;
inline constexpr std::uint8_t kKitWaits = 2;

bool bag_holds(const BrainCtx& c, const BrainSelf& s, std::uint8_t cell) {
    if (cell == kBagNone) return false;
    const BrainBag sl = brain_bag(c, s, cell);
    return sl.item != kInvalidItem && sl.count != 0;
}

// Одно деяние на тик, по гнезду за проход. Гнездо, чьё деяние исполнитель не взял (рука с ношей),
// мозг оставляет как есть до нового решения — иначе он просил бы вечно и не дрался
bool wear_kit(BrainCtx& c, BrainSelf& s, WordKit& kit) {
    if (!bag_holds(c, s, kit.left)) kit.left = kBagNone;
    if (!bag_holds(c, s, kit.body)) kit.body = kBagNone;
    if (!bag_holds(c, s, kit.right)) kit.right = kBagNone;
    struct Nest {
        std::uint8_t* want;
        std::uint8_t have;
        EquipSlot slot;
    };
    const bool armoured =
        kit.body != kBagNone && brain_bag(c, s, kit.body).worn == kTorsoSlot;
    const Nest nests[3] = {
        {&kit.left, brain_hand(c, s, false).cell, hand_slot(false)},
        {&kit.body, armoured ? kit.body : kBagNone, kTorsoSlot},
        {&kit.right, brain_hand(c, s, true).cell, hand_slot(true)},
    };
    for (std::uint8_t i = 0; i < 3; ++i) {
        const Nest& n = nests[i];
        if (*n.want == n.have) continue;
        const std::uint8_t waiting = static_cast<std::uint8_t>(kKitWaits + i);
        if (kit.decided == waiting) {
            *n.want = n.have;
            kit.decided = kKitDecided;
            continue;
        }
        claim_act(s.claim, deed_wear(*n.want, n.slot));
        kit.decided = waiting;
        return true;
    }
    kit.decided = kKitDecided;
    return false;
}

bool equip(BrainCtx& c, BrainSelf& s) {
    WordKit kit = std::bit_cast<WordKit>(s.words.w[kResidentWordKit]);
    const auto wear = [&] {
        const bool said = wear_kit(c, s, kit);
        s.words.w[kResidentWordKit] = std::bit_cast<std::uint32_t>(kit);
        return said;
    };
    const bool inCombat = s.words.w[kResidentWordTask] == kTaskFight;
    bool urgentEquip = kit.decided == 0;
    if (inCombat && !urgentEquip) {
        const BrainHand hand[2] = {brain_hand(c, s, false), brain_hand(c, s, true)};
        const bool emptyGun =
            (hand[0].verb == HandVerb::Shoot || hand[1].verb == HandVerb::Shoot) &&
            !(gun_ready(hand[0]) || gun_ready(hand[1]));
        const bool bareHand = hand[0].item == kInvalidItem;
        urgentEquip = emptyGun || (bareHand && bag_gun_ready(c, s));
    }
    if (!urgentEquip &&
        (static_cast<std::uint64_t>(s.tick) + s.id * 37ull) % kEquipDecideTicks != 0)
        return wear();

    int bestIdx = -1;
    bool bestIsGun = false;
    float bestScore = 0.0f;
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag sl = brain_bag(c, s, i);
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item)) continue;
        if (!bag_ready(sl)) continue;
        if (const RangedDef* rd = ranged_for_item(sl.item)) {
            if (ranged_is_thrown(sl.item)) continue;
            const float score = ranged_dps(*rd);
            if (!bestIsGun || score > bestScore) {
                bestIdx = i; bestScore = score; bestIsGun = true;
            }
        } else if (const MeleeDef* md = melee_for_item(sl.item)) {
            if (bestIsGun) continue;
            const float v = static_cast<float>(md->speedDmps);
            const float strike = static_cast<float>(item_def(sl.item).massG) * v * v;
            if (strike > bestScore) {
                bestIdx = i; bestScore = strike;
            }
        }
    }

    int bestArm = -1;
    int bestSum = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag sl = brain_bag(c, s, i);
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item)) continue;
        const ItemDef& d = item_def(sl.item);
        if (d.equipRole != FormRole::Rigid) continue;
        int sum = 0;
        for (std::size_t ch = 0; ch < kItemResistChannels; ++ch) sum += d.resist[ch];
        if (sum > bestSum) { bestSum = sum; bestArm = i; }
    }

    int bestThr = -1;
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag sl = brain_bag(c, s, i);
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item)) continue;
        const RangedDef* rd = ranged_for_item(sl.item);
        if (!rd || !ranged_is_thrown(sl.item) || !ranged_is_explosive(*rd)) continue;
        if (bestThr < 0) bestThr = i;
    }

    kit.left = bestIdx >= 0 ? static_cast<std::uint8_t>(bestIdx) : kBagNone;
    kit.body = bestArm >= 0 ? static_cast<std::uint8_t>(bestArm) : kBagNone;
    kit.right = bestThr >= 0 ? static_cast<std::uint8_t>(bestThr) : kBagNone;
    if (kit.decided == 0) kit.decided = kKitDecided;
    return wear();
}

struct FightSense {
    vec3 foePos{0.0f, 0.0f, 0.0f};
    vec3 foeEye{0.0f, 0.0f, 0.0f};
    vec3 friendlyAvoidDir{0.0f, 0.0f, 0.0f};
    float stateTimer = 0.0f;
    float meleeReach = 0.0f;
    std::uint8_t gunSockets = 0;
    std::uint8_t readyGunSockets = 0;
    std::uint8_t meleeSockets = 0;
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

void fight_claim(BrainCtx& c, BrainSelf& s, const BrainGo& move, std::uint8_t trigger) {
    if (!brain_go(c, s, SteerRank::Fight, move)) return;
    if (trigger != 0u) brain_hands(c, s, trigger);
}

void fight_maneuver(BrainCtx& c, BrainSelf& s, const vec3& dir, std::uint32_t mode) {
    if (brain_go(c, s, SteerRank::Fight, go_along(dir, s.body.speed))) {
        s.words.w[kResidentWordManeuver] = mode;
        s.words.w[kResidentWordManeuverUntil] = s.tick + kManeuverCommitTicks;
    } else {
        brain_go(c, s, SteerRank::Fight, go_hold());
    }
}

void fight_approach(BrainCtx& c, BrainSelf& s, const vec3& toFoe) {
    if (brain_go(c, s, SteerRank::Fight, go_toward(toFoe, toFoe, s.body.run))) return;
    if (going_quit(brain_going(c, s), SteerRank::Fight, s.body.zone)) return;
    brain_go(c, s, SteerRank::Fight, go_hold());
}

void fight_tactic(BrainCtx& c, BrainSelf& s, const FightSense& f) {
    BrainWords& words = s.words;
    const vec3 toFoe = wrap_delta3(s.body.pos, f.foePos, kWorldExtent);
    const std::uint32_t nowTick = s.tick;

    if (f.gunSockets != 0u) {
        const float dist2 = dot(toFoe, toFoe);
        const bool criticalHp = s.body.health < kLowHpFrac;
        if (f.readyGunSockets == 0u && f.reloading) {
            const float enterD = criticalHp ? kLowHpKiteEnter : kReloadRetreatEnter;
            const float exitD = criticalHp ? (kLowHpKiteEnter + 1.0f) : kReloadRetreatExit;
            if (should_backpedal(words, nowTick, dist2, enterD, exitD)) {
                fight_maneuver(c, s, toFoe * -1.0f, kModeBackpedal);
                return;
            }
            words.w[kResidentWordManeuver] = kModeNone;
            fight_claim(c, s, go_hold(), 0u);
            return;
        }
        if (f.losBlocked) {
            words.w[kResidentWordManeuver] = kModeNone;
            fight_approach(c, s, toFoe);
            return;
        }
        const vec3 toFoeEye = wrap_delta3(s.body.eye, f.foeEye, kWorldExtent);
        const float eyeDist = length(toFoeEye);
        if (eyeDist > 0.35f) {
            if (f.friendlyBlockingFire) {
                fight_maneuver(c, s, f.friendlyAvoidDir, kModeSidestep);
                return;
            }
            if (words.w[kResidentWordManeuver] == kModeSidestep &&
                words.w[kResidentWordManeuverUntil] > nowTick) {
                fight_claim(c, s, go_hold(), 0u);
                return;
            }
            // Пуля летит по центру конуса: ждать, пока он не ляжет в цель шириной с тело
            const float half = s.body.half.x;
            if (!brain_looking(c, s, toFoeEye, eyeDist / std::sqrt(eyeDist * eyeDist + half * half))) {
                fight_claim(c, s, go_hold(), 0u);
                return;
            }
        }
        if (f.stateTimer < kAimTelegraphSec) {
            if (criticalHp && should_backpedal(words, nowTick, dist2, kLowHpKiteEnter,
                                               kLowHpKiteEnter + 1.0f)) {
                fight_maneuver(c, s, toFoe * -1.0f, kModeBackpedal);
                return;
            }
            fight_claim(c, s, go_hold(), 0u);
            return;
        }
        if (f.rapidGunInBurst) {
            const float enterD = criticalHp ? kLowHpKiteEnter : kBurstKiteEnter;
            const float exitD = criticalHp ? (kLowHpKiteEnter + 1.0f) : kBurstKiteExit;
            if (should_backpedal(words, nowTick, dist2, enterD, exitD)) {
                fight_maneuver(c, s, toFoe * -1.0f, kModeBackpedal);
                return;
            }
            words.w[kResidentWordManeuver] = kModeNone;
            fight_claim(c, s, go_hold(), 0u);
            return;
        }
        words.w[kResidentWordManeuver] = kModeNone;
        fight_claim(c, s, go_hold(), f.readyGunSockets);
        return;
    }

    if (f.meleeSockets == 0u) return;

    if (dot(toFoe, toFoe) > f.meleeReach * f.meleeReach) {
        fight_approach(c, s, toFoe);
        return;
    }

    fight_claim(c, s, go_hold(), f.meleeSockets);
}

// Окно руки рвёт окно тела: вне боя вещь в руке пополняют, только когда тело не занято делом
void fill_hands(BrainCtx& c, BrainSelf& s) {
    if (s.claim.act.verb < kVerbCount) return;
    const std::uint32_t task = s.words.w[kResidentWordTask];
    const bool armed = task == kTaskFight || task == kTaskFlee;
    if (!armed && brain_serving(c, s) < kVerbCount) return;
    for (int h = 0; h < 2; ++h) {
        const BrainHand hand = brain_hand(c, s, h == 1);
        if (hand.busy || !hand.spare) continue;
        if (armed ? hand.charge != 0 : hand.charge >= hand.limit) continue;
        claim_act(s.claim, deed_fill(hand.cell));
        return;
    }
}

void fight(BrainCtx& c, BrainSelf& s) {
    const BrainSensed& sen = s.sensed;
    if (s.words.w[kResidentWordTask] != kTaskFight) return;
    const Target t = target_of(sen);
    if (!t.seen) return;
    vec3 aimed{0.0f, 0.0f, 0.0f};
    if (!brain_aimed(c, s, static_cast<std::uint32_t>(kPerceivePeriod) - 1u, aimed)) return;
    const BrainHand hand[2] = {brain_hand(c, s, false), brain_hand(c, s, true)};

    FightSense f;
    const float stateTimer = word_f32(s.words, kResidentWordStateTimer);
    f.foePos = s.body.pos + t.bearing;
    f.foeEye = aimed;
    f.stateTimer = stateTimer;

    for (int h = 0; h < 2; ++h) {
        if (gun_ready(hand[h])) {
            f.gunSockets = static_cast<std::uint8_t>(f.gunSockets | (1u << h));
            if (hand[h].reloading || hand[h].charge == 0) {
                f.reloading = true;
            } else {
                f.readyGunSockets = static_cast<std::uint8_t>(f.readyGunSockets | (1u << h));
                const RangedDef* rd = ranged_for_item(hand[h].item);
                if (rd != nullptr && rd->cooldownMs <= 160u && stateTimer >= 0.28f) {
                    const float phase = std::fmod(stateTimer - 0.28f, 0.93f);
                    if (phase >= 0.55f) f.rapidGunInBurst = true;
                }
            }
        } else if (hand[h].verb == HandVerb::Swing) {
            f.meleeSockets = static_cast<std::uint8_t>(f.meleeSockets | (1u << h));
            f.meleeReach = std::max(f.meleeReach, hand[h].reach);
        }
    }

    if (f.gunSockets != 0u) {
        const BrainLane lane =
            brain_lane(c, s, wrap_delta3(s.body.eye, f.foeEye, kWorldExtent));
        f.losBlocked = lane.what == Lane::Wall;
        f.friendlyBlockingFire = lane.what == Lane::Friend;
        f.friendlyAvoidDir = lane.aside;
    }

    fight_tactic(c, s, f);
}

void patrol(BrainCtx& c, BrainSelf& s) {
    if (!s.body.map) return;
    if (s.words.w[kResidentWordTask] != kTaskPatrol) return;
    const BrainGoing going = brain_going(c, s);
    const float speed = s.body.speed;

    const BrainSensed& sen = s.sensed;
    if (!sen.foe && sen.heardDb >= kAlarmNoiseDb &&
        sen.age <= static_cast<std::uint32_t>(kPerceivePeriod)) {
        if (vec3 aimed{0.0f, 0.0f, 0.0f};
            brain_aimed(c, s, static_cast<std::uint32_t>(kPerceivePeriod) - 1u, aimed) &&
            finite3(aimed)) {
            const vec3 toSound = wrap_delta3(s.body.pos, aimed, kWorldExtent);
            const float d2 = dot(toSound, toSound);
            if (d2 > kInvestigateArriveRadius * kInvestigateArriveRadius &&
                brain_go(c, s, SteerRank::Patrol, go_toward(toSound, toSound, speed)))
                return;
            brain_go(c, s, SteerRank::Patrol, go_hold());
            return;
        }
    }

    std::uint32_t& legWord = s.words.w[kResidentWordPatrolLeg];
    WordLeg plan = leg_of(legWord, s.body.zones);

    const RoomId myZone = s.body.zone;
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
            brain_zone_stroll(c, s, hash3(identity_seed(s.id), plan.hops, kPatrolSalt),
                              kPatrolLegSeconds * speed);
        if (pick == kNoRoom) {
            plan.cooldown = kPatrolRepickCooldown;
            legWord = leg_word(plan);
            return;
        }
        plan.zone = pick;
    }
    legWord = leg_word(plan);

    const SteerFail fail = brain_zone_reach(c, s, plan.zone);
    if (fail == SteerFail::NoRoute || fail == SteerFail::Edge || fail == SteerFail::StepUp ||
        going_stalled(going, plan.zone)) {
        plan.zone = kNoRoom;
        plan.cooldown = kPatrolRepickCooldown;
        legWord = leg_word(plan);
        return;
    }
    brain_go(c, s, SteerRank::Patrol,
             fail == SteerFail::NoBearing ? go_hold() : go_zone(plan.zone, speed));
}

struct Relief {
    float worth = 0.0f;
    VerbId verb = kVerbCount;
    std::uint8_t cell = kBagNone;
};

// Источник при себе — своя сумка; вредная вещь — последней
Relief relief_here(BrainCtx& c, BrainSelf& s, VerbId verb) {
    Relief out;
    out.verb = verb;
    const float need = brain_need(c, s, verb);
    if (!(need > 0.0f)) return out;
    BrainBag best;
    std::int16_t gives = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag b = brain_bag(c, s, i);
        if (b.item == kInvalidItem || b.count == 0) continue;
        const std::int16_t g = item_verbs(b.item)[verb];
        if (g <= 0) continue;
        if (best.item != kInvalidItem &&
            (b.hurts != best.hurts ? b.hurts : g != gives ? g < gives : b.item >= best.item))
            continue;
        best = b;
        gives = g;
        out.cell = static_cast<std::uint8_t>(i);
    }
    if (out.cell != kBagNone) out.worth = need * static_cast<float>(gives);
    return out;
}

struct Spot {
    BrainNear at;
    std::uint32_t row = 0;
};

// Ближайший достижимый навес, чья строка даёт нужду: по одной выборке на строку таблицы навесов
Spot place_for(BrainCtx& c, BrainSelf& s, VerbId verb) {
    Spot best;
    for (std::uint32_t r = 0; r < kInteractCount; ++r) {
        if (kInteractVerbs[r][verb] <= 0) continue;
        BrainNear near[kPlaceTries];
        const int n = brain_near(c, s, static_cast<InteractId>(r), kPlaceSeekM, near, kPlaceTries);
        for (int i = 0; i < n; ++i) {
            if (best.at.dist >= 0.0f && near[i].dist >= best.at.dist) break;
            if (near[i].zone == kNoRoom) continue;
            if (near[i].zone != s.body.zone &&
                brain_zone_reach(c, s, near[i].zone) == SteerFail::NoRoute)
                continue;
            best = Spot{near[i], r};
            break;
        }
    }
    return best;
}

// Голод точит здоровье, не срывая занятия: сорвал вред, только если с убылью пропало и занятие
bool harmed(const BrainCtx& c, BrainSelf& s) {
    BrainWords& words = s.words;
    const float was = word_f32(words, kResidentWordServeHealth);
    if (!(was > 0.0f)) return false;
    const bool serving = brain_serving(c, s) < kVerbCount;
    if (!serving && s.body.health < was)
        words.w[kResidentWordQuietUntil] = s.tick + kHarmQuietTicks;
    const bool waits = !serving && s.tick < words.w[kResidentWordQuietUntil];
    word_f32_set(words, kResidentWordServeHealth, serving || waits ? s.body.health : 0.0f);
    return waits;
}

void errand(BrainCtx& c, BrainSelf& s, bool hurt) {
    if (!s.body.map) return;
    const BrainGoing going = brain_going(c, s);
    Claim& claim = s.claim;
    BrainWords& words = s.words;
    const std::uint32_t task = words.w[kResidentWordTask];
    if (!errand_task(task)) return;
    const VerbId mine = task < kTaskCount ? kTasks[task].need : kVerbNone;
    const double now = s.now;

    const auto hold_still = [&] { brain_go(c, s, SteerRank::Errand, go_hold()); };
    const auto set_next_pick = [&words](float at) {
        word_f32_set(words, kResidentWordNextPick, at);
    };

    const std::uint32_t idSeed = identity_seed(s.id);
    const auto stagger = [&] {
        return static_cast<float>(
            now + static_cast<double>(kRethinkBaseSec) +
            static_cast<double>(rand01(channel_seed(idSeed, kPlaceRepickChannel))) *
                static_cast<double>(kRethinkSpreadSec));
    };
    const auto drop_place = [&] {
        claim_task(claim, task, kNoRoom);
        words.w[kResidentWordPlaceRow] = 0u;
        set_next_pick(stagger());
    };

    const RoomId zone = claim_zone(claim);
    const std::uint32_t placeRow = words.w[kResidentWordPlaceRow];
    if (zone != kNoRoom && (placeRow == 0u || placeRow > kInteractCount || zone > s.body.zones)) {
        drop_place();
        return;
    }

    if (zone == kNoRoom) {
        // занятие бросают только ради нужды острее: долгий сон у бедного места не должен пережить жажду
        const VerbId busy = brain_serving(c, s);
        if (busy < kVerbCount &&
            (busy == mine || !(brain_need(c, s, mine) > brain_need(c, s, busy)))) {
            hold_still();
            return;
        }
        // без «стоять»: тело уводит прогулка этого же тика, иначе оно ждало бы тишины под вредом
        if (hurt) return;
        Relief here;
        VerbId sharp = kVerbCount;
        float sharpNeed = 0.0f;
        bool meant = false;
        for (const VerbId v : kNeedVerbs) {
            const float need = brain_need(c, s, v);
            if (!(need > 0.0f)) continue;
            // Намерение-нужда первым: и вещь при себе, и место под него; прочее — по выгоде
            const bool own = v == mine;
            if (own || (!meant && need > sharpNeed)) {
                sharpNeed = need;
                sharp = v;
            }
            const Relief r = relief_here(c, s, v);
            if (r.worth > 0.0f && (own || (!meant && r.worth > here.worth))) here = r;
            meant = meant || own;
        }
        // занятое тело меняет занятие только на заявленную нужду: иначе две нужды сменяют друг друга по кругу
        if (busy < kVerbCount && here.verb != mine) here = Relief{};
        if (here.worth > 0.0f) {
            // Деяние тика одно: пока его место занято сменой вещи, нужда ждёт следующего тика
            if (s.claim.act.verb < kVerbCount) return;
            claim_act(claim, deed_serve(here.verb, here.cell));
            word_f32_set(words, kResidentWordServeHealth, s.body.health);
            hold_still();
            return;
        }
        if (sharp < kVerbCount &&
            now >= static_cast<double>(word_f32(words, kResidentWordNextPick))) {
            set_next_pick(stagger());
            const Spot spot = place_for(c, s, sharp);
            if (spot.at.dist >= 0.0f) {
                claim_task(claim, task, spot.at.zone);
                words.w[kResidentWordPlaceRow] = spot.row + 1u;
                return;
            }
        }
        // идти некуда — занятие остаётся: без «стоять» его сорвала бы прогулка этого же тика
        if (busy < kVerbCount) hold_still();
        return;
    }

    if (s.body.zone == kNoRoom) return;
    if (s.body.zone != zone) {
        const SteerFail fail = brain_zone_reach(c, s, zone);
        if (fail == SteerFail::NoRoute || fail == SteerFail::Edge || fail == SteerFail::StepUp ||
            going_stalled(going, zone)) {
            drop_place();
            return;
        }
        if (fail == SteerFail::NoBearing) return;
        brain_go(c, s, SteerRank::Errand, go_zone(zone, s.body.speed));
        return;
    }

    BrainNear near;
    if (brain_near(c, s, static_cast<InteractId>(placeRow - 1u), kPlaceSeekM, &near, 1) == 0) {
        drop_place();
        return;
    }
    if (near.dist > s.body.reach) {
        if (!brain_go(c, s, SteerRank::Errand, go_toward(near.to, near.to, s.body.speed)))
            drop_place();
        return;
    }
    VerbId serve = kVerbCount;
    float worth = 0.0f;
    for (const VerbId v : kNeedVerbs) {
        const float w =
            brain_need(c, s, v) * static_cast<float>(kInteractVerbs[placeRow - 1u][v]);
        if (w > worth) {
            worth = w;
            serve = v;
        }
    }
    // отказ двери мозг не читает: место сброшено, новый выбор — через срок перевыбора
    drop_place();
    if (serve >= kVerbCount || s.claim.act.verb < kVerbCount) return;
    claim_act(claim, deed_serve_at(serve, near.object));
    word_f32_set(words, kResidentWordServeHealth, s.body.health);
    hold_still();
}

void wander_walk(BrainCtx& c, BrainSelf& s, const BrainGoing& going, WordLeg& wt) {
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
            wt.zone = brain_zone_stroll(c, s, hash_u32(s.lot ^ s.tick),
                                        kWanderLegSeconds * s.body.speed);
            wt.cooldown = kRepathCooldown;
        }
        stop();
        return;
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
    brain_go(c, s, SteerRank::Walk, go_zone(wt.zone, s.body.speed));
}

void wander(BrainCtx& c, BrainSelf& s) {
    if (!s.body.map) return;
    const BrainGoing going = brain_going(c, s);
    if (going.live) return;
    if (hash_u32(s.lot) % kWanderPeriod != s.tick % kWanderPeriod) return;
    WordLeg wt = leg_of(s.words.w[kResidentWordWanderLeg], s.body.zones);
    wander_walk(c, s, going, wt);
    s.words.w[kResidentWordWanderLeg] = leg_word(wt);
}

void say(BrainSelf& s, const Claim& was) {
    if (s.claim.what == was.what || s.claim.what.verb >= kVerbCount ||
        was.what.verb >= kVerbCount)
        return;
    if (s.now < static_cast<double>(word_f32(s.words, kResidentWordNextSay))) return;
    claim_utter(s.claim, s.claim.what);
    word_f32_set(s.words, kResidentWordNextSay,
                 static_cast<float>(s.now + static_cast<double>(kSayEverySec)));
}

}

void resident_think(BrainCtx& c, BrainSelf& s) {
    if (s.id == kInvalidNpc) return;
    if (s.claim.what.verb >= kVerbCount) {
        s.words.w[kResidentWordPatrolLeg] = leg_word(WordLeg{});
        s.words.w[kResidentWordWanderLeg] = leg_word(WordLeg{});
        s.words.w[kResidentWordKit] = 0u;
        s.words.w[kResidentWordTask] = kTaskNone;
        s.words.w[kResidentWordPlaceRow] = 0u;
        word_f32_set(s.words, kResidentWordNextDecision, 0.0f);
        word_f32_set(s.words, kResidentWordServeHealth, 0.0f);
    }
    const Claim was = s.claim;
    sense(c, s);
    rethink(c, s);
    // Тик, в котором руки меняют вещь, бой пропускает: спуск решён по прежней руке
    if (!equip(c, s)) {
        fill_hands(c, s);
        fight(c, s);
    }
    patrol(c, s);
    errand(c, s, harmed(c, s));
    wander(c, s);
    say(s, was);
}

}
