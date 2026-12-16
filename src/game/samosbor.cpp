#include "game/samosbor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "game/event_bus.h"
#include "game/fast_travel.h"
#include "game/noise.h"
#include "world/los.h"
#include "world/mask.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr std::uint64_t kIdleLookbackSlots = 16ull;
constexpr std::uint64_t kMaxSamosborSlot =
    (~std::uint64_t{0}) >> kSamosborSlotShift;
constexpr std::uint64_t kMaxTicksForU32Ms =
    0xFFFFFFFFull / static_cast<std::uint64_t>(kSimStepMs);

float safe_depth01(int floorZ) {
    if (floorZ <= -kFloorZSpan || floorZ >= kFloorZSpan) return 1.0f;
    return clamp01(mob_depth01(floorZ));
}

std::uint32_t ticks_to_ms_sat(std::uint64_t ticks) {
    if (ticks >= kMaxTicksForU32Ms) return 0xFFFFFFFFu;
    return static_cast<std::uint32_t>(
        ticks * static_cast<std::uint64_t>(kSimStepMs));
}

std::uint32_t lerp_ms(std::uint32_t a, std::uint32_t b, float t) {
    const double da = static_cast<double>(a);
    const double db = static_cast<double>(b);
    const double v = da + (db - da) * static_cast<double>(t);
    return static_cast<std::uint32_t>(v + 0.5);
}

// Расписание самосбора: волна одного слота; хеш-цепочка base→gate→rng
// не менялась ни битом — детерминизм этажей сохранён.
void samosbor_wave_impl(std::uint32_t floorSeed, int floorZ,
                        std::uint64_t slot, SamosborWave& out) {
    out = SamosborWave{};
    const std::uint64_t kMaxSlot = (~std::uint64_t{0}) >> kSamosborSlotShift;
    if (slot >= kMaxSlot) return;

    const std::uint32_t sLo = static_cast<std::uint32_t>(slot);
    const std::uint32_t sHi = static_cast<std::uint32_t>(slot >> 32);
    const std::uint32_t zU = static_cast<std::uint32_t>(floorZ);
    const std::uint32_t base = hash3(floorSeed ^ sHi, zU, sLo ^ 0x5A303B0Du);

    if (slot > 0ull) {
        const double slotMs = static_cast<double>(kSamosborSlotTicks) *
                              static_cast<double>(kSimStepMs);
        const double meanCycleMs =
            static_cast<double>(samosbor_duration_mean_ms(floorZ)) +
            static_cast<double>(samosbor_cooldown_mean_ms(floorZ));
        const double pWave = slotMs / meanCycleMs;
        if (pWave < 1.0) {
            SamosborRng gateRng{hash2(base, 0x11112222u)};
            if (static_cast<double>(samosbor_rand01(gateRng)) >= pWave) return;
        }
    }

    SamosborRng rng{hash2(base, 0x33334444u)};
    out.variant = samosbor_pick_variant(rng);
    const std::uint32_t durMs =
        samosbor_duration_ms(floorZ, out.variant, rng);
    const std::uint64_t warnTicks = ms_to_ticks(kSamosborWarningMs);
    const std::uint64_t afterTicks = ms_to_ticks(kSamosborAftermathMs);
    const std::uint64_t minLeadTicks = ms_to_ticks(kSamosborMinIdleMs);
    const std::uint64_t maxActiveTicks =
        kSamosborSlotTicks - minLeadTicks - warnTicks - afterTicks;
    const std::uint64_t activeTicks =
        std::min<std::uint64_t>(ms_to_ticks(durMs), maxActiveTicks);
    const std::uint64_t cycleTicks = warnTicks + activeTicks + afterTicks;
    const std::uint64_t slackTicks = kSamosborSlotTicks - minLeadTicks - cycleTicks;
    const std::uint64_t maxOffset = minLeadTicks + slackTicks;

    std::uint64_t lo = minLeadTicks;
    std::uint64_t hi = maxOffset;
    if (slot == 0ull) {
        const std::uint64_t firstMin =
            ms_to_ticks(kSamosborFirstTimerMinMs - kSamosborWarningMs);
        const std::uint64_t firstMax =
            ms_to_ticks(kSamosborFirstTimerMaxMs - kSamosborWarningMs);
        if (maxOffset >= firstMin) {
            lo = std::max(minLeadTicks, firstMin);
            hi = std::min(maxOffset, firstMax);
        }
    }
    const std::uint64_t span = hi > lo ? (hi - lo + 1ull) : 1ull;
    std::uint64_t startOffset =
        lo + static_cast<std::uint64_t>(static_cast<double>(samosbor_rand01(rng)) *
                                        static_cast<double>(span));
    if (startOffset > hi) startOffset = hi;

    const std::uint64_t slotStart = slot << kSamosborSlotShift;
    out.waveStartTick = slotStart + startOffset;
    out.activeStartTick = out.waveStartTick + warnTicks;
    out.activeEndTick = out.activeStartTick + activeTicks;
    const std::uint64_t sealBefore =
        ms_to_ticks(samosbor_seal_before_end_ms(out.variant));
    out.sealTick = out.activeEndTick - std::min(activeTicks, sealBefore);
    out.cycleEndTick = out.activeEndTick + afterTicks;
    out.warnMs = kSamosborWarningMs;
    out.activeMs = static_cast<std::uint32_t>(activeTicks * kSimStepMs);
    out.afterMs = kSamosborAftermathMs;
    out.hasWave = true;
}

std::uint64_t find_prev_cycle_end(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t startSlot) {
    const std::uint64_t limit =
        startSlot > kIdleLookbackSlots ? startSlot - kIdleLookbackSlots : 0ull;
    for (std::uint64_t s = startSlot;; --s) {
        SamosborWave w;
        samosbor_wave_impl(floorSeed, floorZ, s, w);
        if (w.hasWave) return w.cycleEndTick;
        if (s == limit) break;
    }
    return limit << kSamosborSlotShift;
}

std::uint64_t find_next_wave_start(std::uint32_t floorSeed, int floorZ,
                                   std::uint64_t startSlot) {
    if (startSlot >= kMaxSamosborSlot) return ~std::uint64_t{0};
    for (std::uint64_t i = 0; i < kIdleLookbackSlots; ++i) {
        if (i >= kMaxSamosborSlot - startSlot) return ~std::uint64_t{0};
        SamosborWave w;
        samosbor_wave_impl(floorSeed, floorZ, startSlot + i, w);
        if (w.hasWave) return w.waveStartTick;
    }
    if (kIdleLookbackSlots >= kMaxSamosborSlot - startSlot)
        return ~std::uint64_t{0};
    return (startSlot + kIdleLookbackSlots) << kSamosborSlotShift;
}

void cell_coords(std::uint32_t ci, int& x, int& y, int& z) {
    x = static_cast<int>(ci % static_cast<std::uint32_t>(kMacroDim));
    y = static_cast<int>((ci / static_cast<std::uint32_t>(kMacroDim)) %
                         static_cast<std::uint32_t>(kMacroDim));
    z = static_cast<int>(
        (ci / static_cast<std::uint32_t>(kMacroDim * kMacroDim)) %
        static_cast<std::uint32_t>(kMacroDim));
}

bool door_touches_room(const FloorRooms& rooms, const MaskGroup& g, RoomId rid) {
    static constexpr int kDirs[7][3] = {
        {0, 0, 0},  {1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
        {0, -1, 0}, {0, 0, 1},  {0, 0, -1},
    };
    for (const MaskCell& mc : g.cells) {
        if (mc.ci >= kMacroCells) continue;
        int cx = 0;
        int cy = 0;
        int cz = 0;
        cell_coords(mc.ci, cx, cy, cz);
        for (const auto& d : kDirs) {
            if (room_at(rooms, cx + d[0], cy + d[1], cz + d[2]) == rid)
                return true;
        }
    }
    return false;
}

} // namespace

void samosbor_wave(std::uint32_t floorSeed, int floorZ,
                   std::uint64_t slot, SamosborWave& out) {
    samosbor_wave_impl(floorSeed, floorZ, slot, out);
}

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
                            safe_depth01(floorZ)));
}

std::uint32_t samosbor_cooldown_mean_ms(int floorZ) {
    return std::max(kSamosborCooldownFloorMs,
                    lerp_ms(kSamosborCooldownAtSurfaceMs, kSamosborCooldownAtDepthMs,
                            safe_depth01(floorZ)));
}

float samosbor_duty01(int floorZ) {
    const double d = static_cast<double>(samosbor_duration_mean_ms(floorZ));
    const double c = static_cast<double>(samosbor_cooldown_mean_ms(floorZ));
    return static_cast<float>(d / (d + c));
}

std::uint32_t samosbor_duration_ms(int floorZ, SamosborVariant variant,
                                  SamosborRng& rng) {
    const SamosborVariantDef& def = samosbor_variant_def(variant);
    const float mult = samosbor_jitter_mult(rng) *
                       (static_cast<float>(def.durationMultX100) * 0.01f);
    return samosbor_scale_ms(samosbor_duration_mean_ms(floorZ), mult, kSamosborDurationFloorMs);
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

SamosborScheduleSample samosbor_sample_at(std::uint32_t floorSeed, int floorZ,
                                          std::uint64_t simTick) {
    SamosborScheduleSample out;
    const std::uint64_t slot = simTick >> kSamosborSlotShift;
    SamosborWave w;
    samosbor_wave(floorSeed, floorZ, slot, w);
    out.slot = slot;
    out.waveStartTick = w.waveStartTick;
    out.activeStartTick = w.activeStartTick;
    out.sealTick = w.sealTick;
    out.activeEndTick = w.activeEndTick;
    out.cycleEndTick = w.cycleEndTick;
    out.variant = w.variant;
    out.hasWave = w.hasWave;

    if (w.hasWave && simTick < w.cycleEndTick) {
        if (simTick < w.waveStartTick) {
            out.phase = SamosborPhase::Idle;
            out.phaseStartTick =
                slot > 0ull ? find_prev_cycle_end(floorSeed, floorZ, slot - 1ull) : 0ull;
            out.phaseEndTick = w.waveStartTick;
            return out;
        }
        if (simTick < w.activeStartTick) {
            out.phase = SamosborPhase::Warning;
            out.phaseStartTick = w.waveStartTick;
            out.phaseEndTick = w.activeStartTick;
            return out;
        }
        if (simTick < w.activeEndTick) {
            out.phase = SamosborPhase::Active;
            out.phaseStartTick = w.activeStartTick;
            out.phaseEndTick = w.activeEndTick;
            out.sealPassed = simTick >= w.sealTick;
            return out;
        }
        out.phase = SamosborPhase::Aftermath;
        out.phaseStartTick = w.activeEndTick;
        out.phaseEndTick = w.cycleEndTick;
        out.sealPassed = true;
        return out;
    }

    out.phase = SamosborPhase::Idle;
    out.phaseStartTick =
        w.hasWave ? w.cycleEndTick
                  : (slot > 0ull ? find_prev_cycle_end(floorSeed, floorZ, slot - 1ull)
                                 : 0ull);
    out.phaseEndTick = find_next_wave_start(floorSeed, floorZ, slot + 1ull);
    return out;
}

void samosbor_project(SamosborState& st, const SamosborScheduleSample& s,
                      std::uint64_t simTick) {
    st.phase = static_cast<std::uint8_t>(s.phase);
    st.variant = static_cast<std::uint8_t>(s.variant);
    const std::uint64_t remTicks =
        s.phaseEndTick > simTick ? (s.phaseEndTick - simTick) : 0ull;
    const std::uint64_t totTicks =
        s.phaseEndTick > s.phaseStartTick ? (s.phaseEndTick - s.phaseStartTick) : 1ull;
    st.phaseMs = ticks_to_ms_sat(remTicks);
    st.phaseTotalMs = ticks_to_ms_sat(totTicks);
    st.activeMs = (s.hasWave && s.activeEndTick > s.activeStartTick)
                      ? ticks_to_ms_sat(s.activeEndTick - s.activeStartTick)
                      : 0u;
}

void samosbor_sync_floor(SamosborState& st, std::uint32_t floorSeed, int floorZ,
                         std::uint64_t simTick) {
    const SamosborScheduleSample s = samosbor_sample_at(floorSeed, floorZ, simTick);
    samosbor_project(st, s, simTick);
    st.sealed = (s.phase == SamosborPhase::Active) ? s.sealPassed : false;
    // тик-проекция step_floor продолжает отсчёт от точки синка
    st.lastBeatTick = simTick;
    st.beatTotalMs = st.phaseTotalMs;
}

SamosborTransition samosbor_force_phase(SamosborState& st, SamosborBeat beat,
                                        SamosborVariant variant,
                                        std::uint32_t warnMs,
                                        std::uint32_t activeMs,
                                        std::uint32_t afterMs,
                                        std::uint64_t nowTick) {
    SamosborTransition out;
    out.from = st.phase;
    out.variant = static_cast<std::uint8_t>(variant);
    st.variant = out.variant;
    switch (beat) {
        case SamosborBeat::Warning:
            st.phase = static_cast<std::uint8_t>(SamosborPhase::Warning);
            st.beatTotalMs = warnMs;
            st.lastBeatTick = nowTick;
            out.warningBegan = true;
            ++out.steps;
            break;
        case SamosborBeat::Impact:
            st.phase = static_cast<std::uint8_t>(SamosborPhase::Active);
            st.beatTotalMs = activeMs;
            st.activeMs = activeMs;
            st.lastBeatTick = nowTick;
            st.sealed = false;
            out.activeBegan = true;
            ++out.steps;
            break;
        case SamosborBeat::Seal:
            if (!st.sealed) {
                st.sealed = true;
                out.sealed = true;
                // печатка — бит внутри Active, не граница фазы: в прежней
                // машине её переход не поднимал steps/changed
            }
            break;
        case SamosborBeat::Clear:
            st.phase = static_cast<std::uint8_t>(SamosborPhase::Aftermath);
            st.beatTotalMs = afterMs;
            st.lastBeatTick = nowTick;
            st.sealed = false;
            out.activeEnded = true;
            ++out.steps;
            break;
        case SamosborBeat::CycleEnd:
            if (st.count < 0xFFFFu) ++st.count;
            st.phase = static_cast<std::uint8_t>(SamosborPhase::Idle);
            st.beatTotalMs = 0;
            st.lastBeatTick = nowTick;
            out.cycleEnded = true;
            ++out.steps;
            break;
        case SamosborBeat::None:
        case SamosborBeat::Count:
            break;
    }
    out.to = st.phase;
    out.changed = out.steps != 0;
    return out;
}

SamosborTransition samosbor_step_floor(SamosborState& st, std::uint32_t floorSeed,
                                       int floorZ, std::uint64_t prevTick,
                                       std::uint64_t simTick,
                                       const SamosborTransition* forced,
                                       EventBus* bus) {
    SamosborTransition out;
    out.from = (forced != nullptr && forced->steps != 0)
                   ? forced->from   // фаза до первого удара дрена
                   : st.phase;
    out.variant = st.variant;

    if (forced != nullptr && bus != nullptr) {
        // Переходы дрена публикуются здесь — тем же окном жизни событий,
        // что у прежнего хардкода: читатель следующего кадра видит их до clear.
        const auto fz = static_cast<std::uint32_t>(floorZ);
        const auto var = static_cast<std::uint32_t>(st.variant);
        if (forced->warningBegan)
            bus->publish(EventType::SamosborPhase,
                         static_cast<std::uint32_t>(SamosborBeat::Warning), fz,
                         var, simTick);
        if (forced->activeBegan)
            bus->publish(EventType::SamosborPhase,
                         static_cast<std::uint32_t>(SamosborBeat::Impact), fz,
                         var, simTick);
        if (forced->sealed)
            bus->publish(EventType::SamosborPhase,
                         static_cast<std::uint32_t>(SamosborBeat::Seal), fz,
                         var, simTick);
        if (forced->activeEnded)
            bus->publish(EventType::SamosborPhase,
                         static_cast<std::uint32_t>(SamosborBeat::Clear), fz,
                         var, simTick);
    }
    out.warningBegan = forced != nullptr && forced->warningBegan;
    out.activeBegan = forced != nullptr && forced->activeBegan;
    out.sealed = forced != nullptr && forced->sealed;
    out.activeEnded = forced != nullptr && forced->activeEnded;
    out.cycleEnded = forced != nullptr && forced->cycleEnded;
    out.steps = forced != nullptr ? forced->steps : 0;

    if (st.phase == static_cast<std::uint8_t>(SamosborPhase::Idle)) {
        // Idle: обратный отсчёт до волны — с живого расписания (строки не
        // тикают в Idle; единственный способ держать phaseMs честным)
        const SamosborScheduleSample cur =
            samosbor_sample_at(floorSeed, floorZ, simTick);
        samosbor_project(st, cur, simTick);
        st.beatTotalMs = st.phaseTotalMs;
        st.lastBeatTick = simTick;
    } else if (st.beatTotalMs > 0u) {
        // фаза, заданная дверью, тикает вниз от последнего удара
        const std::uint64_t elapsed =
            simTick > st.lastBeatTick ? simTick - st.lastBeatTick : 0ull;
        const std::uint64_t elapsedMs = elapsed * static_cast<std::uint64_t>(kSimStepMs);
        st.phaseTotalMs = st.beatTotalMs;
        st.phaseMs = elapsedMs >= st.beatTotalMs
                         ? 0u
                         : st.beatTotalMs - static_cast<std::uint32_t>(elapsedMs);
    }
    out.to = st.phase;
    out.variant = st.variant;
    out.changed = out.steps != 0;
    return out;
}

std::uint32_t samosbor_seal_before_end_ms(SamosborVariant variant) {
    const int delta = samosbor_variant_def(variant).sealDeltaSec;
    const int ms = static_cast<int>(kSamosborSealBeforeEndMs) + delta * 1000;
    return static_cast<std::uint32_t>(ms < 0 ? 0 : ms);
}

float samosbor_phase01(const SamosborState& st) {
    if (st.phaseTotalMs == 0) return 1.0f;
    const std::uint32_t used =
        st.phaseTotalMs > st.phaseMs ? (st.phaseTotalMs - st.phaseMs) : 0u;
    return clamp01(static_cast<float>(used) / static_cast<float>(st.phaseTotalMs));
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
            const int secs = static_cast<int>(
                (st.phaseMs / 1000u) + ((st.phaseMs % 1000u) != 0u ? 1u : 0u));
            // !! САМОСБОР ЧЕРЕЗ %d С: %s | УКРОЙСЯ | пережито %u
            std::snprintf(out, cap,
                          "!! \xd0\xa1\xd0\x90\xd0\x9c\xd0\x9e\xd0\xa1\xd0\x91\xd0"
                          "\x9e\xd0\xa0 \xd0\xa7\xd0\x95\xd0\xa0\xd0\x95\xd0\x97 %d"
                          " \xd0\xa1: %s | \xd0\xa3\xd0\x9a\xd0\xa0\xd0\x9e\xd0\x99"
                          "\xd0\xa1\xd0\xaf | \xd0\xbf\xd0\xb5\xd1\x80\xd0\xb5\xd0"
                          "\xb6\xd0\xb8\xd1\x82\xd0\xbe %u",
                          secs, samosbor_variant_name_ru(v),
                          static_cast<std::uint32_t>(st.count));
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

SamosborPressure samosbor_unsheltered_pressure(SamosborVariant variant) {
    (void)variant;
    return SamosborPressure{kSamosborFogRadiusCells, kSamosborFogStrength,
                            kSamosborUnshelteredHp, kSamosborUnshelteredPsi};
}

bool room_hermetic_sealed(const World& w, const FloorRooms& rooms,
                          std::span<const MaskGroup> doors,
                          SamosborDoorClosedFn doorClosed, RoomId rid) {
    if (rid == kNoRoom || doorClosed == nullptr) return false;
    if ((rooms.room_tags(rid) & kRoomTagHermetic) == 0u) return false;
    for (const MaskGroup& g : doors) {
        if (!door_touches_room(rooms, g, rid)) continue;
        if (!doorClosed(w, g)) return false;
    }
    return true;
}

bool body_is_sheltered(const World& w, const FloorRooms& rooms,
                       std::span<const MaskGroup> doors,
                       std::span<const std::uint32_t> liftPortals,
                       SamosborDoorClosedFn doorClosed, const vec3& pos) {
    if (doorClosed == nullptr) return false;
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
        return false;
    const vec3 wp = wrap_pos(pos, kWorldExtent);
    const int cx = cell_of_metres(wp.x);
    const int cy = cell_of_metres(wp.y);
    const int cz = cell_of_metres(wp.z);

    const RoomId rid = room_at(rooms, cx, cy, cz);
    if (rid != kNoRoom && (rooms.room_tags(rid) & kRoomTagHermetic) != 0u)
        return room_hermetic_sealed(w, rooms, doors, doorClosed, rid);

    const GravityFrame frame = steer_frame_of(&w.gravity());
    const int c[3] = {cx, cy, cz};
    const int ca = c[frame.tanA];
    const int cb = c[frame.tanB];
    const int ch = c[frame.axis];
    const int nearHub = fast_hub_near(ca, cb);
    if (nearHub >= 0) {
        if (fast_hub_at(ca, cb) == nearHub &&
            static_cast<std::size_t>(nearHub) < liftPortals.size()) {
            const std::uint32_t portal =
                liftPortals[static_cast<std::size_t>(nearHub)];
            if (portal < doors.size()) {
                const MaskGroup& lg = doors[portal];
                for (const MaskCell& mc : lg.cells) {
                    if (mc.ci >= kMacroCells) continue;
                    int l[3] = {0, 0, 0};
                    cell_coords(mc.ci, l[0], l[1], l[2]);
                    if (ch == l[frame.axis]) return doorClosed(w, lg);
                }
            }
        }
        return false;
    }

    auto sub_coord = [](float m) -> int {
        const float f = m / kCellSize;
        const float frac = f - std::floor(f);
        return std::clamp(
            static_cast<int>(std::floor(frac * static_cast<float>(kSubDim))), 0,
            kSubDim - 1);
    };
    const std::size_t ci = macro_index(cx, cy, cz);
    const int sb = sub_bit(sub_coord(wp.x), sub_coord(wp.y), sub_coord(wp.z));
    if (w.masks().shielded(ci, sb)) {
        for (const MaskGroup& g : doors) {
            for (const MaskCell& mc : g.cells) {
                if (mc.ci >= kMacroCells) continue;
                int gx = 0;
                int gy = 0;
                int gz = 0;
                cell_coords(mc.ci, gx, gy, gz);
                const int ddx = wrap_delta(cx, gx, kMacroDim);
                const int ddy = wrap_delta(cy, gy, kMacroDim);
                const int ddz = wrap_delta(cz, gz, kMacroDim);
                const int manhattan =
                    (ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy) +
                    (ddz < 0 ? -ddz : ddz);
                if (manhattan <= 1 && !doorClosed(w, g)) return false;
            }
        }
        return true;
    }
    return false;
}

bool samosbor_seal_body(const World& world, const FloorRooms& rooms,
                        std::span<const MaskGroup> doors,
                        std::span<const std::uint32_t> liftPortals,
                        SamosborDoorClosedFn doorClosed, const vec3& pos,
                        SamosborVariant variant, SamosborSealReport& rep,
                        SamosborSealHitFn onHit, Entity target,
                        void* onHitUser) {
    ++rep.tested;
    if (body_is_sheltered(world, rooms, doors, liftPortals, doorClosed, pos)) {
        ++rep.sheltered;
        return false;
    }
    ++rep.hit;
    if (onHit != nullptr) {
        const SamosborPressure sp = samosbor_unsheltered_pressure(variant);
        onHit(target, sp.hpDamage, sp.psiDamage, onHitUser);
    }
    return true;
}

SamosborSealReport samosbor_apply_seal(
    const World& world, const FloorRooms& rooms,
    std::span<const MaskGroup> doors,
    std::span<const std::uint32_t> liftPortals,
    SamosborDoorClosedFn doorClosed,
    std::span<const SamosborSealTarget> targets, SamosborVariant variant,
    SamosborSealHitFn onHit, void* onHitUser) {
    SamosborSealReport rep;
    for (const SamosborSealTarget& t : targets) {
        samosbor_seal_body(world, rooms, doors, liftPortals, doorClosed, t.pos,
                           variant, rep, onHit, t.entity, onHitUser);
    }
    return rep;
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
                            safe_depth01(floorZ));
    const float spawnMult =
        static_cast<float>(samosbor_variant_def(variant).spawnMultX100) * 0.01f;
    const int cap = highRisk ? kThreatSpikeMax : kThreatPressureMax;
    const int want = static_cast<int>(base * spawnMult + 0.5f);
    return static_cast<std::uint8_t>(std::clamp(want, 1, cap));
}

void samosbor_census_add(ThreatCensus& out, vec3 around, vec3 target,
                         const MacroGrid* grid) {
    if (!std::isfinite(around.x) || !std::isfinite(around.y) ||
        !std::isfinite(around.z) || !std::isfinite(target.x) ||
        !std::isfinite(target.y) || !std::isfinite(target.z))
        return;
    const float nearR2 = kThreatNearRadiusM * kThreatNearRadiusM;
    const float outerR2 = kThreatOuterRadiusM * kThreatOuterRadiusM;
    const float dx = wrap_delta_f(around.x, target.x, kWorldExtent);
    const float dy = wrap_delta_f(around.y, target.y, kWorldExtent);
    const float dz = wrap_delta_f(around.z, target.z, kWorldExtent);
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (!(d2 <= outerR2)) return;
    if (out.withinOuter < 0xFFu) ++out.withinOuter;
    if (d2 <= nearR2 && out.withinNear < 0xFFu) ++out.withinNear;
    if (grid != nullptr) {
        const vec3 start = wrap_pos(around, kWorldExtent);
        const vec3 end{start.x + dx, start.y + dy, start.z + dz};
        SubRayHit hit;
        if (!sub_march(*grid, start, end, hit))
            if (out.withLos < 0xFFu) ++out.withLos;
    }
}

ThreatCensus samosbor_census_points(std::span<const vec3> targets, vec3 around,
                                    const MacroGrid* grid) {
    ThreatCensus out;
    for (const vec3& p : targets) samosbor_census_add(out, around, p, grid);
    return out;
}

} // namespace giga::game
