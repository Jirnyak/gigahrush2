#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/tick.h"
#include "game/save.h"

namespace giga::game {

enum class RunPhase : std::uint8_t {
    Menu = 0,
    Playing,
    RunOver,
    Count
};

enum class AutosaveTrigger : std::uint8_t {
    FloorEntry = 0,
    LiftArrival,
    ShiftOrSleep,
    QuitOrConsole,
    Count
};

inline constexpr std::size_t kAutosaveTriggerCount =
    static_cast<std::size_t>(AutosaveTrigger::Count);

enum class SlotReadSource : std::uint8_t {
    None = 0,
    Primary,
    Backup,
    Count
};

struct AutosavePolicy {
    // 2 s / 1 s / 5 s at 125 Hz; QuitOrConsole is 0 so explicit exit never debounces
    std::uint32_t cooldownTicks[kAutosaveTriggerCount] = {
        ms_to_ticks(2000u),
        ms_to_ticks(1000u),
        ms_to_ticks(5000u),
        0u,
    };
};
static_assert(std::is_trivially_copyable_v<AutosavePolicy>);

struct AutosaveRequest {
    AutosaveTrigger trigger = AutosaveTrigger::FloorEntry;
    std::uint8_t pad0_[3] = {};
    std::int32_t floor = 0;
    std::uint64_t tick = 0ull;
};
static_assert(std::is_trivially_copyable_v<AutosaveRequest>);

struct SlotReadResult {
    bool ok = false;
    SlotReadSource source = SlotReadSource::None;
    SaveError primaryError = SaveError::None;
    SaveError backupError = SaveError::None;
    bool primaryMissing = false;
    bool backupMissing = false;
};
static_assert(std::is_trivially_copyable_v<SlotReadResult>);

struct RunCycleState {
    RunPhase phase = RunPhase::Menu;
    AutosaveTrigger lastTrigger = AutosaveTrigger::FloorEntry;
    AutosaveTrigger pendingTrigger = AutosaveTrigger::FloorEntry;
    std::uint8_t pendingAutosave = 0u;
    std::uint8_t hasValidAutosave = 0u;
    std::uint8_t triggerSavedMask = 0u;
    std::uint8_t slotDirty = 0u;
    std::uint8_t pad0_ = 0u;
    std::int32_t activeFloor = 0;
    std::int32_t lastAutosaveFloor = 0;
    std::int32_t pendingFloor = 0;
    std::uint32_t autosaveCount = 0u;
    std::uint32_t debouncedCount = 0u;
    std::uint32_t deathCount = 0u;
    std::uint32_t triggerCounts[kAutosaveTriggerCount] = {};
    std::uint64_t lastAutosaveTick = 0ull;
    std::uint64_t pendingTick = 0ull;
    std::uint64_t lastTriggerTick[kAutosaveTriggerCount] = {};
};
static_assert(std::is_trivially_copyable_v<RunCycleState>);

const char* run_phase_name(RunPhase phase);
const char* autosave_trigger_name(AutosaveTrigger trigger);

void run_cycle_init(RunCycleState& rc, bool slotHasValidSave = false);

bool run_cycle_start_new(RunCycleState& rc, std::int32_t startFloor,
                         std::uint64_t tick, const char* slotPath = nullptr);

bool run_cycle_enter_playing(RunCycleState& rc, std::int32_t floor,
                             std::uint64_t tick, bool armFloorEntry = true,
                             const AutosavePolicy& policy = {});

bool run_cycle_request_autosave(RunCycleState& rc, AutosaveTrigger trigger,
                                std::int32_t floor, std::uint64_t tick,
                                const AutosavePolicy& policy = {});

bool run_cycle_take_pending(RunCycleState& rc, AutosaveRequest& out);

void run_cycle_record_saved(RunCycleState& rc, AutosaveTrigger trigger,
                            std::int32_t floor, std::uint64_t tick);

bool run_cycle_flush_autosave(RunCycleState& rc, const SaveState& st,
                              const char* slotPath);

bool run_cycle_on_death(RunCycleState& rc, std::uint64_t tick);

bool run_cycle_to_menu(RunCycleState& rc);

bool run_cycle_can_continue(const RunCycleState& rc);

bool run_cycle_mark_continued(RunCycleState& rc, std::int32_t loadedFloor,
                              std::uint64_t loadedTick);

bool run_cycle_continue(RunCycleState& rc, const char* slotPath,
                        SaveState& outState, SlotReadResult* readOut = nullptr,
                        SaveHeader* hdrOut = nullptr);

bool run_cycle_slot_write(const char* primaryPath, const SaveState& st);

SlotReadResult run_cycle_slot_read(const char* primaryPath, SaveState& outState,
                                   SaveHeader* hdrOut = nullptr);

bool run_cycle_slot_has_valid(const char* primaryPath);

bool run_cycle_slot_repair_primary(const char* primaryPath);

bool run_cycle_slot_wipe(const char* primaryPath);

bool run_cycle_sync_slot(RunCycleState& rc, const char* primaryPath);

} // namespace giga::game
