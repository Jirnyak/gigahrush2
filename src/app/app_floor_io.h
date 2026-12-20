#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <mutex>
#include <string>

#include "game/floor_column.h"
#include "game/light_vis_bake.h"
#include "game/save.h"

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

    bool commit_run(const game::SaveState& st, const game::FloorDeltas& deltas);
    void read_deltas(const game::FloorColumn& floors, game::FloorDeltas& deltas);

    static void light_vis_cache_path(std::uint64_t key, char* out,
                                     std::size_t cap);
    void flush_light_vis_store();
    void store_light_vis_async(std::uint64_t key, const game::LightVisBake& b,
                               std::size_t keep = kMinLightVisCacheKeep);
    static void prune_light_vis_cache(std::size_t keep,
                                      const std::string& keepPath = {});

    static bool read_run(game::SaveState& st, const char* path,
                         game::SaveError& err);

private:
    std::mutex ioMx_;
    std::future<void> lightVisStorePending_;
    std::uint32_t written_[game::kFloorSlots] = {};
};

} // namespace giga::app
