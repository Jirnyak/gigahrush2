#include "game/rebake.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "core/rng.h"
#include "core/table_guard.h"
#include "game/embody.h"
#include "sim/physics.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {
using Clock = std::chrono::steady_clock;

inline float ms_between(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}

void release_network_field(NetworkField& f) {
    NetworkField empty{};
    std::swap(f, empty);
}

void release_network_topology(NetworkTopology& t) {
    NetworkTopology empty{};
    std::swap(t, empty);
}

void preserve_network_facts(const NetworkField& from, NetworkField& to) {
    to.breaches = from.breaches;
    to.breachCount = from.breachCount;
    to.totalBreaches = from.totalBreaches;
    to.outages = from.outages;
    to.outageCount = from.outageCount;
    to.totalOutages = from.totalOutages;
}

constexpr std::uint8_t bit(std::uint8_t s) {
    return static_cast<std::uint8_t>(1u << s);
}

vec3 stand_body_half() {
    return vec3{kBodyHalfWidth, kBodyHalfWidth, body_half_height(kDefaultHeightMm)};
}

vec3 stand_centre_of(vec3 half, const int (&p)[3]) {
    return vec3{static_cast<float>(p[0]) * kVoxelSize + kContactSkin + half.x,
                static_cast<float>(p[1]) * kVoxelSize + kContactSkin + half.y,
                static_cast<float>(p[2]) * kVoxelSize + kContactSkin + half.z};
}

struct StandAudit {
    std::uint32_t cells = 0;
    std::uint64_t atoms = 0;
    std::uint64_t atomMiss = 0;
    std::uint32_t faces = 0;
    std::uint32_t faceMiss = 0;
};

void audit_stand_cell(const MacroGrid& g, const StandField& f, vec3 half, int x, int y,
                      int z, StandAudit& out) {
    SubMask fit, st;
    if (!stand_cell_masks(g, f.box, f.regime, x, y, z, fit, st)) return;
    const CellStep down = regime_down(f.regime);
    const GravityFrame gf = regime_frame(f.regime);
    const int A[3] = {x, y, z};
    ++out.cells;
    for (int b = 0; b < kSubVoxels; ++b) {
        const int p[3] = {kSubDim * x + (b & 7), kSubDim * y + ((b >> 3) & 7),
                          kSubDim * z + (b >> 6)};
        const StandProbe sp = stand_probe(g, down, stand_centre_of(half, p), half);
        ++out.atoms;
        if (fit.test(b) != sp.fits || st.test(b) != (sp.fits && sp.supported)) ++out.atomMiss;
    }
    for (int a = 0; a < 3; ++a) {
        const int t[2] = {a == 0 ? 1 : 0, a == 2 ? 1 : 2};
        const bool needStand = gf.pull && a != gf.axis;
        int off[3], lo[3], hi[3];
        for (int e = 0; e < 3; ++e) {
            const int n = f.box.n[e];
            off[e] = (gf.pull && e == gf.axis) ? (gf.upSign > 0 ? 0 : n - 1) : n / 2;
            lo[e] = kSubDim * A[e] - off[e];
            hi[e] = kSubDim * A[e] + kSubDim - off[e];
        }
        const int plane = kSubDim * (A[a] + 1);
        lo[a] = plane - (f.box.n[a] + 1) / 2;
        hi[a] = plane - f.box.n[a] / 2 + 1;
        const auto q = [&](const int (&p)[3]) {
            const StandProbe sp = stand_probe(g, down, stand_centre_of(half, p), half);
            return sp.fits && (!needStand || sp.supported);
        };
        bool physOpen = false;
        int p[3];
        for (p[2] = lo[2]; p[2] < hi[2] && !physOpen; ++p[2])
            for (p[1] = lo[1]; p[1] < hi[1] && !physOpen; ++p[1])
                for (p[0] = lo[0]; p[0] < hi[0] && !physOpen; ++p[0])
                    physOpen = q(p);
        const StandWindow w = f.window(x, y, z, 2 * a + 1);
        ++out.faces;
        bool ok = physOpen == w.open;
        if (ok && w.open) {
            p[t[0]] = kSubDim * A[t[0]] + w.u - off[t[0]];
            p[t[1]] = kSubDim * A[t[1]] + w.v - off[t[1]];
            bool any = false;
            for (p[a] = lo[a]; p[a] < hi[a] && !any; ++p[a]) any = q(p);
            ok = any;
        }
        if (!ok) ++out.faceMiss;
    }
}

} // namespace

struct RebakeSection {
    using Self = RebakeScheduler;

    static bool cancelled(const Self& s) {
        return s.cancel_.load(std::memory_order_relaxed);
    }

    static void snap_light(Self& s) {
        s.lampsSnap_ = s.lampsLive_;
        s.lightSlotsSnap_ = s.lightSlots_;
        s.lightTableGenSnap_ = s.lightTableGen_;
        s.lightTableTagSnap_ = s.lightTableTag_;
        s.lightBaked_ = false;
    }

    static void bake_light(Self& s, int threads) {
        if (s.shadowGrid_ == nullptr || cancelled(s)) return;
        if (!s.cycleLightFull_) {
            bake_light_visibility_patch(*s.shadowGrid_, s.lampsSnap_.data(),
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
            cacheKey = light_vis_cache_key(*s.shadowGrid_, s.lampsSnap_.data(),
                                           s.lampsSnap_.size(), s.lightSlotsSnap_);
            keyMs = ms_between(tKey, Clock::now());
        }
        if (fresh && s.lightCacheLoad_ && !cancelled(s)) {
            const auto tLoad = Clock::now();
            cached = s.lightCacheLoad_(cacheKey, s.pendingLight_);
            if (cached && !cancelled(s))
                std::fprintf(stderr,
                             "[lightvis] floor %d CACHED: %u lamps -> %u lit cells, "
                             "R_max %.1f m, key %.1f + load %.1f ms (bake skipped)\n",
                             s.floorNumber_, s.pendingLight_.lampCount,
                             s.pendingLight_.litCells, s.pendingLight_.rMaxM, keyMs,
                             ms_between(tLoad, Clock::now()));
        }
        if (!cached && !cancelled(s)) {
            bake_light_visibility(*s.shadowGrid_, s.lampsSnap_.data(),
                                  s.lampsSnap_.size(), s.lightSlotsSnap_,
                                  s.pendingLight_, threads, &s.cancel_);
            if (!cancelled(s)) {
                s.lightBaked_ = true;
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
        static const bool kPin = std::getenv("GIGA_LIGHT_VIS_PIN") != nullptr;
        if (fresh && kPin && !cancelled(s))
            std::fprintf(stderr, "[lightvis-pin] floor %d fnv=%016llx\n",
                         s.floorNumber_,
                         static_cast<unsigned long long>(
                             light_vis_fnv(s.pendingLight_)));
    }

    static void swap_light(Self& s, std::uint64_t) {
        if (s.cycleLightFull_) {
            s.lightVis_ = std::move(s.pendingLight_);
            s.pendingLight_ = LightVisBake{};
            s.lightSwapPending_ = true;
            s.lightTableBakedGen_ = s.lightTableGenSnap_;
            s.lightTableBakedTag_ = s.lightTableTagSnap_;
            if (s.lightBaked_) ++s.lightFullBakes_;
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

    static void snap_zones(Self&) {}

    static void bake_zones(Self& s, int threads) {
        if (!s.haveZones_ || cancelled(s)) return;
        const auto t0 = Clock::now();
        bake_zone_nav(s.snapRooms_, s.snapClear_, kBodyClearanceSub, s.snapGravity_,
                      s.zonesPending_, threads, &s.cancel_);
        bake_stand(s, threads);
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
        const vec3 half = stand_body_half();
        const auto t0 = Clock::now();
        if (!s.standPending_.build(g, stand_box(half), s.snapGravity_, threads)) {
            std::fprintf(stderr, "[stoyanie] этаж %d: коробка тела больше клетки — поля нет\n",
                         s.floorNumber_);
            return;
        }
        const float buildMs = ms_between(t0, Clock::now());
        if (cancelled(s)) return;
        const StandField& f = s.standPending_;
        const GravityFrame gf = regime_frame(f.regime);
        std::uint32_t restCells = 0, zoneCells = 0, zoneNoRest = 0;
        std::uint32_t open[2] = {}, promised[2] = {}, closedWin[2] = {};
        const RoomId* part = s.zonesPending_.part.built() ? s.zonesPending_.part.at.data()
                                                          : nullptr;
        for (int z = 0; z < kMacroDim; ++z)
            for (int y = 0; y < kMacroDim; ++y)
                for (int x = 0; x < kMacroDim; ++x) {
                    const bool rest = f.rest(x, y, z);
                    if (rest) ++restCells;
                    if (part == nullptr || part[macro_index(x, y, z)] == kNoRoom) continue;
                    const bool navGround =
                        s.snapClear_.supported(x, y, z, kBodyClearanceSub, f.regime);
                    if (navGround) {
                        ++zoneCells;
                        if (!rest) ++zoneNoRest;
                    }
                    for (int a = 0; a < 3; ++a) {
                        const std::size_t nb = macro_index(a == 0 ? wrap_macro(x + 1) : x,
                                                           a == 1 ? wrap_macro(y + 1) : y,
                                                           a == 2 ? wrap_macro(z + 1) : z);
                        if (part[nb] == kNoRoom) continue;
                        const int v = (gf.pull && a == gf.axis) ? 1 : 0;
                        if (v == 0 && (!navGround ||
                                       !s.snapClear_.supported(a == 0 ? x + 1 : x,
                                                               a == 1 ? y + 1 : y,
                                                               a == 2 ? z + 1 : z,
                                                               kBodyClearanceSub, f.regime)))
                            continue;
                        const bool navOpen = s.snapClear_.at(x, y, z, 2 * a + 1) >= kBodyClearanceSub;
                        const bool win = f.window(x, y, z, 2 * a + 1).open;
                        if (navOpen) {
                            ++open[v];
                            if (!win) ++promised[v];
                        } else if (win) {
                            ++closedWin[v];
                        }
                    }
                }
        StandAudit au;
        float auditMs = 0.0f;
        if (s.mode_ == Self::Mode::Fresh) {
            const auto ta = Clock::now();
            constexpr std::uint32_t kRoomCells = 512;
            constexpr std::uint32_t kPinCells = 512;
            std::uint32_t rooms = 0, pins = 0;
            const std::vector<RoomId>& roomAt = s.snapRooms_.roomAt;
            for (int z = 0; z < kMacroDim && !cancelled(s); ++z)
                for (int y = 0; y < kMacroDim; ++y)
                    for (int x = 0; x < kMacroDim; ++x) {
                        const std::size_t ci = macro_index(x, y, z);
                        const std::uint32_t h = hash3(static_cast<std::uint32_t>(x),
                                                      static_cast<std::uint32_t>(y),
                                                      static_cast<std::uint32_t>(z));
                        const bool room = roomAt.size() == kMacroCells && roomAt[ci] != kNoRoom;
                        const bool pin = g.pinned(ci) != nullptr;
                        if (room && rooms < kRoomCells && (h & 63u) == 0u) {
                            ++rooms;
                            audit_stand_cell(g, f, half, x, y, z, au);
                        } else if (pin && pins < kPinCells && (h & 15u) == 0u) {
                            ++pins;
                            audit_stand_cell(g, f, half, x, y, z, au);
                        }
                    }
            auditMs = ms_between(ta, Clock::now());
        }
        const auto pct = [](std::uint32_t a, std::uint32_t b) {
            return b != 0u ? 100.0 * static_cast<double>(a) / static_cast<double>(b) : 0.0;
        };
        char audit[192] = "сверка с физикой — на входе этажа";
        if (s.mode_ == Self::Mode::Fresh)
            std::snprintf(audit, sizeof(audit),
                          "сверка с физикой: клеток %u, позиций %llu, расхождений %llu; "
                          "граней %u, расхождений %u (%.0f мс)",
                          au.cells, static_cast<unsigned long long>(au.atoms),
                          static_cast<unsigned long long>(au.atomMiss), au.faces, au.faceMiss,
                          static_cast<double>(auditMs));
        std::fprintf(stderr,
                     "[stoyanie] этаж %d: коробка %u×%u×%u атомов, сборка %.0f мс, %.1f МиБ | "
                     "клеток с местом покоя %u | клеток зон с опорой по наву %u, без места покоя %u | "
                     "нав по полу между опорами: открыто %u, окна для тела нет %u (%.1f%%), закрыто при окне %u | "
                     "по вертикали: открыто %u, окна нет %u, закрыто при окне %u | %s\n",
                     s.floorNumber_, f.box.n[0], f.box.n[1], f.box.n[2],
                     static_cast<double>(buildMs),
                     static_cast<double>(f.bytes()) / (1024.0 * 1024.0), restCells, zoneCells,
                     zoneNoRest, open[0], promised[0], pct(promised[0], open[0]), closedWin[0],
                     open[1], promised[1], closedWin[1], audit);
    }

    static void swap_zones(Self& s, std::uint64_t) {
        if (s.haveZones_) s.zones_ = std::move(s.zonesPending_);
        if (s.standPending_.built()) s.stand_ = std::move(s.standPending_);
    }

    static void patch_zones(Self& s, const std::uint32_t* cells, std::size_t n,
                            std::uint64_t, bool) {
        if (!s.stand_.built() || s.liveGrid_ == nullptr) return;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint32_t idx = cells[i];
            if (idx >= kMacroCells) continue;
            s.stand_.patch(*s.liveGrid_, static_cast<int>(idx % kMacroDim),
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
        bake_sound_field(s.snapRooms_, s.snapClear_, *s.shadowGrid_,
                         s.doorsSnap_.list.empty() ? nullptr : s.doorsSnap_.list.data(),
                         s.doorsSnap_.list.size(), s.soundFieldPending_, nullptr,
                         &s.cancel_);
    }

    static void swap_sound(Self& s, std::uint64_t) {
        s.soundField_ = std::move(s.soundFieldPending_);
    }

    static void patch_sound(Self& s, const std::uint32_t* cells, std::size_t n,
                            std::uint64_t, bool replay) {
        if (!s.soundField_.built() || s.liveGrid_ == nullptr) return;
        const MaskGroup* doors =
            s.liveDoors_ != nullptr ? s.liveDoors_->list.data() : nullptr;
        const std::size_t doorCount =
            s.liveDoors_ != nullptr ? s.liveDoors_->list.size() : 0u;
        if (n != 0u)
            sound_field_patch_cells(s.soundField_, *s.liveGrid_, s.navClear_, cells,
                                    n, doors, doorCount, s.liveSubMat_);
        if (replay && doors != nullptr)
            sound_field_sync_doors(s.soundField_, *s.liveGrid_, s.liveSubMat_, doors,
                                   doorCount);
    }

    static void snap_network(Self& s) {
        if (s.haveNetwork_) s.networkTopoSnap_ = s.networkTopo_;
        else release_network_topology(s.networkTopoSnap_);
    }

    static void bake_network(Self& s, int) {
        if (!s.haveNetwork_ || s.shadowGrid_ == nullptr || cancelled(s)) return;
        bake_network_field(s.networkTopoSnap_, *s.shadowGrid_, s.pendingNetwork_,
                           &s.cancel_);
    }

    static void swap_network(Self& s, std::uint64_t) {
        if (!s.haveNetwork_ || !s.pendingNetwork_.built()) {
            release_network_field(s.pendingNetwork_);
            if (!s.haveNetwork_) release_network_field(s.network_);
            return;
        }
        network_sync_nodes(s.pendingNetwork_, s.networkTopo_);
        preserve_network_facts(s.network_, s.pendingNetwork_);
        if (s.pendingNetwork_.epoch <= s.network_.epoch)
            s.pendingNetwork_.epoch = s.network_.epoch + 1u;
        s.network_ = std::move(s.pendingNetwork_);
        release_network_field(s.pendingNetwork_);
    }

    static void patch_network(Self& s, const std::uint32_t* cells, std::size_t n,
                              std::uint64_t simTick, bool replay) {
        if (!s.network_.built() || s.liveGrid_ == nullptr || n == 0u) return;
        const auto t0 = Clock::now();
        const std::uint64_t dirty =
            network_patch_cells(s.network_, *s.liveGrid_, cells, n, simTick, !replay);
        if (dirty != 0u)
            std::fprintf(stderr,
                         "[сеть] %s: клеток %zu, доменов-маска %llx, ветка %.3f мс MAIN\n",
                         replay ? "повтор после подмены" : "живой патч", n,
                         static_cast<unsigned long long>(dirty),
                         ms_between(t0, Clock::now()));
    }

    struct Row {
        Self::Section id;
        void (*snap)(Self&);
        void (*bake)(Self&, int threads);
        void (*swap)(Self&, std::uint64_t simTick);
        void (*patch)(Self&, const std::uint32_t* cells, std::size_t n,
                      std::uint64_t simTick, bool replay);
    };

    static constexpr Row kRows[] = {
        {Self::kSecLight, &snap_light, &bake_light, &swap_light, nullptr},
        {Self::kSecZones, &snap_zones, &bake_zones, &swap_zones, &patch_zones},
        {Self::kSecSound, &snap_sound, &bake_sound, &swap_sound, &patch_sound},
        {Self::kSecNetwork, &snap_network, &bake_network, &swap_network, &patch_network},
    };
    GIGA_TABLE_BY_ENUM(kRows, &Row::id, Self::kSecCount);
};

RebakeScheduler::RebakeScheduler() {
    // max(2, hw/2) — вывод в заголовке у set_rebake_threads.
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

void RebakeScheduler::set_light_table(const LightVisLamp* lamps, std::size_t n,
                                      std::uint32_t slots,
                                      std::uint32_t tableGen) {
    lampsLive_.assign(lamps, lamps + n);
    lightSlots_ = slots;
    lightTableTag_ = tableGen;
    ++lightTableGen_;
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
        shadowGrid_->pin_assign(idx, liveGrid_->pinned(idx));
    }
}

void RebakeScheduler::discard_pending() {
    zonesPending_ = ZoneNav{};
    standPending_ = StandField{};
    soundFieldPending_ = SoundField{};
    release_network_field(pendingNetwork_);
    release_network_topology(networkTopoSnap_);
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
    lightBaked_ = false;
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

void RebakeScheduler::swap_sections(std::uint8_t sections, std::uint64_t simTick) {
    for (const RebakeSection::Row& row : RebakeSection::kRows) {
        const std::uint8_t b = bit(row.id);
        if ((sections & b) == 0u || (swappedMask_ & b) != 0u) continue;
        row.swap(*this, simTick);
        if (row.patch != nullptr)
            row.patch(*this, carvedSinceLight_.data(), carvedSinceLight_.size(),
                      simTick, true);
        sectionMs_[row.id] = pendingMs_[row.id];
        swappedMask_ = static_cast<std::uint8_t>(swappedMask_ | b);
    }
}

bool RebakeScheduler::set_network_node_enabled(std::uint16_t nodeId,
                                               bool enabled,
                                               std::uint64_t simTick) {
    if (nodeId < networkTopo_.nodes.size())
        networkTopo_.nodes[nodeId].enabled = enabled ? 1u : 0u;
    if (!network_.built()) return false;
    const auto t0 = Clock::now();
    if (!network_set_node_enabled(network_, nodeId, enabled, simTick)) return false;
    std::fprintf(stderr, "[сеть] рубильник %u: %s, ветка %.3f мс MAIN\n",
                 static_cast<unsigned>(nodeId), enabled ? "вкл" : "выкл",
                 ms_between(t0, Clock::now()));
    return true;
}

void RebakeScheduler::cancel() {
    if (running_) cancel_.store(true, std::memory_order_relaxed);
}

void RebakeScheduler::start_fresh(const MacroGrid& grid, FloorKind kind,
                                  int floorNumber, const FloorRooms* rooms,
                                  GravityRegime gravity, bool lightAsync,
                                  const Doors* doors,
                                  const NetworkTopology* network) {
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

    (void)kind;
    floorNumber_ = floorNumber;

    const auto tClear = Clock::now();
    navClear_.build(grid);
    const float clearMs = ms_between(tClear, Clock::now());
    liveGrid_ = &grid;
    const auto tShadow = Clock::now();
    shadowGrid_ = std::make_unique<MacroGrid>(grid);
    const float shadowMs = ms_between(tShadow, Clock::now());
    std::fprintf(stderr,
                 "[entry] prior bake join %.1f ms | clearance build %.1f ms | "
                 "shadow grid copy %.1f ms\n",
                 static_cast<double>(joinMs), static_cast<double>(clearMs),
                 static_cast<double>(shadowMs));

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
    liveSubMat_ = nullptr;
    haveNetwork_ = network != nullptr && !network->empty();
    if (haveNetwork_) networkTopo_ = *network;
    else release_network_topology(networkTopo_);

    for (float& ms : sectionMs_) ms = 0.0f;
    snapGen_ = worldGen_;
    bakedGen_ = worldGen_;
    lastSeenGen_ = worldGen_;
    haveDirty_ = false;
    lastRebakeDurTicks_ = 0;
    lastStartTick_ = 0;

    mode_ = Mode::Fresh;
    cycleLightFull_ = true;
    snapClear_.vals = navClear_.vals;
    std::uint8_t sections = static_cast<std::uint8_t>((1u << kSecCount) - 1u);
    if (!lightAsync) {
        const auto tLight = Clock::now();
        RebakeSection::snap_light(*this);
        RebakeSection::bake_light(*this, 0);
        RebakeSection::swap_light(*this, 0);
        sectionMs_[kSecLight] = ms_between(tLight, Clock::now());
        sections = static_cast<std::uint8_t>(sections & ~bit(kSecLight));
    }
    for (const RebakeSection::Row& row : RebakeSection::kRows)
        if ((sections & bit(row.id)) != 0u) row.snap(*this);
    workMask_ = sections;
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
    if ((sections & (bit(kSecZones) | bit(kSecSound))) != 0u)
        snapClear_.vals = navClear_.vals;
    if ((sections & bit(kSecZones)) != 0u) {
        lastStartTick_ = simTick;
        for (float& ms : sectionMs_) ms = 0.0f;
    }
    snapGen_ = worldGen_;

    mode_ = Mode::Cycle;
    for (const RebakeSection::Row& row : RebakeSection::kRows)
        if ((sections & bit(row.id)) != 0u) row.snap(*this);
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
            swap_sections(doneMask_.load(std::memory_order_acquire), simTick);
        if (!exited_.load(std::memory_order_acquire)) return false;
        join_worker();
        swap_sections(doneMask_.load(std::memory_order_acquire), simTick);
        const bool fresh = mode_ == Mode::Fresh;
        const std::uint8_t derived = static_cast<std::uint8_t>(
            bit(kSecZones) | bit(kSecSound) | bit(kSecNetwork));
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
                     "start->swap | печь: свет %.0f зоны %.0f звук %.0f сеть %.0f мс | "
                     "resident %.1f MiB\n",
                     fresh ? "fresh" : "cycle", floorNumber_,
                     static_cast<unsigned long long>(bakedGen_),
                     static_cast<unsigned long long>(lastRebakeDurTicks_),
                     static_cast<double>(sectionMs_[kSecLight]),
                     static_cast<double>(sectionMs_[kSecZones]),
                     static_cast<double>(sectionMs_[kSecSound]),
                     static_cast<double>(sectionMs_[kSecNetwork]),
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
    if (!navClear_.built()) return false;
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
                lightTableGen_ != lightTableBakedGen_ || overdue, simTick);
    return false;
}

void RebakeScheduler::patch_carved_cells(const MacroGrid& grid,
                                         const std::uint32_t* cells,
                                         std::size_t n, std::uint64_t simTick) {
    if (!navClear_.built() || cells == nullptr || n == 0u) return;
    if (&grid != liveGrid_) return;
    const std::vector<CellType>& types = grid.types();
    const std::vector<SubMask>& masks = grid.masks();
    std::size_t aged = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t idx = cells[i];
        if (idx >= kMacroCells) continue;
        const int cx = static_cast<int>(idx % kMacroDim);
        const int cy = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(idx / (kMacroDim * kMacroDim));
        for (int axis = 0; axis < 3; ++axis) {
            navClear_.set_face(cx, cy, cz, axis,
                               face_clearance_at(grid, cx, cy, cz, axis));
            const int mx = axis == 0 ? cx - 1 : cx;
            const int my = axis == 1 ? cy - 1 : cy;
            const int mz = axis == 2 ? cz - 1 : cz;
            navClear_.set_face(mx, my, mz, axis,
                               face_clearance_at(grid, mx, my, mz, axis));
        }
    }
    for (const RebakeSection::Row& row : RebakeSection::kRows)
        if (row.patch != nullptr) row.patch(*this, cells, n, simTick, false);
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

} // namespace giga::game
