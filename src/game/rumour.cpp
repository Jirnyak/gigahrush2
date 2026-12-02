#include "core/rng.h"
#include "game/rumour.h"

#include <cstdio>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/faction_relations.h"
#include "game/prey.h"
#include "game/mob_spawn.h"
#include "game/samosbor.h"
#include "world/types.h"

namespace giga::game {

namespace {


std::uint16_t sample_live_mob_kind(const Registry& reg, LayerId layer,
                                   std::uint32_t roll, std::uint32_t& countOut) {
    std::uint32_t seen = 0;
    std::uint16_t pick = 0xFFFFu;
    for (auto e : reg.view<const MobRef, const Transform>()) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        if (reg.get<const Transform>(e).layer != layer) continue;
        ++seen;
        if (roll % seen == 0) pick = reg.get<const MobRef>(e).kind;
        roll = hash_u32(roll);
    }
    countOut = seen;
    return pick;
}

} // namespace

Faction dominant_faction(const NpcPool& pool, int floorNumber) {
    std::uint32_t tally[kFactionCount] = {};
    for (NpcId id : const_cast<NpcPool&>(pool).floor_bucket(
             static_cast<std::int16_t>(floorNumber))) {
        ++tally[body_row(pool, id)];
    }
    std::size_t best = 0;
    for (std::size_t i = 1; i < kFactionCount; ++i)
        if (tally[i] > tally[best]) best = i;
    return static_cast<Faction>(best);
}

NpcId nearest_speaker(const Registry& reg, LayerId layer) {
    // The listener.
    Entity ear = entt::null;
    vec3 earPos{0, 0, 0};
    for (auto e : reg.view<const CameraTag, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        ear = e;
        earPos = t.pos;
        break;
    }
    if (ear == entt::null) return kInvalidNpc;

    NpcId best = kInvalidNpc;
    float bestD2 = kOverhearRange * kOverhearRange;
    for (auto e : reg.view<const NpcRef, const Transform>()) {
        if (e == ear) continue;                  // you do not overhear yourself
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        // Monsters are not embodied records and carry no NpcRef, so they cannot be
        // reached by this view at all — no explicit exclusion needed.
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

Rumour rumour_for(const Registry& reg, const NpcPool& pool, NpcId speaker,
                  LayerId layer, int floorZ, const SamosborState& sb) {
    Rumour r;
    if (!pool.valid(speaker) || !pool.alive(speaker)) return r;

    const std::uint32_t seed =
        hash_u32(speaker * 0x9e3779b9u ^ static_cast<std::uint32_t>(floorZ * 2654435761u));

    if (sb.phase == static_cast<std::uint8_t>(SamosborPhase::Warning)) {
        r.kind = RumourKind::Imminent;
        r.subject = sb.variant;
        // Round UP, the same way `samosbor_beat_text` does: a line that says "0 s" for
        // the last 999 ms is telling the player the window has shut while it is open.
        r.value = static_cast<std::int32_t>((sb.phaseMs + 999u) / 1000u);
        r.valid = true;
        return r;
    }

    // Which kind of thing this person talks about. Not uniform: a threat warning and
    // the fog schedule are the two most actionable, so they get the larger share.
    const std::uint32_t pick = seed % 100u;
    RumourKind kind;
    if (pick < 30) kind = RumourKind::Threat;
    else if (pick < 55) kind = RumourKind::Fog;
    else if (pick < 75) kind = RumourKind::Wealth;
    else if (pick < 90) kind = RumourKind::Territory;
    else kind = RumourKind::Depth;

    if (kind == RumourKind::Fog) {
        if (sb.phase == static_cast<std::uint8_t>(SamosborPhase::Active)) {
            r.kind = RumourKind::Variant;
            r.subject = sb.variant;
            r.value = static_cast<std::int32_t>(sb.count);
            r.valid = true;
            return r;
        }
        // Только взведённый Idle: в другой фазе phaseMs — чужой остаток, у невзведённых часов — ноль
        if (sb.phase == static_cast<std::uint8_t>(SamosborPhase::Idle) &&
            sb.phaseTotalMs != 0 &&
            sb.phaseMs <= kRumourLullSpeakMs - kSamosborWarningMs) {
            r.kind = RumourKind::Lull;
            r.value = static_cast<std::int32_t>(
                (sb.phaseMs + kSamosborWarningMs + 999u) / 1000u);
            r.valid = true;
            return r;
        }
        if (sb.count > 0 && (seed & 0x00010000u) != 0u) {
            r.kind = RumourKind::Veteran;
            const FogRoster roster =
                samosbor_fog_roster(floorZ, sb.count);
            r.subject = static_cast<std::uint16_t>(roster.n);
            r.value = static_cast<std::int32_t>(sb.count);
            r.valid = true;
            return r;
        }
    }

    switch (kind) {
        case RumourKind::Threat: {
            std::uint32_t live = 0;
            const std::uint16_t k =
                sample_live_mob_kind(reg, layer, hash_u32(seed ^ 0x11u), live);
            // Живых нет — строка о доле тумана: она верна без условий, а пустая угроза была бы ложью
            if (k == 0xFFFFu || live == 0) {
                r.kind = RumourKind::Fog;
                r.value = static_cast<std::int32_t>(
                    samosbor_duty01(floorZ) * 1000.0f);
                r.valid = true;
                return r;
            }
            r.kind = RumourKind::Threat;
            r.subject = k;
            r.value = static_cast<std::int32_t>(live);
            r.valid = true;
            return r;
        }
        case RumourKind::Fog:
            r.kind = kind;
            // Per-mille, so the integer keeps a floor's 1.6% distinguishable from
            // another's 10.0% without carrying a float through a POD.
            r.value = static_cast<std::int32_t>(samosbor_duty01(floorZ) * 1000.0f);
            r.valid = true;
            return r;
        case RumourKind::Wealth:
            r.kind = kind;
            r.value = kLootValueCap[economy_band(floorZ)];
            r.valid = true;
            return r;
        case RumourKind::Territory:
            r.kind = kind;
            r.subject =
                static_cast<std::uint16_t>(dominant_faction(pool, floorZ));
            r.valid = true;
            return r;
        case RumourKind::Depth:
        default:
            r.kind = RumourKind::Depth;
            // The speaker's own read on how deep is survivable, anchored on where the
            // duty cycle crosses half — which is a real threshold, not a mood.
            r.value = floorZ < 0 ? -34 : 34;
            r.valid = true;
            return r;
    }
}

namespace {

// Never leave a truncated multi-byte UTF-8 sequence when snprintf hits `cap`.
bool utf8_safe_terminate(char* out, std::size_t cap, int written) {
    if (written < 0) {
        out[0] = '\0';
        return false;
    }
    const std::size_t w = static_cast<std::size_t>(written);
    if (w < cap) return true;

    std::size_t end = cap - 1u;
    auto byte_at = [&](std::size_t idx) {
        return static_cast<unsigned char>(out[idx]);
    };
    std::size_t start = end;
    while (start > 0 && (byte_at(start - 1u) & 0xC0u) == 0x80u) --start;
    if (start > 0) --start;

    std::size_t expected = 1u;
    const unsigned char lead = byte_at(start);
    if (lead < 0x80u) expected = 1u;
    else if ((lead & 0xE0u) == 0xC0u) expected = 2u;
    else if ((lead & 0xF0u) == 0xE0u) expected = 3u;
    else if ((lead & 0xF8u) == 0xF0u) expected = 4u;
    else expected = cap;

    if (end - start < expected) end = start;
    out[end] = '\0';
    return true;
}

} // namespace

bool rumour_text(const Rumour& r, char* out, std::size_t cap) {
    if (!r.valid || !out || cap < 160) return false;
    int written = -1;
    switch (r.kind) {
        case RumourKind::Threat:
            if (r.subject >= kMobKindCount) return false;
            written = std::snprintf(
                out, cap,
                "\xd0\xa2\xd1\x83\xd1\x82 \xd0\xb2\xd0\xbe\xd0\xb4\xd0\xb8"
                "\xd1\x82\xd1\x81\xd1\x8f %s. \xd0\x98\xd1\x85 %d.",
                mob_name(static_cast<MobKind>(r.subject)),
                static_cast<int>(r.value));
            break;
        case RumourKind::Fog: {
            // Three bands, because the useful information is "often / sometimes /
            // almost always" rather than a percentage nobody can act on.
            const char* how =
                r.value < 100
                    ? "\xd1\x80\xd0\xb5\xd0\xb4\xd0\xba\xd0\xbe"          // rarely
                    : (r.value < 500
                           ? "\xd1\x87\xd0\xb0\xd1\x81\xd1\x82\xd0\xbe"   // often
                           : "\xd0\xbf\xd0\xbe\xd1\x87\xd1\x82\xd0\xb8 "
                             "\xd0\xb2\xd1\x81\xd0\xb5\xd0\xb3\xd0\xb4\xd0\xb0");
            written = std::snprintf(
                out, cap,
                "\xd0\xa1\xd0\xb0\xd0\xbc\xd0\xbe\xd1\x81\xd0\xb1\xd0\xbe"
                "\xd1\x80 \xd0\xb7\xd0\xb4\xd0\xb5\xd1\x81\xd1\x8c %s "
                "(%d.%d%%).",
                how, static_cast<int>(r.value) / 10,
                static_cast<int>(r.value) % 10);
            break;
        }
        case RumourKind::Wealth:
            written = std::snprintf(
                out, cap,
                "\xd0\xa5\xd0\xbe\xd1\x80\xd0\xbe\xd1\x88\xd0\xb5\xd0\xb5 "
                "\xd0\xb7\xd0\xb4\xd0\xb5\xd1\x81\xd1\x8c \xd0\xb8\xd0\xb4"
                "\xd1\x91\xd1\x82 \xd0\xb4\xd0\xbe %d \xd1\x80\xd1\x83\xd0"
                "\xb1.",
                static_cast<int>(r.value));
            break;
        case RumourKind::Territory:
            if (r.subject >= kFactionCount) return false;
            written = std::snprintf(
                out, cap,
                "\xd0\xad\xd1\x82\xd0\xbe\xd1\x82 \xd1\x8d\xd1\x82\xd0\xb0"
                "\xd0\xb6 \xd0\xb4\xd0\xb5\xd1\x80\xd0\xb6\xd0\xb0\xd1\x82"
                " %s.",
                faction_name(static_cast<Faction>(r.subject)));
            break;
        case RumourKind::Imminent:
            written = std::snprintf(
                out, cap,
                "\xd0\xa7\xd0\xb5\xd1\x80\xd0\xb5\xd0\xb7 %d \xd1\x81 "
                "\xd1\x81\xd0\xb0\xd0\xbc\xd0\xbe\xd1\x81\xd0\xb1\xd0\xbe"
                "\xd1\x80: %s. \xd0\x91\xd0\xb5\xd0\xb3\xd0\xb8 \xd0\xba "
                "\xd0\xb3\xd0\xb5\xd1\x80\xd0\xbc\xd0\xb5.",
                static_cast<int>(r.value),
                samosbor_variant_name_ru(
                    static_cast<SamosborVariant>(r.subject)));
            break;
        case RumourKind::Variant:
            written = std::snprintf(
                out, cap, "\xd0\x98\xd0\xb4\xd1\x91\xd1\x82 %s: %s.",
                samosbor_variant_name_ru(
                    static_cast<SamosborVariant>(r.subject)),
                samosbor_variant_effect_ru(
                    static_cast<SamosborVariant>(r.subject)));
            break;
        case RumourKind::Veteran:
            written = std::snprintf(
                out, cap,
                "\xd0\xa1\xd0\xb0\xd0\xbc\xd0\xbe\xd1\x81\xd0\xb1\xd0\xbe"
                "\xd1\x80\xd0\xbe\xd0\xb2 %d. \xd0\xa2\xd0\xb2\xd0\xb0"
                "\xd1\x80\xd0\xb5\xd0\xb9 \xd0\xb8\xd0\xb7 \xd1\x82\xd1"
                "\x83\xd0\xbc\xd0\xb0\xd0\xbd\xd0\xb0 \xd1\x83\xd0\xb6"
                "\xd0\xb5 %d.",
                static_cast<int>(r.value), static_cast<int>(r.subject));
            break;
        case RumourKind::Lull:
            // Порог 90 с, а не 60: под полторы минуты решают секунды; минуты дальше округляются вверх
            if (r.value < 90)
                // "Самосбор через %d с. Иди к герме." — 54 B of literal.
                written = std::snprintf(
                    out, cap,
                    "\xd0\xa1\xd0\xb0\xd0\xbc\xd0\xbe\xd1\x81\xd0\xb1"
                    "\xd0\xbe\xd1\x80 \xd1\x87\xd0\xb5\xd1\x80\xd0"
                    "\xb5\xd0\xb7 %d \xd1\x81. \xd0\x98\xd0\xb4\xd0"
                    "\xb8 \xd0\xba \xd0\xb3\xd0\xb5\xd1\x80\xd0\xbc"
                    "\xd0\xb5.",
                    static_cast<int>(r.value));
            else
                // "Самосбор через %d мин. Время ещё есть." — 64 B, the ceiling.
                written = std::snprintf(
                    out, cap,
                    "\xd0\xa1\xd0\xb0\xd0\xbc\xd0\xbe\xd1\x81\xd0\xb1"
                    "\xd0\xbe\xd1\x80 \xd1\x87\xd0\xb5\xd1\x80\xd0"
                    "\xb5\xd0\xb7 %d \xd0\xbc\xd0\xb8\xd0\xbd. \xd0"
                    "\x92\xd1\x80\xd0\xb5\xd0\xbc\xd1\x8f \xd0\xb5"
                    "\xd1\x89\xd1\x91 \xd0\xb5\xd1\x81\xd1\x82\xd1"
                    "\x8c.",
                    static_cast<int>((r.value + 59) / 60));
            break;
        case RumourKind::Depth:
        default:
            written = std::snprintf(
                out, cap,
                "\xd0\x93\xd0\xbb\xd1\x83\xd0\xb1\xd0\xb6\xd0\xb5 %d "
                "\xd0\xbd\xd0\xb5 \xd0\xb2\xd0\xbe\xd0\xb7\xd0\xb2\xd1\x80"
                "\xd0\xb0\xd1\x89\xd0\xb0\xd1\x8e\xd1\x82\xd1\x81\xd1\x8f.",
                static_cast<int>(r.value));
            break;
    }
    return utf8_safe_terminate(out, cap, written);
}

} // namespace giga::game
