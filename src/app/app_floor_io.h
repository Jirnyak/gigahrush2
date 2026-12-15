#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <mutex>
#include <string>
#include <unordered_map>

#include "game/light_vis_bake.h"
#include "game/save.h"

namespace giga {
class World;
}

namespace giga::app {

inline constexpr int kMaxSaveSlots = 8;
inline constexpr std::size_t kMinLightVisCacheKeep = 64;

class FloorIoState {
public:
    int saveSlot = 1;

    FloorIoState() = default;
    ~FloorIoState();
    FloorIoState(const FloorIoState&) = delete;
    FloorIoState& operator=(const FloorIoState&) = delete;

    void slot_dir_path(char* out, std::size_t cap, int slot) const;
    void run_save_path(char* out, std::size_t cap) const;

    bool commit_run(const game::SaveState& st);
    bool write_floor_file(const World& w, int floor,
                          const game::FloorEntityState& ents,
                          const game::FloorModuleKey& key);
    bool flush_floor_write();
    bool floor_write_ready();
    bool write_floor_file_async(World& w, int floor,
                                game::FloorEntityState ents,
                                game::FloorModuleKey key);

    static void light_vis_cache_path(std::uint64_t key, char* out,
                                     std::size_t cap);
    void flush_light_vis_store();
    void store_light_vis_async(std::uint64_t key, const game::LightVisBake& b,
                               std::size_t keep = kMinLightVisCacheKeep);
    static void prune_light_vis_cache(std::size_t keep,
                                      const std::string& keepPath = {});

    bool take_pending_restore(int floor, game::FloorEntityState& out);
    void clear_pending_restore();
    bool apply_floor_file(World& w, int floor, const game::FloorModuleKey& key);

    static bool read_run(game::SaveState& st, const char* path,
                         game::SaveError& err);

private:
    std::mutex ioMx_;
    std::future<bool> floorWritePending_;
    int floorWriteFloor_ = 0;
    std::future<void> lightVisStorePending_;

    std::mutex restoreMx_;
    std::unordered_map<int, game::FloorEntityState> pendingRestore_;
};

} // namespace giga::app
