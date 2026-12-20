#include "app/app_floor_io.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>
#include <utility>
#include <vector>

#include "app/app_paths.h"
#include "app/save_slot.h"

namespace giga::app {

FloorIoState::~FloorIoState() { flush_light_vis_store(); }

void FloorIoState::slot_dir_path(char* out, std::size_t cap, int slot) const {
    if (!out || cap == 0) return;
    const std::string p = app_paths().slot_dir(slot);
    std::snprintf(out, cap, "%s", p.c_str());
}

void FloorIoState::run_save_path(char* out, std::size_t cap) const {
    if (!out || cap == 0) return;
    const std::string p = app_paths().run_save(saveSlot);
    std::snprintf(out, cap, "%s", p.c_str());
}

bool FloorIoState::commit_run(const game::SaveState& st,
                              const game::FloorDeltas& deltas) {
    std::uint32_t floors = 0;
    std::size_t total = 0;
    for (int i = 0; i < game::kFloorSlots; ++i) {
        if (deltas.stamp[i] == written_[i] || deltas.bytes[i].empty()) continue;
        const int floor = i + game::kMinFloor;
        const std::string path = slot_floor_write(saveSlot, floor);
        if (path.empty() || !write_bytes_file(deltas.bytes[i], path.c_str())) {
            std::fprintf(stderr, "[save] ОШИБКА: дельта этажа %d не легла на диск\n",
                         floor);
            return false;
        }
        written_[i] = deltas.stamp[i];
        total += deltas.bytes[i].size();
        ++floors;
    }
    std::vector<std::uint8_t> bytes;
    game::save_write(st, bytes);
    const bool ok = slot_commit(saveSlot, bytes);
    std::fprintf(stderr,
                 "[save] коммит слота %d%s: дельт этажей %u (%.2f МиБ), запись мира %.2f МиБ\n",
                 saveSlot, ok ? "" : " НЕ УДАЛСЯ", floors,
                 static_cast<double>(total) / (1024.0 * 1024.0),
                 static_cast<double>(bytes.size()) / (1024.0 * 1024.0));
    return ok;
}

void FloorIoState::read_deltas(const game::FloorColumn& floors,
                               game::FloorDeltas& deltas) {
    deltas.clear();
    std::uint32_t n = 0;
    std::size_t total = 0;
    for (std::uint32_t i = 0; i < floors.count; ++i) {
        const int floor = floors.numbers[i];
        const std::string path = slot_floor_read(saveSlot, floor);
        std::vector<std::uint8_t> bytes;
        if (path.empty() || !read_bytes_file(bytes, path.c_str()) || bytes.empty())
            continue;
        total += bytes.size();
        ++n;
        deltas.put(floor, std::move(bytes));
    }
    for (int i = 0; i < game::kFloorSlots; ++i) written_[i] = deltas.stamp[i];
    std::fprintf(stderr, "[load] слот %d: дельт этажей с диска %u (%.2f МиБ)\n", saveSlot,
                 n, static_cast<double>(total) / (1024.0 * 1024.0));
}

void FloorIoState::light_vis_cache_path(std::uint64_t key, char* out,
                                        std::size_t cap) {
    if (!out || cap == 0) return;
    const std::string p = app_paths().light_vis_file(key);
    std::snprintf(out, cap, "%s", p.c_str());
}

void FloorIoState::flush_light_vis_store() {
    std::future<void> fut;
    {
        std::lock_guard<std::mutex> lk(ioMx_);
        if (!lightVisStorePending_.valid()) return;
        fut = std::move(lightVisStorePending_);
    }
    fut.get();
}

void FloorIoState::store_light_vis_async(std::uint64_t key,
                                         const game::LightVisBake& b,
                                         std::size_t keep) {
    const std::size_t effectiveKeep = std::max(keep, kMinLightVisCacheKeep);
    auto bytes = std::make_shared<std::vector<std::uint8_t>>();
    game::light_vis_cache_encode(b, key, *bytes);
    const std::string p = app_paths().light_vis_file(key);
    flush_light_vis_store();
    std::future<void> fut = std::async(
        std::launch::async, [bytes, p, effectiveKeep]() {
            if (!write_bytes_file(*bytes, p.c_str()))
                std::fprintf(stderr, "[lightvis] cache store FAILED: %s\n",
                             p.c_str());
            prune_light_vis_cache(effectiveKeep, p);
        });
    {
        std::lock_guard<std::mutex> lk(ioMx_);
        lightVisStorePending_ = std::move(fut);
    }
}

void FloorIoState::prune_light_vis_cache(std::size_t keep,
                                         const std::string& keepPath) {
    const std::size_t effectiveKeep = std::max(keep, kMinLightVisCacheKeep);
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path cacheDir = fs_path_from_utf8(app_paths().light_vis_dir());
    if (!fs::is_directory(cacheDir, ec)) return;

    const fs::path protectedPath =
        keepPath.empty() ? fs::path{} : fs_path_from_utf8(keepPath);
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    ec.clear();
    fs::directory_iterator it(cacheDir, ec), end;
    if (ec) {
        std::fprintf(stderr,
                     "[lightvis] WARN: cache dir scan failed: %s\n",
                     ec.message().c_str());
        return;
    }
    for (; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        if (p.extension() != ".lvc") continue;
        if (!protectedPath.empty() && p.filename() == protectedPath.filename())
            continue;
        std::error_code tec;
        const fs::file_time_type mtime = fs::last_write_time(p, tec);
        if (tec) continue;
        files.emplace_back(mtime, p);
    }
    if (ec) {
        std::fprintf(stderr,
                     "[lightvis] WARN: cache dir iteration error: %s\n",
                     ec.message().c_str());
    }
    const std::size_t otherKeep =
        (!protectedPath.empty() && effectiveKeep > 0) ? (effectiveKeep - 1)
                                                      : effectiveKeep;
    if (files.size() <= otherKeep) return;
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i + otherKeep < files.size(); ++i) {
        std::error_code rmEc;
        (void)fs::remove(files[i].second, rmEc);
        if (rmEc) {
            std::fprintf(stderr,
                         "[lightvis] WARN: cache prune remove failed: %s\n",
                         rmEc.message().c_str());
        }
    }
}

bool FloorIoState::read_run(game::SaveState& st, const char* path,
                            game::SaveError& err) {
    err = game::SaveError::None;
    if (!path || *path == '\0') return false;
    std::vector<std::uint8_t> bytes;
    if (!read_bytes_file(bytes, path)) return false;
    return game::save_read(bytes.data(), bytes.size(), st, &err);
}

} // namespace giga::app
