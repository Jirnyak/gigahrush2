#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace giga::app {

enum class AutosaveReason : std::uint8_t {
    Manual = 0,
    RunStart,
    LiftArrival,
    SamosborEnd,
    CleanExit,
};

inline const char* autosave_reason_tag(AutosaveReason reason) {
    switch (reason) {
    case AutosaveReason::Manual:      return "run";
    case AutosaveReason::RunStart:    return "run_start";
    case AutosaveReason::LiftArrival: return "lift_arrival";
    case AutosaveReason::SamosborEnd: return "samosbor_end";
    case AutosaveReason::CleanExit:   return "clean_exit";
    }
    return "run";
}

struct SlotIoOps {
    bool (*writeBytes)(const std::vector<std::uint8_t>& bytes,
                       const std::filesystem::path& dst) = nullptr;
    bool (*replaceAtomic)(const std::filesystem::path& src,
                          const std::filesystem::path& dst) = nullptr;
};

inline constexpr std::size_t kSlotRunMinBytes = 72u;

inline bool slot_valid_run_bytes(const std::vector<std::uint8_t>& runBytes) {
    return runBytes.size() >= kSlotRunMinBytes &&
           runBytes[0] == static_cast<std::uint8_t>('G') &&
           runBytes[1] == static_cast<std::uint8_t>('H') &&
           runBytes[2] == static_cast<std::uint8_t>('2') &&
           runBytes[3] == static_cast<std::uint8_t>('S');
}

inline std::size_t slot_purge_stale_tmp(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(dir, ec) || ec) return 0u;
    std::vector<fs::path> stale;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code rec;
        const fs::path p = it->path();
        if (it->is_regular_file(rec) && !rec && p.extension() == ".tmp")
            stale.push_back(p);
    }
    std::size_t removed = 0u;
    for (const fs::path& p : stale) {
        std::error_code rec;
        if (fs::remove(p, rec) && !rec) ++removed;
    }
    return removed;
}

inline bool slot_replace_atomic_portable(const std::filesystem::path& src,
                                         const std::filesystem::path& dst) {
    std::error_code ec;
    std::filesystem::rename(src, dst, ec);
    return !ec;
}

inline bool slot_write_bytes_portable(const std::vector<std::uint8_t>& bytes,
                                      const std::filesystem::path& dst) {
    namespace fs = std::filesystem;
    if (dst.empty()) return false;
    std::error_code ec;
    const fs::path parent = dst.parent_path();
    if (!parent.empty() && !fs::is_directory(parent, ec)) {
        ec.clear();
        if (!fs::create_directories(parent, ec) && !fs::is_directory(parent, ec))
            return false;
    }
    fs::path tmpPath = dst;
    tmpPath += ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        if (!bytes.empty()) {
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
        }
        out.flush();
        const bool ok = out.good();
        out.close();
        if (!ok || !out.good()) {
            std::error_code rmEc;
            fs::remove(tmpPath, rmEc);
            return false;
        }
    }
    if (!slot_replace_atomic_portable(tmpPath, dst)) {
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        return false;
    }
    return true;
}

inline bool slot_occupied_dir(const std::filesystem::path& slotDir) {
    namespace fs = std::filesystem;
    std::error_code ec1, ec2;
    return fs::is_regular_file(slotDir / "run.sav", ec1) ||
           fs::is_regular_file(slotDir / "draft" / "run.sav", ec2);
}

inline bool slot_recover_dir(const std::filesystem::path& slotDir,
                             const SlotIoOps* ops = nullptr,
                             std::size_t* movedFloorsOut = nullptr,
                             std::size_t* droppedOldOut = nullptr) {
    namespace fs = std::filesystem;
    if (movedFloorsOut) *movedFloorsOut = 0u;
    if (droppedOldOut) *droppedOldOut = 0u;
    if (slotDir.empty()) return false;

    const fs::path draft = slotDir / "draft";
    const fs::path marker = draft / "run.sav";
    const fs::path fresh = draft / "fresh";
    const fs::path runDst = slotDir / "run.sav";

    (void)slot_purge_stale_tmp(slotDir);
    (void)slot_purge_stale_tmp(draft);

    std::error_code mec;
    if (!fs::is_regular_file(marker, mec) || mec) return true;

    const auto replaceFn = (ops && ops->replaceAtomic)
                               ? ops->replaceAtomic
                               : &slot_replace_atomic_portable;

    std::error_code ec;
    bool ok = true;
    std::size_t dropped = 0u;
    std::error_code fec;
    if (fs::is_regular_file(fresh, fec) && !fec) {
        std::vector<fs::path> old;
        for (fs::directory_iterator it(slotDir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code rec;
            if (it->is_regular_file(rec)) old.push_back(it->path());
            if (rec) ok = false;
        }
        if (ec) ok = false;
        for (std::size_t i = 0; ok && i < old.size(); ++i) {
            std::error_code rec;
            if (fs::remove(old[i], rec)) ++dropped;
            if (rec) ok = false;
        }
        std::error_code rec;
        if (ok) fs::remove(fresh, rec);
        std::error_code stillEc;
        if (rec || fs::is_regular_file(fresh, stillEc)) ok = false;
    }

    std::vector<fs::path> floors;
    if (ok) {
        ec.clear();
        for (fs::directory_iterator it(draft, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code rec;
            const fs::path& f = it->path();
            if (it->is_regular_file(rec) && f.extension() == ".sav" &&
                f.filename() != marker.filename()) {
                floors.push_back(f);
            }
            if (rec) ok = false;
        }
        if (ec) ok = false;
    }
    for (std::size_t i = 0; ok && i < floors.size(); ++i) {
        if (!replaceFn(floors[i], slotDir / floors[i].filename())) ok = false;
    }
    if (ok) {
        ok = replaceFn(marker, runDst);
    }
    if (!ok) return false;

    ec.clear();
    fs::remove_all(draft, ec);
    (void)slot_purge_stale_tmp(slotDir);
    if (movedFloorsOut) *movedFloorsOut = floors.size();
    if (droppedOldOut) *droppedOldOut = dropped;
    return true;
}

inline bool slot_commit_dir(const std::filesystem::path& slotDir,
                            const std::vector<std::uint8_t>& runBytes,
                            const SlotIoOps* ops = nullptr,
                            std::size_t* movedFloorsOut = nullptr,
                            std::size_t* droppedOldOut = nullptr) {
    if (slotDir.empty() || !slot_valid_run_bytes(runBytes)) return false;
    const auto writeFn = (ops && ops->writeBytes)
                             ? ops->writeBytes
                             : &slot_write_bytes_portable;
    if (!writeFn(runBytes, slotDir / "draft" / "run.sav")) return false;
    return slot_recover_dir(slotDir, ops, movedFloorsOut, droppedOldOut);
}

inline bool slot_continue_dir(const std::filesystem::path& slotDir,
                              std::uintmax_t* droppedFilesOut = nullptr) {
    namespace fs = std::filesystem;
    if (droppedFilesOut) *droppedFilesOut = 0u;
    if (slotDir.empty()) return false;
    (void)slot_purge_stale_tmp(slotDir);
    const fs::path draft = slotDir / "draft";
    std::error_code ec;
    const std::uintmax_t n = fs::remove_all(draft, ec);
    if (droppedFilesOut) *droppedFilesOut = (ec || n == 0u) ? 0u : n - 1u;
    std::error_code xec;
    return !ec && !fs::exists(draft, xec) && !xec;
}

inline bool slot_new_run_dir(const std::filesystem::path& slotDir,
                             const SlotIoOps* ops = nullptr) {
    if (!slot_continue_dir(slotDir)) return false;
    const auto writeFn = (ops && ops->writeBytes)
                             ? ops->writeBytes
                             : &slot_write_bytes_portable;
    const std::vector<std::uint8_t> none;
    return writeFn(none, slotDir / "draft" / "fresh");
}

bool write_bytes_file(const std::vector<std::uint8_t>& bytes, const char* path);
bool read_bytes_file(std::vector<std::uint8_t>& bytes, const char* path);

bool slot_occupied(int slot);

std::string slot_floor_read(int slot, int floor);
std::string slot_floor_write(int slot, int floor);

bool slot_commit(int slot, const std::vector<std::uint8_t>& runBytes);
bool slot_recover(int slot);
bool slot_continue(int slot);
bool slot_new_run(int slot);

} // namespace giga::app
