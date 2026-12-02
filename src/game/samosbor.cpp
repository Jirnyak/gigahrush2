#include "game/samosbor.h"

#include <algorithm>
#include <cstdio>

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/mob_spawn.h"

namespace giga::game {

namespace {

std::uint32_t lerp_ms(std::uint32_t a, std::uint32_t b, float t) {
    const double da = static_cast<double>(a);
    const double db = static_cast<double>(b);
    const double v = da + (db - da) * static_cast<double>(t);
    return static_cast<std::uint32_t>(v + 0.5);
}

float jitter_mult(SamosborRng& rng) {
    return 1.0f - kSamosborJitter + samosbor_rand01(rng) * (2.0f * kSamosborJitter);
}

std::uint32_t scale_ms(std::uint32_t base, float mult, std::uint32_t floorMs) {
    const double v = static_cast<double>(base) * static_cast<double>(mult);
    const std::uint32_t r = static_cast<std::uint32_t>(v + 0.5);
    return r < floorMs ? floorMs : r;
}

// Enter a phase, resetting the countdown pair together so phaseTotalMs can never
// drift out of step with phaseMs (which would show as a HUD bar that overfills).
void enter(SamosborState& st, SamosborPhase p, std::uint32_t ms) {
    st.phase = static_cast<std::uint8_t>(p);
    st.phaseMs = ms;
    st.phaseTotalMs = ms;
}

} // namespace

std::uint32_t samosbor_rand(SamosborRng& rng) {
    return giga::hash_u32(rng.state += 0x9e3779b9u);
}

float samosbor_rand01(SamosborRng& rng) {
    // Top 24 bits: every bit a float mantissa can hold, and the high bits of a
    // scrambler are the ones with the best distribution.
    return static_cast<float>(samosbor_rand(rng) >> 8) * (1.0f / 16777216.0f);
}

const std::array<SamosborVariantDef, kSamosborVariantCount> kSamosborVariants = {{
    //                                       weight  durX100  spawnX100  sealDelta
    {static_cast<std::uint8_t>(SamosborVariant::Classic),   60, 100, 100,  0},
    {static_cast<std::uint8_t>(SamosborVariant::Wet),       20, 108, 105,  2},
    {static_cast<std::uint8_t>(SamosborVariant::Electric),  16,  95, 100,  4},
    {static_cast<std::uint8_t>(SamosborVariant::Meat),      14, 115, 118,  0},
    {static_cast<std::uint8_t>(SamosborVariant::Maronary),   4,  82,  78, -2},
    {static_cast<std::uint8_t>(SamosborVariant::Istotit),    3,  92,  52,  3},
    {static_cast<std::uint8_t>(SamosborVariant::Veretar),    4,  96,  78, -1},
}};

const std::array<const char*, kSamosborVariantCount> kSamosborVariantNames = {{
    "classic", "wet", "electric", "meat", "maronary", "istotit", "veretar",
}};

const std::array<const char*, kSamosborVariantCount> kSamosborVariantNamesRu = {{
    // Типовой (ГОСТ-С)
    "\xd0\xa2\xd0\xb8\xd0\xbf\xd0\xbe\xd0\xb2\xd0\xbe\xd0\xb9"
    " (\xd0\x93\xd0\x9e\xd0\xa1\xd0\xa2-\xd0\xa1)",
    // Тяжелый влажный
    "\xd0\xa2\xd1\x8f\xd0\xb6\xd0\xb5\xd0\xbb\xd1\x8b\xd0\xb9"
    " \xd0\xb2\xd0\xbb\xd0\xb0\xd0\xb6\xd0\xbd\xd1\x8b\xd0\xb9",
    // Озоновый пробой
    "\xd0\x9e\xd0\xb7\xd0\xbe\xd0\xbd\xd0\xbe\xd0\xb2\xd1\x8b\xd0\xb9"
    " \xd0\xbf\xd1\x80\xd0\xbe\xd0\xb1\xd0\xbe\xd0\xb9",
    // Красный биологический
    "\xd0\x9a\xd1\x80\xd0\xb0\xd1\x81\xd0\xbd\xd1\x8b\xd0\xb9"
    " \xd0\xb1\xd0\xb8\xd0\xbe\xd0\xbb\xd0\xbe\xd0\xb3\xd0\xb8"
    "\xd1\x87\xd0\xb5\xd1\x81\xd0\xba\xd0\xb8\xd0\xb9",
    // Маронарий
    "\xd0\x9c\xd0\xb0\xd1\x80\xd0\xbe\xd0\xbd\xd0\xb0\xd1\x80\xd0\xb8\xd0\xb9",
    // Истотит
    "\xd0\x98\xd1\x81\xd1\x82\xd0\xbe\xd1\x82\xd0\xb8\xd1\x82",
    // Веретар
    "\xd0\x92\xd0\xb5\xd1\x80\xd0\xb5\xd1\x82\xd0\xb0\xd1\x80",
}};

const std::array<const char*, kSamosborVariantCount> kSamosborVariantEffectRu = {{
    // фиолетовый туман и твари по щелям
    "\xd1\x84\xd0\xb8\xd0\xbe\xd0\xbb\xd0\xb5\xd1\x82\xd0\xbe"
    "\xd0\xb2\xd1\x8b\xd0\xb9 \xd1\x82\xd1\x83\xd0\xbc\xd0"
    "\xb0\xd0\xbd \xd0\xb8 \xd1\x82\xd0\xb2\xd0\xb0\xd1\x80"
    "\xd0\xb8 \xd0\xbf\xd0\xbe \xd1\x89\xd0\xb5\xd0\xbb\xd1"
    "\x8f\xd0\xbc",
    // пол мокрый, шаги слышно дальше
    "\xd0\xbf\xd0\xbe\xd0\xbb \xd0\xbc\xd0\xbe\xd0\xba\xd1"
    "\x80\xd1\x8b\xd0\xb9, \xd1\x88\xd0\xb0\xd0\xb3\xd0\xb8 "
    "\xd1\x81\xd0\xbb\xd1\x8b\xd1\x88\xd0\xbd\xd0\xbe \xd0"
    "\xb4\xd0\xb0\xd0\xbb\xd1\x8c\xd1\x88\xd0\xb5",
    "\xd0\xbb\xd0\xb0\xd0\xbc\xd0\xbf\xd1\x8b \xd0\xb1\xd1"
    "\x8c\xd1\x8e\xd1\x82, \xd0\xb3\xd0\xb5\xd1\x80\xd0\xbc"
    "\xd1\x8b \xd1\x89\xd1\x91\xd0\xbb\xd0\xba\xd0\xb0\xd1"
    "\x8e\xd1\x82 \xd1\x80\xd0\xb0\xd0\xbd\xd1\x8c\xd1\x88"
    "\xd0\xb5",
    // стены тёплые, тварей больше обычного
    "\xd1\x81\xd1\x82\xd0\xb5\xd0\xbd\xd1\x8b \xd1\x82\xd1"
    "\x91\xd0\xbf\xd0\xbb\xd1\x8b\xd0\xb5, \xd1\x82\xd0\xb2"
    "\xd0\xb0\xd1\x80\xd0\xb5\xd0\xb9 \xd0\xb1\xd0\xbe\xd0"
    "\xbb\xd1\x8c\xd1\x88\xd0\xb5 \xd0\xbe\xd0\xb1\xd1\x8b"
    "\xd1\x87\xd0\xbd\xd0\xbe\xd0\xb3\xd0\xbe",
    // вещи станут не своими
    "\xd0\xb2\xd0\xb5\xd1\x89\xd0\xb8 \xd1\x81\xd1\x82\xd0"
    "\xb0\xd0\xbd\xd1\x83\xd1\x82 \xd0\xbd\xd0\xb5 \xd1\x81"
    "\xd0\xb2\xd0\xbe\xd0\xb8\xd0\xbc\xd0\xb8",
    // укрытий меньше, чем людей
    "\xd1\x83\xd0\xba\xd1\x80\xd1\x8b\xd1\x82\xd0\xb8\xd0\xb9"
    " \xd0\xbc\xd0\xb5\xd0\xbd\xd1\x8c\xd1\x88\xd0\xb5, \xd1"
    "\x87\xd0\xb5\xd0\xbc \xd0\xbb\xd1\x8e\xd0\xb4\xd0\xb5"
    "\xd0\xb9",
    // что-то исчезнет и оставит белый песок
    "\xd1\x87\xd1\x82\xd0\xbe-\xd1\x82\xd0\xbe \xd0\xb8\xd1"
    "\x81\xd1\x87\xd0\xb5\xd0\xb7\xd0\xbd\xd0\xb5\xd1\x82 "
    "\xd0\xb8 \xd0\xbe\xd1\x81\xd1\x82\xd0\xb0\xd0\xb2\xd0"
    "\xb8\xd1\x82 \xd0\xb1\xd0\xb5\xd0\xbb\xd1\x8b\xd0\xb9 "
    "\xd0\xbf\xd0\xb5\xd1\x81\xd0\xbe\xd0\xba",
}};

SamosborVariant samosbor_pick_variant(SamosborRng& rng) {
    const std::uint32_t roll = samosbor_rand(rng) % kSamosborWeightTotal;
    std::uint32_t acc = 0;
    for (std::size_t i = 0; i < kSamosborVariantCount; ++i) {
        acc += kSamosborVariants[i].weight;
        if (roll < acc) return static_cast<SamosborVariant>(i);
    }
    return SamosborVariant::Classic;
}

std::uint32_t samosbor_duration_mean_ms(int floorZ) {
    return std::max(kSamosborDurationFloorMs,
                    lerp_ms(kSamosborDurationAtSurfaceMs, kSamosborDurationAtDepthMs,
                            mob_depth01(floorZ)));
}

std::uint32_t samosbor_cooldown_mean_ms(int floorZ) {
    return std::max(kSamosborCooldownFloorMs,
                    lerp_ms(kSamosborCooldownAtSurfaceMs, kSamosborCooldownAtDepthMs,
                            mob_depth01(floorZ)));
}

float samosbor_duty01(int floorZ) {
    const double d = static_cast<double>(samosbor_duration_mean_ms(floorZ));
    const double c = static_cast<double>(samosbor_cooldown_mean_ms(floorZ));
    return static_cast<float>(d / (d + c));
}

std::uint32_t samosbor_duration_ms(int floorZ, SamosborVariant variant,
                                  SamosborRng& rng) {
    const SamosborVariantDef& def = samosbor_variant_def(variant);
    const float mult = jitter_mult(rng) *
                       (static_cast<float>(def.durationMultX100) * 0.01f);
    return scale_ms(samosbor_duration_mean_ms(floorZ), mult, kSamosborDurationFloorMs);
}

std::uint32_t samosbor_cooldown_ms(int floorZ, SamosborRng& rng) {
    return scale_ms(samosbor_cooldown_mean_ms(floorZ), jitter_mult(rng),
                    kSamosborCooldownFloorMs);
}

std::uint32_t samosbor_first_cooldown_ms(SamosborRng& rng) {
    return lerp_ms(kSamosborFirstTimerMinMs, kSamosborFirstTimerMaxMs,
                   samosbor_rand01(rng));
}

const char* samosbor_phase_name(SamosborPhase p) {
    switch (p) {
        case SamosborPhase::Idle:      return "idle";
        case SamosborPhase::Warning:   return "warning";
        case SamosborPhase::Active:    return "active";
        case SamosborPhase::Aftermath: return "aftermath";
        default:                       return "invalid";
    }
}

void samosbor_arm(SamosborState& st, std::uint32_t untilActiveMs) {
    const std::uint32_t until = std::max(untilActiveMs, kSamosborArmFloorMs);
    enter(st, SamosborPhase::Idle, until - kSamosborWarningMs);
    st.sealed = false;
}

SamosborState samosbor_new_game(SamosborRng& rng) {
    SamosborState st;
    samosbor_arm(st, samosbor_first_cooldown_ms(rng));
    return st;
}

SamosborState samosbor_enter_floor(const SamosborState& prev, int floorZ,
                                   SamosborRng& rng) {
    SamosborState st;
    st.count = prev.count;
    samosbor_arm(st, samosbor_cooldown_ms(floorZ, rng) - kSamosborAftermathMs);
    return st;
}

std::uint32_t samosbor_seal_before_end_ms(SamosborVariant variant) {
    const int delta = samosbor_variant_def(variant).sealDeltaSec;
    const int ms = static_cast<int>(kSamosborSealBeforeEndMs) + delta * 1000;
    return static_cast<std::uint32_t>(ms < 0 ? 0 : ms);
}

float samosbor_phase01(const SamosborState& st) {
    if (st.phaseTotalMs == 0) return 1.0f;
    const float used = static_cast<float>(st.phaseTotalMs - st.phaseMs);
    return clamp01(used / static_cast<float>(st.phaseTotalMs));
}

SamosborBeat samosbor_beat(const SamosborState& st) {
    // Насыщение: phaseMs > phaseTotalMs достижимо из загрузки, перенос дал бы «фазу длиной 49 суток»
    const std::uint32_t elapsed =
        st.phaseTotalMs > st.phaseMs ? st.phaseTotalMs - st.phaseMs : 0u;

    switch (static_cast<SamosborPhase>(st.phase)) {
        case SamosborPhase::Warning:
            return SamosborBeat::Warning;

        case SamosborPhase::Active: {
            const std::uint32_t sealAt =
                samosbor_seal_before_end_ms(static_cast<SamosborVariant>(st.variant));
            // Сравнение до вычитания: иначе разность переносится всю первую половину Active и баннер вечен
            if (st.sealed && st.phaseMs <= sealAt &&
                sealAt - st.phaseMs <= kSamosborBeatSealMs)
                return SamosborBeat::Seal;
            if (elapsed < kSamosborBeatImpactMs) return SamosborBeat::Impact;
            return SamosborBeat::None;
        }

        case SamosborPhase::Aftermath:
            return elapsed < kSamosborBeatClearMs ? SamosborBeat::Clear
                                                 : SamosborBeat::None;

        case SamosborPhase::Idle:
        default:
            return SamosborBeat::None;
    }
}

bool samosbor_beat_text(const SamosborState& st, char* out, std::size_t cap) {
    if (out == nullptr || cap < kSamosborBeatTextCap) return false;
    const SamosborVariant v = static_cast<SamosborVariant>(st.variant);

    switch (samosbor_beat(st)) {
        case SamosborBeat::Warning: {
            const int secs = static_cast<int>((st.phaseMs + 999u) / 1000u);
            // !! САМОСБОР ЧЕРЕЗ %d С: %s | УКРОЙСЯ | пережито %u
            std::snprintf(out, cap,
                          "!! \xd0\xa1\xd0\x90\xd0\x9c\xd0\x9e\xd0\xa1\xd0\x91\xd0"
                          "\x9e\xd0\xa0 \xd0\xa7\xd0\x95\xd0\xa0\xd0\x95\xd0\x97 %d"
                          " \xd0\xa1: %s | \xd0\xa3\xd0\x9a\xd0\xa0\xd0\x9e\xd0\x99"
                          "\xd0\xa1\xd0\xaf | \xd0\xbf\xd0\xb5\xd1\x80\xd0\xb5\xd0"
                          "\xb6\xd0\xb8\xd1\x82\xd0\xbe %u",
                          secs, samosbor_variant_name_ru(v),
                          static_cast<unsigned>(st.count));
            return true;
        }
        case SamosborBeat::Impact: {
            const std::uint32_t total = st.phaseTotalMs / 1000u;
            // !! САМОСБОР ЗДЕСЬ: %s | %d:%02d до конца
            std::snprintf(out, cap,
                          "!! \xd0\xa1\xd0\x90\xd0\x9c\xd0\x9e\xd0\xa1\xd0\x91\xd0"
                          "\x9e\xd0\xa0 \xd0\x97\xd0\x94\xd0\x95\xd0\xa1\xd0\xac: %"
                          "s | %d:%02d \xd0\xb4\xd0\xbe \xd0\xba\xd0\xbe\xd0\xbd"
                          "\xd1\x86\xd0\xb0",
                          samosbor_variant_name_ru(v),
                          static_cast<int>(total / 60u),
                          static_cast<int>(total % 60u));
            return true;
        }
        case SamosborBeat::Seal:
            // Число из того же аксессора, что уходит в apply_damage: иначе подсказка и механика разойдутся
            std::snprintf(out, cap,
                          "!! \xd0\x9f\xd0\x95\xd0\xa7\xd0\x90\xd0\xa2\xd0\xac: "
                          "\xd0\xb1\xd0\xb5\xd0\xb7 \xd1\x83\xd0\xba\xd1\x80\xd1"
                          "\x8b\xd1\x82\xd0\xb8\xd1\x8f %d HP",
                          static_cast<int>(samosbor_unsheltered_pressure(v).hpDamage));
            return true;
        case SamosborBeat::Clear:
            // САМОСБОР КОНЧИЛСЯ: туман уходит
            std::snprintf(out, cap,
                          "\xd0\xa1\xd0\x90\xd0\x9c\xd0\x9e\xd0\xa1\xd0\x91\xd0\x9e"
                          "\xd0\xa0 \xd0\x9a\xd0\x9e\xd0\x9d\xd0\xa7\xd0\x98\xd0"
                          "\x9b\xd0\xa1\xd0\xaf: \xd1\x82\xd1\x83\xd0\xbc\xd0\xb0"
                          "\xd0\xbd \xd1\x83\xd1\x85\xd0\xbe\xd0\xb4\xd0\xb8\xd1"
                          "\x82");
            return true;
        case SamosborBeat::None:
        default:
            return false;
    }
}

float samosbor_beat_pulse01(const SamosborState& st) {
    const SamosborBeat b = samosbor_beat(st);
    if (b == SamosborBeat::None) return 0.0f;
    const std::uint32_t period =
        (b == SamosborBeat::Warning && st.phaseMs < kSamosborBeatFastPulseMs)
            ? kSamosborBeatFastPulsePeriodMs
            : kSamosborBeatPulseMs;
    const float u =
        static_cast<float>(st.phaseMs % period) / static_cast<float>(period);
    return u < 0.5f ? u * 2.0f : (1.0f - u) * 2.0f;
}

SamosborAlarm samosbor_alarm(const SamosborState& st) {
    SamosborAlarm out;
    const SamosborBeat b = samosbor_beat(st);
    out.beat = static_cast<std::uint8_t>(b);
    if (b == SamosborBeat::None) return out;
    // on — по записанному тексту, а не по биту: урезанный буфер дал бы пустой красный баннер
    out.on = samosbor_beat_text(st, out.text, sizeof(out.text));
    if (!out.on) return out;
    out.pulse = samosbor_beat_pulse01(st);
    return out;
}

SamosborTransition samosbor_step(SamosborState& st, std::uint32_t dtMs, int floorZ,
                                 SamosborRng& rng) {
    SamosborTransition out;
    out.from = st.phase;
    out.to = st.phase;
    out.variant = st.variant;

    // Один полный цикл: огромный dt (стойка загрузки) не крутит часы, остаток отбрасывается
    constexpr int kMaxCrossings = 4;

    for (int guard = 0; guard < kMaxCrossings; ++guard) {
        const bool expired = dtMs >= st.phaseMs;
        if (expired) {
            dtMs -= st.phaseMs;
            st.phaseMs = 0;
        } else {
            st.phaseMs -= dtMs;
            dtMs = 0;
        }

        // Печать по остатку после отсчёта: фаза короче окна печати печатается на первом тике, а не никогда
        if (st.phase == static_cast<std::uint8_t>(SamosborPhase::Active) && !st.sealed) {
            const std::uint32_t sealAt =
                samosbor_seal_before_end_ms(static_cast<SamosborVariant>(st.variant));
            if (st.phaseMs <= sealAt) {
                st.sealed = true;
                out.sealed = true;
            }
        }

        if (!expired) break;

        switch (static_cast<SamosborPhase>(st.phase)) {
            case SamosborPhase::Idle: {
                const SamosborVariant v = samosbor_pick_variant(rng);
                st.variant = static_cast<std::uint8_t>(v);
                st.activeMs = samosbor_duration_ms(floorZ, v, rng);
                st.sealed = false;
                enter(st, SamosborPhase::Warning, kSamosborWarningMs);
                out.warningBegan = true;
                out.variant = st.variant;
                break;
            }
            case SamosborPhase::Warning:
                enter(st, SamosborPhase::Active, st.activeMs);
                out.activeBegan = true;
                break;
            case SamosborPhase::Active:
                enter(st, SamosborPhase::Aftermath, kSamosborAftermathMs);
                out.activeEnded = true;
                break;
            case SamosborPhase::Aftermath:
                // A survived samosbor is progression, not a statistic: `count`
                // is what MobDef::minSamosbor gates the deeper roster on.
                if (st.count < 0xFFFFu) ++st.count;
                samosbor_arm(st, samosbor_cooldown_ms(floorZ, rng) -
                                     kSamosborAftermathMs);
                out.cycleEnded = true;
                break;
            default:
                // Corrupt phase byte (a bad save, a memset). Re-arm rather than
                // sit in an unreachable state forever.
                samosbor_arm(st, samosbor_cooldown_ms(floorZ, rng));
                break;
        }

        ++out.steps;
        if (dtMs == 0) break;
    }

    out.to = st.phase;
    out.changed = out.steps != 0;
    return out;
}

SamosborPressure samosbor_unsheltered_pressure(SamosborVariant variant) {
    (void)variant;
    return SamosborPressure{kSamosborFogRadiusCells, kSamosborFogStrength,
                            kSamosborUnshelteredHp, kSamosborUnshelteredPsi};
}

bool samosbor_fog_spawn_allowed(const ThreatCensus& census, bool highRisk) {
    if (census.withinOuter >= kThreatHardMaxOuter) return false;
    if (census.withinNear >= kThreatBackoffNear) return false;
    if (census.withLos >= kThreatBackoffLos) return false;
    const std::uint8_t outerGate = highRisk ? kThreatSpikeMax : kThreatBackoffOuter;
    return census.withinOuter < outerGate;
}

std::uint8_t samosbor_threat_headroom(const ThreatCensus& census, bool highRisk) {
    if (!samosbor_fog_spawn_allowed(census, highRisk)) return 0;
    const std::uint8_t outerGate = highRisk ? kThreatSpikeMax : kThreatBackoffOuter;
    const std::uint8_t outerRoom =
        static_cast<std::uint8_t>(outerGate - census.withinOuter);
    const std::uint8_t nearRoom =
        static_cast<std::uint8_t>(kThreatBackoffNear - census.withinNear);
    return std::min(outerRoom, nearRoom);
}

std::uint8_t samosbor_threat_target(int floorZ, SamosborVariant variant,
                                    bool highRisk) {
    const float base = lerp(static_cast<float>(kThreatPressureMin),
                            static_cast<float>(kThreatPressureMax),
                            mob_depth01(floorZ));
    const float spawnMult =
        static_cast<float>(samosbor_variant_def(variant).spawnMultX100) * 0.01f;
    const int cap = highRisk ? kThreatSpikeMax : kThreatPressureMax;
    const int want = static_cast<int>(base * spawnMult + 0.5f);
    return static_cast<std::uint8_t>(std::clamp(want, 1, cap));
}

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around) {
    ThreatCensus out;
    // Squared radii, so the whole scan is multiplies and compares with no sqrt.
    const float nearR2 = kThreatNearRadiusM * kThreatNearRadiusM;
    const float outerR2 = kThreatOuterRadiusM * kThreatOuterRadiusM;

    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const float dx = wrap_delta_f(around.x, tr.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(around.y, tr.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(around.z, tr.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > outerR2) continue;
        if (out.withinOuter < 0xFFu) ++out.withinOuter;
        if (d2 <= nearR2 && out.withinNear < 0xFFu) ++out.withinNear;
    }
    return out;
}

bool samosbor_allows_kind(const MobDef& def, std::uint16_t samosborCount) {
    return samosborCount >= static_cast<std::uint16_t>(def.minSamosbor);
}

} // namespace giga::game
