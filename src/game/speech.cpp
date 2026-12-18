#include "game/speech.h"
#include <algorithm>
#include <cstring>

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/combat.h"
#include "game/condition.h"
#include "game/embody.h"
#include "game/needs.h"
#include "game/samosbor.h"
#include "game/speech_grammar_table.h"
#include "world/types.h"

namespace giga::game {

// Глагольные ситуации идут через колонку speech_group (verbs.csv); порядок
// ситуаций стережёт сверка с SITUATIONS генератора speech-таблицы.
static_assert(static_cast<std::uint8_t>(SamosborPhase::Idle) == 0 &&
                  static_cast<std::uint8_t>(SamosborPhase::Warning) == 1 &&
                  static_cast<std::uint8_t>(SamosborPhase::Active) == 2 &&
                  static_cast<std::uint8_t>(SamosborPhase::Aftermath) == 3,
              "speech_situation maps SamosborPhase by value; samosbor.h reordered it");

namespace {

// Слово золотого сечения: годится любой нечётный с хорошим разбросом, развязывающий пере-бросок
constexpr std::uint32_t kRerollSalt = 0x9e3779b9u;

struct LineUnion {
    std::uint16_t specFirst = 0;
    std::uint16_t specCount = 0;
    std::uint16_t anyFirst = 0;
    std::uint16_t anyCount = 0;
    std::uint32_t total = 0;
};

LineUnion line_union(SpeechSituation s, std::uint16_t faction) {
    // Своя полка — только у обществ; «Свои» (Ш3) и номера за перечнем говорят
    // общим регистром (джокер), без маски `& 3`, сложившей бы Диких в Жильцов.
    const SpeechBucket& an = speech_bucket(s, kSpeechAnySlot);
    LineUnion u;
    if (faction < kSocietyCount) {
        const SpeechBucket& sp =
            speech_bucket(s, static_cast<std::uint8_t>(faction));
        u.specFirst = sp.first;
        u.specCount = sp.count;
    }
    u.anyFirst = an.first;
    u.anyCount = an.count;
    u.total = static_cast<std::uint32_t>(u.specCount) + static_cast<std::uint32_t>(an.count);
    return u;
}

// Position `k` in [0, total) -> index into kSpeechText.
std::uint16_t at(const LineUnion& u, std::uint32_t k) {
    return k < u.specCount
               ? static_cast<std::uint16_t>(u.specFirst + k)
               : static_cast<std::uint16_t>(u.anyFirst + (k - u.specCount));
}

std::uint32_t position_of(const LineUnion& u, std::uint16_t idx) {
    if (u.specCount != 0 && idx >= u.specFirst &&
        idx < static_cast<std::uint16_t>(u.specFirst + u.specCount))
        return static_cast<std::uint32_t>(idx - u.specFirst);
    if (u.anyCount != 0 && idx >= u.anyFirst &&
        idx < static_cast<std::uint16_t>(u.anyFirst + u.anyCount))
        return u.specCount + static_cast<std::uint32_t>(idx - u.anyFirst);
    return u.total;
}

float reserve_severity(float value, float warnAt) {
    if (warnAt <= 0.0f || value >= warnAt) return 0.0f;
    const float v = value < 0.0f ? 0.0f : value;
    return (warnAt - v) / warnAt;
}



// Severity of a rising pressure: 0 below the warning band, 1 at kNeedMax.
float pressure_severity(float value, float warnAt) {
    const float span = kNeedMax - warnAt;
    if (span <= 0.0f || value <= warnAt) return 0.0f;
    const float v = value > kNeedMax ? kNeedMax : value;
    return (v - warnAt) / span;
}

bool speech_in_recent(const SpeechMemory& mem, std::size_t slot,
                      std::uint32_t tag, std::uint16_t idx, bool checkRing) {
    if (mem.owner[slot] != tag) return false;
    if (mem.last[slot] == idx) return true;
    if (!checkRing) return false;
    return mem.recent[slot][0] == idx || mem.recent[slot][1] == idx ||
           mem.recent[slot][2] == idx;
}

void speech_remember(SpeechMemory& mem, std::size_t slot, std::uint32_t tag,
                     std::uint16_t idx) {
    if (mem.owner[slot] != tag) {
        mem.owner[slot] = tag;
        mem.recent[slot][0] = kSpeechNoLine;
        mem.recent[slot][1] = kSpeechNoLine;
        mem.recent[slot][2] = kSpeechNoLine;
    } else {
        mem.recent[slot][2] = mem.recent[slot][1];
        mem.recent[slot][1] = mem.recent[slot][0];
        mem.recent[slot][0] = mem.last[slot];
    }
    mem.last[slot] = idx;
}

bool speech_once_used(const SpeechMemory& mem, std::int16_t floorZ,
                      std::uint16_t idx) {
    if (mem.onceFloorZ != floorZ || mem.onceFloorCount == 0u) return false;
    const std::size_t n = mem.onceFloorCount < kSpeechOnceFloorCap
                              ? mem.onceFloorCount
                              : kSpeechOnceFloorCap;
    for (std::size_t i = 0; i < n; ++i)
        if (mem.onceFloor[i] == idx) return true;
    return false;
}

void speech_once_mark(SpeechMemory& mem, std::int16_t floorZ, std::uint16_t idx) {
    if (mem.onceFloorZ != floorZ) {
        mem.onceFloorZ = floorZ;
        mem.onceFloorCursor = 0u;
        mem.onceFloorCount = 0u;
    }
    const std::size_t pos = mem.onceFloorCursor % kSpeechOnceFloorCap;
    mem.onceFloor[pos] = idx;
    mem.onceFloorCursor =
        static_cast<std::uint8_t>((pos + 1u) % kSpeechOnceFloorCap);
    if (mem.onceFloorCount < kSpeechOnceFloorCap) ++mem.onceFloorCount;
}

bool speech_gate_before_speak(const SpeechMemory& mem, const SpeechContext& ctx,
                              SpeechSituation s, const CondCtx& cond,
                              std::uint16_t idx) {
    const SpeechMeta& m = kSpeechMeta[idx];
    if (s == SpeechSituation::Hide && (m.flags & kSpeechFlagLoud) != 0u)
        return false;
    const bool criticalHp =
        ctx.maxHp > 0 && static_cast<std::int32_t>(ctx.hp) * 100 <=
                             static_cast<std::int32_t>(ctx.maxHp) * 35;
    if ((s == SpeechSituation::Fear || criticalHp) &&
        (m.afterVerb == kVerbStrike || m.afterVerb == kVerbCombat))
        return false;
    if ((m.flags & kSpeechFlagExpectReply) != 0u) {
        const bool hasPartner = cond.partner != entt::null;
        const bool lowPsi =
            ctx.maxPsi > 0 && static_cast<std::uint32_t>(ctx.psi) * 100u <
                                  static_cast<std::uint32_t>(ctx.maxPsi) * 40u;
        if (!hasPartner && !lowPsi) return false;
    }
    if ((m.flags & kSpeechFlagOncePerFloor) != 0u &&
        speech_once_used(mem, ctx.floorZ, idx))
        return false;
    return true;
}

std::uint16_t speech_cond_count(SpeechSituation s, std::uint8_t factionSlot) {
    const std::size_t si = static_cast<std::size_t>(s);
    const std::size_t fi = factionSlot;
    if (si >= kSpeechSituationCount || fi >= kSpeechFactionSlots)
        return kSpeechCondCount[kSpeechAnySlot];
    return kSpeechCondCount[si * kSpeechFactionSlots + fi];
}

std::uint16_t speech_pick_conditional(const SpeechMemory& mem, std::size_t slot,
                                      std::uint32_t tag, NpcId speaker,
                                      const SpeechContext& ctx,
                                      SpeechSituation s, std::uint16_t faction,
                                      std::uint32_t seed, const CondCtx& cond,
                                      std::uint8_t triggerVerb) {
    struct Span {
        std::uint16_t first = 0;
        std::uint16_t count = 0;
    };
    Span spans[2];
    int spanN = 0;
    if (faction < kSocietyCount) {
        const auto fSlot = static_cast<std::uint8_t>(faction);
        const std::uint16_t cc = speech_cond_count(s, fSlot);
        if (cc > 0) spans[spanN++] = {speech_bucket(s, fSlot).first, cc};
    }
    const std::uint16_t anyCc = speech_cond_count(s, kSpeechAnySlot);
    if (anyCc > 0) spans[spanN++] = {speech_bucket(s, kSpeechAnySlot).first, anyCc};
    if (spanN == 0) return kSpeechNoLine;

    int bestPrio = -1;
    std::uint16_t bestFresh = kSpeechNoLine;
    std::uint32_t freshSeen = 0;
    std::uint16_t bestAny = kSpeechNoLine;
    std::uint32_t anySeen = 0;

    for (int si = 0; si < spanN; ++si) {
        const std::uint16_t end =
            static_cast<std::uint16_t>(spans[si].first + spans[si].count);
        for (std::uint16_t idx = spans[si].first; idx < end; ++idx) {
            const SpeechMeta& m = kSpeechMeta[idx];
            if (static_cast<int>(m.prio) < bestPrio) break;
            if (m.onVerb != triggerVerb) continue;
            if (!speech_gate_before_speak(mem, ctx, s, cond, idx)) continue;
            if (m.when != kNoCond && !cond_eval(cond, m.when)) continue;
            if (static_cast<int>(m.prio) > bestPrio) {
                bestPrio = static_cast<int>(m.prio);
                bestFresh = kSpeechNoLine;
                freshSeen = 0;
                bestAny = kSpeechNoLine;
                anySeen = 0;
            }
            const std::uint32_t h = hash3(speaker, seed ^ 0x51C0u, idx);
            ++anySeen;
            if (rand_below(h, anySeen) == 0u) bestAny = idx;
            if (!speech_in_recent(mem, slot, tag, idx, true)) {
                ++freshSeen;
                if (rand_below(h ^ kRerollSalt, freshSeen) == 0u)
                    bestFresh = idx;
            }
        }
    }
    return bestFresh != kSpeechNoLine ? bestFresh : bestAny;
}

NpcId speech_find_banter_partner(const CondCtx& cond, const NpcPool& pool,
                                 NpcId speaker, std::uint8_t speakerVoice) {
    if (cond.view == nullptr || cond.view->body.reg == nullptr)
        return kInvalidNpc;
    const Registry& reg = *cond.view->body.reg;
    if (!reg.valid(cond.self)) return kInvalidNpc;
    const Transform* selfTr = reg.try_get<const Transform>(cond.self);
    if (selfTr == nullptr) return kInvalidNpc;
    const float maxD2 = kSpeechRange * kSpeechRange;
    NpcId bestDiffVoice = kInvalidNpc;
    float bestDiffD2 = maxD2;
    NpcId bestSameVoice = kInvalidNpc;
    float bestSameD2 = maxD2;
    for (auto e : reg.view<const NpcRef, const Transform>()) {
        if (e == cond.self || e == cond.partner) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != selfTr->layer) continue;
        const NpcId nid = reg.get<const NpcRef>(e).id;
        if (nid == kInvalidNpc || nid == speaker || !pool.valid(nid)) continue;
        const float dx = wrap_delta_f(selfTr->pos.x, t.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(selfTr->pos.y, t.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(selfTr->pos.z, t.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= maxD2) continue;
        const std::uint8_t v = speech_voice_identity(pool, nid).voiceIdx;
        if (v != speakerVoice) {
            if (d2 < bestDiffD2) {
                bestDiffD2 = d2;
                bestDiffVoice = nid;
            }
        } else if (d2 < bestSameD2) {
            bestSameD2 = d2;
            bestSameVoice = nid;
        }
    }
    return bestDiffVoice != kInvalidNpc ? bestDiffVoice : bestSameVoice;
}

void speech_record_post_say(SpeechMemory& mem, const NpcPool& pool,
                            NpcId speaker, const SpeechContext& ctx,
                            const CondCtx* cond, std::uint16_t idx,
                            std::uint32_t seed, std::uint8_t hop) {
    if (idx >= kSpeechLineCount) return;
    const SpeechMeta& m = kSpeechMeta[idx];
    if ((m.flags & kSpeechFlagOncePerFloor) != 0u)
        speech_once_mark(mem, ctx.floorZ, idx);
    if ((m.flags & kSpeechFlagExpectReply) != 0u &&
        m.afterVerb != kVerbNone && cond != nullptr && cond->view != nullptr &&
        cond->view->body.tick != nullptr && hop < kSpeechBanterMaxHops) {
        const std::uint8_t myVoice =
            speech_voice_identity(pool, speaker).voiceIdx;
        const NpcId listener =
            speech_find_banter_partner(*cond, pool, speaker, myVoice);
        if (listener != kInvalidNpc) {
            speech_banter_enqueue(mem.banter, listener, speaker, m.afterVerb,
                                  *cond->view->body.tick, hop, seed);
        }
    }
}

} // namespace

std::uint16_t speech_line_count(SpeechSituation s, std::uint16_t faction) {
    const LineUnion u = line_union(s, faction);
    return static_cast<std::uint16_t>(u.total);
}

std::uint16_t speech_line_index(NpcId speaker, SpeechSituation s,
                                std::uint16_t faction, std::uint32_t seed) {
    const LineUnion u = line_union(s, faction);
    if (u.total == 0) return kSpeechNoLine;  // generator-gated unreachable

    // Ситуация в ключе хеша: иначе вся толпа сменила бы реплики согласованно со сменой настроения
    const std::uint32_t key = static_cast<std::uint32_t>(s) |
                              (static_cast<std::uint32_t>(faction) << 8);
    const std::uint32_t h = hash3(speaker, key, seed);
    return at(u, rand_below(h, u.total));
}

const char* speech_text(std::uint16_t index) {
    if (index >= kSpeechLineCount)
        return kSpeechText[speech_bucket(SpeechSituation::Ambient, kSpeechAnySlot).first];
    return kSpeechText[index];
}

SpeechContext speech_context(const Registry& reg, const NpcPool& pool, NpcId speaker,
                             std::uint8_t samosborPhase) {
    SpeechContext c;
    c.samosborPhase = samosborPhase;

    NpcPool& p = const_cast<NpcPool&>(pool);
    if (p.valid(speaker)) {
        c.hp = p.hp(speaker);
        c.maxHp = p.max_hp(speaker);
        c.needs = p.needs(speaker);
        const RpgStats& r = p.rpg(speaker);
        c.psi = r.psi;
        c.maxPsi = max_psi(r);
        const std::int16_t fl = p.floor(speaker);
        c.floorZ = (fl == kNoFloorLabel) ? 0 : fl;
    }
    if (samosborPhase == static_cast<std::uint8_t>(SamosborPhase::Aftermath))
        c.envFlags |= SpeechEnvPostRaid;

    // The committed verb lives on the embodied entity, not the record. One linear
    // pass over the embodied set, at most once per kSpeechCooldownTicks.
    for (auto e : reg.view<const NpcRef, const AiBrain>()) {
        if (reg.get<const NpcRef>(e).id != speaker) continue;
        c.verb = reg.get<const AiBrain>(e).currentVerb;
        break;
    }
    return c;
}

SpeechSituation speech_situation(const SpeechContext& c) {
    if (c.samosborPhase == static_cast<std::uint8_t>(SamosborPhase::Warning))
        return SpeechSituation::Hide;
    if (c.samosborPhase == static_cast<std::uint8_t>(SamosborPhase::Active))
        return SpeechSituation::Fog;

    // Глагольные ситуации — из колонки speech_group (verbs.csv). Порядок прежний:
    // бой/бегство раньше крови, кровь раньше нужд; none/неизвестный глагол — вниз.
    const bool haveVerb = c.verb < kVerbCount;
    const VerbSpeechGroup group =
        haveVerb ? kVerbSpeechGroup[c.verb] : VerbSpeechGroup::None;

    // Порога опасности нет: бегство решает score_verbs, второй порог разошёлся бы с мозгом
    if (group == VerbSpeechGroup::Alarm) return SpeechSituation::Combat;
    if (group == VerbSpeechGroup::Fear) return SpeechSituation::Fear;

    // 3. Hurt. Checked before the needs because blood outranks lunch.
    if (group == VerbSpeechGroup::Care) return SpeechSituation::Wounded;
    if (c.maxHp > 0 &&
        static_cast<float>(c.hp) <=
            static_cast<float>(c.maxHp) * kSpeechWoundedHpFrac)
        return SpeechSituation::Wounded;

    // 4. The fog has been and gone.
    if (c.samosborPhase == static_cast<std::uint8_t>(SamosborPhase::Aftermath))
        return SpeechSituation::After;

    // 5. Needs, from the committed verb first. Позиция прежнего switch по
    // IntentId — ДО severity-фолбэка, поэтому нужды НЕ в speech_group.
    if (haveVerb) {
        switch (c.verb) {
            case kVerbEat:    return SpeechSituation::Hunger;
            case kVerbDrink:  return SpeechSituation::Thirst;
            case kVerbSleep:  return SpeechSituation::Sleep;
            case kVerbToilet: return SpeechSituation::Relief;
            default: break;
        }
    }

    if (c.needs.seeded != 0) {
        float best = 0.0f;
        SpeechSituation pick = SpeechSituation::Ambient;
        const NeedsFloat ndf = needs_unpack(c.needs);
        const float sev[4] = {
            reserve_severity(ndf.food, kFoodWarnAt),
            reserve_severity(ndf.water, kWaterWarnAt),
            reserve_severity(ndf.sleep, kSleepWarnAt),
            std::max(pressure_severity(ndf.pee, kPeeWarnAt),
                       pressure_severity(ndf.poo, kPooWarnAt)),
        };
        const SpeechSituation kMap[4] = {
            SpeechSituation::Hunger, SpeechSituation::Thirst,
            SpeechSituation::Sleep, SpeechSituation::Relief,
        };
        for (int i = 0; i < 4; ++i) {
            if (sev[i] > best) {
                best = sev[i];
                pick = kMap[i];
            }
        }
        if (best > 0.0f) return pick;
    }

    // 6. What it was doing.
    if (group == VerbSpeechGroup::Smalltalk) return SpeechSituation::Social;
    if (group == VerbSpeechGroup::Work) return SpeechSituation::Work;

    return SpeechSituation::Ambient;
}

const char* speech_say(SpeechMemory& mem, NpcId speaker, SpeechSituation s,
                       std::uint16_t faction, std::uint32_t seed,
                       std::uint16_t* outIndex) {
    const std::size_t slot =
        static_cast<std::size_t>(speaker) & (kSpeechMemorySlots - 1u);
    const std::uint32_t tag = static_cast<std::uint32_t>(speaker) + 1u;
    const LineUnion u = line_union(s, faction);
    const bool checkRing = u.total > 4u;

    std::uint16_t idx = speech_line_index(speaker, s, faction, seed);
    if (speech_in_recent(mem, slot, tag, idx, checkRing)) {
        idx = speech_line_index(speaker, s, faction, seed ^ kRerollSalt);
        if (speech_in_recent(mem, slot, tag, idx, checkRing)) {
            const std::uint32_t p = position_of(u, idx);
            if (u.total > 1u && p < u.total) {
                const std::uint32_t maxStep = u.total < 6u ? u.total : 6u;
                for (std::uint32_t step = 1u; step < maxStep; ++step) {
                    const std::uint16_t cand = at(u, (p + step) % u.total);
                    if (!speech_in_recent(mem, slot, tag, cand, checkRing)) {
                        idx = cand;
                        break;
                    }
                }
                if (mem.owner[slot] == tag && idx == mem.last[slot])
                    idx = at(u, (p + 1u) % u.total);
            }
        }
    }

    speech_remember(mem, slot, tag, idx);
    if (outIndex != nullptr) *outIndex = idx;
    return speech_text(idx);
}

NpcId nearest_speaker(const Registry& reg, LayerId layer, const vec3& earPos,
                      Entity self) {
    NpcId best = kInvalidNpc;
    float bestD2 = kSpeechRange * kSpeechRange;
    for (auto e : reg.view<const NpcRef, const Transform>()) {
        if (e == self) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const float dx = wrap_delta_f(earPos.x, t.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(earPos.y, t.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(earPos.z, t.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= bestD2) continue;
        const NpcId id = reg.get<const NpcRef>(e).id;
        if (id == kInvalidNpc) continue;
        bestD2 = d2;
        best = id;
    }
    return best;
}

const char* speech_say(SpeechMemory& mem, const NpcPool& pool, NpcId speaker,
                       const SpeechContext& ctx, std::uint32_t seed,
                       SpeechSituation* outSituation, const CondCtx* cond,
                       std::uint8_t triggerVerb, std::uint16_t* outIndex) {
    NpcPool& p = const_cast<NpcPool&>(pool);
    const SpeechSituation s = speech_situation(ctx);
    if (outSituation != nullptr) *outSituation = s;
    const std::uint16_t fac = p.faction(speaker);
    if (cond != nullptr) {
        const std::size_t slot =
            static_cast<std::size_t>(speaker) & (kSpeechMemorySlots - 1u);
        const std::uint32_t tag = static_cast<std::uint32_t>(speaker) + 1u;
        const std::uint16_t cidx = speech_pick_conditional(
            mem, slot, tag, speaker, ctx, s, fac, seed, *cond, triggerVerb);
        if (cidx != kSpeechNoLine) {
            speech_remember(mem, slot, tag, cidx);
            speech_record_post_say(
                mem, pool, speaker, ctx, cond, cidx, seed,
                triggerVerb == kVerbNone ? 0u : 1u);
            if (outIndex != nullptr) *outIndex = cidx;
            return speech_text(cidx);
        }
    }
    std::uint16_t fbIdx = kSpeechNoLine;
    const char* line = speech_say(mem, speaker, s, fac, seed, &fbIdx);
    if (cond != nullptr) {
        speech_record_post_say(mem, pool, speaker, ctx, cond, fbIdx, seed,
                               triggerVerb == kVerbNone ? 0u : 1u);
    }
    if (outIndex != nullptr) *outIndex = fbIdx;
    return line;
}

namespace {

static_assert(static_cast<std::size_t>(GrammarTag::Ambient) == 0 &&
                  static_cast<std::size_t>(GrammarTag::Work) == 12,
              "first 13 GrammarTag entries must align with SpeechSituation");

constexpr std::uint16_t kNoGrammarClause = 0xFFFFu;
constexpr std::uint8_t kGrammarRhythmCount = 9;
constexpr std::size_t kEchoMinWordBytes = 6;
constexpr std::size_t kEchoMaxWordBytes = 48;

std::uint8_t compute_madness(const SpeechContext& ctx, std::uint16_t faction) {
    const float psiFrac =
        ctx.maxPsi > 0
            ? std::clamp(static_cast<float>(ctx.psi) / static_cast<float>(ctx.maxPsi),
                         0.0f, 1.0f)
            : 1.0f;
    const bool deep =
        (ctx.floorZ != kNoFloorLabel) && (ctx.floorZ <= -2 || ctx.floorZ >= 15);
    const bool activeFog =
        ctx.samosborPhase == static_cast<std::uint8_t>(SamosborPhase::Active);
    const bool warnFog =
        ctx.samosborPhase == static_cast<std::uint8_t>(SamosborPhase::Warning);
    const bool cult = faction == static_cast<std::uint16_t>(Faction::Cultists);
    const bool wild = faction == static_cast<std::uint16_t>(Faction::Wild);

    int m = 0;
    if (psiFrac < 0.15f) m = 3;
    else if (psiFrac < 0.35f) m = 2;
    else if (psiFrac < 0.60f) m = 1;

    if (activeFog) m = std::max(m, 2) + ((m >= 2 || cult || deep) ? 1 : 0);
    else if (warnFog) m = std::max(m, 1);

    if (deep && m < 2 && (psiFrac < 0.80f || cult || warnFog || activeFog)) ++m;
    if (cult && m == 0 && (deep || warnFog || activeFog || psiFrac < 0.75f)) m = 1;
    if (wild && m == 0 && (psiFrac < 0.55f || activeFog)) m = 1;
    if (m > 3) m = 3;
    return static_cast<std::uint8_t>(m);
}

GrammarTag resolve_core_tag(const SpeechContext& ctx, SpeechSituation sit,
                            std::uint32_t roll) {
    if (sit == SpeechSituation::Hide || sit == SpeechSituation::Fog ||
        sit == SpeechSituation::Combat || sit == SpeechSituation::Fear ||
        sit == SpeechSituation::Wounded) {
        return static_cast<GrammarTag>(sit);
    }
    if ((ctx.envFlags & SpeechEnvGas) != 0) return GrammarTag::Gas;
    if (sit == SpeechSituation::Hunger || sit == SpeechSituation::Thirst ||
        sit == SpeechSituation::Sleep || sit == SpeechSituation::Relief ||
        sit == SpeechSituation::After) {
        return static_cast<GrammarTag>(sit);
    }
    if ((ctx.envFlags & SpeechEnvPostRaid) != 0) return GrammarTag::PostRaid;
    if ((ctx.envFlags & SpeechEnvDark) != 0 && sit == SpeechSituation::Ambient)
        return GrammarTag::Dark;
    if ((ctx.envFlags & SpeechEnvBarter) != 0 &&
        (sit == SpeechSituation::Ambient || sit == SpeechSituation::Social))
        return GrammarTag::Barter;
    const bool deep =
        (ctx.floorZ != kNoFloorLabel) && (ctx.floorZ <= -2 || ctx.floorZ >= 15);
    if (deep && sit == SpeechSituation::Ambient && (roll & 1u) != 0u)
        return GrammarTag::Deep;
    return static_cast<GrammarTag>(sit);
}

GrammarTag resolve_detail_tag(GrammarTag coreTag, const SpeechContext& ctx,
                              std::uint32_t roll) {
    if (coreTag == GrammarTag::Gas) return GrammarTag::Gas;
    if (coreTag == GrammarTag::Dark) return GrammarTag::Dark;
    if (coreTag == GrammarTag::Deep) return GrammarTag::Deep;
    if (coreTag == GrammarTag::Combat || coreTag == GrammarTag::Fear ||
        coreTag == GrammarTag::Hide || coreTag == GrammarTag::Fog ||
        coreTag == GrammarTag::PostRaid) {
        return GrammarTag::Alarm;
    }
    if (coreTag == GrammarTag::Hunger || coreTag == GrammarTag::Thirst ||
        coreTag == GrammarTag::Sleep || coreTag == GrammarTag::Relief ||
        coreTag == GrammarTag::Wounded) {
        return (roll % 4u == 0u) ? GrammarTag::Any : GrammarTag::Need;
    }
    const bool deep =
        (ctx.floorZ != kNoFloorLabel) && (ctx.floorZ <= -2 || ctx.floorZ >= 15);
    if (deep && (roll & 1u) != 0u) return GrammarTag::Deep;
    return GrammarTag::Any;
}

std::uint16_t pick_span_clause(const SpeechGrammarSpan& sp, std::uint8_t minBand,
                               std::uint8_t maxBand, std::uint32_t h) {
    if (sp.count == 0) return kNoGrammarClause;
    std::uint32_t eligible = 0;
    for (std::uint16_t i = 0; i < sp.count; ++i) {
        const std::uint8_t b = kSpeechGrammarClauses[sp.first + i].psiBand;
        if (b == 3u || (b >= minBand && b <= maxBand)) ++eligible;
    }
    if (eligible == 0) return kNoGrammarClause;
    std::uint32_t target = rand_below(h, eligible);
    for (std::uint16_t i = 0; i < sp.count; ++i) {
        const std::uint8_t b = kSpeechGrammarClauses[sp.first + i].psiBand;
        if (b == 3u || (b >= minBand && b <= maxBand)) {
            if (target == 0) return static_cast<std::uint16_t>(sp.first + i);
            --target;
        }
    }
    return sp.first;
}

std::uint16_t pick_clause(GrammarSlot slot, GrammarTag tag, std::uint8_t facSlot,
                          std::uint8_t minBand, std::uint8_t maxBand,
                          std::uint32_t h, std::uint32_t specPct) {
    const SpeechGrammarSpan& spFac =
        facSlot < kSpeechGrammarAnyFaction
            ? speech_grammar_span(slot, tag, facSlot)
            : SpeechGrammarSpan{0, 0};
    const SpeechGrammarSpan& spAny =
        speech_grammar_span(slot, tag, kSpeechGrammarAnyFaction);

    if (spFac.count > 0 && (spAny.count == 0 || (h % 100u) < specPct)) {
        const std::uint16_t idx = pick_span_clause(spFac, minBand, maxBand, hash_u32(h));
        if (idx != kNoGrammarClause) return idx;
    }
    if (spAny.count > 0) {
        const std::uint16_t idx = pick_span_clause(spAny, minBand, maxBand, hash_u32(h ^ 0x517cc1b7u));
        if (idx != kNoGrammarClause) return idx;
    }
    if (spFac.count > 0) {
        return pick_span_clause(spFac, minBand, maxBand, hash_u32(h ^ 0x9e3779b9u));
    }
    return kNoGrammarClause;
}

std::uint8_t pick_rhythm(std::uint16_t faction, bool urgent, std::uint8_t madness,
                         std::uint32_t roll) {
    const std::uint32_t r = roll % 100u;
    if (madness >= 3) {
        if (r < 45u) return 7u;
        if (r < 90u) return 8u;
        return urgent ? 1u : 2u;
    }
    if (madness == 2) {
        if (r < 45u) return 7u;
        if (r < 70u) return 8u;
        if (urgent) return (r < 85u) ? 1u : 4u;
        return (r < 85u) ? 5u : 2u;
    }
    if (madness == 1) {
        if (r < 35u) return 7u;
    }

    if (urgent) {
        if (r < 18u) return 0u;
        if (r < 52u) return 1u;
        if (r < 76u) return 4u;
        if (r < 90u) return 2u;
        return 6u;
    }

    if (faction == static_cast<std::uint16_t>(Faction::Liquidators) ||
        faction == static_cast<std::uint16_t>(Faction::Wild)) {
        if (r < 34u) return 1u;
        if (r < 64u) return 4u;
        if (r < 80u) return 2u;
        if (r < 92u) return 6u;
        return 3u;
    }
    if (faction == static_cast<std::uint16_t>(Faction::Scientists)) {
        if (r < 24u) return 2u;
        if (r < 50u) return 5u;
        if (r < 74u) return 6u;
        if (r < 88u) return 1u;
        return 4u;
    }
    if (faction == static_cast<std::uint16_t>(Faction::Cultists)) {
        if (r < 26u) return 3u;
        if (r < 50u) return 1u;
        if (r < 74u) return 6u;
        if (r < 88u) return 5u;
        return 2u;
    }
    if (r < 16u) return 1u;
    if (r < 34u) return 2u;
    if (r < 48u) return 3u;
    if (r < 64u) return 4u;
    if (r < 82u) return 5u;
    return 6u;
}

std::size_t utf8_safe_prefix(const char* s, std::size_t maxBytes) {
    std::size_t n = 0;
    while (n < maxBytes && s[n] != '\0') {
        const unsigned char b = static_cast<unsigned char>(s[n]);
        std::size_t seq = 1;
        if (b < 0x80u) seq = 1;
        else if ((b & 0xE0u) == 0xC0u) seq = 2;
        else if ((b & 0xF0u) == 0xE0u) seq = 3;
        else if ((b & 0xF8u) == 0xF0u) seq = 4;
        else break;
        if (n + seq > maxBytes) break;
        bool ok = true;
        for (std::size_t k = 1; k < seq; ++k) {
            if ((static_cast<unsigned char>(s[n + k]) & 0xC0u) != 0x80u) {
                ok = false;
                break;
            }
        }
        if (!ok) break;
        n += seq;
    }
    return n;
}

bool append_clause(char* out, std::size_t cap, std::size_t& pos, std::uint16_t clauseIdx) {
    if (clauseIdx >= kSpeechGrammarCount) return false;
    const char* text = kSpeechGrammarRu[clauseIdx];
    if (text == nullptr || text[0] == '\0') return false;
    const std::size_t len = std::strlen(text);
    const char* sep = kSpeechGrammarRu[kSpeechGrammarSepSpace];
    const std::size_t sepLen = (pos > 0) ? std::strlen(sep) : 0u;

    if (pos == 0) {
        const std::size_t fit = utf8_safe_prefix(text, cap - 1u);
        if (fit == 0) return false;
        std::memcpy(out, text, fit);
        pos = fit;
        out[pos] = '\0';
        return true;
    }
    if (pos + sepLen + len >= cap) return false;
    std::memcpy(out + pos, sep, sepLen);
    pos += sepLen;
    std::memcpy(out + pos, text, len);
    pos += len;
    out[pos] = '\0';
    return true;
}

bool is_upper_cyrillic_or_ascii(const char* s, std::size_t len) {
    if (len == 0) return true;
    const unsigned char b0 = static_cast<unsigned char>(s[0]);
    if (b0 >= 'A' && b0 <= 'Z') return true;
    if (b0 == 0xD0u && len >= 2) {
        const unsigned char b1 = static_cast<unsigned char>(s[1]);
        if ((b1 >= 0x90u && b1 <= 0xAFu) || b1 == 0x81u) return true;
    }
    return false;
}

bool append_echo(char* out, std::size_t cap, std::size_t& pos) {
    if (pos < kEchoMinWordBytes + 2u) return false;
    const char* ellMid = kSpeechGrammarRu[kSpeechGrammarSepEchoMid];
    const char* ellEnd = kSpeechGrammarRu[kSpeechGrammarSepEchoEnd];
    const std::size_t midLen = std::strlen(ellMid);
    const std::size_t endLen = std::strlen(ellEnd);

    std::size_t end = pos;
    if (end >= endLen && std::memcmp(out + end - endLen, ellEnd, endLen) == 0) {
        end -= endLen;
    } else {
        const char tail = out[end - 1u];
        if (tail == '.' || tail == '!' || tail == '?') --end;
    }

    std::size_t start = end;
    while (start > 0 && out[start - 1u] != ' ') --start;
    if (start == 0) return false;
    const std::size_t wordLen = end - start;
    if (wordLen < kEchoMinWordBytes || wordLen > kEchoMaxWordBytes) return false;
    if (is_upper_cyrillic_or_ascii(out + start, wordLen)) return false;

    for (std::size_t i = start; i < end; ++i) {
        const unsigned char c = static_cast<unsigned char>(out[i]);
        if (c == ',' || c == ':' || c == ';' || c == '.' || c == '!' || c == '?')
            return false;
    }
    if (end + midLen + wordLen + endLen >= cap) return false;

    char wordBuf[kEchoMaxWordBytes];
    std::memcpy(wordBuf, out + start, wordLen);
    pos = end;
    std::memcpy(out + pos, ellMid, midLen);
    pos += midLen;
    std::memcpy(out + pos, wordBuf, wordLen);
    pos += wordLen;
    std::memcpy(out + pos, ellEnd, endLen);
    pos += endLen;
    out[pos] = '\0';
    return true;
}

} // namespace

std::size_t speech_compose(SpeechMemory& mem, NpcId speaker,
                           const SpeechContext& ctx, std::uint16_t faction,
                           std::uint32_t seed, char* out, std::size_t cap,
                           SpeechComposeInfo* outInfo) {
    if (out == nullptr || cap == 0) return 0;
    out[0] = '\0';
    if (cap == 1) return 0;

    const SpeechSituation sit = speech_situation(ctx);
    const std::uint8_t facSlot =
        faction < kFactionCount ? static_cast<std::uint8_t>(faction)
                                : kSpeechGrammarAnyFaction;
    const std::uint8_t madness = compute_madness(ctx, faction);

    const std::size_t memSlot =
        static_cast<std::size_t>(speaker) & (kSpeechMemorySlots - 1u);
    const std::uint32_t ownerTag = static_cast<std::uint32_t>(speaker) + 1u;
    const std::uint16_t prevSig =
        (mem.owner[memSlot] == ownerTag) ? mem.last[memSlot] : kSpeechNoLine;

    std::uint32_t workSeed = seed;
    std::uint8_t rhythm = 0;
    std::uint16_t openIdx = kNoGrammarClause;
    std::uint16_t coreIdx = kNoGrammarClause;
    std::uint16_t detailIdx = kNoGrammarClause;
    std::uint16_t tailIdx = kNoGrammarClause;
    std::uint16_t shiftIdx = kNoGrammarClause;
    std::uint16_t sig = 0;

    for (int attempt = 0; attempt < 2; ++attempt) {
        const std::uint32_t key = static_cast<std::uint32_t>(sit) |
                                  (static_cast<std::uint32_t>(facSlot) << 8) |
                                  (static_cast<std::uint32_t>(madness) << 16) |
                                  (static_cast<std::uint32_t>(ctx.envFlags) << 20);
        const std::uint32_t h0 = hash3(speaker, key, workSeed);
        const std::uint32_t h1 = hash_u32(h0 ^ 0x6a09e667u);
        const std::uint32_t h2 = hash_u32(h1 ^ 0xbb67ae85u);
        const std::uint32_t h3 = hash_u32(h2 ^ 0x3c6ef372u);
        const std::uint32_t h4 = hash_u32(h3 ^ 0xa54ff53au);
        const std::uint32_t h5 = hash_u32(h4 ^ 0x510e527fu);

        const GrammarTag coreTag = resolve_core_tag(ctx, sit, h0);
        const bool urgent =
            coreTag == GrammarTag::Hide || coreTag == GrammarTag::Fog ||
            coreTag == GrammarTag::Combat || coreTag == GrammarTag::Fear ||
            coreTag == GrammarTag::Wounded || coreTag == GrammarTag::Gas;
        const GrammarTag detailTag = resolve_detail_tag(coreTag, ctx, h1);
        const GrammarTag tailTag =
            (coreTag == GrammarTag::Hide || coreTag == GrammarTag::Fog ||
             coreTag == GrammarTag::Combat || coreTag == GrammarTag::Fear)
                ? GrammarTag::Alarm
                : GrammarTag::Any;

        rhythm = pick_rhythm(faction, urgent, madness, h0);
        if (rhythm >= kGrammarRhythmCount) rhythm = 1u;

        openIdx = pick_clause(GrammarSlot::Open, GrammarTag::Any, facSlot, 0u, 3u, h1, 82u);
        coreIdx = pick_clause(GrammarSlot::Core, coreTag, facSlot, 0u, 3u, h2, 28u);
        detailIdx = pick_clause(GrammarSlot::Detail, detailTag, kSpeechGrammarAnyFaction, 0u, 3u, h3, 0u);
        tailIdx = pick_clause(GrammarSlot::Tail, tailTag, facSlot, 0u, 3u, h4, 60u);

        if (madness >= 1) {
            const std::uint8_t minB = (madness >= 3) ? 2u : 1u;
            const std::uint8_t maxB = (madness == 1) ? 1u : 2u;
            shiftIdx = pick_clause(GrammarSlot::Shift, GrammarTag::Any,
                                   kSpeechGrammarAnyFaction, minB, maxB, h5, 0u);
        } else {
            shiftIdx = kNoGrammarClause;
        }

        const std::uint32_t mix =
            static_cast<std::uint32_t>(coreIdx) ^
            (static_cast<std::uint32_t>(openIdx) << 3) ^
            (static_cast<std::uint32_t>(tailIdx) << 5) ^
            (static_cast<std::uint32_t>(shiftIdx) << 7);
        sig = static_cast<std::uint16_t>((mix & 0x0FFFu) |
                                         (static_cast<std::uint16_t>(rhythm & 0x0Fu) << 12));
        if (sig != prevSig) break;
        workSeed ^= kRerollSalt;
    }

    std::size_t pos = 0;
    std::uint8_t clauses = 0;
    auto push = [&](std::uint16_t idx) -> bool {
        if (append_clause(out, cap, pos, idx)) {
            ++clauses;
            return true;
        }
        return false;
    };
    auto reset_buf = [&]() {
        pos = 0;
        clauses = 0;
        out[0] = '\0';
    };

    switch (rhythm) {
        case 0:
            push(coreIdx);
            break;
        case 1:
            push(openIdx);
            if (!push(coreIdx)) {
                reset_buf();
                push(coreIdx);
            }
            break;
        case 2:
            push(coreIdx);
            push(detailIdx);
            break;
        case 3:
            push(detailIdx);
            push(tailIdx);
            break;
        case 4:
            push(coreIdx);
            push(tailIdx);
            break;
        case 5:
            push(openIdx);
            push(detailIdx);
            if (!push(coreIdx)) {
                reset_buf();
                push(openIdx);
                push(coreIdx);
            }
            break;
        case 6:
            push(openIdx);
            push(coreIdx);
            push(tailIdx);
            break;
        case 7:
            push(openIdx);
            push(coreIdx);
            if (!push(shiftIdx)) {
                reset_buf();
                push(coreIdx);
                push(shiftIdx);
            }
            break;
        case 8:
            push(openIdx);
            if (!push(shiftIdx)) {
                reset_buf();
                push(shiftIdx);
            }
            push(tailIdx);
            break;
        default:
            push(coreIdx);
            break;
    }

    if (pos == 0) {
        const char* fb = speech_say(mem, speaker, sit, faction, seed);
        const std::size_t fit = utf8_safe_prefix(fb, cap - 1u);
        std::memcpy(out, fb, fit);
        pos = fit;
        out[pos] = '\0';
        clauses = pos > 0 ? 1u : 0u;
    }

    bool echoed = false;
    if (madness >= 1 && pos > 0) {
        const std::uint32_t echoRoll =
            hash3(speaker, static_cast<std::uint32_t>(madness) | 0xE000u, workSeed) % 100u;
        const std::uint32_t echoChance =
            (madness == 1) ? 15u : ((madness == 2) ? 35u : 55u);
        if (echoRoll < echoChance) echoed = append_echo(out, cap, pos);
    }

    mem.owner[memSlot] = ownerTag;
    mem.last[memSlot] = sig;

    if (outInfo != nullptr) {
        outInfo->situation = sit;
        outInfo->rhythm = rhythm;
        outInfo->madness = madness;
        outInfo->clauses = clauses;
        outInfo->echoed = echoed;
    }
    return pos;
}

} // namespace giga::game
