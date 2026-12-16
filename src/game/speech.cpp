#include "game/speech.h"
#include <algorithm>

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h" // AiBrain::currentVerb в speech_context
#include "game/combat.h"
#include "game/embody.h"
#include "game/needs.h"
#include "game/samosbor.h"
#include "world/types.h"

namespace giga::game {

// Б28 §3 этап 4: static_assert на НОМЕРА IntentId снесён вместе с самим enum —
// глагольные ситуации идут через колонку speech_group (verbs.csv), порядок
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
        c.needs = p.needs(speaker);   // `seeded` travels with it, and gates the fallback
    }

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

    // Б28 §1: глагольные ситуации — из колонки speech_group (verbs.csv).
    // Порядок прежний: бой/бегство раньше крови, кровь раньше нужд, работа —
    // после нужд. none/неизвестный глагол — выпадает вниз, как раньше.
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
        const float sev[4] = {
            reserve_severity(c.needs.food, kFoodWarnAt),
            reserve_severity(c.needs.water, kWaterWarnAt),
            reserve_severity(c.needs.sleep, kSleepWarnAt),
            std::max(pressure_severity(c.needs.pee, kPeeWarnAt),
                       pressure_severity(c.needs.poo, kPooWarnAt)),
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
    // `owner` holds speaker+1, so a zeroed table reads as empty rather than as
    // "speaker 0 last said line 0".
    const std::uint32_t tag = static_cast<std::uint32_t>(speaker) + 1u;
    const bool mine = mem.owner[slot] == tag;
    const std::uint16_t prev = mine ? mem.last[slot] : kSpeechNoLine;

    std::uint16_t idx = speech_line_index(speaker, s, faction, seed);
    if (idx == prev) {
        idx = speech_line_index(speaker, s, faction, seed ^ kRerollSalt);
        if (idx == prev) {
            const LineUnion u = line_union(s, faction);
            const std::uint32_t p = position_of(u, idx);
            if (u.total > 1 && p < u.total) idx = at(u, (p + 1u) % u.total);
        }
    }

    mem.owner[slot] = tag;
    mem.last[slot] = idx;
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
                       SpeechSituation* outSituation) {
    NpcPool& p = const_cast<NpcPool&>(pool);
    const SpeechSituation s = speech_situation(ctx);
    if (outSituation != nullptr) *outSituation = s;
    return speech_say(mem, speaker, s, p.faction(speaker), seed);
}

} // namespace giga::game
