#include "game/rebake.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <utility>
#include <vector>

#include "core/jobs.h"
#include "core/table_guard.h"
#include "game/embody.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {
using Clock = std::chrono::steady_clock;

inline float ms_between(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}

constexpr std::uint8_t bit(std::uint8_t s) {
    return static_cast<std::uint8_t>(1u << s);
}

constexpr bool stands_clear(std::size_t t) {
    return kMatPhase[t] == static_cast<std::uint8_t>(MatPhase::Solid) && kMatLightPass[t] != 0;
}

constexpr std::size_t kClearSolidCount = [] {
    std::size_t n = 0;
    for (std::size_t t = 0; t < kMatCount; ++t) n += stands_clear(t) ? 1u : 0u;
    return n;
}();

constexpr std::array<CellType, kClearSolidCount> kClearSolids = [] {
    std::array<CellType, kClearSolidCount> out{};
    std::size_t n = 0;
    for (std::size_t t = 0; t < kMatCount; ++t)
        if (stands_clear(t)) out[n++] = static_cast<CellType>(t);
    return out;
}();

// страниц до миллиона на этаж: сперва сравнение всей страницы без ветвей, разбор атомов — только у стекла
bool page_has_clear(const CellType* page) {
    CellType hit = 0;
    for (int i = 0; i < kSubVoxels; ++i)
        for (const CellType g : kClearSolids) hit |= static_cast<CellType>(page[i] == g);
    return hit != 0;
}

// Что в клетке держит свет; ответ — есть ли в ней прозрачная твердь
bool cell_hold(const MacroGrid& grid, const SubField<CellType>* mats, std::size_t ci,
               SubMask& hold) {
    hold = grid.masks()[ci];
    if (hold.empty()) return false;
    const CellType* page = mats != nullptr ? mats->page(ci) : nullptr;
    if (page == nullptr) {
        if (!material_passes_light(grid.types()[ci])) return false;
        hold.clear_all();
        return true;
    }
    if (!page_has_clear(page)) return false;
    bool clear = false;
    for (std::size_t w = 0; w < kSubMaskWords; ++w) {
        for (std::uint64_t bits = hold.words[w]; bits != 0; bits &= bits - 1) {
            const int b = std::countr_zero(bits);
            if (!material_passes_light(page[w * 64 + static_cast<std::size_t>(b)])) continue;
            hold.words[w] &= ~(std::uint64_t{1} << b);
            clear = true;
        }
    }
    return clear;
}

void hold_build(LightHold& h, const MacroGrid& grid, const SubField<CellType>* mats) {
    constexpr std::size_t kSlice = static_cast<std::size_t>(kMacroDim) * kMacroDim;
    struct Slice {
        std::vector<std::uint32_t> cells;
        std::vector<SubMask> holds;
    };
    std::vector<Slice> slices(kMacroDim);
    parallel_for(kMacroDim, [&](int z) {
        Slice& s = slices[static_cast<std::size_t>(z)];
        SubMask hold;
        for (std::size_t ci = z * kSlice; ci < (z + 1) * kSlice; ++ci) {
            if (!cell_hold(grid, mats, ci, hold)) continue;
            s.cells.push_back(static_cast<std::uint32_t>(ci));
            s.holds.push_back(hold);
        }
    });
    h.marked.assign(kMacroCells / 64, 0u);
    h.cells.clear();
    h.holds.clear();
    for (const Slice& s : slices) {
        h.cells.insert(h.cells.end(), s.cells.begin(), s.cells.end());
        h.holds.insert(h.holds.end(), s.holds.begin(), s.holds.end());
    }
    for (const std::uint32_t ci : h.cells) h.marked[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
}

bool hold_same(const LightHold& h, const MacroGrid& grid, const SubField<CellType>* mats,
               std::uint32_t ci) {
    SubMask now;
    const bool clear = cell_hold(grid, mats, ci, now);
    const SubMask* was = h.at(ci);
    return was != nullptr ? std::equal(now.words, now.words + kSubMaskWords, was->words) : !clear;
}

void hold_patch(LightHold& h, const MacroGrid& grid, const SubField<CellType>* mats,
                std::uint32_t ci) {
    SubMask now;
    const bool clear = cell_hold(grid, mats, ci, now);
    const auto it = std::lower_bound(h.cells.begin(), h.cells.end(), ci);
    const auto row = h.holds.begin() + (it - h.cells.begin());
    if (h.at(ci) != nullptr) {
        *row = now;
        return;
    }
    if (!clear) return;
    h.holds.insert(row, now);
    h.cells.insert(it, ci);
    h.marked[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
}

}

struct RebakeSection {
    using Self = RebakeScheduler;

    static bool cancelled(const Self& s) {
        return s.cancel_.load(std::memory_order_relaxed);
    }

    static void snap_light(Self& s) {
        s.lampsSnap_ = s.lampsLive_;
        s.levelsSnap_ = s.levelsLive_;
        s.lightTableTagSnap_ = s.lightTableTag_;
    }

    static void bake_light(Self& s, int threads) {
        if (s.shadowGrid_ == nullptr || cancelled(s)) return;
        if (!s.cycleLightFull_) {
            bake_light_visibility_patch(*s.shadowGrid_, s.lightHold_, s.lampsSnap_.data(),
                                        s.lampsSnap_.size(), s.carvedSnap_.data(),
                                        s.carvedSnap_.size(), s.pendingPatch_,
                                        threads, &s.cancel_);
            return;
        }
        const bool fresh = s.mode_ == Self::Mode::Fresh;
        std::uint64_t cacheKey = 0;
        double keyMs = 0.0;
        bool cached = false;
        if (fresh && (s.lightCacheLoad_ || s.lightCacheStore_)) {
            const auto tKey = Clock::now();
            cacheKey = light_vis_cache_key(*s.shadowGrid_, s.lightHold_, s.lampsSnap_.data(),
                                           s.levelsSnap_.data(), s.lampsSnap_.size(),
                                           kLightVisCellSlots);
            keyMs = ms_between(tKey, Clock::now());
        }
        if (fresh && s.lightCacheLoad_ && !cancelled(s)) {
            const auto tLoad = Clock::now();
            cached = s.lightCacheLoad_(cacheKey, s.pendingLight_);
            if (cached) {
                s.pendingLight_.luxLamps = s.lampsSnap_;
                s.pendingLight_.luxLevel = s.levelsSnap_;
            }
            if (cached && !cancelled(s))
                std::fprintf(stderr,
                             "[lightvis] floor %d CACHED: %u lamps -> %u lit cells, "
                             "R_max %.1f m, key %.1f + load %.1f ms (bake skipped)\n",
                             s.floorNumber_, s.pendingLight_.lampCount,
                             s.pendingLight_.litCells, s.pendingLight_.rMaxM, keyMs,
                             ms_between(tLoad, Clock::now()));
        }
        if (!cached && !cancelled(s)) {
            bake_light_visibility(*s.shadowGrid_, s.lightHold_, s.lampsSnap_.data(),
                                  s.levelsSnap_.data(), s.lampsSnap_.size(),
                                  kLightVisCellSlots, s.pendingLight_, threads, &s.cancel_);
            if (!cancelled(s)) {
                if (fresh && s.lightCacheStore_)
                    s.lightCacheStore_(cacheKey, s.pendingLight_);
                std::fprintf(stderr,
                             "[lightvis] floor %d gen %llu %s: %u lamps -> %u lit "
                             "cells (mean %.1f packed %.1f max %u/cell, overflow %u), "
                             "R_max %.1f m, %.0f ms @ %d threads\n",
                             s.floorNumber_,
                             static_cast<unsigned long long>(s.snapGen_),
                             fresh ? "FRESH" : "rebaked FULL",
                             s.pendingLight_.lampCount, s.pendingLight_.litCells,
                             s.pendingLight_.meanPerCell,
                             s.pendingLight_.packedMeanPerCell,
                             s.pendingLight_.maxPerCell,
                             s.pendingLight_.overflowCells, s.pendingLight_.rMaxM,
                             s.pendingLight_.bakeMs, threads);
            }
        }
    }

    static void swap_light(Self& s) {
        if (s.cycleLightFull_) {
            s.lightVis_ = std::move(s.pendingLight_);
            s.lightVis_.hold = &s.lightHold_;
            s.pendingLight_ = LightVisBake{};
            s.lightSwapPending_ = true;
            s.lightTableBakedTag_ = s.lightTableTagSnap_;
        } else {
            const std::size_t changed = light_vis_apply_patch(
                s.lightVis_, s.pendingPatch_, s.lampsSnap_.data(),
                s.lampsSnap_.size(), &s.patchChangedCells_);
            s.lightPatchPending_ = true;
            std::fprintf(stderr,
                         "[lightvis] floor %d gen %llu patch: %u lamps affected -> "
                         "%zu cells changed in %.1f ms | shadow sync %.2f ms MAIN\n",
                         s.floorNumber_, static_cast<unsigned long long>(s.snapGen_),
                         s.pendingPatch_.affectedLamps, changed,
                         s.pendingPatch_.bakeMs, s.snapCopyMs_);
            s.pendingPatch_ = LightVisPatch{};
        }
        s.lightGen_ = s.snapGen_;
        s.carvedSnap_.clear();
    }

    static void bake_zones(Self& s, int threads) {
        if (!s.haveZones_ || cancelled(s)) return;
        const auto t0 = Clock::now();
        bake_stand(s, threads);
        if (!s.zonesPending_.stand.built() || cancelled(s)) return;
        bake_zone_nav(s.snapRooms_, s.zonesPending_, threads, &s.cancel_);
        if (s.mode_ == Self::Mode::Cycle && !cancelled(s))
            std::fprintf(stderr,
                         "[rebake] floor %d gen %llu baked: zones %.0f ms @ %d threads "
                         "| shadow sync %.2f ms MAIN\n",
                         s.floorNumber_, static_cast<unsigned long long>(s.snapGen_),
                         ms_between(t0, Clock::now()), threads, s.snapCopyMs_);
    }

    static void bake_stand(Self& s, int threads) {
        if (s.shadowGrid_ == nullptr || cancelled(s)) return;
        const MacroGrid& g = *s.shadowGrid_;
        const vec3 half = body_half_of(mob_def(kPersonKind), kDefaultHeightMm);
        const auto t0 = Clock::now();
        if (!s.zonesPending_.stand.build(g, stand_box(half), s.snapGravity_, threads)) {
            std::fprintf(stderr, "[stoyanie] этаж %d: коробка тела больше клетки — поля нет\n",
                         s.floorNumber_);
            return;
        }
        const float buildMs = ms_between(t0, Clock::now());
        if (cancelled(s)) return;
        const StandField& f = s.zonesPending_.stand;
        std::uint32_t restCells = 0;
        for (const std::uint32_t c : f.cells) restCells += (c >> StandField::kRestBit) & 1u;
        std::fprintf(stderr,
                     "[stoyanie] этаж %d: коробка %u×%u×%u атомов, сборка %.0f мс, %.1f МиБ | "
                     "клеток с местом покоя %u\n",
                     s.floorNumber_, f.box.n[0], f.box.n[1], f.box.n[2],
                     static_cast<double>(buildMs),
                     static_cast<double>(f.bytes()) / (1024.0 * 1024.0), restCells);
    }

    static void swap_zones(Self& s) {
        if (s.haveZones_) s.zones_ = std::move(s.zonesPending_);
    }

    static void patch_zones(Self& s, const std::uint32_t* cells, std::size_t n, bool) {
        if (!s.zones_.stand.built() || s.liveGrid_ == nullptr) return;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint32_t idx = cells[i];
            if (idx >= kMacroCells) continue;
            s.zones_.stand.patch(*s.liveGrid_, static_cast<int>(idx % kMacroDim),
                           static_cast<int>((idx / kMacroDim) % kMacroDim),
                           static_cast<int>(idx / (kMacroDim * kMacroDim)));
        }
    }

    static void snap_sound(Self& s) {
        if (s.liveDoors_ != nullptr) s.doorsSnap_ = *s.liveDoors_;
        else s.doorsSnap_ = Doors{};
    }

    static void bake_sound(Self& s, int) {
        if (s.shadowGrid_ == nullptr || cancelled(s)) return;
        bake_sound_field(s.snapRooms_, *s.shadowGrid_,
                         s.doorsSnap_.list.empty() ? nullptr : s.doorsSnap_.list.data(),
                         s.doorsSnap_.list.size(), s.soundFieldPending_, &s.cancel_);
    }

    static void swap_sound(Self& s) {
        s.soundField_ = std::move(s.soundFieldPending_);
    }

    static void patch_sound(Self& s, const std::uint32_t* cells, std::size_t n,
                            bool replay) {
        if (!s.soundField_.built() || s.liveGrid_ == nullptr) return;
        const MaskGroup* doors =
            s.liveDoors_ != nullptr ? s.liveDoors_->list.data() : nullptr;
        const std::size_t doorCount =
            s.liveDoors_ != nullptr ? s.liveDoors_->list.size() : 0u;
        if (n != 0u)
            sound_field_patch_cells(s.soundField_, *s.liveGrid_, cells, n, doors,
                                    doorCount, s.liveSubMat_);
        if (replay && doors != nullptr)
            sound_field_sync_doors(s.soundField_, *s.liveGrid_, s.liveSubMat_, doors,
                                   doorCount);
    }

    struct Row {
        Self::Section id;
        void (*snap)(Self&);
        void (*bake)(Self&, int threads);
        void (*swap)(Self&);
        void (*patch)(Self&, const std::uint32_t* cells, std::size_t n, bool replay);
    };

    static constexpr Row kRows[] = {
        {Self::kSecLight, &snap_light, &bake_light, &swap_light, nullptr},
        {Self::kSecZones, nullptr, &bake_zones, &swap_zones, &patch_zones},
        {Self::kSecSound, &snap_sound, &bake_sound, &swap_sound, &patch_sound},
    };
    GIGA_TABLE_BY_ENUM(kRows, &Row::id, Self::kSecCount);
};

RebakeScheduler::RebakeScheduler() {
    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    rebakeThreads_ = hw / 2 < 2 ? 2 : hw / 2;
}

RebakeScheduler::~RebakeScheduler() {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
}

void RebakeScheduler::join_worker() {
    if (worker_.joinable()) worker_.join();
    running_ = false;
}

void RebakeScheduler::set_light_table(const LightVisLamp* lamps, const float* levels,
                                      std::size_t n, std::uint32_t tableGen) {
    lampsLive_.assign(lamps, lamps + n);
    levelsLive_.assign(n, 0.0f);
    if (levels != nullptr) levelsLive_.assign(levels, levels + n);
    lightTableTag_ = tableGen;
    // таблица ламп — вход печи, как клетки: без подъёма поколения полная печь света не случится
    ++worldGen_;
}

void RebakeScheduler::sync_shadow() {
    if (shadowGrid_ == nullptr || liveGrid_ == nullptr) return;
    const std::vector<SubMask>& masks = liveGrid_->masks();
    const std::vector<CellType>& types = liveGrid_->types();
    for (std::uint32_t idx : carvedSinceLight_) {
        const int x = static_cast<int>(idx % kMacroDim);
        const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
        shadowGrid_->mask(x, y, z) = masks[idx];
        shadowGrid_->set_cell(x, y, z, types[idx]);
        shadowGrid_->owners().assign(idx, liveGrid_->pinned(idx));
        hold_patch(lightHold_, *liveGrid_, liveSubMat_, idx);
    }
}

void RebakeScheduler::discard_pending() {
    zonesPending_ = ZoneNav{};
    soundFieldPending_ = SoundField{};
    pendingLight_ = LightVisBake{};
    pendingPatch_ = LightVisPatch{};
    // карвы отменённого цикла — назад в долг: выброс оставил бы их клетки навсегда без патча света
    carvedSinceLight_.insert(carvedSinceLight_.end(), carvedSnap_.begin(),
                             carvedSnap_.end());
    carvedSnap_.clear();
    doneMask_.store(0u, std::memory_order_relaxed);
    exited_.store(false, std::memory_order_relaxed);
    workMask_ = 0u;
    swappedMask_ = 0u;
    for (float& ms : pendingMs_) ms = 0.0f;
}

void RebakeScheduler::start_worker(int threads) {
    running_ = true;
    worker_ = std::thread([this, threads]() {
        for (const RebakeSection::Row& row : RebakeSection::kRows) {
            const std::uint8_t b = bit(row.id);
            if ((workMask_ & b) == 0u) continue;
            if (cancel_.load(std::memory_order_relaxed)) break;
            const auto t0 = Clock::now();
            row.bake(*this, threads);
            if (cancel_.load(std::memory_order_relaxed)) break;
            pendingMs_[row.id] = ms_between(t0, Clock::now());
            doneMask_.fetch_or(b, std::memory_order_release);
        }
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::swap_sections(std::uint8_t sections) {
    for (const RebakeSection::Row& row : RebakeSection::kRows) {
        const std::uint8_t b = bit(row.id);
        if ((sections & b) == 0u || (swappedMask_ & b) != 0u) continue;
        row.swap(*this);
        if (row.patch != nullptr)
            row.patch(*this, carvedSinceLight_.data(), carvedSinceLight_.size(), true);
        sectionMs_[row.id] = pendingMs_[row.id];
        swappedMask_ = static_cast<std::uint8_t>(swappedMask_ | b);
    }
}

void RebakeScheduler::cancel() {
    if (running_) cancel_.store(true, std::memory_order_relaxed);
}

void RebakeScheduler::start_fresh(const World& world, int floorNumber,
                                  const FloorRooms* rooms, GravityRegime gravity,
                                  const Doors* doors) {
    const auto tJoin = Clock::now();
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    const float joinMs = ms_between(tJoin, Clock::now());
    cancel_.store(false, std::memory_order_relaxed);
    discard_pending();
    carvedSinceLight_.clear();
    carvedSnap_.clear();
    patchChangedCells_.clear();
    lightPatchPending_ = false;

    floorNumber_ = floorNumber;

    liveGrid_ = &world.grid();
    const auto tShadow = Clock::now();
    shadowGrid_ = std::make_unique<MacroGrid>(world.grid());
    const float shadowMs = ms_between(tShadow, Clock::now());
    const auto tHold = Clock::now();
    hold_build(lightHold_, world.grid(), world.cached_sub_material());
    const float holdMs = ms_between(tHold, Clock::now());
    std::fprintf(stderr,
                 "[entry] prior bake join %.1f ms | shadow grid copy %.1f ms | "
                 "прозрачная твердь: клеток %zu, %.1f мс\n",
                 static_cast<double>(joinMs), static_cast<double>(shadowMs),
                 lightHold_.cells.size(), static_cast<double>(holdMs));

    // живой граф освободить сразу: до свапа ready() == false и толпа стоит, а не ходит по чужому этажу
    forget_live_graph();

    haveZones_ = rooms != nullptr && !rooms->roomAt.empty();
    if (haveZones_) {
        snapRooms_.roomAt = rooms->roomAt;
        snapRooms_.features.assign(rooms->features.size(), RoomFeature{});
        snapGravity_ = gravity;
    } else {
        snapRooms_ = FloorRooms{};
    }
    liveDoors_ = doors;
    liveSubMat_ = world.cached_sub_material();

    for (float& ms : sectionMs_) ms = 0.0f;
    snapGen_ = worldGen_;
    bakedGen_ = worldGen_;
    lastSeenGen_ = worldGen_;
    haveDirty_ = false;
    lastRebakeDurTicks_ = 0;
    lastStartTick_ = 0;

    mode_ = Mode::Fresh;
    cycleLightFull_ = true;
    for (const RebakeSection::Row& row : RebakeSection::kRows)
        if (row.snap != nullptr) row.snap(*this);
    workMask_ = static_cast<std::uint8_t>((1u << kSecCount) - 1u);
    swappedMask_ = 0u;
    start_worker(0);
}

void RebakeScheduler::start_prebuild(std::function<void()> job) {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    cancel_.store(false, std::memory_order_relaxed);
    discard_pending();
    prebuiltPending_ = false;

    running_ = true;
    mode_ = Mode::Prebuild;
    worker_ = std::thread([this, job = std::move(job)]() {
        if (!cancel_.load(std::memory_order_relaxed)) job();
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::start_cycle(std::uint8_t sections, bool lightFull,
                                  std::uint64_t simTick) {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    discard_pending();
    cancel_.store(false, std::memory_order_relaxed);

    const auto tSnap = Clock::now();
    sync_shadow();
    snapCopyMs_ = ms_between(tSnap, Clock::now());
    carvedSnap_.insert(carvedSnap_.end(), carvedSinceLight_.begin(),
                       carvedSinceLight_.end());
    carvedSinceLight_.clear();
    std::sort(carvedSnap_.begin(), carvedSnap_.end());
    carvedSnap_.erase(std::unique(carvedSnap_.begin(), carvedSnap_.end()),
                      carvedSnap_.end());
    cycleLightFull_ = lightFull;
    if (!lightFull && carvedSnap_.empty())
        sections = static_cast<std::uint8_t>(sections & ~bit(kSecLight));
    if ((sections & bit(kSecZones)) != 0u) {
        lastStartTick_ = simTick;
        for (float& ms : sectionMs_) ms = 0.0f;
    }
    snapGen_ = worldGen_;

    mode_ = Mode::Cycle;
    for (const RebakeSection::Row& row : RebakeSection::kRows)
        if ((sections & bit(row.id)) != 0u && row.snap != nullptr) row.snap(*this);
    workMask_ = sections;
    swappedMask_ = 0u;
    start_worker(rebakeThreads_);
}

bool RebakeScheduler::step(std::uint64_t simTick) {
    // дебаунс меряется от ПОСЛЕДНЕЙ мутации, дедлайн — от ПЕРВОЙ незапечённой
    if (worldGen_ != lastSeenGen_) {
        lastSeenGen_ = worldGen_;
        lastMutTick_ = simTick;
        if (!haveDirty_) {
            haveDirty_ = true;
            firstDirtyTick_ = simTick;
        }
    }

    if (running_) {
        if (cancel_.load(std::memory_order_relaxed)) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                discard_pending();
                cancel_.store(false, std::memory_order_relaxed);
                mode_ = Mode::Idle;
            }
            return false;
        }
        if (mode_ == Mode::Prebuild) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                mode_ = Mode::Idle;
                prebuiltPending_ = true;
            }
            return false;
        }
        if (mode_ == Mode::Cycle)
            swap_sections(doneMask_.load(std::memory_order_acquire));
        if (!exited_.load(std::memory_order_acquire)) return false;
        join_worker();
        swap_sections(doneMask_.load(std::memory_order_acquire));
        const bool fresh = mode_ == Mode::Fresh;
        const std::uint8_t derived = static_cast<std::uint8_t>(
            bit(kSecZones) | bit(kSecSound));
        const bool full = (workMask_ & derived) == derived;
        mode_ = Mode::Idle;
        workMask_ = 0u;
        swappedMask_ = 0u;
        doneMask_.store(0u, std::memory_order_relaxed);
        exited_.store(false, std::memory_order_relaxed);
        if (!full) return false;
        bakedGen_ = snapGen_;
        if (!fresh) lastRebakeDurTicks_ = simTick - lastStartTick_;
        std::fprintf(stderr,
                     "[rebake] swap %s: floor %d gen %llu live | %llu ticks "
                     "start->swap | печь: свет %.0f зоны %.0f звук %.0f мс | "
                     "resident %.1f MiB\n",
                     fresh ? "fresh" : "cycle", floorNumber_,
                     static_cast<unsigned long long>(bakedGen_),
                     static_cast<unsigned long long>(lastRebakeDurTicks_),
                     static_cast<double>(sectionMs_[kSecLight]),
                     static_cast<double>(sectionMs_[kSecZones]),
                     static_cast<double>(sectionMs_[kSecSound]),
                     static_cast<double>(resident_bytes()) / (1024.0 * 1024.0));
        if (bakedGen_ == lastSeenGen_) {
            haveDirty_ = false;
        } else {
            haveDirty_ = true;
            firstDirtyTick_ = simTick;
        }
        return fresh;
    }

    if (!ready()) return false;
    if (bakedGen_ == worldGen_) return false;
    const bool quiet = simTick - lastMutTick_ >= kRebakeQuietTicks;
    const bool overdue =
        haveDirty_ && simTick - firstDirtyTick_ >= kRebakeDeadlineTicks;
    const bool fullDue = (quiet || overdue) &&
                         simTick - lastStartTick_ >= lastRebakeDurTicks_;
    if (!fullDue) {
        if (lightVis_.valid() && !carvedSinceLight_.empty() &&
            simTick - lastMutTick_ >= kLightPatchQuietTicks)
            start_cycle(bit(kSecLight), false, simTick);
        return false;
    }
    start_cycle(static_cast<std::uint8_t>((1u << kSecCount) - 1u),
                lightTableTag_ != lightTableBakedTag_ || overdue, simTick);
    return false;
}

bool RebakeScheduler::settle(std::uint64_t simTick) {
    if (!running_) return false;
    if (worker_.joinable()) worker_.join();
    return step(simTick);
}

void RebakeScheduler::patch_carved_cells(const MacroGrid& grid,
                                         const std::uint32_t* cells, std::size_t n) {
    if (cells == nullptr || n == 0u) return;
    if (&grid != liveGrid_) return;
    const std::vector<CellType>& types = grid.types();
    const std::vector<SubMask>& masks = grid.masks();
    std::size_t aged = 0;
    for (const RebakeSection::Row& row : RebakeSection::kRows)
        if (row.patch != nullptr) row.patch(*this, cells, n, false);
    // долг — только клетки, разошедшиеся с тенью: иначе каждый вход на этаж давал бы холостой цикл
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t idx = cells[i];
        if (idx >= kMacroCells) continue;
        if (shadowGrid_ != nullptr) {
            const int x = static_cast<int>(idx % kMacroDim);
            const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
            const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
            const SubMask& was = shadowGrid_->mask(x, y, z);
            bool same = shadowGrid_->cell(x, y, z) == types[idx];
            for (std::size_t wd = 0; same && wd < kSubMaskWords; ++wd)
                same = was.words[wd] == masks[idx].words[wd];
            const SubMask* pinWas = shadowGrid_->pinned(idx);
            const SubMask* pinNow = grid.pinned(idx);
            if (same && (pinWas == nullptr) != (pinNow == nullptr)) same = false;
            for (std::size_t wd = 0; same && pinNow != nullptr && wd < kSubMaskWords; ++wd)
                same = pinWas->words[wd] == pinNow->words[wd];
            same = same && hold_same(lightHold_, grid, liveSubMat_, idx);
            if (same) continue;
        }
        carvedSinceLight_.push_back(idx);
        ++aged;
    }
    if (aged != 0) ++worldGen_;
}

void RebakeScheduler::sync_sound_doors(const World& world, const Doors& doors) {
    liveDoors_ = &doors;
    liveSubMat_ = world.subfields().find<CellType>(kSubMaterialName);
    if (!soundField_.built()) return;
    sound_field_sync_doors(soundField_, world.grid(), liveSubMat_,
                           doors.list.data(), doors.list.size());
}

}
