#include "game/ai.h"
#include <algorithm>

#include <cmath>
#include <vector>

#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/guide.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/combat.h"
#include "game/equip.h"
#include "game/investigate.h"
#include "game/noise.h"
#include "game/patrol.h"
#include "game/perceive.h"
#include "game/ranged_pick.h"
#include "game/rpg.h"
#include "game/verb_table.h"
#include "game/zone_nav.h"
#include "game/weapon_table.h"
#include "sim/diffusion.h"
#include "world/field.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr std::uint8_t kAlarmNoiseDb = 85u;

inline bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// clampScore: NaN -> 0, else clamp to [0, 100].
inline float clamp_score(float s) {
    if (s != s) return 0.0f; // NaN
    return s < 0.0f ? 0.0f : (s > 100.0f ? 100.0f : s);
}

// Normalise a heterogeneous "unit-ish" input to [0,1] by magnitude band:
// <=1 already unit, <=100 percent, else byte.
inline float unitish(float v) {
    if (v != v) return 0.0f; // NaN
    const float a = v < 0.0f ? -v : v;
    if (a <= 1.0f) return giga::clamp01(v);
    if (a <= 100.0f) return giga::clamp01(v / 100.0f);
    return giga::clamp01(v / 255.0f);
}

// максимум, а не сумма: память не досчитывает поверх живого поля той же силы
inline float compute_threat_pressure(const Perception& p) {
    float m = unitish(p.danger);
    m = std::max(m, unitish(p.monster));
    m = std::max(m, unitish(p.gunfire) * 0.75f);
    m = std::max(m, unitish(p.rememberedThreat) * kMemThreatWeight);
    m = std::max(m, giga::clamp01(p.visibleHostiles / 3.0f) * 0.85f);
    m = std::max(m, p.threatDistance < 0.0f
                    ? 0.0f
                    : giga::clamp01((16.0f - p.threatDistance) / 16.0f));
    return giga::clamp01(m);
}

// Решения памяти ключуются VerbId (data/verbs.csv): факт несёт СВОЙ глагол.

// Оценка боевой силы жителя по доле HP, вооружённости и шву capability.
float npc_combat_power(const Registry& reg, Entity ent, float hp, float maxHp,
                       bool hasRanged, bool hasMelee) noexcept {
    const float hp01 = maxHp > 0.0f ? giga::clamp01(hp / maxHp) : 0.0f;
    const float weaponFactor = hasRanged ? 1.6f : (hasMelee ? 1.2f : 0.6f);
    const float cap = capability(reg.try_get<const RpgStats>(ent), kVerbStrike);
    return hp01 * weaponFactor * cap;
}

// Оценка боевой силы воспринимаемого врага (NPC или моб).
float foe_combat_power(const Registry& reg, NpcPool& pool, Entity foeEnt) noexcept {
    if (const NpcRef* nr = reg.try_get<const NpcRef>(foeEnt)) {
        if (!pool.valid(nr->id) || !pool.alive(nr->id)) return 0.0f;
        const Equipped* feq = reg.try_get<const Equipped>(foeEnt);
        const Inventory& finv = pool.inventory(nr->id);
        return npc_combat_power(reg, foeEnt,
                                static_cast<float>(pool.hp(nr->id)),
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

} // namespace

void score_verbs(const Perception& p, const Needs& needs,
                 float out[kVerbCount]) {
    const BrainTraits& tr = brain_traits(p.brainId);

    // Деяния и плановые дела — не выбор мозга: не выбираются, дрожжа нет.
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

    const auto local = [&](std::uint8_t intent) -> float {
        return p.localScore[intent];
    };
    const auto tpen = [&](std::uint8_t intent) -> float {
        return p.targetPenalty[intent];
    };
    const auto stick = [&](std::uint8_t intent) -> float {
        return p.currentVerb == intent ? p.stickinessAmount : 0.0f;
    };

    // Веса девяти нужд — колонки verbs.csv (base/urgent/threat), литералы
    // прежнего кода: порядок слагаемых сохранён дословно — золотой дамп байт-в-байт.
    constexpr float kWorkDriveW = 18.0f;  // work: drive_work прежних черт
    constexpr float kPatrolDutyW = 18.0f; // patrol: duty прежних черт
    const auto baseW = [](VerbId v) { return static_cast<float>(kVerbBaseW[v]); };
    const auto urgentW = [](VerbId v) { return static_cast<float>(kVerbUrgentW[v]); };
    const auto threatW = [](VerbId v) { return static_cast<float>(kVerbThreatW[v]); };

    out[kVerbSafety] = clamp_score(
        threat * 44.0f +
        local(kVerbSafety) + stick(kVerbSafety) - tpen(kVerbSafety));

    out[kVerbCombat] = clamp_score(
        vhp * 34.0f + ctp * 12.0f + (p.armed ? 18.0f : -16.0f) +
        tr.risk * 22.0f + tr.duty * 10.0f - hpP * 30.0f - tr.panic * 12.0f -
        (stronger ? 14.0f : 0.0f) + local(kVerbCombat) + stick(kVerbCombat) -
        tpen(kVerbCombat));

    out[kVerbFlee] = clamp_score(
        vhp * 24.0f + threat * 42.0f + unitish(p.monster) * 24.0f +
        hpP * 32.0f + (stronger ? 18.0f : 0.0f) +
        (1.0f - tr.risk) * 15.0f + tr.panic * 18.0f +
        -(p.armed ? 5.0f : 0.0f) +
        local(kVerbFlee) + stick(kVerbFlee) - tpen(kVerbFlee));

    out[kVerbToilet] =
        clamp_score(toiletP * baseW(kVerbToilet) + local(kVerbToilet) +
                    stick(kVerbToilet) - threatW(kVerbToilet) * threat -
                    tpen(kVerbToilet));

    out[kVerbDrink] =
        clamp_score(drinkP * baseW(kVerbDrink) + local(kVerbDrink) +
                    stick(kVerbDrink) - threatW(kVerbDrink) * threat -
                    tpen(kVerbDrink));

    out[kVerbEat] = clamp_score(eatP * baseW(kVerbEat) + local(kVerbEat) +
                                 stick(kVerbEat) - threatW(kVerbEat) * threat -
                                 tpen(kVerbEat));

    out[kVerbSleep] = clamp_score(
        sleepP * baseW(kVerbSleep) +
        local(kVerbSleep) + stick(kVerbSleep) - threatW(kVerbSleep) * threat -
        tpen(kVerbSleep));

    out[kVerbWork] = clamp_score(
        tr.duty * baseW(kVerbWork) + tr.driveWork * kWorkDriveW +
        local(kVerbWork) +
        stick(kVerbWork) - urgentW(kVerbWork) * urgent - threatW(kVerbWork) * threat -
        tpen(kVerbWork));

    out[kVerbHeal] = clamp_score(
        hpP * baseW(kVerbHeal) /* + occupation heal-idle bonus (0: no occupations) */ +
        local(kVerbHeal) + stick(kVerbHeal) - threatW(kVerbHeal) * threat -
        tpen(kVerbHeal));

    out[kVerbSocial] = clamp_score(
        tr.sociability * baseW(kVerbSocial) + local(kVerbSocial) +
        stick(kVerbSocial) - urgentW(kVerbSocial) * urgent - threatW(kVerbSocial) * threat -
        tpen(kVerbSocial));

    out[kVerbPatrol] = clamp_score(
        tr.drivePatrol * baseW(kVerbPatrol) + tr.duty * kPatrolDutyW -
        threatW(kVerbPatrol) * threat + // угроза питает: threat_w = -10 в CSV
        local(kVerbPatrol) + stick(kVerbPatrol) - urgentW(kVerbPatrol) * urgent -
        tpen(kVerbPatrol));

    // wander carries its own internal signed jitter (channel "wander_score",
    // amp 3) on top of the shared body.
    const float wanderJitter =
        jitter_signed(channel_seed(p.idSeed, "wander_score"), 3.0f);
    out[kVerbWander] = clamp_score(
        baseW(kVerbWander) + wanderJitter +
        local(kVerbWander) + stick(kVerbWander) - urgentW(kVerbWander) * urgent -
        threatW(kVerbWander) * threat - tpen(kVerbWander));

    // Дрожж канала "score:<id>" — только решающим глаголам: имена каналов не фиксируются.
    for (std::size_t d = 0; d < kDecisionVerbCount; ++d) {
        const VerbId v = kDecisionVerbs[d];
        out[v] = clamp_score(
            out[v] +
            jitter_signed(channel_seed(p.idSeed, kVerbScoreChannel[v]), 2.5f));
    }
}

std::uint8_t select_verb_raw(const float scores[kVerbCount]) {
    std::uint8_t best = 0;
    for (std::uint8_t i = 1; i < kVerbCount; ++i) {
        if (scores[i] > scores[best]) best = i; // strict > => ties favour lower i
    }
    return best;
}

std::uint8_t select_verb(const float scores[kVerbCount],
                         std::uint8_t current) {
    const std::uint8_t best = select_verb_raw(scores);
    if (current >= kVerbCount) return best; // no valid current (kVerbNone)
    if (best == current) return current;
    if (scores[best] > scores[current] + kSwitchMargin) return best;
    return current;
}

void AiMemory::ensure(NpcId id) {
    if (id < rows_.size()) return;
    std::size_t want = rows_.empty() ? static_cast<std::size_t>(kMemChunk)
                                     : rows_.size() * 2;
    while (want <= static_cast<std::size_t>(id)) want *= 2;
    if (want > static_cast<std::size_t>(kNpcPoolSize))
        want = static_cast<std::size_t>(kNpcPoolSize);
    rows_.resize(want); // MemoryRow default-constructs to all-FactNone == empty
}

bool AiMemory::remember(NpcId id, std::uint8_t kind, std::uint32_t payload,
                        float strength01, double now) {
    if (kind == FactNone || kind >= kFactKindCount) return false;
    if (id >= kNpcPoolSize) return false; // the column can never cover it
    ensure(id);

    MemoryRow& row = rows_[id];
    const float t = static_cast<float>(now);
    const std::uint32_t pay = payload & kMemPayloadMask;

    for (int i = 0; i < kMemSlots; ++i) {
        MemoryTrace& s = row.slot[i];
        if (s.kind() != kind || s.payload() != pay) continue;
        if (t - s.seenAt >= mem_ttl_sec(kind)) continue; // dead; stage 2 reuses it
        const float have = s.strength();
        s = mem_trace(kind, pay, have > strength01 ? have : strength01, t);
        ++coalesced_;
        return true;
    }

    for (int i = 0; i < kMemSlots; ++i) {
        MemoryTrace& s = row.slot[i];
        const std::uint8_t k = s.kind();
        if (k != FactNone && t - s.seenAt < mem_ttl_sec(k)) continue;
        s = mem_trace(kind, pay, strength01, t);
        ++writes_;
        return true;
    }

    int victim = 0;
    float worst = 1e30f;
    for (int i = 0; i < kMemSlots; ++i) {
        const MemoryTrace& s = row.slot[i];
        const float rank =
            s.strength() * 100.0f + mem_freshness(t - s.seenAt);
        if (rank < worst) {
            worst = rank;
            victim = i;
        }
    }
    row.slot[victim] = mem_trace(kind, pay, strength01, t);
    ++writes_;
    ++evictions_;
    return true;
}

std::uint32_t AiMemory::live_traces(NpcId id, double now) const {
    const MemoryRow& r = row(id);
    const float t = static_cast<float>(now);
    std::uint32_t n = 0;
    for (int i = 0; i < kMemSlots; ++i) {
        const std::uint8_t k = r.slot[i].kind();
        if (k == FactNone) continue;
        if (t - r.slot[i].seenAt >= mem_ttl_sec(k)) continue;
        ++n;
    }
    return n;
}

void AiMemory::forget(NpcId id) {
    if (id >= rows_.size()) return;
    rows_[id] = MemoryRow{};
}

bool ai_remember_cell(AiMemory& mem, NpcId id, std::uint8_t kind, int cx, int cy,
                      int cz, float strength01, double now) {
    if (fact_is_actor(kind)) return false;
    return mem.remember(
        id, kind,
        mem_pack_cell(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)),
        strength01, now);
}

MemoryRecall ai_recall(const AiMemory& mem, NpcId id, int cx, int cy, int cz,
                       double now) {
    MemoryRecall out;
    const MemoryRow& r = mem.row(id);
    const float t = static_cast<float>(now);
    float sumX = 0.0f;
    float sumY = 0.0f;

    for (int i = 0; i < kMemSlots; ++i) {
        const MemoryTrace& s = r.slot[i];
        const std::uint8_t kind = s.kind();
        if (kind == FactNone) continue;
        if (kind >= kFactKindCount) continue;
        const float age = t - s.seenAt;
        if (age >= mem_ttl_sec(kind)) continue; // expired: invisible, not deleted
        ++out.live;

        const float str = s.strength();
        // 1 when just seen, 0 at the TTL. The reference's freshness curve,
        // renormalised to a multiplier.
        const float fresh = mem_freshness(age) / kMemFreshnessMax;

        if (fact_is_actor(kind)) {
            const float w = str * fresh;
            const VerbId actor = fact_verb(kind);
            if (actor == kVerbCombat) { // бывший MemFoe: обида называет врага
                if (w > out.grudge) {
                    out.grudge = w;
                    out.foe = s.payload();
                }
            } else if (w > out.siteStrength[actor]) { // бывший MemAlly (social)
                out.siteStrength[actor] = w;
                out.siteDistCells[actor] = 0.0f; // a person is not a place
            }
            continue;
        }

        // A place. Toroidal on all three axes — a memory two cells away across the
        // seam must not read as 126 cells away ([AGENTS.md] toroidal invariants).
        const int dx = wrap_delta(cx, mem_cell_x(s.payload()), kMacroDim);
        const int dy = wrap_delta(cy, mem_cell_y(s.payload()), kMacroDim);
        const int dz = wrap_delta(cz, mem_cell_z(s.payload()), kMacroDim);
        const int d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > kMemRecallCells * kMemRecallCells) continue; // too far to matter
        const float dist = std::sqrt(static_cast<float>(d2));
        // 1 at the cell itself, 0 at the recall radius.
        const float prox = 1.0f - dist / static_cast<float>(kMemRecallCells);

        if (kind == FactThreat) { // один факт угрозы
            const float th = giga::clamp01(str * prox * fresh);
            if (th > out.threat) out.threat = th;
            sumX -= static_cast<float>(dx) * th;
            sumY -= static_cast<float>(dy) * th;
        } else {
            const float w = giga::clamp01(str * fresh);
            if (w > out.siteStrength[kind]) {
                out.siteStrength[kind] = w;
                out.siteDistCells[kind] = dist;
            }
        }
    }

    const float mag2 = sumX * sumX + sumY * sumY;
    if (mag2 > kMinFleeGrad2) {
        const float inv = 1.0f / std::sqrt(mag2);
        out.awayX = sumX * inv;
        out.awayY = sumY * inv;
        out.haveAway = true;
    }
    return out;
}

void apply_recall(const MemoryRecall& r, std::uint8_t brainId, Perception& p) {
    p.rememberedThreat = r.threat;
    p.grudge = r.grudge;

    if (r.grudge > 0.0f) {
        const BrainTraits& tr = brain_traits(brainId);
        const float bonus = r.grudge * kMemAffordanceCap;
        p.localScore[kVerbCombat] += bonus * tr.risk;
        p.localScore[kVerbFlee] += bonus * (1.0f - tr.risk);
    }

    // Аффорданс добавляется факту памяти (+= не =): знание, где кухня, должно
    // ДОБАВЛЯТЬ к стоянию в ней. Дальность — прежний targetPenalty: clamp01(d/96)*24.
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        const float s = r.siteStrength[v];
        if (s <= 0.0f) continue;
        p.localScore[v] += kMemAffordanceCap * s;
        const float metres = r.siteDistCells[v] * kCellSize;
        p.targetPenalty[v] +=
            giga::clamp01(metres / kMemTargetDistSpan) * kMemTargetDistWeight;
    }
}

std::uint32_t ai_init(Registry& reg, LayerId layer) {
    std::vector<Entity> fresh;

    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (reg.all_of<AiBrain>(e)) continue;   // already has a brain
        if (decider_of(reg, e) != Decider::Resident) continue;
        fresh.push_back(e);
    }

    for (Entity e : fresh) reg.emplace<AiBrain>(e);
    return static_cast<std::uint32_t>(fresh.size());
}

AiTick ai_step(Registry& reg, NpcPool& pool, const Field<float>* danger,
               const MacroGrid& grid, LayerId layer, double now, float dt,
               const AiConfig& cfg, AiMemory* mem,
               const void* doorsDead, const World* world, EventBus* bus,
               std::uint64_t tick, const ZoneNav* zones) {
    AiTick out;
    if (!cfg.enabled) return out;

    const bool useMem = (mem != nullptr) && cfg.memory;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    if (useMem) {
        if (bus != nullptr) {
            const std::size_t evN = bus->size();
            const Event* evs = bus->events();
            for (std::size_t i = 0; i < evN; ++i) {
                if (evs[i].type == EventType::NpcDied && evs[i].a != kInvalidNpc)
                    mem->forget(evs[i].a);
            }
        }
        auto deadView = reg.view<const NpcRef, const Corpse>();
        for (auto de : deadView) {
            const NpcRef& dnr = deadView.get<const NpcRef>(de);
            if (dnr.id < mem->rows() && !pool.alive(dnr.id))
                mem->forget(dnr.id);
        }
    }
    const GravityFrame gf =
        steer_frame_of(world != nullptr ? &world->gravity() : nullptr);
    const auto tangent = [&gf](float x, float y, float z) {
        return steer_tangent(gf, x, y, z);
    };
    // Земля сторожа края — та же, что возьмёт писатель: выход упёршегося
    // бегства судится той же дверью шага ([game/guide.h] `steer_exit_toward`).
    const SteerGround ground =
        steer_ground_of(&grid, world != nullptr ? &world->gravity() : nullptr);
    MemoryRecall recall;

    steer_pool_warm(reg);
    // СКОРОСТИ В ВИДЕ НЕТ: бегство заявляет ПЕЛЕНГ, пишет `guide_step`.
    auto view = reg.view<AiBrain, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;

        AiBrain& brain = view.get<AiBrain>(e);

        if (decider_of(reg, e) != Decider::Resident) continue;

        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id)) continue;
        if (reg.all_of<Dead>(e)) {
            if (useMem) mem->forget(id);
            continue;
        }
        ++out.considered;
        const std::uint32_t idSeed = identity_seed(id);

        const int cx = wrap_macro(static_cast<int>(std::floor(tr.pos.x / kCellSize)));
        const int cy = wrap_macro(static_cast<int>(std::floor(tr.pos.y / kCellSize)));
        const int cz = wrap_macro(static_cast<int>(std::floor(tr.pos.z / kCellSize)));

        const float dangerHere = danger != nullptr ? danger->at(cx, cy, cz) : 0.0f;

        const std::int16_t hpNow = pool.hp(id);
        if (useMem && hpNow < brain.lastHp) {
            const float maxHp = static_cast<float>(pool.max_hp(id));
            const float lost = static_cast<float>(brain.lastHp - hpNow);
            // Strength is the FRACTION of max HP lost — a real varying number, not
            // a constant standing in for one.
            const float frac = maxHp > 0.0f ? lost / maxHp : 1.0f;
            if (ai_remember_cell(*mem, id, FactThreat, cx, cy, cz, frac, now))
                ++out.remembered;
            if (const Offence* off = reg.try_get<const Offence>(e);
                off != nullptr && reg.valid(off->who)) {
                if (const NpcRef* onr = reg.try_get<const NpcRef>(off->who);
                    onr != nullptr && pool.valid(onr->id) && onr->id != id) {
                    if (mem->remember(id, fact_of_verb(kVerbCombat), onr->id, 1.0f, now))
                        ++out.remembered;
                }
            }
        }
        brain.lastHp = hpNow;

        const Senses* senNow = reg.try_get<const Senses>(e);
        const bool alarmHeard =
            senNow != nullptr && senNow->heardDb >= kAlarmNoiseDb &&
            stamp - senNow->tick <= static_cast<std::uint32_t>(kPerceivePeriod * 2u);
        bool wantReplan = now >= static_cast<double>(brain.nextDecisionAt);
        if (!wantReplan && brain.currentVerb != kVerbCombat &&
            brain.currentVerb != kVerbFlee && brain.currentVerb != kVerbSafety) {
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
        bool haveRecall = false;
        if (useMem && (wantReplan || brain.currentVerb == kVerbFlee)) {
            recall = ai_recall(*mem, id, cx, cy, cz, now);
            haveRecall = true;
            ++out.recalled;
        }

        if (wantReplan) {
            Perception p;
            p.idSeed = idSeed;
            p.brainId = pool.brain(id);
            p.hp = static_cast<float>(hpNow);
            p.maxHp = static_cast<float>(pool.max_hp(id));
            p.danger = dangerHere;
            const Equipped* eq = reg.try_get<Equipped>(e);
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
                    p.allyPower = npc_combat_power(reg, e, p.hp, p.maxHp,
                                                   selfRanged, selfMelee);
                    p.strongerHostile = (p.hostilePower > p.allyPower * 1.25f);
                }
            }
            p.currentVerb = brain.currentVerb;
            // Zeroed when hysteresis is off, so the two arms of the measurement
            // differ in exactly the mechanism under test and nothing else.
            p.stickinessAmount =
                cfg.hysteresis ? stickiness_amount(brain.stateTimer) : 0.0f;
            if (haveRecall) apply_recall(recall, p.brainId, p);
            // Every other Perception field stays at its stubbed default, so its
            // scorer term contributes 0 — the faithful-port invariant.

            const Needs needs = needs_row_for(pool, id);
            float scores[kVerbCount];
            score_verbs(p, needs, scores);

            const std::uint8_t next = cfg.hysteresis
                                          ? select_verb(scores, brain.currentVerb)
                                          : select_verb_raw(scores);
            if (next != brain.currentVerb) {
                if (brain.currentVerb != kVerbNone) {
                    ++brain.switches;
                    ++out.switches;
                }
                brain.currentVerb = next;
                brain.stateTimer = 0.0f;
            }
            ++brain.decisions;
            brain.nextDecisionAt = static_cast<float>(
                now + static_cast<double>(cfg.rethinkBaseSec) +
                static_cast<double>(rand01(channel_seed(idSeed, kRethinkChannel))) *
                    static_cast<double>(cfg.rethinkSpreadSec));
            ++out.replanned;

            if (useMem) {
                const float sev = unitish(dangerHere);
                if (sev >= kMemDangerRecordUnit &&
                    ai_remember_cell(*mem, id, FactThreat, cx, cy, cz, sev, now))
                    ++out.remembered;
                if (foeEnt != entt::null) {
                    if (const NpcRef* fnr = reg.try_get<const NpcRef>(foeEnt);
                        fnr != nullptr && pool.valid(fnr->id) && fnr->id != id) {
                        if (mem->remember(id, fact_of_verb(kVerbCombat), fnr->id, 0.85f, now))
                            ++out.remembered;
                    }
                    if (const Transform* ft = reg.try_get<const Transform>(foeEnt);
                        ft != nullptr && ft->layer == layer && finite3(ft->pos)) {
                        const int fcx = wrap_macro(static_cast<int>(std::floor(ft->pos.x / kCellSize)));
                        const int fcy = wrap_macro(static_cast<int>(std::floor(ft->pos.y / kCellSize)));
                        const int fcz = wrap_macro(static_cast<int>(std::floor(ft->pos.z / kCellSize)));
                        if (ai_remember_cell(*mem, id, FactThreat, fcx, fcy, fcz, 0.85f, now))
                            ++out.remembered;
                    }
                } else if (alarmHeard && p.gunfire >= kMemDangerRecordUnit) {
                    if (const Aim* aim = reg.try_get<const Aim>(e);
                        aim != nullptr &&
                        stamp - aim->tick <= static_cast<std::uint32_t>(kPerceivePeriod * 2u) &&
                        finite3(aim->point)) {
                        const int scx = wrap_macro(static_cast<int>(std::floor(aim->point.x / kCellSize)));
                        const int scy = wrap_macro(static_cast<int>(std::floor(aim->point.y / kCellSize)));
                        const int scz = wrap_macro(static_cast<int>(std::floor(aim->point.z / kCellSize)));
                        if (ai_remember_cell(*mem, id, FactThreat, scx, scy, scz, p.gunfire, now))
                            ++out.remembered;
                    }
                }
            }
        }
        brain.stateTimer += dt;

        vec3 dir{0.0f, 0.0f, 0.0f};
        bool owned = false;
        bool viaMemory = false;
        // Класс исполнения — колонка steer из verbs.csv, не switch по enum'у:
        // away — поведение прежнего switch по IntentFlee.
        if (brain.currentVerb < kVerbCount &&
            kVerbSteer[brain.currentVerb] == VerbSteer::Away) {
            if (!owned && danger != nullptr) {
                // Down the gradient: the field is danger, so safety is -grad.
                const vec3 g = diffusion_gradient(*danger, grid, cx, cy, cz);
                const vec3 away = tangent(-g.x, -g.y, -g.z);
                const float d2 = away.x * away.x + away.y * away.y + away.z * away.z;
                if (d2 > kMinFleeGrad2) {
                    dir = away * (1.0f / std::sqrt(d2));
                    owned = true;
                }
            }
            if (!owned && senNow != nullptr && senNow->foe != entt::null &&
                reg.valid(senNow->foe) && !reg.any_of<Dead, Corpse>(senNow->foe)) {
                if (const Transform* ft = reg.try_get<const Transform>(senNow->foe);
                    ft != nullptr && ft->layer == layer && finite3(ft->pos)) {
                    const vec3 fromFoe = wrap_delta3(ft->pos, tr.pos, kWorldExtent);
                    const vec3 away = tangent(fromFoe.x, fromFoe.y, fromFoe.z);
                    const float d2 = away.x * away.x + away.y * away.y + away.z * away.z;
                    if (d2 > 1e-8f) {
                        dir = away * (1.0f / std::sqrt(d2));
                        owned = true;
                    }
                }
            }
            if (!owned && haveRecall && recall.haveAway) {
                // след — данные (x, y): проекция на плоскость хода может обнулить его; ноль не берём — тело бы замерло
                const vec3 away = tangent(recall.awayX, recall.awayY, 0.0f);
                const float d2 = away.x * away.x + away.y * away.y + away.z * away.z;
                if (d2 > 1e-8f) {
                    dir = away * (1.0f / std::sqrt(d2));
                    owned = true;
                    viaMemory = true;
                }
            }
            if (!owned) {
                if (const Aim* aim = reg.try_get<const Aim>(e);
                    aim != nullptr &&
                    stamp - aim->tick <= static_cast<std::uint32_t>(kSimHz) * 3u &&
                    finite3(aim->point)) {
                    const vec3 fromNoise = wrap_delta3(aim->point, tr.pos, kWorldExtent);
                    const vec3 away = tangent(fromNoise.x, fromNoise.y, fromNoise.z);
                    const float d2 = away.x * away.x + away.y * away.y + away.z * away.z;
                    if (d2 > 1e-8f) {
                        dir = away * (1.0f / std::sqrt(d2));
                        owned = true;
                    } else {
                        dir = look_birth_dir(gf, idSeed);
                        owned = true;
                    }
                }
            }
        }


        ++out.byVerb[brain.currentVerb < kVerbCount
                           ? brain.currentVerb
                           : static_cast<std::uint8_t>(kVerbWander)];

        RoomId fleeExit = kNoRoom;
        if (owned && zones != nullptr) {
            const RoomId mine = zone_of_body(*zones, cx, cy, cz);
            if (steer_quit(reg, e, SteerRank::Flee, mine)) {
                fleeExit = steer_exit_toward(reg, e, *zones, gf, ground, tr.pos,
                                             mine, dir);
                if (fleeExit == kNoRoom) owned = false;
            }
        }

        if (!owned) {
            ++out.wanderOwned;
            continue;
        }

        ++out.aiOwned;
        if (viaMemory) ++out.memoryFled;
        // Скорость бегства — политика исполнителя, не колонка: kFleeSpeed у flee и safety, дела — шагом.
        const float speed = (brain.currentVerb == kVerbFlee ||
                             brain.currentVerb == kVerbSafety)
                                ? kFleeSpeed
                                : kErrandSpeed;
        steer_claim(reg, e, tick, SteerRank::Flee,
                    fleeExit != kNoRoom ? target_zone(fleeExit, speed)
                                        : target_dir(dir, speed));
    }
    return out;
}

PatrolTick ai_patrol_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                          const GravityField* gravity, std::uint64_t tick,
                          const MacroGrid* grid) {
    PatrolTick out;
    if (!zones.built()) return out;
    const GravityFrame gf = steer_frame_of(gravity);
    // Земля под сторожа края — та же, что возьмёт писатель ([game/guide.h]).
    const SteerGround ground = steer_ground_of(grid, gravity);

    steer_pool_warm(reg);
    auto view = reg.view<AiBrain, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (decider_of(reg, e) != Decider::Resident) continue;
        AiBrain& brain = view.get<AiBrain>(e);
        // to_zone — только у patrol.
        if (brain.currentVerb >= kVerbCount ||
            kVerbSteer[brain.currentVerb] != VerbSteer::ToZone)
            continue;
        if (steer_claimed_by_stronger(reg, e, SteerRank::Patrol, tick)) continue;
        // после отказа по токену: знаменатель доли прибытий — тела, которых вёл бы проход, а не чужой арбитраж
        ++out.considered;

        const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
        if (const Senses* sen = reg.try_get<const Senses>(e);
            sen != nullptr && sen->foe == entt::null &&
            sen->heardDb >= kAlarmNoiseDb &&
            stamp - sen->tick <= static_cast<std::uint32_t>(kPerceivePeriod)) {
            if (const Aim* aim = reg.try_get<const Aim>(e);
                aim != nullptr && stamp - aim->tick < kAimFreshTicks &&
                finite3(aim->point)) {
                const vec3 toSound = wrap_delta3(tr.pos, aim->point, kWorldExtent);
                const float d2 = dot(toSound, toSound);
                Target inspect = target_hold();
                if (d2 > kInvestigateArriveRadius * kInvestigateArriveRadius) {
                    (void)steer_pursue(reg, e, &zones, gf, ground, tr.pos,
                                       toSound, toSound, kErrandSpeed,
                                       SteerRank::Patrol, inspect);
                }
                ++out.walking;
                steer_claim(reg, e, tick, SteerRank::Patrol, inspect);
                continue;
            }
        }

        const int cx = wrap_macro(static_cast<int>(std::floor(tr.pos.x / kCellSize)));
        const int cy = wrap_macro(static_cast<int>(std::floor(tr.pos.y / kCellSize)));
        const int cz = wrap_macro(static_cast<int>(std::floor(tr.pos.z / kCellSize)));

        if (!reg.all_of<PatrolPlan>(e)) reg.emplace<PatrolPlan>(e);
        PatrolPlan& plan = reg.get<PatrolPlan>(e);

        const RoomId myZone = zone_of_body(zones, cx, cy, cz);
        if (myZone == kNoRoom) {
            // Тело стоит там, где по карте путей стоять нельзя (нет касания):
            // вести его некуда, отдаём вандеру.
            ++out.offnav;
            ++out.idle;
            continue;
        }

        if (plan.cooldown > 0) --plan.cooldown;

        const bool hadLeg = plan.zoneTo != kNoRoom;
        if (!hadLeg || myZone == plan.zoneTo) {
            if (plan.cooldown > 0) {
                ++out.idle;
                continue;
            }
            if (hadLeg) ++out.arrived;
            ++plan.hops;
            const RoomId pick =
                zone_pick_near(zones, myZone,
                               hash3(identity_seed(view.get<const NpcRef>(e).id),
                                     plan.hops, kPatrolSalt),
                               zone_hops_for_metres(zones.part, kPatrolLegMetres));
            if (pick == kNoRoom) {
                ++out.unreachable;
                ++out.idle;
                plan.cooldown = kPatrolRepickCooldown;
                continue; // изолированная зона — забота вандера
            }
            plan.zoneTo = pick;
            ++out.repicked;
        }

        const AABB* box = reg.try_get<AABB>(e);
        const SteerStep st = steer_to_zone(
            zones, gf, ground, tr.pos,
            box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f}, cx, cy, cz,
            myZone, plan.zoneTo, steer_climbs(reg, e));
        if (st.fail == SteerFail::NoRoute || st.fail == SteerFail::Edge ||
            st.fail == SteerFail::StepUp ||
            steer_stalled(reg, e, plan.zoneTo)) {
            ++out.unreachable;
            plan.zoneTo = kNoRoom;
            plan.cooldown = kPatrolRepickCooldown;
            ++out.idle;
            continue;
        }
        ++out.walking;
        {
            const std::uint16_t zd = zones.dist.at(
                static_cast<std::uint32_t>(myZone) - 1u,
                static_cast<std::uint32_t>(plan.zoneTo) - 1u);
            if (zd != kZoneUnreachable) {
                out.zoneDistSum += zd;
                ++out.zoneDistBodies;
            }
        }
        steer_claim(reg, e, tick, SteerRank::Patrol,
                    st.fail == SteerFail::NoBearing
                        ? target_hold()
                        : target_zone(plan.zoneTo, kErrandSpeed));
    }
    return out;
}

void ai_panic_publish_step(Registry& reg, const NpcPool& pool,
                           DiffusionDriver& driver, World& world,
                           LayerId layer, float dt) {
    constexpr float kPanicEmit = 1.0f;

    auto view = reg.view<const AiBrain, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const AiBrain& brain = view.get<const AiBrain>(e);
        if (brain.currentVerb == kVerbFlee || brain.currentVerb == kVerbSafety) {
            const NpcId id = view.get<const NpcRef>(e).id;
            if (!pool.valid(id)) continue;

            const BrainTraits& mt = brain_traits(pool.brain(id));
            const float emitAmount = kPanicEmit * dt * mt.panic;
            if (emitAmount > 0.0f) {
                diffusion_driver_add_at(driver, world, tr.pos, emitAmount, kDangerField);
            }
        }
    }
}

void ai_equip_step(Registry& reg, const NpcPool& pool, LayerId layer,
                   std::uint64_t tick) {
    // 250 тиков = 2 с при kSimHz 125; сдвиг по id — толпа не решает в один тик
    constexpr std::uint64_t kEquipDecideTicks = 250;

    auto view = reg.view<const AiBrain, const NpcRef, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (decider_of(reg, e) != Decider::Resident) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id)) continue;
        const AiBrain& brain = view.get<const AiBrain>(e);
        const bool inCombat = brain.currentVerb < kVerbCount &&
                              kVerbSteer[brain.currentVerb] == VerbSteer::Pursue;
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
        if (!urgentEquip && (tick + id * 37ull) % kEquipDecideTicks != 0) continue;

        const Inventory& inv = pool.inventory(id);
        Equipped& eq = reg.get_or_emplace<Equipped>(e);

        int bestIdx = -1;
        bool bestIsGun = false;
        float bestScore = 0.0f;
        for (int i = 0; i < kInvSlots; ++i) {
            const ItemSlot& s = inv.slots[i];
            if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
            if (const RangedDef* rd = ranged_for_item(s.item)) {
                if (ranged_is_thrown(s.item)) continue;
                if (!gun_loaded(inv, s.item)) continue;
                const float score = ranged_dps(*rd);
                if (!bestIsGun || score > bestScore) {
                    bestIdx = i; bestScore = score; bestIsGun = true;
                }
            } else if (const MeleeDef* md = melee_for_item(s.item)) {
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

        // ARMOUR: best total resistance, the sum sync_armour integrates.
        int bestArm = -1;
        int bestSum = 0;
        for (int i = 0; i < kInvSlots; ++i) {
            const ItemSlot& s = inv.slots[i];
            if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
            const ItemDef& d = item_def(s.item);
            if (d.equipRole != FormRole::Rigid) continue;
            int sum = 0;
            for (std::size_t c = 0; c < kItemResistChannels; ++c) sum += d.resist[c];
            if (sum > bestSum) { bestSum = sum; bestArm = i; }
        }
        if (bestArm >= 0)
            equip_item(inv, eq, static_cast<std::uint8_t>(bestArm));
        else
            unequip_slot(eq, kTorsoSlot);
        {
            int bestThr = -1;
            float bestThrScore = 0.0f;
            for (int i = 0; i < kInvSlots; ++i) {
                const ItemSlot& s = inv.slots[i];
                if (s.item == kInvalidItem || s.count == 0 ||
                    !item_valid(s.item))
                    continue;
                const RangedDef* rd = ranged_for_item(s.item);
                if (!rd || !ranged_is_thrown(s.item) || !ranged_is_explosive(*rd)) continue;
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
        }

        sync_armour(reg, pool, e);
    }
}

std::uint32_t ai_fight_step(Registry& reg, const NpcPool& pool, LayerId layer,
                            std::uint64_t tick, const ZoneNav* zones,
                            const GravityField* gravity, const MacroGrid* grid) {
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    const GravityFrame gf = steer_frame_of(gravity);
    const SteerGround ground = steer_ground_of(grid, gravity);
    steer_pool_warm(reg);
    (void)reg.storage<HandTrigger>();
    std::uint32_t triggered = 0;
    auto view = reg.view<const AiBrain, const NpcRef, const Transform,
                         const Senses, const Aim, const Equipped>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (decider_of(reg, e) != Decider::Resident) continue;
        const AiBrain& brain = view.get<const AiBrain>(e);
        if (brain.currentVerb >= kVerbCount ||
            kVerbSteer[brain.currentVerb] != VerbSteer::Pursue)
            continue;
        const Entity foe = view.get<const Senses>(e).foe;
        if (foe == entt::null || !reg.valid(foe) || reg.any_of<Dead, Corpse>(foe))
            continue;
        if (stamp - view.get<const Aim>(e).tick >= kAimFreshTicks) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;
        const Inventory& inv = pool.inventory(id);
        const Equipped& eq = view.get<const Equipped>(e);
        std::uint8_t gunSockets = 0;
        std::uint8_t readyGunSockets = 0;
        bool reloading = false;
        const Acting* act = reg.try_get<const Acting>(e);
        for (int h = 0; h < 2; ++h) {
            const ItemId it = equipped_hand(inv, eq, h == 1);
            if (hand_verb(it) == HandVerb::Shoot && gun_loaded(inv, it)) {
                gunSockets = static_cast<std::uint8_t>(gunSockets | (1u << h));
                const ActSlot hs = h == 1 ? ActSlot::HandR : ActSlot::HandL;
                if (act != nullptr && acting_what(*act, hs, tick) == kActReload)
                    reloading = true;
                else
                    readyGunSockets = static_cast<std::uint8_t>(readyGunSockets | (1u << h));
            }
        }
        if (gunSockets != 0) {
            const Transform* ft = reg.try_get<const Transform>(foe);
            if (ft == nullptr || ft->layer != layer) continue;
            const vec3 pos = view.get<const Transform>(e).pos;
            const vec3 toFoe = wrap_delta3(pos, ft->pos, kWorldExtent);
            const float dist2 = dot(toFoe, toFoe);
            if (readyGunSockets == 0 && reloading) {
                Target reloadMove = target_hold();
                if (dist2 <= 2.2f * 2.2f) {
                    const vec3 back = steer_tangent(gf, -toFoe.x, -toFoe.y, -toFoe.z);
                    const float bLen = length(back);
                    if (bLen > 1e-4f)
                        reloadMove = target_dir(back * (1.0f / bLen), kWalkSpeedMps);
                }
                (void)steer_claim(reg, e, tick, SteerRank::Fight, reloadMove);
                continue;
            }
            const vec3 eye = body_eye_at(reg, e, pos, gf);
            const vec3 foeEye = body_eye_at(reg, foe, ft->pos, gf);
            const vec3 toFoeEye = wrap_delta3(eye, foeEye, kWorldExtent);
            const float eyeDist = length(toFoeEye);
            if (grid != nullptr && eyeDist > 0.25f && sight_blocked(*grid, eye, eye + toFoeEye)) {
                Target walk = target_hold();
                if (!steer_pursue(reg, e, zones, gf, ground, pos, toFoe, toFoe,
                                  kRunSpeedMps, SteerRank::Fight, walk)) {
                    const RoomId here =
                        zones != nullptr
                            ? zone_of_body(*zones, cell_of_metres(pos.x),
                                           cell_of_metres(pos.y), cell_of_metres(pos.z))
                            : kNoRoom;
                    if (steer_quit(reg, e, SteerRank::Fight, here)) continue;
                }
                steer_claim(reg, e, tick, SteerRank::Fight, walk);
                continue;
            }
            if (eyeDist > 0.35f) {
                const vec3 dirEye = toFoeEye * (1.0f / eyeDist);
                vec3 sideDir{0.0f, 0.0f, 0.0f};
                if (friendly_in_line_of_fire(reg, pool, layer, e, id, foe, eye,
                                             dirEye, eyeDist, gf, sideDir)) {
                    const Target move = dot(sideDir, sideDir) > 1e-4f
                                            ? target_dir(sideDir, kWalkSpeedMps)
                                            : target_hold();
                    (void)steer_claim(reg, e, tick, SteerRank::Fight, move);
                    continue;
                }
                if (const Look* lk = reg.try_get<const Look>(e);
                    lk != nullptr &&
                    !looking_at(lk->dir, toFoeEye.x, toFoeEye.y, toFoeEye.z, 0.90f)) {
                    (void)steer_claim(reg, e, tick, SteerRank::Fight, target_hold());
                    continue;
                }
            }
            constexpr float kAimTelegraphSec = 0.28f;
            if (brain.stateTimer < kAimTelegraphSec) {
                (void)steer_claim(reg, e, tick, SteerRank::Fight, target_hold());
                continue;
            }
            bool inBurstPause = false;
            for (int h = 0; h < 2; ++h) {
                if ((readyGunSockets & (1u << h)) == 0u) continue;
                const RangedDef* rd = ranged_for_item(equipped_hand(inv, eq, h == 1));
                if (rd != nullptr && rd->cooldownMs <= 160u) {
                    const float fireTime = brain.stateTimer - kAimTelegraphSec;
                    const float phase = std::fmod(fireTime, 0.93f);
                    if (phase >= 0.55f) inBurstPause = true;
                }
            }
            if (inBurstPause) {
                (void)steer_claim(reg, e, tick, SteerRank::Fight, target_hold());
                continue;
            }
            if (!steer_claim(reg, e, tick, SteerRank::Fight, target_hold())) continue;
            hand_trigger(reg, e, tick, readyGunSockets);
            ++triggered;
            continue;
        }
        std::uint8_t sockets = 0;
        {
            const Transform* ft = reg.try_get<const Transform>(foe);
            if (ft == nullptr || ft->layer != layer) continue;
            float reach = 0.0f;
            for (int h = 0; h < 2; ++h)
                if (hand_verb(equipped_hand(inv, eq, h == 1)) == HandVerb::Swing) {
                    sockets = static_cast<std::uint8_t>(sockets | (1u << h));
                    reach = std::max(reach, melee_reach(hand_melee(&inv, &eq, h == 1)));
                }
            if (sockets == 0) continue;
            const vec3 pos = view.get<const Transform>(e).pos;
            const vec3 toFoe = wrap_delta3(pos, ft->pos, kWorldExtent);
            if (toFoe.x * toFoe.x + toFoe.y * toFoe.y + toFoe.z * toFoe.z >
                reach * reach) {
                Target walk = target_hold();
                if (!steer_pursue(reg, e, zones, gf, ground, pos, toFoe, toFoe,
                                  kRunSpeedMps, SteerRank::Fight, walk)) {
                    const RoomId here =
                        zones != nullptr
                            ? zone_of_body(*zones, cell_of_metres(pos.x),
                                           cell_of_metres(pos.y), cell_of_metres(pos.z))
                            : kNoRoom;
                    if (steer_quit(reg, e, SteerRank::Fight, here)) continue;
                }
                // пеленг упёрся без отказа дозора — держать место: заявка, пропущенная на тик, рвёт деяние и списывает цену заново
                steer_claim(reg, e, tick, SteerRank::Fight, walk);
                continue;
            }
        }
        if (!steer_claim(reg, e, tick, SteerRank::Fight, target_hold())) continue;
        hand_trigger(reg, e, tick, sockets);
        ++triggered;
    }
    return triggered;
}

BoiCensus boi_census(const Registry& reg, const NpcPool& pool, LayerId layer) {
    BoiCensus out;
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (decider_of(reg, e) != Decider::Resident || reg.all_of<Dead>(e)) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;
        ++out.bodies;
        const Offence* off = reg.try_get<Offence>(e);
        if (off != nullptr) ++out.offended;
        if (const Senses* s = reg.try_get<Senses>(e);
            s != nullptr && s->foe != entt::null && reg.valid(s->foe) &&
            !reg.any_of<Dead, Corpse>(s->foe)) {
            ++out.seeFoe;
            if (off != nullptr && off->who == s->foe) ++out.foeIsOffender;
        }
        if (const AiBrain* b = reg.try_get<AiBrain>(e);
            b != nullptr && b->currentVerb == kVerbCombat)
            ++out.fight;
        const Inventory& inv = pool.inventory(id);
        const Equipped* eq = reg.try_get<Equipped>(e);
        if (loaded_gun(inv, eq) != kInvalidItem) {
            ++out.gunLoaded;
        } else if (equipped_ranged(inv, eq) != kInvalidItem) {
            ++out.gunEmpty;
        } else if (equipped_melee(inv, eq) != kInvalidItem) {
            ++out.blade;
        }
    }
    return out;
}

} // namespace giga::game
