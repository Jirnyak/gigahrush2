#include "game/run_cycle.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace giga::game {

namespace {

namespace fs = std::filesystem;

bool valid_trigger(AutosaveTrigger t) {
    return static_cast<std::size_t>(t) < kAutosaveTriggerCount;
}

fs::path path_from_utf8(const char* utf8) {
    if (!utf8 || *utf8 == '\0') return {};
    const std::size_t n = std::strlen(utf8);
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8), n));
}

fs::path sibling_path(const char* baseUtf8, const char* suffix) {
    std::string combined(baseUtf8);
    combined += suffix;
    return path_from_utf8(combined.c_str());
}

std::FILE* open_file_native(const fs::path& p, bool writeMode) {
#ifdef _WIN32
    return _wfopen(p.c_str(), writeMode ? L"wb" : L"rb");
#else
    return std::fopen(p.c_str(), writeMode ? "wb" : "rb");
#endif
}

bool is_regular_noexcept(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && !ec;
}

constexpr std::uintmax_t kMaxRunFileBytes = 1024ull * 1024ull * 1024ull;

bool read_raw_file(const fs::path& p, std::vector<std::uint8_t>& out,
                   bool& missing, bool& oversized) {
    oversized = false;
    missing = !is_regular_noexcept(p);
    if (missing) return false;
    std::error_code szEc;
    const std::uintmax_t sz = fs::file_size(p, szEc);
    if (!szEc && sz > kMaxRunFileBytes) {
        oversized = true;
        out.clear();
        return false;
    }
    std::FILE* f = open_file_native(p, false);
    if (!f) {
        missing = !is_regular_noexcept(p);
        return false;
    }
    out.clear();
    if (!szEc && sz > 0u) out.reserve(static_cast<std::size_t>(sz));
    std::uint8_t buf[4096];
    for (;;) {
        const std::size_t got = std::fread(buf, 1, sizeof(buf), f);
        if (got == 0) break;
        if (static_cast<std::uintmax_t>(out.size()) + got > kMaxRunFileBytes) {
            std::fclose(f);
            out.clear();
            oversized = true;
            return false;
        }
        out.insert(out.end(), buf, buf + got);
    }
    const bool ioErr = (std::ferror(f) != 0);
    std::fclose(f);
    if (ioErr) {
        out.clear();
        return false;
    }
    return true;
}

bool replace_file_atomic(const fs::path& src, const fs::path& dst) {
#ifdef _WIN32
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (MoveFileExW(src.c_str(), dst.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD err = GetLastError();
        if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION)
            return false;
        Sleep(10);
    }
    return false;
#else
    std::error_code ec;
    fs::rename(src, dst, ec);
    if (ec) return false;
    const fs::path parent = dst.parent_path();
    if (!parent.empty()) {
        const int dfd = ::open(parent.c_str(), O_RDONLY);
        if (dfd >= 0) {
            while (::fsync(dfd) < 0 && errno == EINTR) {}
            ::close(dfd);
        }
    }
    return true;
#endif
}

bool write_raw_flushed(const fs::path& targetPath, const std::vector<std::uint8_t>& bytes) {
    std::error_code ec;
    const fs::path parent = targetPath.parent_path();
    if (!parent.empty() && !fs::is_directory(parent, ec)) {
        ec.clear();
        if (!fs::create_directories(parent, ec) && !fs::is_directory(parent, ec))
            return false;
    }

    std::FILE* f = open_file_native(targetPath, true);
    if (!f) return false;
    const std::size_t n =
        bytes.empty() ? 0u : std::fwrite(bytes.data(), 1, bytes.size(), f);
    bool ok = (n == bytes.size()) && (std::fflush(f) == 0) && (std::ferror(f) == 0);
    if (ok) {
#ifdef _WIN32
        ok = (_commit(_fileno(f)) == 0);
#else
        const int fd = fileno(f);
        bool synced = false;
#ifdef __APPLE__
        synced = (::fcntl(fd, F_FULLFSYNC) == 0);
#endif
        if (!synced) {
            while (::fsync(fd) < 0) {
                if (errno == EINTR) continue;
                if (errno == EINVAL || errno == ENOTSUP) break;
                ok = false;
                break;
            }
        }
#endif
    }
    const bool closed = (std::fclose(f) == 0);
    if (!ok || !closed) {
        std::error_code rmEc;
        fs::remove(targetPath, rmEc);
        return false;
    }
    return true;
}

bool atomic_replace_raw(const fs::path& finalPath, const fs::path& tmpPath,
                        const std::vector<std::uint8_t>& bytes) {
    if (!write_raw_flushed(tmpPath, bytes)) return false;
    if (!replace_file_atomic(tmpPath, finalPath)) {
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        return false;
    }
    return true;
}

bool validate_raw_save(const std::vector<std::uint8_t>& bytes) {
    SaveState probe;
    SaveError err = SaveError::None;
    return save_read(bytes.data(), bytes.size(), probe, &err);
}

bool remove_if_exists(const fs::path& p) {
    std::error_code ec;
    fs::remove(p, ec);
    std::error_code checkEc;
    return !fs::exists(p, checkEc) && !checkEc;
}

} // namespace

const char* run_phase_name(RunPhase phase) {
    switch (phase) {
        case RunPhase::Menu:    return "menu";
        case RunPhase::Playing: return "playing";
        case RunPhase::RunOver: return "run_over";
        case RunPhase::Count:   break;
    }
    return "unknown";
}

const char* autosave_trigger_name(AutosaveTrigger trigger) {
    switch (trigger) {
        case AutosaveTrigger::FloorEntry:    return "floor_entry";
        case AutosaveTrigger::LiftArrival:   return "lift_arrival";
        case AutosaveTrigger::ShiftOrSleep:  return "shift_or_sleep";
        case AutosaveTrigger::QuitOrConsole: return "quit_or_console";
        case AutosaveTrigger::Count:         break;
    }
    return "unknown";
}

void run_cycle_init(RunCycleState& rc, bool slotHasValidSave) {
    rc = RunCycleState{};
    rc.phase = RunPhase::Menu;
    rc.hasValidAutosave = slotHasValidSave ? 1u : 0u;
}

bool run_cycle_start_new(RunCycleState& rc, std::int32_t startFloor,
                         std::uint64_t tick, const char* slotPath) {
    if (slotPath && *slotPath != '\0') {
        if (!run_cycle_slot_wipe(slotPath)) return false;
    }
    rc = RunCycleState{};
    rc.phase = RunPhase::Playing;
    rc.activeFloor = startFloor;
    rc.pendingAutosave = 1u;
    rc.pendingTrigger = AutosaveTrigger::FloorEntry;
    rc.pendingFloor = startFloor;
    rc.pendingTick = tick;
    rc.slotDirty = 1u;
    return true;
}

bool run_cycle_enter_playing(RunCycleState& rc, std::int32_t floor,
                             std::uint64_t tick, bool armFloorEntry,
                             const AutosavePolicy& policy) {
    rc.phase = RunPhase::Playing;
    rc.activeFloor = floor;
    if (armFloorEntry)
        (void)run_cycle_request_autosave(rc, AutosaveTrigger::FloorEntry, floor, tick, policy);
    return true;
}

bool run_cycle_request_autosave(RunCycleState& rc, AutosaveTrigger trigger,
                                std::int32_t floor, std::uint64_t tick,
                                const AutosavePolicy& policy) {
    if (rc.phase != RunPhase::Playing || !valid_trigger(trigger)) return false;

    const std::size_t idx = static_cast<std::size_t>(trigger);
    const std::uint32_t cooldown = policy.cooldownTicks[idx];
    const bool seenBefore =
        (rc.triggerSavedMask & static_cast<std::uint8_t>(1u << idx)) != 0u;
    const bool sameFloor = (floor == rc.lastAutosaveFloor);
    if (cooldown > 0u && seenBefore && sameFloor &&
        tick >= rc.lastTriggerTick[idx] &&
        (tick - rc.lastTriggerTick[idx]) < static_cast<std::uint64_t>(cooldown)) {
        ++rc.debouncedCount;
        return false;
    }

    if (rc.pendingAutosave == 0u) {
        rc.pendingAutosave = 1u;
        rc.pendingTrigger = trigger;
    } else if (trigger == AutosaveTrigger::QuitOrConsole ||
               rc.pendingTrigger != AutosaveTrigger::QuitOrConsole) {
        rc.pendingTrigger = trigger;
    }
    rc.pendingFloor = floor;
    rc.pendingTick = tick;
    rc.activeFloor = floor;
    rc.slotDirty = 1u;
    return true;
}

bool run_cycle_take_pending(RunCycleState& rc, AutosaveRequest& out) {
    if (rc.phase != RunPhase::Playing || rc.pendingAutosave == 0u) return false;
    out.trigger = rc.pendingTrigger;
    out.floor = rc.pendingFloor;
    out.tick = rc.pendingTick;
    rc.pendingAutosave = 0u;
    return true;
}

void run_cycle_record_saved(RunCycleState& rc, AutosaveTrigger trigger,
                            std::int32_t floor, std::uint64_t tick) {
    rc.hasValidAutosave = 1u;
    rc.lastTrigger = trigger;
    rc.lastAutosaveFloor = floor;
    rc.lastAutosaveTick = tick;
    ++rc.autosaveCount;
    if (valid_trigger(trigger)) {
        const std::size_t idx = static_cast<std::size_t>(trigger);
        ++rc.triggerCounts[idx];
        rc.triggerSavedMask |= static_cast<std::uint8_t>(1u << idx);
        rc.lastTriggerTick[idx] = tick;
    }
    rc.slotDirty = 0u;
}

bool run_cycle_flush_autosave(RunCycleState& rc, const SaveState& st,
                              const char* slotPath) {
    AutosaveRequest req{};
    if (!run_cycle_take_pending(rc, req)) return false;
    if (!run_cycle_slot_write(slotPath, st)) {
        rc.pendingAutosave = 1u;
        rc.pendingTrigger = req.trigger;
        rc.pendingFloor = req.floor;
        rc.pendingTick = req.tick;
        return false;
    }
    run_cycle_record_saved(rc, req.trigger, req.floor, req.tick);
    return true;
}

bool run_cycle_on_death(RunCycleState& rc, std::uint64_t tick) {
    (void)tick;
    if (rc.phase != RunPhase::Playing) return false;
    // Death cancels armed autosaves and preserves hasValidAutosave so pre-lift runs survive
    rc.phase = RunPhase::RunOver;
    rc.pendingAutosave = 0u;
    ++rc.deathCount;
    return true;
}

bool run_cycle_to_menu(RunCycleState& rc) {
    rc.phase = RunPhase::Menu;
    rc.pendingAutosave = 0u;
    return true;
}

bool run_cycle_can_continue(const RunCycleState& rc) {
    return (rc.phase == RunPhase::Menu || rc.phase == RunPhase::RunOver) &&
           rc.hasValidAutosave != 0u;
}

bool run_cycle_mark_continued(RunCycleState& rc, std::int32_t loadedFloor,
                              std::uint64_t loadedTick) {
    if (rc.phase != RunPhase::Menu && rc.phase != RunPhase::RunOver) return false;
    rc.phase = RunPhase::Playing;
    rc.hasValidAutosave = 1u;
    rc.pendingAutosave = 0u;
    rc.activeFloor = loadedFloor;
    rc.lastAutosaveFloor = loadedFloor;
    rc.lastAutosaveTick = loadedTick;
    rc.slotDirty = 0u;
    return true;
}

bool run_cycle_continue(RunCycleState& rc, const char* slotPath,
                        SaveState& outState, SlotReadResult* readOut,
                        SaveHeader* hdrOut) {
    if (rc.phase != RunPhase::Menu && rc.phase != RunPhase::RunOver) return false;
    const SlotReadResult res = run_cycle_slot_read(slotPath, outState, hdrOut);
    if (readOut) *readOut = res;
    if (!res.ok) {
        rc.hasValidAutosave = 0u;
        return false;
    }
    return run_cycle_mark_continued(rc, outState.player.floorNumber, outState.simTick);
}

bool run_cycle_slot_write(const char* primaryPath, const SaveState& st) {
    if (!primaryPath || *primaryPath == '\0') return false;

    std::vector<std::uint8_t> bytes;
    save_write(st, bytes);

    const fs::path primary = path_from_utf8(primaryPath);
    const fs::path tmp = sibling_path(primaryPath, ".tmp");
    const fs::path bak = sibling_path(primaryPath, ".bak");
    const fs::path bakTmp = sibling_path(primaryPath, ".bak.tmp");

    if (!write_raw_flushed(tmp, bytes)) return false;

    bool primaryMissing = false;
    bool primaryOversized = false;
    std::vector<std::uint8_t> prevBytes;
    const bool prevValid =
        read_raw_file(primary, prevBytes, primaryMissing, primaryOversized) &&
        validate_raw_save(prevBytes);

    bool bakUpdated = false;
    if (prevValid) {
        // Rotate validated previous generation to .bak before replacing primary
        if (!atomic_replace_raw(bak, bakTmp, prevBytes)) {
            std::error_code rmEc;
            fs::remove(tmp, rmEc);
            return false;
        }
        bakUpdated = true;
    }

    if (!replace_file_atomic(tmp, primary)) {
        std::error_code rmEc;
        fs::remove(tmp, rmEc);
        return false;
    }

    if (!bakUpdated) {
        bool bakMissing = false;
        bool bakOversized = false;
        std::vector<std::uint8_t> bakBytes;
        const bool bakAlreadyValid =
            read_raw_file(bak, bakBytes, bakMissing, bakOversized) &&
            validate_raw_save(bakBytes);
        if (!bakAlreadyValid)
            (void)atomic_replace_raw(bak, bakTmp, bytes);
    }
    return true;
}

SlotReadResult run_cycle_slot_read(const char* primaryPath, SaveState& outState,
                                   SaveHeader* hdrOut) {
    SlotReadResult res{};
    if (!primaryPath || *primaryPath == '\0') {
        res.primaryMissing = true;
        res.backupMissing = true;
        return res;
    }

    const fs::path primary = path_from_utf8(primaryPath);
    std::vector<std::uint8_t> bytes;
    bool primaryOversized = false;
    SaveHeader tmpHdr{};
    if (read_raw_file(primary, bytes, res.primaryMissing, primaryOversized)) {
        if (save_read(bytes.data(), bytes.size(), outState, &res.primaryError,
                      &tmpHdr)) {
            if (hdrOut) *hdrOut = tmpHdr;
            res.ok = true;
            res.source = SlotReadSource::Primary;
            return res;
        }
    } else if (primaryOversized) {
        res.primaryError = SaveError::SizeMismatch;
    }

    const fs::path bak = sibling_path(primaryPath, ".bak");
    std::vector<std::uint8_t> bakBytes;
    bool backupOversized = false;
    if (read_raw_file(bak, bakBytes, res.backupMissing, backupOversized)) {
        if (save_read(bakBytes.data(), bakBytes.size(), outState, &res.backupError,
                      &tmpHdr)) {
            if (hdrOut) *hdrOut = tmpHdr;
            res.ok = true;
            res.source = SlotReadSource::Backup;
            return res;
        }
    } else if (backupOversized) {
        res.backupError = SaveError::SizeMismatch;
    }

    return res;
}

bool run_cycle_slot_has_valid(const char* primaryPath) {
    SaveState probe;
    return run_cycle_slot_read(primaryPath, probe).ok;
}

bool run_cycle_slot_repair_primary(const char* primaryPath) {
    if (!primaryPath || *primaryPath == '\0') return false;
    const fs::path primary = path_from_utf8(primaryPath);
    bool primaryMissing = false;
    bool primaryOversized = false;
    std::vector<std::uint8_t> curBytes;
    if (read_raw_file(primary, curBytes, primaryMissing, primaryOversized) &&
        validate_raw_save(curBytes)) {
        return true;
    }
    const fs::path bak = sibling_path(primaryPath, ".bak");
    bool bakMissing = false;
    bool bakOversized = false;
    std::vector<std::uint8_t> bakBytes;
    if (!read_raw_file(bak, bakBytes, bakMissing, bakOversized) ||
        !validate_raw_save(bakBytes)) {
        return false;
    }
    const fs::path tmp = sibling_path(primaryPath, ".tmp");
    return atomic_replace_raw(primary, tmp, bakBytes);
}

bool run_cycle_slot_wipe(const char* primaryPath) {
    if (!primaryPath || *primaryPath == '\0') return false;
    const bool r0 = remove_if_exists(path_from_utf8(primaryPath));
    const bool r1 = remove_if_exists(sibling_path(primaryPath, ".bak"));
    const bool r2 = remove_if_exists(sibling_path(primaryPath, ".tmp"));
    const bool r3 = remove_if_exists(sibling_path(primaryPath, ".bak.tmp"));
    return r0 && r1 && r2 && r3;
}

bool run_cycle_sync_slot(RunCycleState& rc, const char* primaryPath) {
    const bool valid = run_cycle_slot_has_valid(primaryPath);
    rc.hasValidAutosave = valid ? 1u : 0u;
    return valid;
}

} // namespace giga::game
