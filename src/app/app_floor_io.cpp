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
#include "world/destruct.h"
#include "world/floor_awaken.h"
#include "world/stain.h"
#include "world/world.h"

namespace giga::app {

namespace {

void backup_floor_file_before_overwrite(const std::string& pathUtf8) {
    if (pathUtf8.empty()) return;
    std::vector<std::uint8_t> existing;
    if (!read_bytes_file(existing, pathUtf8.c_str()) || existing.empty()) return;
    const std::string bakPath = pathUtf8 + ".bak";
    if (!write_bytes_file(existing, bakPath.c_str())) {
        std::fprintf(stderr,
                     "[save] ПРЕДУПРЕЖДЕНИЕ: не удалось обновить резерв %s\n",
                     bakPath.c_str());
    }
}

} // namespace

FloorIoState::~FloorIoState() {
    (void)flush_floor_write();
    flush_light_vis_store();
}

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

bool FloorIoState::commit_run(const game::SaveState& st) {
    std::vector<std::uint8_t> bytes;
    game::save_write(st, bytes);
    return slot_commit(saveSlot, bytes);
}

bool FloorIoState::flush_floor_write() {
    std::future<bool> fut;
    int floor = 0;
    {
        std::lock_guard<std::mutex> lk(ioMx_);
        if (!floorWritePending_.valid()) return true;
        fut = std::move(floorWritePending_);
        floor = floorWriteFloor_;
    }
    const bool ok = fut.get();
    if (!ok) {
        std::fprintf(stderr,
                     "[save] BACKGROUND floor %d write FAILED\n", floor);
    }
    return ok;
}

bool FloorIoState::floor_write_ready() {
    std::lock_guard<std::mutex> lk(ioMx_);
    return !floorWritePending_.valid() ||
           floorWritePending_.wait_for(std::chrono::seconds(0)) ==
               std::future_status::ready;
}

bool FloorIoState::write_floor_file(const World& w, int floor,
                                    const game::FloorEntityState& ents,
                                    const game::FloorModuleKey& key) {
    const auto t0 = std::chrono::steady_clock::now();
    (void)flush_floor_write();
    const auto t1 = std::chrono::steady_clock::now();
    std::vector<std::uint8_t> bytes;
    game::floor_file_write(w, floor, bytes, &ents, &key);
    const auto t2 = std::chrono::steady_clock::now();
    const std::string path = slot_floor_write(saveSlot, floor);
    if (!path.empty()) backup_floor_file_before_overwrite(path);
    const bool ok = !path.empty() && write_bytes_file(bytes, path.c_str());
    const auto t3 = std::chrono::steady_clock::now();
    const auto ms = [](std::chrono::steady_clock::time_point a,
                       std::chrono::steady_clock::time_point b) {
        return std::chrono::duration<float, std::milli>(b - a).count();
    };
    std::fprintf(stderr,
                 "[save] floor %d sync write%s: flush-wait %.0f | encode %.0f | "
                 "disk %.0f ms (%.1f МиБ)\n",
                 floor, ok ? "" : " FAILED", ms(t0, t1), ms(t1, t2), ms(t2, t3),
                 static_cast<double>(bytes.size()) / (1024.0 * 1024.0));
    return ok;
}

bool FloorIoState::write_floor_file_async(World& w, int floor,
                                          game::FloorEntityState ents,
                                          game::FloorModuleKey key) {
    (void)flush_floor_write();
    std::string p = slot_floor_write(saveSlot, floor);
    if (p.empty()) {
        std::fprintf(stderr,
                     "[save] ОШИБКА: этаж %d не записан — черновик слота занят "
                     "недописанным снимком\n",
                     floor);
        return false;
    }
    // Страницы уводятся перемещением, не копией: после вызова их у World нет; копия пула — хитч
    const auto t0 = std::chrono::steady_clock::now();
    auto types = std::make_shared<std::vector<CellType>>(w.grid().types());
    auto masks = std::make_shared<std::vector<SubMask>>(w.grid().masks());
    std::shared_ptr<SubField<CellType>> mats;
    if (SubField<CellType>* f = w.subfields().find<CellType>(kSubMaterialName))
        mats = std::make_shared<SubField<CellType>>(std::move(*f));
    std::shared_ptr<SubField<StainRGB>> stains;
    if (SubField<StainRGB>* sf = w.subfields().find<StainRGB>(kStainFieldName))
        stains = std::make_shared<SubField<StainRGB>>(std::move(*sf));
    auto ep = std::make_shared<game::FloorEntityState>(std::move(ents));
    std::fprintf(stderr,
                 "[lift] leave %d: copy %.0f ms, encode+disk in background\n",
                 floor,
                 std::chrono::duration<float, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count());
    std::future<bool> fut = std::async(
        std::launch::async, [types, masks, mats, stains, ep, key, floor, p]() {
            World tmp;
            tmp.grid().types_mut() = std::move(*types);
            tmp.grid().masks_mut() = std::move(*masks);
            if (mats)
                tmp.subfields().get_or_create<CellType>(kSubMaterialName) =
                    std::move(*mats);
            if (stains)
                tmp.subfields().get_or_create<StainRGB>(kStainFieldName) =
                    std::move(*stains);
            const std::size_t settled = settle_uniform_pages(tmp);
            if (settled > 0)
                std::fprintf(stderr,
                             "[floor] %d: exit settle %zu uniform pages "
                             "folded before codec\n",
                             floor, settled);
            std::vector<std::uint8_t> bytes;
            game::floor_file_write(tmp, floor, bytes, ep.get(), &key);
            backup_floor_file_before_overwrite(p);
            return write_bytes_file(bytes, p.c_str());
        });
    {
        std::lock_guard<std::mutex> lk(ioMx_);
        floorWritePending_ = std::move(fut);
        floorWriteFloor_ = floor;
    }
    return true;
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

bool FloorIoState::take_pending_restore(int floor,
                                        game::FloorEntityState& out) {
    std::lock_guard<std::mutex> lk(restoreMx_);
    auto it = pendingRestore_.find(floor);
    if (it == pendingRestore_.end()) return false;
    out = std::move(it->second);
    pendingRestore_.erase(it);
    return true;
}

void FloorIoState::clear_pending_restore() {
    std::lock_guard<std::mutex> lk(restoreMx_);
    pendingRestore_.clear();
}

bool FloorIoState::apply_floor_file(World& w, int floor,
                                    const game::FloorModuleKey& key) {
    // Дождаться фоновой записи ушедшего этажа до чтения того же слота
    (void)flush_floor_write();
    {
        std::lock_guard<std::mutex> lk(restoreMx_);
        pendingRestore_.erase(floor);
    }
    const std::string path = slot_floor_read(saveSlot, floor);
    if (path.empty()) return false;
    std::vector<std::uint8_t> bytes;
    const bool primaryRead = read_bytes_file(bytes, path.c_str());
    game::SaveError err = game::SaveError::None;
    game::FloorEntityState ents;
    bool decoded = false;
    if (primaryRead) {
        decoded = game::floor_file_read(bytes.data(), bytes.size(), w, nullptr,
                                        &err, &key, &ents);
    }
    if (!decoded) {
        if (primaryRead && !bytes.empty()) {
            const std::string corruptBak = path + ".corrupt.bak";
            if (write_bytes_file(bytes, corruptBak.c_str())) {
                std::fprintf(stderr,
                             "[save] ВНИМАНИЕ: повреждённый файл этажа %d (%s) "
                             "отклонён (%s); копия сохранена в %s\n",
                             floor, path.c_str(), game::save_error_text(err),
                             corruptBak.c_str());
            } else {
                std::fprintf(stderr,
                             "[save] ВНИМАНИЕ: файл этажа %d (%s) отклонён (%s), "
                             "сохранить .corrupt.bak не удалось\n",
                             floor, path.c_str(), game::save_error_text(err));
            }
        }
        std::vector<std::string> fallbacks;
        fallbacks.push_back(path + ".bak");
        const std::string committed = app_paths().floor_save(saveSlot, floor);
        if (committed != path && !committed.empty()) {
            fallbacks.push_back(committed);
            fallbacks.push_back(committed + ".bak");
        }
        for (const std::string& fbPath : fallbacks) {
            std::vector<std::uint8_t> fbBytes;
            if (!read_bytes_file(fbBytes, fbPath.c_str()) || fbBytes.empty())
                continue;
            game::SaveError fbErr = game::SaveError::None;
            game::FloorEntityState fbEnts;
            if (game::floor_file_read(fbBytes.data(), fbBytes.size(), w,
                                      nullptr, &fbErr, &key, &fbEnts)) {
                ents = std::move(fbEnts);
                decoded = true;
                std::fprintf(
                    stderr,
                    "[save] ВОССТАНОВЛЕНИЕ: этаж %d успешно загружен из "
                    "резервной копии %s — схроны и разрушения сохранены\n",
                    floor, fbPath.c_str());
                break;
            }
            std::fprintf(stderr,
                         "[save] резервная копия этажа %d (%s) не подошла: %s\n",
                         floor, fbPath.c_str(), game::save_error_text(fbErr));
        }
        if (!decoded) {
            if (primaryRead) {
                std::fprintf(
                    stderr,
                    "[save] ПРЕДУПРЕЖДЕНИЕ: все копии этажа %d недействительны "
                    "(%s); выполняется перегенерация этажа\n",
                    floor, game::save_error_text(err));
            }
            return false;
        }
    }
    {
        std::lock_guard<std::mutex> lk(restoreMx_);
        pendingRestore_[floor] = std::move(ents);
    }
    return true;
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
