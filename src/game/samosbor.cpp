#include "game/samosbor.h"

#include <algorithm>
#include <cstdio>

#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/fast_travel.h"
#include "game/mob_spawn.h"
#include "game/npc_pool.h"
#include "game/rpg.h"
#include "world/los.h"
#include "world/mask.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr std::uint64_t kIdleLookbackSlots = 16ull;

struct SlotWave {
    std::uint64_t waveStartTick = 0;
    std::uint64_t activeStartTick = 0;
    std::uint64_t sealTick = 0;
    std::uint64_t activeEndTick = 0;
    std::uint64_t cycleEndTick = 0;
    SamosborVariant variant = SamosborVariant::Classic;
    bool hasWave = false;
};

std::uint32_t lerp_ms(std::uint32_t a, std::uint32_t b, float t) {
    const double da = static_cast<double>(a);
    const double db = static_cast<double>(b);
    const double v = da + (db - da) * static_cast<double>(t);
    return static_cast<std::uint32_t>(v + 0.5);
}

std::uint32_t samosbor_rand(SamosborRng& rng) {
    return giga::hash_u32(rng.state += 0x9e3779b9u);
}

float samosbor_rand01(SamosborRng& rng) {
    // Старшие 24 бита мантиссы float — лучшее распределение хеша
    return static_cast<float>(samosbor_rand(rng) >> 8) * (1.0f / 16777216.0f);
}

float jitter_mult(SamosborRng& rng) {
    return 1.0f - kSamosborJitter + samosbor_rand01(rng) * (2.0f * kSamosborJitter);
}

std::uint32_t scale_ms(std::uint32_t base, float mult, std::uint32_t floorMs) {
    const double v = static_cast<double>(base) * static_cast<double>(mult);
    const std::uint32_t r = static_cast<std::uint32_t>(v + 0.5);
    return r < floorMs ? floorMs : r;
}

SlotWave slot_wave(std::uint32_t floorSeed, int floorZ, std::uint64_t slot) {
    SlotWave w;
    const std::uint32_t sLo = static_cast<std::uint32_t>(slot);
    const std::uint32_t sHi = static_cast<std::uint32_t>(slot >> 32);
    const std::uint32_t zU = static_cast<std::uint32_t>(floorZ);
    const std::uint32_t base = hash3(floorSeed ^ sHi, zU, sLo ^ 0x5A303B0Du);

    if (slot > 0ull) {
        const double slotMs =
            static_cast<double>(kSamosborSlotTicks) * static_cast<double>(kSimStepMs);
        const double meanCycleMs =
            static_cast<double>(samosbor_duration_mean_ms(floorZ)) +
            static_cast<double>(samosbor_cooldown_mean_ms(floorZ));
        const double pWave = slotMs / meanCycleMs;
        if (pWave < 1.0) {
            SamosborRng gateRng{hash2(base, 0x11112222u)};
            if (static_cast<double>(samosbor_rand01(gateRng)) >= pWave) return w;
        }
    }

    SamosborRng rng{hash2(base, 0x33334444u)};
    w.variant = samosbor_pick_variant(rng);
    const std::uint32_t durMs = samosbor_duration_ms(floorZ, w.variant, rng);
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
    w.waveStartTick = slotStart + startOffset;
    w.activeStartTick = w.waveStartTick + warnTicks;
    w.activeEndTick = w.activeStartTick + activeTicks;
    const std::uint64_t sealBefore =
        ms_to_ticks(samosbor_seal_before_end_ms(w.variant));
    w.sealTick = w.activeEndTick - std::min(activeTicks, sealBefore);
    w.cycleEndTick = w.activeEndTick + afterTicks;
    w.hasWave = true;
    return w;
}

std::uint64_t find_prev_cycle_end(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t startSlot) {
    const std::uint64_t limit =
        startSlot > kIdleLookbackSlots ? startSlot - kIdleLookbackSlots : 0ull;
    for (std::uint64_t s = startSlot;; --s) {
        const SlotWave w = slot_wave(floorSeed, floorZ, s);
        if (w.hasWave) return w.cycleEndTick;
        if (s == limit) break;
    }
    return limit << kSamosborSlotShift;
}

std::uint64_t find_next_wave_start(std::uint32_t floorSeed, int floorZ,
                                   std::uint64_t startSlot) {
    for (std::uint64_t i = 0; i < kIdleLookbackSlots; ++i) {
        const SlotWave w = slot_wave(floorSeed, floorZ, startSlot + i);
        if (w.hasWave) return w.waveStartTick;
    }
    return (startSlot + kIdleLookbackSlots) << kSamosborSlotShift;
}

void cell_coords(std::uint32_t ci, int& x, int& y, int& z) {
    x = static_cast<int>(ci % static_cast<std::uint32_t>(kMacroDim));
    y = static_cast<int>((ci / static_cast<std::uint32_t>(kMacroDim)) %
                         static_cast<std::uint32_t>(kMacroDim));
    z = static_cast<int>(ci / static_cast<std::uint32_t>(kMacroDim * kMacroDim));
}

bool door_touches_room(const FloorRooms& rooms, const MaskGroup& g, RoomId rid) {
    static constexpr int kDirs[7][3] = {
        {0, 0, 0},  {1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
        {0, -1, 0}, {0, 0, 1},  {0, 0, -1},
    };
    for (const MaskCell& mc : g.cells) {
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

const std::array<SamosborVariantDef, kSamosborVariantCount> kSamosborVariants = {{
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
    const SlotWave w = slot_wave(floorSeed, floorZ, slot);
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
    const std::uint64_t remMs =
        remTicks * static_cast<std::uint64_t>(kSimStepMs);
    const std::uint64_t totMs =
        totTicks * static_cast<std::uint64_t>(kSimStepMs);
    st.phaseMs = static_cast<std::uint32_t>(std::min<std::uint64_t>(remMs, 0xFFFFFFFFull));
    st.phaseTotalMs =
        static_cast<std::uint32_t>(std::min<std::uint64_t>(totMs, 0xFFFFFFFFull));
    st.activeMs = (s.hasWave && s.activeEndTick > s.activeStartTick)
                      ? static_cast<std::uint32_t>(
                            (s.activeEndTick - s.activeStartTick) *
                            static_cast<std::uint64_t>(kSimStepMs))
                      : 0u;
}

void samosbor_sync_floor(SamosborState& st, std::uint32_t floorSeed, int floorZ,
                         std::uint64_t simTick) {
    const SamosborScheduleSample s = samosbor_sample_at(floorSeed, floorZ, simTick);
    samosbor_project(st, s, simTick);
    st.sealed = (s.phase == SamosborPhase::Active) ? s.sealPassed : false;
}

SamosborTransition samosbor_step_floor(SamosborState& st, std::uint32_t floorSeed,
                                       int floorZ, std::uint64_t prevTick,
                                       std::uint64_t simTick) {
    SamosborTransition out;
    out.from = st.phase;
    const SamosborScheduleSample cur = samosbor_sample_at(floorSeed, floorZ, simTick);
    if (simTick <= prevTick) {
        samosbor_project(st, cur, simTick);
        out.to = st.phase;
        out.variant = st.variant;
        return out;
    }

    const std::uint64_t s0 = prevTick >> kSamosborSlotShift;
    const std::uint64_t s1 = std::min(cur.slot, s0 + 4ull);
    for (std::uint64_t s = s0; s <= s1; ++s) {
        const SlotWave w = slot_wave(floorSeed, floorZ, s);
        if (!w.hasWave) continue;
        if (prevTick < w.waveStartTick && simTick >= w.waveStartTick) {
            out.warningBegan = true;
            ++out.steps;
        }
        if (prevTick < w.activeStartTick && simTick >= w.activeStartTick) {
            out.activeBegan = true;
            ++out.steps;
            st.sealed = false;
        }
        if (prevTick < w.sealTick && simTick >= w.sealTick && !st.sealed) {
            st.sealed = true;
            out.sealed = true;
        }
        if (prevTick < w.activeEndTick && simTick >= w.activeEndTick) {
            out.activeEnded = true;
            ++out.steps;
            st.sealed = false;
        }
        if (prevTick < w.cycleEndTick && simTick >= w.cycleEndTick) {
            if (st.count < 0xFFFFu) ++st.count;
            out.cycleEnded = true;
            ++out.steps;
        }
    }

    samosbor_project(st, cur, simTick);
    if (cur.phase != SamosborPhase::Active) st.sealed = false;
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
        if (g.mechanism != 0u) continue;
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
    const int cx = cell_of_metres(pos.x);
    const int cy = cell_of_metres(pos.y);
    const int cz = cell_of_metres(pos.z);

    const RoomId rid = room_at(rooms, cx, cy, cz);
    if (rid != kNoRoom && (rooms.room_tags(rid) & kRoomTagHermetic) != 0u)
        return room_hermetic_sealed(w, rooms, doors, doorClosed, rid);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        if (static_cast<std::size_t>(hub) >= liftPortals.size()) break;
        std::uint8_t hcx = 0;
        std::uint8_t hcy = 0;
        fast_hub_cell(hub, hcx, hcy);
        if (cx != static_cast<int>(hcx) || cy != static_cast<int>(hcy)) continue;
        const std::uint32_t portal = liftPortals[static_cast<std::size_t>(hub)];
        if (portal >= doors.size()) continue;
        const MaskGroup& lg = doors[portal];
        if (lg.cells.empty()) continue;
        int lx = 0;
        int ly = 0;
        int lz = 0;
        cell_coords(lg.cells.front().ci, lx, ly, lz);
        if (cz == lz && doorClosed(w, lg)) return true;
    }
    return false;
}

SamosborSealReport samosbor_apply_seal(Registry& reg, NpcPool& pool,
                                       const World& world,
                                       const FloorRooms& rooms,
                                       std::span<const MaskGroup> doors,
                                       std::span<const std::uint32_t> liftPortals,
                                       SamosborDoorClosedFn doorClosed,
                                       LayerId layer, SamosborVariant variant,
                                       std::uint64_t simTick) {
    SamosborSealReport rep;
    const SamosborPressure sp = samosbor_unsheltered_pressure(variant);

    auto apply_one = [&](Entity e, const vec3& pos) {
        ++rep.tested;
        if (body_is_sheltered(world, rooms, doors, liftPortals, doorClosed, pos)) {
            ++rep.sheltered;
            return;
        }
        ++rep.hit;
        const DamageResult dr = apply_damage(
            reg, pool, e, sp.hpDamage, DamageChannel::Kinetic, kWorldActor,
            &world.grid(), nullptr, &world.gravity(), 0u, nullptr, simTick);
        if (reg.all_of<CameraTag>(e))
            rep.cameraDamage = static_cast<std::int16_t>(rep.cameraDamage + dr.applied);
        if (dr.hit && sp.psiDamage > 0) {
            if (auto* rpg = reg.try_get<RpgStats>(e)) {
                const std::uint16_t loss = static_cast<std::uint16_t>(sp.psiDamage);
                rpg->psi = rpg->psi > loss
                               ? static_cast<std::uint16_t>(rpg->psi - loss)
                               : 0u;
            }
        }
    };

    for (auto e : reg.view<const NpcRef, const Transform>()) {
        if (reg.any_of<Dead, Corpse, MobRef>(e)) continue;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        apply_one(e, tr.pos);
    }
    for (auto e : reg.view<const MobRef, const Transform>()) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        apply_one(e, tr.pos);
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
                            mob_depth01(floorZ));
    const float spawnMult =
        static_cast<float>(samosbor_variant_def(variant).spawnMultX100) * 0.01f;
    const int cap = highRisk ? kThreatSpikeMax : kThreatPressureMax;
    const int want = static_cast<int>(base * spawnMult + 0.5f);
    return static_cast<std::uint8_t>(std::clamp(want, 1, cap));
}

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around,
                             const MacroGrid* grid) {
    ThreatCensus out;
    const float nearR2 = kThreatNearRadiusM * kThreatNearRadiusM;
    const float outerR2 = kThreatOuterRadiusM * kThreatOuterRadiusM;

    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const float dx = wrap_delta_f(around.x, tr.pos.x, kWorldExtent);
        const float dy = wrap_delta_f(around.y, tr.pos.y, kWorldExtent);
        const float dz = wrap_delta_f(around.z, tr.pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > outerR2) continue;
        if (out.withinOuter < 0xFFu) ++out.withinOuter;
        if (d2 <= nearR2 && out.withinNear < 0xFFu) ++out.withinNear;
        if (grid != nullptr) {
            const vec3 end{around.x + dx, around.y + dy, around.z + dz};
            SubRayHit hit;
            if (!sub_march(*grid, around, end, hit))
                if (out.withLos < 0xFFu) ++out.withLos;
        }
    }
    return out;
}

bool samosbor_allows_kind(const MobDef& def, std::uint16_t samosborCount) {
    return samosborCount >= static_cast<std::uint16_t>(def.minSamosbor);
}

} // namespace giga::game
