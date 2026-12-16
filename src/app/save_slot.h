#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace giga::app {

enum class AutosaveReason : std::uint8_t {
    Manual = 0,
    RunStart,
    SamosborEnd,
    CleanExit,
};

inline const char* autosave_reason_tag(AutosaveReason reason) {
    switch (reason) {
    case AutosaveReason::Manual:      return "run";
    case AutosaveReason::RunStart:    return "run_start";
    case AutosaveReason::SamosborEnd: return "samosbor_end";
    case AutosaveReason::CleanExit:   return "clean_exit";
    }
    return "run";
}

struct SlotMetaInfo {
    int floor = 0;
    int hp = 0;
    int maxHp = 0;
    std::int32_t accountRub = 0;
    std::uint32_t samosborCycles = 0;
    std::uint64_t simTick = 0;
    std::int64_t timestampSec = 0;
    char reason[32]{};
    bool watchMode = true;
    std::uint8_t deathMode = 0;
    bool runDead = false;
    std::uint16_t deathCount = 0;
    bool valid = false;
};

bool write_bytes_file(const std::vector<std::uint8_t>& bytes, const char* path);
bool read_bytes_file(std::vector<std::uint8_t>& bytes, const char* path);

bool slot_occupied(int slot);

std::string slot_floor_read(int slot, int floor);
std::string slot_floor_write(int slot, int floor);

bool slot_commit(int slot, const std::vector<std::uint8_t>& runBytes);
bool slot_recover(int slot);
bool slot_continue(int slot);
bool slot_new_run(int slot);

std::string slot_meta_path(int slot);
std::string slot_quicksave_backup_path(int slot);
std::string slot_prev_run_path(int slot);
std::string slot_clean_exit_path(int slot);
bool slot_backup_quicksave(int slot, const std::vector<std::uint8_t>& runBytes);
bool slot_write_clean_exit(int slot, const std::vector<std::uint8_t>& runBytes);
bool slot_write_meta(int slot, const SlotMetaInfo& meta);
bool slot_read_meta(int slot, SlotMetaInfo& out);

} // namespace giga::app
