#include "app/save_slot.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

#include "app/app_paths.h"

namespace giga::app {

namespace {

namespace fs = std::filesystem;

bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

bool drop_draft(int slot, std::uintmax_t& files) {
    const AppPaths p = app_paths();
    const fs::path draft = fs_path_from_utf8(p.draft_dir(slot));
    std::error_code ec;
    const std::uintmax_t n = fs::remove_all(draft, ec);
    files = ec || n == 0 ? 0 : n - 1;
    std::error_code xec;
    if (!ec && !fs::exists(draft, xec)) return true;
    std::fprintf(stderr, "[save] ОШИБКА: черновик слота %d не удалён: %s\n", slot,
                 p.draft_dir(slot).c_str());
    return false;
}

} // namespace

// Пишем в path.tmp и rename поверх: "wb" по живому сейву обнулил бы его до первого байта
bool write_bytes_file(const std::vector<std::uint8_t>& bytes, const char* path) {
    std::error_code ec;
    const fs::path finalPath = fs_path_from_utf8(path);
    fs::create_directories(finalPath.parent_path(), ec);

    const std::string tmpStr = std::string(path) + ".tmp";
    const fs::path tmpPath = fs_path_from_utf8(tmpStr);

    std::FILE* f = fopen_utf8(tmpStr, "wb");
    if (!f) return false;
    const std::size_t n = std::fwrite(bytes.data(), 1, bytes.size(), f);
    const bool wrote = (n == bytes.size()) && (std::fclose(f) == 0);
    if (!wrote) {
        fs::remove(tmpPath, ec);
        return false;
    }

    fs::rename(tmpPath, finalPath, ec);
    if (ec) {
        fs::remove(tmpPath, ec);
        return false;
    }
    return true;
}

bool read_bytes_file(std::vector<std::uint8_t>& bytes, const char* path) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) return false;
    bytes.clear();
    std::uint8_t chunk[4096];
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof(chunk), f);
        if (got == 0) break;
        bytes.insert(bytes.end(), chunk, chunk + got);
    }
    std::fclose(f);
    return true;
}

bool slot_occupied(int slot) {
    const AppPaths p = app_paths();
    return is_file(fs_path_from_utf8(p.run_save(slot))) ||
           is_file(fs_path_from_utf8(p.run_draft(slot)));
}

std::string slot_floor_read(int slot, int floor) {
    const AppPaths p = app_paths();
    std::string draft = p.floor_draft(slot, floor);
    if (is_file(fs_path_from_utf8(draft))) return draft;
    if (is_file(fs_path_from_utf8(p.fresh_mark(slot)))) return {};
    return p.floor_save(slot, floor);
}

std::string slot_floor_write(int slot, int floor) {
    if (!slot_recover(slot)) return {};
    return app_paths().floor_draft(slot, floor);
}

bool slot_commit(int slot, const std::vector<std::uint8_t>& runBytes) {
    const std::string marker = app_paths().run_draft(slot);
    if (!write_bytes_file(runBytes, marker.c_str())) return false;
    return slot_recover(slot);
}

// run.sav в черновике — отметка совершённого сейва: переносится последним, иначе упавший перенос не доделать
bool slot_recover(int slot) {
    const AppPaths p = app_paths();
    const fs::path draft = fs_path_from_utf8(p.draft_dir(slot));
    const fs::path marker = fs_path_from_utf8(p.run_draft(slot));
    const fs::path fresh = fs_path_from_utf8(p.fresh_mark(slot));
    const fs::path slotDir = fs_path_from_utf8(p.slot_dir(slot));
    if (!is_file(marker)) return true;

    std::error_code ec;
    bool ok = true;
    std::size_t dropped = 0;
    if (is_file(fresh)) {
        std::vector<fs::path> old;
        for (fs::directory_iterator it(slotDir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code rec;
            if (it->is_regular_file(rec)) old.push_back(it->path());
        }
        if (ec) ok = false;
        for (std::size_t i = 0; ok && i < old.size(); ++i) {
            std::error_code rec;
            if (fs::remove(old[i], rec)) ++dropped;
            if (rec) ok = false;
        }
        // Отметка нового забега снимается до переноса: повторный перенос стёр бы уже перенесённые этажи
        std::error_code rec;
        if (ok) fs::remove(fresh, rec);
        if (rec || is_file(fresh)) ok = false;
    }
    std::vector<fs::path> floors;
    for (fs::directory_iterator it(draft, ec), end; ok && !ec && it != end; it.increment(ec)) {
        const fs::path& f = it->path();
        if (f.extension() == ".sav" && f.filename() != marker.filename())
            floors.push_back(f);
    }
    if (ec) ok = false;
    for (std::size_t i = 0; ok && i < floors.size(); ++i) {
        std::error_code rec;
        fs::rename(floors[i], slotDir / floors[i].filename(), rec);
        if (rec) ok = false;
    }
    if (ok) {
        fs::rename(marker, fs_path_from_utf8(p.run_save(slot)), ec);
        ok = !ec;
    }
    if (!ok) {
        std::fprintf(stderr,
                     "[save] ОШИБКА: снимок слота %d не дописан (%s) — слот не трогается "
                     "до успешного переноса\n",
                     slot, p.draft_dir(slot).c_str());
        return false;
    }
    fs::remove_all(draft, ec);
    std::fprintf(stderr,
                 "[save] слот %d: снимок зафиксирован, этажей из черновика %zu, "
                 "файлов прошлого забега снято %zu\n",
                 slot, floors.size(), dropped);
    return true;
}

bool slot_continue(int slot) {
    std::uintmax_t n = 0;
    const bool ok = drop_draft(slot, n);
    if (n > 0)
        std::fprintf(stderr, "[load] слот %d: черновик после снимка выброшен (%llu файлов)\n",
                     slot, static_cast<unsigned long long>(n));
    return ok;
}

bool slot_new_run(int slot) {
    std::uintmax_t n = 0;
    if (!drop_draft(slot, n)) return false;
    const std::vector<std::uint8_t> none;
    if (write_bytes_file(none, app_paths().fresh_mark(slot).c_str())) return true;
    std::fprintf(stderr, "[save] ОШИБКА: отметка нового забега слота %d не записана\n", slot);
    return false;
}

} // namespace giga::app
