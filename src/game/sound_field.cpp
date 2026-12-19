#include "game/sound_field.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "core/wrap.h"
#include "world/clearance.h"
#include "world/mask.h"
#include "world/material_props.h"
#include "world/nav.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr float kUnreachableDistM = 1.0e30f;
constexpr float kMinBendStepM = 0.05f;
constexpr float kInvHalfPi = 2.0f / 3.14159265f;
constexpr float kSubFaceAreaM2 = kVoxelSize * kVoxelSize;
constexpr std::uint64_t kLoNibbles = 0x0F0F0F0F0F0F0F0Full;
constexpr std::uint64_t kHiNibbles = 0xF0F0F0F0F0F0F0F0ull;
constexpr std::uint64_t kNo7F = 0x7F7F7F7F7F7F7F7Full;
constexpr std::uint64_t kLsbGather = 0x0102040810204080ull;

struct SoundSpreadEntry {
    std::uint16_t node = kNoSoundNode;
    std::uint16_t entryPortal = kNoSoundPortal;
    std::uint16_t distCm = 0;
    std::uint16_t bendsQ8 = 0;
    std::int8_t inDir[3] = {0, 0, 0};
    std::uint8_t hasDir = 0;
};

struct WallMemo {
    std::uint32_t cellLo = 0xFFFFFFFFu;
    std::uint32_t cellHi = 0xFFFFFFFFu;
    std::uint64_t graphEpoch = 0;
    SoundWall wall{};
    float headroomDb = 0.0f;
    std::uint8_t reached = 0;
};

// bodies hear a journal that steps refresh every ~60 ms: one wall ray per pair of cells, not per record
inline constexpr std::size_t kWallMemoCap = 4096u;

struct SoundSpreadSlot {
    std::uint32_t noiseId = 0;
    std::uint64_t graphEpoch = 0;
    std::uint16_t srcNode = kNoSoundNode;
    std::uint16_t count = 0;
    float maxBudgetM = 0.0f;
    vec3 srcPos{};
    std::array<SoundSpreadEntry, kSoundSpreadTableCap> table{};
};

struct SoundPointSlot {
    std::uint32_t cellIdx = 0;
    std::uint32_t budgetCm = 0;
    std::uint64_t graphEpoch = 0;
    std::uint16_t srcNode = kNoSoundNode;
    std::uint16_t count = 0;
    float maxBudgetM = 0.0f;
    vec3 srcPos{};
    std::array<SoundSpreadEntry, kSoundSpreadTableCap> table{};
};

struct HeapItem {
    float effDist;
    std::uint16_t node;
};

struct SoundMassRay {
    SoundWall wall{};
    float surfaceMassKgM2 = 0.0f;
    float directDistM = 0.0f;
    float solidMetres = 0.0f;
    std::uint32_t voxels = 0;
    std::uint8_t hitLiquidBoundary = 0;
    std::uint8_t reached = 0;
};

} // namespace

struct SoundSpreadCache {
    std::array<SoundSpreadSlot, kNoiseCap> noiseSlots{};
    std::array<WallMemo, kWallMemoCap> wall{};
    std::array<SoundPointSlot, kSoundPointSlots> pointSlots{};
    std::uint32_t pointCursor = 0;

    std::vector<float> bestEff;
    std::vector<float> distM;
    std::vector<float> bends;
    std::vector<vec3> lastPos;
    std::vector<vec3> lastDir;
    std::vector<std::uint32_t> lastDoor;
    std::vector<std::uint16_t> entryPortal;
    std::vector<std::uint8_t> hasDir;
    std::vector<std::uint8_t> closed;
    std::vector<std::uint16_t> touched;
    std::vector<HeapItem> heap;

    void init(std::size_t nodeCount, std::size_t edgeCap = 0u) {
        bestEff.assign(nodeCount, kUnreachableDistM);
        distM.assign(nodeCount, kUnreachableDistM);
        bends.assign(nodeCount, 0.0f);
        lastPos.assign(nodeCount, vec3{});
        lastDir.assign(nodeCount, vec3{});
        lastDoor.assign(nodeCount, kNoSoundDoor);
        entryPortal.assign(nodeCount, kNoSoundPortal);
        hasDir.assign(nodeCount, 0u);
        closed.assign(nodeCount, 0u);
        touched.clear();
        touched.reserve(nodeCount);
        const std::size_t hCap = std::max<std::size_t>(
            nodeCount * 2u, std::max<std::size_t>(edgeCap + 1u, 2048u));
        heap.resize(hCap);
        for (SoundSpreadSlot& s : noiseSlots) {
            s.noiseId = 0;
            s.graphEpoch = 0;
        }
        for (SoundPointSlot& s : pointSlots) {
            s.graphEpoch = 0;
            s.cellIdx = 0;
        }
        pointCursor = 0;
        for (WallMemo& e : wall) e.graphEpoch = 0;
    }

    std::size_t bytes() const noexcept {
        return sizeof(SoundSpreadCache) +
               bestEff.capacity() * sizeof(float) +
               distM.capacity() * sizeof(float) +
               bends.capacity() * sizeof(float) +
               lastPos.capacity() * sizeof(vec3) +
               lastDir.capacity() * sizeof(vec3) +
               lastDoor.capacity() * sizeof(std::uint32_t) +
               entryPortal.capacity() * sizeof(std::uint16_t) +
               hasDir.capacity() +
               closed.capacity() +
               touched.capacity() * sizeof(std::uint16_t) +
               heap.capacity() * sizeof(HeapItem);
    }
};

static std::uint16_t sound_field_node_at(const SoundField& sf, const vec3& pos);
static SoundMassRay sound_trace_mass(const MacroGrid& grid,
                                     const SubField<CellType>* subMat,
                                     const vec3& from, const vec3& to,
                                     float stopDb, float lowHz) noexcept;

namespace {

inline vec3 wrap_vec3(const vec3& p) noexcept {
    return vec3{wrapf(p.x, kWorldExtent), wrapf(p.y, kWorldExtent),
                wrapf(p.z, kWorldExtent)};
}

inline void cell_coords(std::uint32_t ci, int& x, int& y, int& z) noexcept {
    x = static_cast<int>(ci % kMacroDim);
    y = static_cast<int>((ci / kMacroDim) % kMacroDim);
    z = static_cast<int>(ci / (kMacroDim * kMacroDim));
}

inline vec3 cell_center(int x, int y, int z) noexcept {
    return vec3{(static_cast<float>(x) + 0.5f) * kCellSize,
                (static_cast<float>(y) + 0.5f) * kCellSize,
                (static_cast<float>(z) + 0.5f) * kCellSize};
}

inline std::uint64_t byte_nonzero_msb(std::uint64_t t) noexcept {
    return (((t & kNo7F) + kNo7F) | t) & ~kNo7F;
}

inline std::uint64_t pack_byte_flags(std::uint64_t t) noexcept {
    return ((byte_nonzero_msb(t) >> 7) * kLsbGather) >> 56;
}

std::uint64_t half_proj_solid(const SubMask& m, int axis, bool high) noexcept {
    if (axis == 2) {
        const int s0 = high ? kSubDim / 2 : 0;
        return m.words[s0] | m.words[s0 + 1] | m.words[s0 + 2] | m.words[s0 + 3];
    }
    std::uint64_t proj = 0;
    if (axis == 0) {
        const std::uint64_t half = high ? kHiNibbles : kLoNibbles;
        for (int sz = 0; sz < kSubDim; ++sz)
            proj |= pack_byte_flags(m.words[sz] & half) << (sz * kSubDim);
        return proj;
    }
    for (int sz = 0; sz < kSubDim; ++sz) {
        std::uint64_t h = high ? (m.words[sz] >> 32)
                               : (m.words[sz] & 0xFFFFFFFFull);
        h |= h >> 16;
        h |= h >> 8;
        proj |= (h & 0xFFull) << (sz * kSubDim);
    }
    return proj;
}

int popcount64(std::uint64_t v) noexcept {
    int c = 0;
    while (v != 0) {
        v &= (v - 1);
        ++c;
    }
    return c;
}

int face_open_lanes(const SubMask& a, const SubMask& b, int axis) noexcept {
    const std::uint64_t solid =
        half_proj_solid(a, axis, true) | half_proj_solid(b, axis, false);
    return kSubDim * kSubDim - popcount64(solid);
}

float door_open_ratio(const MacroGrid& grid, const SubField<CellType>* subMat,
                      const MaskGroup& g) noexcept {
    int total = 0;
    int blocked = 0;
    const auto& masks = grid.masks();
    const auto& types = grid.types();
    for (const MaskCell& mc : g.cells) {
        if (mc.ci >= kMacroCells) continue;
        const SubMask& m = masks[mc.ci];
        const CellType* pg = subMat != nullptr ? subMat->page(mc.ci) : nullptr;
        const CellType cellMat = types[mc.ci];
        for (int wd = 0; wd < static_cast<int>(kSubMaskWords); ++wd)
            total += popcount64(mc.allow.words[wd]);
        if (m.empty()) continue;
        for (int b = 0; b < kSubVoxels; ++b) {
            if (!mc.allow.test(b) || !m.test(b)) continue;
            if (pg == nullptr) {
                if (cellMat == g.mat || cellMat == kCellAir ||
                    material_phase(cellMat) == MatPhase::Solid)
                    ++blocked;
            } else {
                const CellType mat = pg[b];
                if (mat == g.mat || mat == kCellAir ||
                    material_phase(mat) == MatPhase::Solid)
                    ++blocked;
            }
        }
    }
    if (total <= 0) return 0.0f;
    return static_cast<float>(total - blocked) / static_cast<float>(total);
}

SubMask subtract_mask(const SubMask& m, const SubMask& cut) noexcept {
    SubMask out = m;
    for (std::size_t w = 0; w < kSubMaskWords; ++w) out.words[w] &= ~cut.words[w];
    return out;
}

std::uint32_t spread_hash(std::uint16_t node) noexcept {
    return (static_cast<std::uint32_t>(node) * 0x9E3779B1u) &
           static_cast<std::uint32_t>(kSoundSpreadTableCap - 1u);
}

void table_insert(std::array<SoundSpreadEntry, kSoundSpreadTableCap>& table,
                  const SoundSpreadEntry& e) noexcept {
    std::uint32_t idx = spread_hash(e.node);
    for (std::size_t probe = 0; probe < kSoundSpreadTableCap; ++probe) {
        SoundSpreadEntry& slot = table[idx];
        if (slot.node == kNoSoundNode || slot.node == e.node) {
            slot = e;
            return;
        }
        idx = (idx + 1u) & static_cast<std::uint32_t>(kSoundSpreadTableCap - 1u);
    }
}

const SoundSpreadEntry* table_find(
    const std::array<SoundSpreadEntry, kSoundSpreadTableCap>& table,
    std::uint16_t node) noexcept {
    std::uint32_t idx = spread_hash(node);
    for (std::size_t probe = 0; probe < kSoundSpreadTableCap; ++probe) {
        const SoundSpreadEntry& slot = table[idx];
        if (slot.node == node) return &slot;
        if (slot.node == kNoSoundNode) return nullptr;
        idx = (idx + 1u) & static_cast<std::uint32_t>(kSoundSpreadTableCap - 1u);
    }
    return nullptr;
}

// ISO 9613-1 at 20 C, 50 % RH, 1 atm: water vapour 1.153 %, O2 and N2 relaxation frequencies
constexpr float kAirRelaxO2Hz = 35413.9f;
constexpr float kAirRelaxN2Hz = 331.85f;
constexpr float kAirClassical = 1.84e-11f;
constexpr float kAirO2 = 6.1424e-6f;
constexpr float kAirN2 = 1.1552e-6f;
constexpr float kPi = 3.14159265f;
constexpr float kAirImpedance = kMatDensity[kCellAir] * kSoundSpeedMS;
// Sharp 1978: incidence spread up to 78 degrees takes 5.5 dB off the normal-incidence mass law
constexpr float kFieldIncidenceDb = 5.5f;
// Kirchhoff plate: f_c h = c^2 sqrt(12) / (2 pi c_L)
constexpr float kCoincidenceHzM = kSoundSpeedMS * kSoundSpeedMS * 3.4641016f / (2.0f * kPi);
// a 90-degree turn of a 2 m corridor: two 1 m legs to the apex against their 1.41 m chord
constexpr float kCornerDetourM = 0.586f;
// half the Maekawa thin-screen loss: corridor walls reflect part of the shadowed highs past the corner
constexpr float kCornerShare = 0.5f;

float air_absorption_db_per_m(float f) noexcept {
    const float f2 = f * f;
    return 8.686f * f2 *
           (kAirClassical + kAirO2 / (kAirRelaxO2Hz + f2 / kAirRelaxO2Hz) +
            kAirN2 / (kAirRelaxN2Hz + f2 / kAirRelaxN2Hz));
}

float normal_mass_law_db(float f, float sigmaKgM2) noexcept {
    return 20.0f * std::log10(kPi * f * sigmaKgM2 / kAirImpedance);
}

float limp_loss_db(float f, float sigmaKgM2) noexcept {
    if (!(sigmaKgM2 > 0.0f)) return 0.0f;
    return std::max(0.0f, normal_mass_law_db(f, sigmaKgM2) - kFieldIncidenceDb);
}

float coincidence_hz(const SoundWallRun& r) noexcept {
    return kCoincidenceHzM / (kMatSoundMps[r.mat] * r.thicknessM);
}

// Bies and Hansen: the damped plate is followed only until it reaches the field mass law
float plate_loss_db(const SoundWallRun& r, float f, float fc) noexcept {
    const float normal = normal_mass_law_db(f, r.sigmaKgM2);
    const float damp = 10.0f * std::log10(2.0f * kMatLossFactor[r.mat] * f / (kPi * fc));
    return std::max(0.0f, normal + std::min(damp, -kFieldIncidenceDb));
}

float run_loss_db(const SoundWallRun& r, float f) noexcept {
    const float fc = coincidence_hz(r);
    if (f < 0.5f * fc) return limp_loss_db(f, r.sigmaKgM2);
    if (f >= fc) return plate_loss_db(r, f, fc);
    const float lo = limp_loss_db(0.5f * fc, r.sigmaKgM2);
    return lo + (plate_loss_db(r, fc, fc) - lo) * std::log2(2.0f * f / fc);
}

float run_floor_db(const SoundWallRun& r, float lowHz) noexcept {
    return std::min(run_loss_db(r, lowHz), run_loss_db(r, std::max(lowHz, coincidence_hz(r))));
}

float wall_loss_db(const SoundWall& w, float f) noexcept {
    float db = limp_loss_db(f, w.limpKgM2);
    for (std::uint8_t k = 0; k < w.runs; ++k) db += run_loss_db(w.run[k], f);
    return db;
}

struct MatSharp {
    float massDb = 0.0f;
    float dampDb = 0.0f;
    float coincDb = 0.0f;
    float halfDb = 0.0f;
};

const std::array<MatSharp, kMatCount>& mat_sharp() noexcept {
    static const std::array<MatSharp, kMatCount> table = [] {
        std::array<MatSharp, kMatCount> t{};
        for (std::size_t m = 0; m < kMatCount; ++m) {
            if (!(kMatLossFactor[m] > 0.0f)) continue;
            const float fcHzM = kCoincidenceHzM / kMatSoundMps[m];
            t[m].massDb = normal_mass_law_db(1.0f, kMatDensity[m]);
            t[m].dampDb = 10.0f * std::log10(2.0f * kMatLossFactor[m] / (kPi * fcHzM));
            t[m].coincDb = normal_mass_law_db(fcHzM, kMatDensity[m]) +
                           std::min(10.0f * std::log10(2.0f * kMatLossFactor[m] / kPi),
                                    -kFieldIncidenceDb);
            t[m].halfDb = normal_mass_law_db(0.5f * fcHzM, kMatDensity[m]) - kFieldIncidenceDb;
        }
        return t;
    }();
    return table;
}

float run_stop_metres(CellType mat, float lowHz, float lgLowHz, float targetDb) noexcept {
    if (!(targetDb > 0.0f)) return 0.0f;
    const MatSharp& m = mat_sharp()[mat];
    const float massDb = m.massDb + 20.0f * lgLowHz;
    const float massM = std::pow(10.0f, (targetDb + kFieldIncidenceDb - massDb) / 20.0f);
    if (targetDb <= std::min(m.coincDb, m.halfDb)) return massM;
    if (targetDb > m.coincDb)
        return std::max(massM, std::pow(10.0f, (targetDb - massDb - m.dampDb - 10.0f * lgLowHz) / 30.0f));
    return kCoincidenceHzM / (kMatSoundMps[mat] * lowHz);
}

float corner_loss_db(float f) noexcept {
    const float fresnel = 2.0f * kCornerDetourM * f / kSoundSpeedMS;
    return kCornerShare * 10.0f * std::log10(3.0f + 20.0f * fresnel);
}

constexpr float kNoPathDb = -1.0e4f;
// a path 10 dB under another adds 0.4 dB to their sum: past it a wall ray is not worth tracing
constexpr float kShadowDb = 10.0f;

float spreading_db(float pathM) noexcept {
    return 20.0f * std::log10(std::max(pathM, 1.0f));
}

float spread_budget_m(float sourceDb) noexcept {
    return sound_free_range_m(sourceDb);
}

float body_bend_db() noexcept {
    static const float db = corner_loss_db(kBodyBandHz);
    return db;
}

float air_path_db(const SoundEval& ev, float f) noexcept {
    return ev.sourceDb - spreading_db(ev.airDistM) - ev.bends * corner_loss_db(f) -
           air_absorption_db_per_m(f) * ev.airDistM;
}

float wall_path_db(const SoundEval& ev, float f, float lossDb) noexcept {
    return ev.sourceDb - spreading_db(ev.directDistM) - lossDb - air_absorption_db_per_m(f) * ev.directDistM;
}

float sum_db(float a, float b) noexcept {
    const float hi = std::max(a, b);
    if (!(hi > kNoPathDb)) return kNoPathDb;
    return hi + 10.0f * std::log10(1.0f + std::pow(10.0f, (std::min(a, b) - hi) / 10.0f));
}

void judge_body(SoundEval& out, const vec3& airApparent, const vec3& srcPos) noexcept {
    const float air = out.airPath ? air_path_db(out, kBodyBandHz) : kNoPathDb;
    const float wall = out.wallPath ? wall_path_db(out, kBodyBandHz, out.wall.bodyLossDb) : kNoPathDb;
    out.heardDb = sum_db(air, wall);
    out.viaAir = out.airPath && air >= wall;
    out.pathM = out.viaAir ? out.airDistM : out.directDistM;
    out.flightS = out.viaAir     ? out.airDistM / kSoundSpeedMS
                  : out.wallPath ? out.wall.flightS
                                 : out.directDistM / kSoundSpeedMS;
    out.apparentPos = out.viaAir ? airApparent : srcPos;
    out.audible = out.heardDb > kHearingFloorDb;
}

std::uint32_t cell_at(const vec3& pos) noexcept {
    const vec3 p = wrap_vec3(pos);
    return static_cast<std::uint32_t>(
        macro_index(cell_of_metres(p.x), cell_of_metres(p.y), cell_of_metres(p.z)));
}

WallMemo* wall_memo(SoundSpreadCache* sc, std::uint64_t epoch, const vec3& srcPos,
                    const vec3& listenerPos) noexcept {
    if (sc == nullptr) return nullptr;
    const std::uint32_t a = cell_at(srcPos);
    const std::uint32_t b = cell_at(listenerPos);
    const std::uint32_t lo = a < b ? a : b;
    const std::uint32_t hi = a < b ? b : a;
    const std::size_t at = ((lo * 2654435761u) ^ (hi * 2246822519u)) >> 20;
    for (std::size_t k = 0; k < 8u; ++k) {
        WallMemo& e = sc->wall[(at + k) & (kWallMemoCap - 1u)];
        const bool live = e.graphEpoch == epoch;
        if (!live || (e.cellLo == lo && e.cellHi == hi)) {
            if (!live) e = WallMemo{lo, hi, epoch};
            return &e;
        }
    }
    WallMemo& e = sc->wall[at & (kWallMemoCap - 1u)];
    e = WallMemo{lo, hi, epoch};
    return &e;
}

void trace_wall(SoundEval& out, const MacroGrid& grid, const SubField<CellType>* subMat,
                const vec3& srcPos, const vec3& listenerPos, float headroomDb,
                float lowHz, WallMemo* memo, SoundFieldStats* stats) noexcept {
    if (!(headroomDb > 0.0f)) return;
    if (memo != nullptr && memo->headroomDb > 0.0f &&
        (memo->reached != 0u || memo->headroomDb >= headroomDb)) {
        if (stats != nullptr) ++stats->wallMemoHits;
        if (memo->reached == 0u) return;
        out.wallPath = true;
        out.wall = memo->wall;
        return;
    }
    const SoundMassRay ray =
        sound_trace_mass(grid, subMat, srcPos, listenerPos, headroomDb, lowHz);
    if (stats != nullptr) {
        ++stats->wallRays;
        stats->wallVoxels += ray.voxels;
    }
    if (memo != nullptr) {
        memo->wall = ray.wall;
        memo->headroomDb = headroomDb;
        memo->reached = ray.reached;
    }
    if (ray.reached == 0u) return;
    out.wallPath = true;
    out.wall = ray.wall;
}

inline const SoundPortal* portal_at(const SoundField& sf,
                                    std::uint16_t idx) noexcept {
    const std::size_t mainCount = sf.portals.size();
    if (idx < mainCount) return &sf.portals[idx];
    const std::size_t dynIdx = static_cast<std::size_t>(idx) - mainCount;
    if (dynIdx < sf.dynamicCount) return &sf.dynamicPortals[dynIdx];
    return nullptr;
}

inline vec3 clamp_portal_point(const SoundPortal& p, const vec3& ref) noexcept {
    if (p.doorIdx != kNoSoundDoor) return p.centre;
    const vec3 d = wrap_delta3(p.centre, ref, kWorldExtent);
    const float cx = std::clamp(d.x, -p.halfExtent.x, p.halfExtent.x);
    const float cy = std::clamp(d.y, -p.halfExtent.y, p.halfExtent.y);
    const float cz = std::clamp(d.z, -p.halfExtent.z, p.halfExtent.z);
    return wrap_vec3(vec3{p.centre.x + cx, p.centre.y + cy, p.centre.z + cz});
}

inline std::uint16_t quantize_bends(float bends) noexcept {
    const float scaled = std::clamp(bends * 256.0f, 0.0f, 65535.0f);
    return static_cast<std::uint16_t>(scaled + 0.5f);
}

inline void pack_dir(const vec3& d, std::int8_t out[3],
                     std::uint8_t& hasOut) noexcept {
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1.0e-4f) {
        out[0] = out[1] = out[2] = 0;
        hasOut = 0;
        return;
    }
    const float s = 127.0f / len;
    out[0] = static_cast<std::int8_t>(std::clamp(d.x * s, -127.0f, 127.0f));
    out[1] = static_cast<std::int8_t>(std::clamp(d.y * s, -127.0f, 127.0f));
    out[2] = static_cast<std::int8_t>(std::clamp(d.z * s, -127.0f, 127.0f));
    hasOut = 1;
}

inline float angle_bends(const vec3& a, const vec3& b) noexcept {
    const float la = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    const float lb = std::sqrt(b.x * b.x + b.y * b.y + b.z * b.z);
    if (la < 1.0e-4f || lb < 1.0e-4f) return 0.0f;
    const float c = std::clamp((a.x * b.x + a.y * b.y + a.z * b.z) / (la * lb),
                               -1.0f, 1.0f);
    return std::acos(c) * kInvHalfPi;
}

void run_dijkstra(const SoundField& sf, std::uint16_t srcNode,
                  const vec3& srcPos, float budgetM,
                  std::array<SoundSpreadEntry, kSoundSpreadTableCap>& table,
                  std::uint16_t& outCount) {
    table.fill(SoundSpreadEntry{});
    outCount = 0;
    if (srcNode == kNoSoundNode || srcNode >= sf.nodes.size() || !sf.cache)
        return;

    SoundSpreadCache& sc = *sf.cache;
    if (sc.bestEff.size() < sf.nodes.size())
        sc.init(sf.nodes.size(), sf.edges.size() + kSoundDynamicPortalCap * 2u);

    sc.touched.clear();
    std::size_t heapLen = 0;
    const auto heapCmp = [](const HeapItem& a, const HeapItem& b) noexcept {
        return a.effDist > b.effDist;
    };
    const auto touch = [&](std::uint16_t u) noexcept {
        if (sc.bestEff[u] >= kUnreachableDistM * 0.5f && !sc.closed[u])
            sc.touched.push_back(u);
    };

    const vec3 srcW = wrap_vec3(srcPos);
    touch(srcNode);
    sc.bestEff[srcNode] = 0.0f;
    sc.distM[srcNode] = 0.0f;
    sc.bends[srcNode] = 0.0f;
    sc.lastPos[srcNode] = srcW;
    sc.lastDir[srcNode] = vec3{0.0f, 0.0f, 0.0f};
    sc.lastDoor[srcNode] = kNoSoundDoor;
    sc.entryPortal[srcNode] = kNoSoundPortal;
    sc.hasDir[srcNode] = 0u;
    sc.heap[heapLen++] = HeapItem{0.0f, srcNode};
    std::push_heap(sc.heap.data(), sc.heap.data() + heapLen, heapCmp);

    const float bendDb = body_bend_db();
    const auto relax_edge = [&](std::uint16_t u, std::uint16_t v,
                                std::uint16_t pIdx) noexcept {
        if (v >= sf.nodes.size() || sc.closed[v]) return;
        const SoundPortal* p = portal_at(sf, pIdx);
        if (p == nullptr || p->openRatio <= 0.01f) return;

        const vec3 prevPos = sc.lastPos[u];
        const vec3 pPt = clamp_portal_point(*p, prevPos);
        const vec3 stepVec = wrap_delta3(prevPos, pPt, kWorldExtent);
        const float stepLen = std::sqrt(stepVec.x * stepVec.x +
                                        stepVec.y * stepVec.y +
                                        stepVec.z * stepVec.z);

        const float effArea = p->areaM2 * p->openRatio;
        const float narrow =
            (p->doorIdx == kNoSoundDoor || p->doorIdx != sc.lastDoor[u])
                ? 2.0f * std::max(0.0f, 1.0f - effArea / 1.5f)
                : 0.0f;

        float nextBends = sc.bends[u];
        vec3 nextDir = sc.lastDir[u];
        std::uint8_t nextHasDir = sc.hasDir[u];
        if (stepLen >= kMinBendStepM) {
            if (sc.hasDir[u]) nextBends += angle_bends(sc.lastDir[u], stepVec);
            nextDir = stepVec;
            nextHasDir = 1u;
        }
        const float nextDist = sc.distM[u] + stepLen + narrow;
        const float nextEff = nextDist * std::pow(10.0f, nextBends * bendDb * 0.05f);
        if (nextEff > budgetM) return;

        if (nextEff < sc.bestEff[v]) {
            touch(v);
            sc.bestEff[v] = nextEff;
            sc.distM[v] = nextDist;
            sc.bends[v] = nextBends;
            sc.lastPos[v] = stepLen >= kMinBendStepM ? pPt : prevPos;
            sc.lastDir[v] = nextDir;
            sc.lastDoor[v] =
                p->doorIdx != kNoSoundDoor ? p->doorIdx : sc.lastDoor[u];
            sc.entryPortal[v] = pIdx;
            sc.hasDir[v] = nextHasDir;
            if (heapLen < sc.heap.size()) {
                sc.heap[heapLen++] = HeapItem{nextEff, v};
                std::push_heap(sc.heap.data(), sc.heap.data() + heapLen,
                               heapCmp);
            }
        }
    };

    while (heapLen > 0) {
        std::pop_heap(sc.heap.data(), sc.heap.data() + heapLen, heapCmp);
        const HeapItem top = sc.heap[--heapLen];
        const std::uint16_t u = top.node;
        if (sc.closed[u]) continue;
        sc.closed[u] = 1u;

        if (outCount < kSoundSpreadNodesCap) {
            SoundSpreadEntry entry{};
            entry.node = u;
            entry.entryPortal = sc.entryPortal[u];
            const float dCm = std::clamp(sc.distM[u] * 100.0f, 0.0f, 65535.0f);
            entry.distCm = static_cast<std::uint16_t>(dCm + 0.5f);
            entry.bendsQ8 = quantize_bends(sc.bends[u]);
            if (sc.hasDir[u])
                pack_dir(sc.lastDir[u], entry.inDir, entry.hasDir);
            table_insert(table, entry);
            ++outCount;
        }
        if (outCount >= kSoundSpreadNodesCap) break;

        if (u + 1u < sf.edgeOffset.size()) {
            const std::uint32_t e0 = sf.edgeOffset[u];
            const std::uint32_t e1 = sf.edgeOffset[u + 1u];
            for (std::uint32_t ei = e0; ei < e1; ++ei)
                relax_edge(u, sf.edges[ei].toNode, sf.edges[ei].portalIdx);
        }
        if (u < sf.dynamicHead.size()) {
            for (std::uint16_t he = sf.dynamicHead[u]; he != kNoSoundPortal;
                 he = sf.dynamicNext[he]) {
                relax_edge(u, sf.dynamicTo[he], sf.dynamicPortalIdx[he]);
            }
        }
    }

    for (std::uint16_t u : sc.touched) {
        sc.bestEff[u] = kUnreachableDistM;
        sc.distM[u] = kUnreachableDistM;
        sc.bends[u] = 0.0f;
        sc.closed[u] = 0u;
        sc.hasDir[u] = 0u;
        sc.lastDoor[u] = kNoSoundDoor;
        sc.entryPortal[u] = kNoSoundPortal;
    }
}

// keyed by the journal slot, not by id: live ids are not contiguous, so id & 63 let two live noises evict each other on every eval
const SoundSpreadSlot& ensure_noise_spread(const SoundField& sf,
                                           const Noise& n, std::size_t journalSlot,
                                           float sourceDb) {
    SoundSpreadCache& sc = *sf.cache;
    SoundSpreadSlot& slot = sc.noiseSlots[journalSlot];
    const float budget = spread_budget_m(sourceDb);
    if (slot.noiseId == n.id && slot.graphEpoch == sf.epoch &&
        slot.maxBudgetM >= budget) {
        ++sf.stats.noiseHits;
        return slot;
    }
    ++sf.stats.noiseRuns;
    const vec3 srcPos{n.x, n.y, n.z};
    slot.noiseId = n.id;
    slot.graphEpoch = sf.epoch;
    slot.srcPos = wrap_vec3(srcPos);
    slot.srcNode = sound_field_node_at(sf, slot.srcPos);
    slot.maxBudgetM = budget;
    run_dijkstra(sf, slot.srcNode, slot.srcPos, budget, slot.table, slot.count);
    return slot;
}

const SoundPointSlot& ensure_point_spread(const SoundField& sf,
                                          const vec3& srcPos, float sourceDb) {
    SoundSpreadCache& sc = *sf.cache;
    const vec3 srcW = wrap_vec3(srcPos);
    const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(
        cell_of_metres(srcW.x), cell_of_metres(srcW.y), cell_of_metres(srcW.z)));
    const float budget = spread_budget_m(sourceDb);
    const std::uint32_t budgetCm =
        static_cast<std::uint32_t>(std::clamp(budget * 100.0f, 0.0f, 1e9f));

    for (const SoundPointSlot& s : sc.pointSlots) {
        if (s.graphEpoch == sf.epoch && s.cellIdx == ci &&
            s.budgetCm >= budgetCm &&
            wrap_dist2(s.srcPos, srcW, kWorldExtent) <= 0.0625f) {
            ++sf.stats.pointHits;
            return s;
        }
    }
    ++sf.stats.pointRuns;

    SoundPointSlot& slot = sc.pointSlots[sc.pointCursor];
    sc.pointCursor = (sc.pointCursor + 1u) % kSoundPointSlots;
    slot.cellIdx = ci;
    slot.budgetCm = budgetCm;
    slot.graphEpoch = sf.epoch;
    slot.srcPos = srcW;
    slot.srcNode = sound_field_node_at(sf, srcW);
    slot.maxBudgetM = budget;
    run_dijkstra(sf, slot.srcNode, srcW, budget, slot.table, slot.count);
    return slot;
}

SoundEval eval_with_spread(
    const SoundField& sf, const MacroGrid& grid,
    const SubField<CellType>* subMat, const vec3& srcPos,
    const vec3& listenerPos, float sourceDb, float lowHz, float needDb,
    std::uint16_t srcNode,
    const std::array<SoundSpreadEntry, kSoundSpreadTableCap>& table,
    bool memo) noexcept {
    SoundEval out{};
    out.sourceDb = sourceDb;
    const vec3 delta = wrap_delta3(srcPos, listenerPos, kWorldExtent);
    const float dDirect =
        std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    out.directDistM = dDirect;
    out.pathM = dDirect;
    out.apparentPos = srcPos;
    if (!(sourceDb > 0.0f) || !std::isfinite(dDirect)) return out;
    const float directDb = sourceDb - spreading_db(dDirect);
    if (!(directDb > needDb)) return out;

    float airDist = kUnreachableDistM;
    float airBends = 0.0f;
    vec3 airApparent = srcPos;
    bool airValid = false;

    const std::uint16_t dstNode = sound_field_node_at(sf, listenerPos);
    if (srcNode != kNoSoundNode && dstNode != kNoSoundNode) {
        if (dstNode == srcNode) {
            airDist = dDirect;
            airBends = 0.0f;
            airApparent = srcPos;
            airValid = true;
        } else {
            const SoundSpreadEntry* e = table_find(table, dstNode);
            if (e != nullptr && e->entryPortal != kNoSoundPortal) {
                const SoundPortal* p = portal_at(sf, e->entryPortal);
                if (p != nullptr) {
                    const vec3 pPt = clamp_portal_point(*p, listenerPos);
                    const vec3 leg = wrap_delta3(pPt, listenerPos, kWorldExtent);
                    const float legLen =
                        std::sqrt(leg.x * leg.x + leg.y * leg.y + leg.z * leg.z);
                    airDist = static_cast<float>(e->distCm) * 0.01f + legLen;
                    airBends = static_cast<float>(e->bendsQ8) * (1.0f / 256.0f);
                    if (e->hasDir && legLen >= kMinBendStepM) {
                        const vec3 inD{static_cast<float>(e->inDir[0]),
                                       static_cast<float>(e->inDir[1]),
                                       static_cast<float>(e->inDir[2])};
                        airBends += angle_bends(inD, leg);
                    }
                    airDist = std::max(airDist, dDirect);
                    airApparent = pPt;
                    airValid = true;
                }
            }
        }
    }

    const bool nearDirect =
        airValid &&
        airDist * std::pow(10.0f, airBends * body_bend_db() * 0.05f) <= dDirect * 1.05f;
    if (airValid) {
        out.airPath = true;
        out.airDistM = airDist;
        out.bends = airBends;
    }
    if (!nearDirect) {
        const float wallNeedDb =
            airValid ? std::max(needDb, air_path_db(out, lowHz) - kShadowDb) : needDb;
        trace_wall(out, grid, subMat, srcPos, listenerPos, directDb - wallNeedDb, lowHz,
                   memo ? wall_memo(sf.cache.get(), sf.epoch, srcPos, listenerPos) : nullptr,
                   &sf.stats);
    }
    judge_body(out, airApparent, srcPos);
    return out;
}

bool add_dynamic_portal(SoundField& sf, const SoundPortal& p) noexcept {
    if (p.nodeA == kNoSoundNode || p.nodeB == kNoSoundNode ||
        p.nodeA == p.nodeB || p.nodeA >= sf.dynamicHead.size() ||
        p.nodeB >= sf.dynamicHead.size())
        return false;
    if (sf.dynamicCount >= kSoundDynamicPortalCap) {
        ++sf.dynamicOverflow;
        return false;
    }
    const std::size_t totalPortals = sf.portals.size() + sf.dynamicCount;
    if (totalPortals >= kNoSoundPortal) return false;
    const std::uint16_t pIdx = static_cast<std::uint16_t>(totalPortals);

    // If a dynamic portal already connects this pair, refresh it instead of doubling edges
    if (p.nodeA < sf.dynamicHead.size()) {
        for (std::uint16_t he = sf.dynamicHead[p.nodeA]; he != kNoSoundPortal;
             he = sf.dynamicNext[he]) {
            if (sf.dynamicTo[he] != p.nodeB) continue;
            const std::uint16_t ei = sf.dynamicPortalIdx[he];
            if (ei >= sf.portals.size() &&
                ei - sf.portals.size() < sf.dynamicCount) {
                SoundPortal& prev = sf.dynamicPortals[ei - sf.portals.size()];
                if (prev.doorIdx == p.doorIdx) {
                    prev.openRatio = std::max(prev.openRatio, p.openRatio);
                    prev.areaM2 = std::max(prev.areaM2, p.areaM2);
                    return true;
                }
            }
        }
    }

    const std::uint32_t dynIdx = sf.dynamicCount++;
    sf.dynamicPortals[dynIdx] = p;
    const std::uint16_t he0 = static_cast<std::uint16_t>(dynIdx * 2u);
    const std::uint16_t he1 = static_cast<std::uint16_t>(dynIdx * 2u + 1u);
    sf.dynamicTo[he0] = p.nodeB;
    sf.dynamicPortalIdx[he0] = pIdx;
    sf.dynamicNext[he0] = sf.dynamicHead[p.nodeA];
    sf.dynamicHead[p.nodeA] = he0;

    sf.dynamicTo[he1] = p.nodeA;
    sf.dynamicPortalIdx[he1] = pIdx;
    sf.dynamicNext[he1] = sf.dynamicHead[p.nodeB];
    sf.dynamicHead[p.nodeB] = he1;
    return true;
}

float quantile(std::vector<float>& v, float q) {
    if (v.empty()) return 0.0f;
    const std::size_t k = static_cast<std::size_t>(q * static_cast<float>(v.size() - 1u));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}

void report_node_tails(const SoundField& sf, std::uint32_t orphans, float bakeMs) {
    const NodeAcoustics& a = sf.acoustics;
    std::vector<float> v[2], alpha[2], open[2];
    for (std::size_t i = 0; i < sf.nodes.size() && i < a.airM3.size(); ++i) {
        const int k = sf.nodes[i].roomId != kNoRoom ? 0 : 1;
        const float bound = a.wallM2[i] + a.openM2[i];
        v[k].push_back(a.airM3[i]);
        alpha[k].push_back(a.wallM2[i] > 0.0f ? a.wallAbsorbM2[i] / a.wallM2[i] : 0.0f);
        open[k].push_back(bound > 0.0f ? a.openM2[i] / bound : 0.0f);
    }
    const std::size_t rooms = v[0].size(), others = v[1].size();
    std::fprintf(stderr,
                 "[хвост] узлов %zu; комнат %zu: V %.0f м³, α стен %.3f, доля проёмов "
                 "%.2f / %.2f (50/90 %%); прочих %zu: V %.0f м³, α стен %.3f, доля проёмов "
                 "%.2f; воздух без узла %u клеток; %.1f мс\n",
                 sf.nodes.size(), rooms, quantile(v[0], 0.5f), quantile(alpha[0], 0.5f),
                 quantile(open[0], 0.5f), quantile(open[0], 0.9f), others,
                 quantile(v[1], 0.5f), quantile(alpha[1], 0.5f), quantile(open[1], 0.5f),
                 orphans, bakeMs);
}

} // namespace

SoundField::SoundField() = default;
SoundField::~SoundField() = default;
SoundField::SoundField(SoundField&&) noexcept = default;
SoundField& SoundField::operator=(SoundField&&) noexcept = default;

std::size_t SoundField::bytes() const noexcept {
    return cellNode.capacity() * sizeof(std::uint16_t) +
           nodes.capacity() * sizeof(SoundNode) +
           portals.capacity() * sizeof(SoundPortal) +
           edgeOffset.capacity() * sizeof(std::uint32_t) +
           edges.capacity() * sizeof(SoundEdge) +
           doorPortalOffset.capacity() * sizeof(std::uint32_t) +
           doorPortalIndices.capacity() * sizeof(std::uint16_t) +
           binPortalOffset.capacity() * sizeof(std::uint32_t) +
           binPortalIndices.capacity() * sizeof(std::uint16_t) +
           dynamicPortals.capacity() * sizeof(SoundPortal) +
           dynamicHead.capacity() * sizeof(std::uint16_t) +
           dynamicTo.capacity() * sizeof(std::uint16_t) +
           dynamicPortalIdx.capacity() * sizeof(std::uint16_t) +
           dynamicNext.capacity() * sizeof(std::uint16_t) +
           acoustics.bytes() + (cache ? cache->bytes() : 0u);
}

float sound_free_range_m(float sourceDb) noexcept {
    if (!(sourceDb > kHearingFloorDb)) return 0.0f;
    return std::pow(10.0f, (sourceDb - kHearingFloorDb) / 20.0f);
}

float sound_band_db(const SoundEval& ev, float freqHz) noexcept {
    const float air = ev.airPath ? air_path_db(ev, freqHz) : kNoPathDb;
    const float wall = ev.wallPath ? wall_path_db(ev, freqHz, wall_loss_db(ev.wall, freqHz)) : kNoPathDb;
    return sum_db(air, wall);
}

static SoundMassRay sound_trace_mass(const MacroGrid& grid,
                                     const SubField<CellType>* subMat,
                                     const vec3& from, const vec3& to,
                                     float stopDb, float lowHz) noexcept {
    SoundMassRay res{};
    res.reached = 1;
    if (!std::isfinite(from.x) || !std::isfinite(from.y) ||
        !std::isfinite(from.z) || !std::isfinite(to.x) ||
        !std::isfinite(to.y) || !std::isfinite(to.z))
        return res;
    const vec3 d = wrap_delta3(from, to, kWorldExtent);
    const float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    res.directDistM = std::isfinite(dist) ? dist : 0.0f;
    res.wall.flightS = res.directDistM / kSoundSpeedMS;
    if (grid.masks().size() != kMacroCells || grid.types().size() != kMacroCells)
        return res;
    if (!(dist >= 1.0e-4f) || !std::isfinite(dist)) return res;
    res.wall.flightS = 0.0f;

    auto split_sub = [](int v, int& c, int& s) noexcept {
        c = v >= 0 ? v / kSubDim : (v - (kSubDim - 1)) / kSubDim;
        s = v - c * kSubDim;
    };
    const auto& masks = grid.masks();
    const auto& types = grid.types();
    auto sample_mat = [&](const ivec3& sv, std::size_t& cachedCi,
                          const CellType*& cachedPage, CellType& cachedCellMat,
                          const SubMask*& cachedMask) noexcept -> CellType {
        int cx = 0, cy = 0, cz = 0, sx = 0, sy = 0, sz = 0;
        split_sub(sv.x, cx, sx);
        split_sub(sv.y, cy, sy);
        split_sub(sv.z, cz, sz);
        const std::size_t ci =
            macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
        if (ci != cachedCi) {
            cachedCi = ci;
            cachedMask = &masks[ci];
            cachedCellMat = types[ci];
            cachedPage = subMat != nullptr ? subMat->page(ci) : nullptr;
        }
        const int bit = sub_bit(sx, sy, sz);
        if (cachedPage != nullptr) {
            const CellType m = cachedPage[bit];
            if (m == kCellAir && cachedMask->test(bit))
                return CellType{1}; // concrete fallback for untyped solid test bits
            return m;
        }
        if (cachedMask->test(bit))
            return cachedCellMat != kCellAir ? cachedCellMat : CellType{1};
        if (cachedCellMat != kCellAir &&
            material_phase(cachedCellMat) != MatPhase::Solid)
            return cachedCellMat;
        return kCellAir;
    };

    ivec3 sv{static_cast<int>(std::floor(from.x / kVoxelSize)),
             static_cast<int>(std::floor(from.y / kVoxelSize)),
             static_cast<int>(std::floor(from.z / kVoxelSize))};

    std::size_t cachedCi = ~std::size_t{0};
    const CellType* cachedPage = nullptr;
    CellType cachedCellMat = kCellAir;
    const SubMask* cachedMask = nullptr;

    const CellType startMat =
        sample_mat(sv, cachedCi, cachedPage, cachedCellMat, cachedMask);
    const bool startLiquid =
        startMat != kCellAir && material_phase(startMat) == MatPhase::Liquid;

    int stepDir[3] = {0, 0, 0};
    float tMax[3] = {3.0e30f, 3.0e30f, 3.0e30f};
    float tDelta[3] = {3.0e30f, 3.0e30f, 3.0e30f};
    const float dv[3] = {d.x, d.y, d.z};
    const float av[3] = {from.x, from.y, from.z};
    const int sv0[3] = {sv.x, sv.y, sv.z};

    for (int i = 0; i < 3; ++i) {
        if (!(std::fabs(dv[i]) > 1.0e-9f)) continue;
        const int s = dv[i] > 0.0f ? 1 : -1;
        stepDir[i] = s;
        const float boundary =
            static_cast<float>(s > 0 ? sv0[i] + 1 : sv0[i]) * kVoxelSize;
        tMax[i] = (boundary - av[i]) / dv[i];
        tDelta[i] = kVoxelSize / std::fabs(dv[i]);
    }

    float tPrev = 0.0f;
    CellType curMat = startMat;
    bool prevLiquid = startLiquid;
    const int guard = static_cast<int>(dist / kVoxelSize) * 3 + 8;

    SoundWall& wall = res.wall;
    const float lgLowHz = std::log10(lowHz);
    SoundWallRun run{};
    float runMatKgM2 = 0.0f;
    CellType alt = kCellAir;
    float altKgM2 = 0.0f;
    float runStopM = 0.0f;
    float closedFloorDb = 0.0f;
    float matterM = 0.0f;
    bool stopped = false;
    auto below_floor = [&]() noexcept {
        return closedFloorDb + limp_loss_db(lowHz, wall.limpKgM2) >= stopDb;
    };
    auto close_run = [&]() noexcept {
        if (!(run.thicknessM > 0.0f)) return false;
        if (wall.runs < kSoundWallRunsCap) {
            wall.run[wall.runs++] = run;
            closedFloorDb += run_floor_db(run, lowHz);
        } else {
            SoundWallRun& last = wall.run[kSoundWallRunsCap - 1u];
            closedFloorDb -= run_floor_db(last, lowHz);
            last.sigmaKgM2 += run.sigmaKgM2;
            last.thicknessM += run.thicknessM;
            closedFloorDb += run_floor_db(last, lowHz);
        }
        run = SoundWallRun{};
        return below_floor();
    };

    for (int step = 0; step < guard; ++step) {
        int ax = 0;
        float tNext = tMax[0];
        if (tMax[1] < tNext) {
            tNext = tMax[1];
            ax = 1;
        }
        if (tMax[2] < tNext) {
            tNext = tMax[2];
            ax = 2;
        }

        const float tSegEnd = tNext < 1.0f ? tNext : 1.0f;
        const float ds = (tSegEnd - tPrev) * dist;

        if (ds > 0.0f && curMat != kCellAir) {
            wall.flightS += ds / kMatSoundMps[curMat];
            matterM += ds;
            const MatPhase phase = material_phase(curMat);
            const bool curLiquid = phase == MatPhase::Liquid;
            if (curLiquid != prevLiquid) {
                wall.limpKgM2 += kAcousticLiquidIfaceKgM2;
                res.surfaceMassKgM2 += kAcousticLiquidIfaceKgM2;
                res.hitLiquidBoundary = 1;
            }
            prevLiquid = curLiquid;
            if (phase == MatPhase::Solid) {
                const float kg = ds * kMatDensity[curMat];
                res.surfaceMassKgM2 += kg;
                res.solidMetres += ds;
                bool restop = false;
                if (!(run.thicknessM > 0.0f)) {
                    run.mat = curMat;
                    runMatKgM2 = 0.0f;
                    alt = kCellAir;
                    altKgM2 = 0.0f;
                    restop = true;
                }
                run.sigmaKgM2 += kg;
                run.thicknessM += ds;
                if (curMat == run.mat) {
                    runMatKgM2 += kg;
                } else if (curMat == alt) {
                    altKgM2 += kg;
                } else {
                    alt = curMat;
                    altKgM2 = kg;
                }
                if (altKgM2 > runMatKgM2) {
                    std::swap(run.mat, alt);
                    std::swap(runMatKgM2, altKgM2);
                    restop = true;
                }
                if (restop)
                    runStopM = run_stop_metres(
                        run.mat, lowHz, lgLowHz,
                        stopDb - closedFloorDb - limp_loss_db(lowHz, wall.limpKgM2));
                if (run.thicknessM >= runStopM) {
                    stopped = true;
                    break;
                }
            } else {
                if (close_run()) {
                    stopped = true;
                    break;
                }
                if (curLiquid) {
                    const float kg = ds * kMatDensity[curMat] * (startLiquid ? 0.05f : 1.0f);
                    wall.limpKgM2 += kg;
                    res.surfaceMassKgM2 += kg;
                    res.solidMetres += ds;
                    if (below_floor()) {
                        stopped = true;
                        break;
                    }
                }
            }
        } else if (curMat == kCellAir) {
            if (ds > 0.0f && close_run()) {
                stopped = true;
                break;
            }
            if (prevLiquid) {
                wall.limpKgM2 += kAcousticLiquidIfaceKgM2;
                res.surfaceMassKgM2 += kAcousticLiquidIfaceKgM2;
                res.hitLiquidBoundary = 1;
                prevLiquid = false;
                if (below_floor()) {
                    stopped = true;
                    break;
                }
            }
        }

        ++res.voxels;
        if (tNext >= 1.0f) break;
        tPrev = tNext;
        tMax[ax] += tDelta[ax];
        if (ax == 0) sv.x += stepDir[0];
        else if (ax == 1) sv.y += stepDir[1];
        else sv.z += stepDir[2];

        curMat = sample_mat(sv, cachedCi, cachedPage, cachedCellMat, cachedMask);
    }
    if (stopped || close_run()) {
        res.reached = 0;
        return res;
    }
    wall.flightS += std::max(0.0f, dist - matterM) / kSoundSpeedMS;
    wall.bodyLossDb = wall_loss_db(wall, kBodyBandHz);
    return res;
}

void bake_sound_field(const FloorRooms& fr, const ClearanceField& clear,
                      const MacroGrid& grid, const MaskGroup* doors,
                      std::size_t doorCount, SoundField& out,
                      const SubField<CellType>* subMat,
                      const std::atomic<bool>* cancel) {
    const auto stop = [&]() {
        if (cancel == nullptr || !cancel->load(std::memory_order_relaxed)) return false;
        out.nodes.clear();
        out.cellNode.clear();
        return true;
    };
    out.nodes.clear();
    out.portals.clear();
    out.edgeOffset.clear();
    out.edges.clear();
    out.doorPortalOffset.clear();
    out.doorPortalIndices.clear();
    out.binPortalOffset.clear();
    out.binPortalIndices.clear();
    out.dynamicCount = 0;
    out.dynamicOverflow = 0;
    out.acoustics = NodeAcoustics{};
    ++out.epoch;

    if (!clear.built() || grid.masks().size() != kMacroCells) {
        out.cellNode.clear();
        return;
    }

    out.cellNode.assign(kMacroCells, kNoSoundNode);
    std::vector<std::uint32_t> cellDoor(kMacroCells, kNoSoundDoor);
    std::vector<SubMask> cellDoorAllow;
    if (doors != nullptr && doorCount > 0u) {
        cellDoorAllow.resize(doorCount);
        for (std::size_t di = 0; di < doorCount; ++di) {
            SubMask combined;
            for (const MaskCell& mc : doors[di].cells) {
                if (mc.ci < kMacroCells)
                    cellDoor[mc.ci] = static_cast<std::uint32_t>(di);
                for (std::size_t w = 0; w < kSubMaskWords; ++w)
                    combined.words[w] |= mc.allow.words[w];
            }
            cellDoorAllow[di] = combined;
        }
    }

    const std::size_t zRooms = fr.size();
    const std::size_t roomCap =
        zRooms < kMaxSoundNodes ? zRooms : static_cast<std::size_t>(kMaxSoundNodes);
    out.nodes.resize(roomCap);
    for (std::size_t r = 0; r < roomCap; ++r)
        out.nodes[r].roomId = static_cast<RoomId>(r + 1u);

    const auto& masks = grid.masks();
    const bool hasRooms = fr.roomAt.size() == kMacroCells && roomCap > 0u;
    if (hasRooms) {
        for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
            const RoomId rid = fr.roomAt[ci];
            if (rid == kNoRoom || rid > roomCap) continue;
            if (cellDoor[ci] != kNoSoundDoor) continue;
            if (masks[ci].full()) continue;
            out.cellNode[ci] = static_cast<std::uint16_t>(rid - 1u);
        }
    }

    std::vector<std::uint16_t> doorNodeOf;
    if (doors != nullptr && doorCount > 0u) {
        doorNodeOf.assign(doorCount, kNoSoundNode);
        for (std::size_t di = 0; di < doorCount; ++di) {
            if (out.nodes.size() >= kMaxSoundNodes) break;
            const std::uint16_t nid = static_cast<std::uint16_t>(out.nodes.size());
            SoundNode sn{};
            sn.centroid = wrap_vec3(doors[di].centre);
            sn.roomId = kNoRoom;
            out.nodes.push_back(sn);
            doorNodeOf[di] = nid;
            for (const MaskCell& mc : doors[di].cells)
                if (mc.ci < kMacroCells) out.cellNode[mc.ci] = nid;
        }
    }

    if (stop()) return;
    // 8^3 bin connected components for kNoRoom corridors/shafts
    constexpr int kBinEdge = kRoomBinEdge;
    constexpr int kBinDim = kRoomBinDim;
    constexpr int kBinCells = kBinEdge * kBinEdge * kBinEdge;
    std::uint16_t bfsQ[kBinCells]{};
    for (int bz = 0; bz < kBinDim && out.nodes.size() < kMaxSoundNodes; ++bz) {
        for (int by = 0; by < kBinDim && out.nodes.size() < kMaxSoundNodes; ++by) {
            for (int bx = 0; bx < kBinDim && out.nodes.size() < kMaxSoundNodes; ++bx) {
                const int ox = bx << kRoomBinShift;
                const int oy = by << kRoomBinShift;
                const int oz = bz << kRoomBinShift;
                for (int lz = 0; lz < kBinEdge && out.nodes.size() < kMaxSoundNodes; ++lz) {
                    for (int ly = 0; ly < kBinEdge && out.nodes.size() < kMaxSoundNodes; ++ly) {
                        for (int lx = 0; lx < kBinEdge && out.nodes.size() < kMaxSoundNodes; ++lx) {
                            const int x = ox + lx;
                            const int y = oy + ly;
                            const int z = oz + lz;
                            const std::size_t seedCi = macro_index(x, y, z);
                            if (out.cellNode[seedCi] != kNoSoundNode || masks[seedCi].full())
                                continue;

                            const std::uint16_t nid =
                                static_cast<std::uint16_t>(out.nodes.size());
                            out.nodes.push_back(SoundNode{});
                            out.cellNode[seedCi] = nid;

                            std::size_t head = 0;
                            std::size_t tail = 0;
                            bfsQ[tail++] = static_cast<std::uint16_t>(
                                (lz * kBinEdge + ly) * kBinEdge + lx);
                            while (head < tail) {
                                const std::uint16_t packed = bfsQ[head++];
                                const int ulx = packed & 7;
                                const int uly = (packed >> 3) & 7;
                                const int ulz = (packed >> 6) & 7;
                                const int ux = ox + ulx;
                                const int uy = oy + uly;
                                const int uz = oz + ulz;
                                for (int d = 0; d < 6; ++d) {
                                    const int nlx = ulx + nav::kNavDir[d][0];
                                    const int nly = uly + nav::kNavDir[d][1];
                                    const int nlz = ulz + nav::kNavDir[d][2];
                                    if (nlx < 0 || nlx >= kBinEdge ||
                                        nly < 0 || nly >= kBinEdge ||
                                        nlz < 0 || nlz >= kBinEdge)
                                        continue;
                                    const std::size_t nci =
                                        macro_index(ox + nlx, oy + nly, oz + nlz);
                                    if (out.cellNode[nci] != kNoSoundNode ||
                                        masks[nci].full())
                                        continue;
                                    if (clear.at(ux, uy, uz, d) < kAcousticClearanceSub)
                                        continue;
                                    out.cellNode[nci] = nid;
                                    bfsQ[tail++] = static_cast<std::uint16_t>(
                                        (nlz * kBinEdge + nly) * kBinEdge + nlx);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    const std::size_t N = out.nodes.size();
    {
        std::vector<vec3> refPos(N);
        std::vector<vec3> sumDelta(N);
        std::vector<std::uint32_t> counts(N, 0u);
        for (int z = 0; z < kMacroDim; ++z) {
            for (int y = 0; y < kMacroDim; ++y) {
                for (int x = 0; x < kMacroDim; ++x) {
                    const std::uint16_t nid = out.cellNode[macro_index(x, y, z)];
                    if (nid == kNoSoundNode) continue;
                    const vec3 c = cell_center(x, y, z);
                    if (counts[nid] == 0u) {
                        refPos[nid] = c;
                        counts[nid] = 1u;
                    } else {
                        const vec3 d = wrap_delta3(refPos[nid], c, kWorldExtent);
                        sumDelta[nid].x += d.x;
                        sumDelta[nid].y += d.y;
                        sumDelta[nid].z += d.z;
                        ++counts[nid];
                    }
                }
            }
        }
        for (std::size_t i = 0; i < N; ++i) {
            if (counts[i] == 0u) continue;
            const float inv = 1.0f / static_cast<float>(counts[i]);
            out.nodes[i].centroid = wrap_vec3(vec3{
                refPos[i].x + sumDelta[i].x * inv,
                refPos[i].y + sumDelta[i].y * inv,
                refPos[i].z + sumDelta[i].z * inv});
        }
        if (doors != nullptr) {
            for (std::size_t di = 0; di < doorNodeOf.size(); ++di) {
                if (doorNodeOf[di] != kNoSoundNode)
                    out.nodes[doorNodeOf[di]].centroid =
                        wrap_vec3(doors[di].centre);
            }
        }
    }

    struct RawPortal {
        std::uint16_t nA;
        std::uint16_t nB;
        std::uint32_t doorIdx;
        std::uint32_t cellA;
        std::uint32_t cellB;
        std::uint8_t axis;
        vec3 pos;
        float areaM2;
    };
    std::vector<RawPortal> raw;
    raw.reserve(1u << 14);

    std::vector<float> doorOpenCache;
    if (doors != nullptr && doorCount > 0u) {
        doorOpenCache.resize(doorCount);
        for (std::size_t di = 0; di < doorCount; ++di)
            doorOpenCache[di] = door_open_ratio(grid, subMat, doors[di]);
    }

    const auto door_mask_for_cell = [&](std::uint32_t ci,
                                        std::uint32_t di) -> const SubMask* {
        if (doors == nullptr || di >= doorCount) return nullptr;
        for (const MaskCell& mc : doors[di].cells)
            if (mc.ci == ci) return &mc.allow;
        return nullptr;
    };

    for (int z = 0; z < kMacroDim; ++z) {
        if (stop()) return;
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(x, y, z));
                const std::uint16_t nA = out.cellNode[ci];
                if (nA == kNoSoundNode) continue;
                for (int axis = 0; axis < 3; ++axis) {
                    const int nx = axis == 0 ? wrap_macro(x + 1) : x;
                    const int ny = axis == 1 ? wrap_macro(y + 1) : y;
                    const int nz = axis == 2 ? wrap_macro(z + 1) : z;
                    const std::uint32_t nci =
                        static_cast<std::uint32_t>(macro_index(nx, ny, nz));
                    const std::uint16_t nB = out.cellNode[nci];
                    if (nB == kNoSoundNode || nB == nA) continue;

                    const std::uint32_t dA = cellDoor[ci];
                    const std::uint32_t dB = cellDoor[nci];
                    const std::uint32_t dIdx =
                        dA != kNoSoundDoor ? dA : dB;

                    int openLanes = 0;
                    if (dIdx == kNoSoundDoor) {
                        if (clear.at(x, y, z, 2 * axis + 1) < kAcousticClearanceSub)
                            continue;
                        openLanes = face_open_lanes(masks[ci], masks[nci], axis);
                    } else {
                        const SubMask* cutA =
                            dA != kNoSoundDoor ? door_mask_for_cell(ci, dA) : nullptr;
                        const SubMask* cutB =
                            dB != kNoSoundDoor ? door_mask_for_cell(nci, dB) : nullptr;
                        const SubMask mA =
                            cutA ? subtract_mask(masks[ci], *cutA) : masks[ci];
                        const SubMask mB =
                            cutB ? subtract_mask(masks[nci], *cutB) : masks[nci];
                        if (face_clearance(mA, mB, axis) < kAcousticClearanceSub)
                            continue;
                        openLanes = face_open_lanes(mA, mB, axis);
                    }
                    if (openLanes <= 0) continue;

                    const vec3 fc{
                        (static_cast<float>(x) + (axis == 0 ? 1.0f : 0.5f)) * kCellSize,
                        (static_cast<float>(y) + (axis == 1 ? 1.0f : 0.5f)) * kCellSize,
                        (static_cast<float>(z) + (axis == 2 ? 1.0f : 0.5f)) * kCellSize};
                    RawPortal rp{};
                    if (nA < nB) {
                        rp.nA = nA;
                        rp.nB = nB;
                        rp.cellA = ci;
                        rp.cellB = nci;
                    } else {
                        rp.nA = nB;
                        rp.nB = nA;
                        rp.cellA = nci;
                        rp.cellB = ci;
                    }
                    rp.doorIdx = dIdx;
                    rp.axis = static_cast<std::uint8_t>(axis);
                    rp.pos = wrap_vec3(fc);
                    rp.areaM2 = static_cast<float>(openLanes) * kSubFaceAreaM2;
                    raw.push_back(rp);
                }
            }
        }
    }

    if (stop()) return;
    std::sort(raw.begin(), raw.end(),
              [](const RawPortal& a, const RawPortal& b) {
                  if (a.nA != b.nA) return a.nA < b.nA;
                  if (a.nB != b.nB) return a.nB < b.nB;
                  return a.doorIdx < b.doorIdx;
              });

    out.portals.reserve(std::min<std::size_t>(raw.size(), kNoSoundPortal));
    for (std::size_t i = 0; i < raw.size();) {
        std::size_t j = i + 1u;
        while (j < raw.size() && raw[j].nA == raw[i].nA &&
               raw[j].nB == raw[i].nB && raw[j].doorIdx == raw[i].doorIdx) {
            ++j;
        }
        if (out.portals.size() >= kNoSoundPortal) break;

        SoundPortal p{};
        p.nodeA = raw[i].nA;
        p.nodeB = raw[i].nB;
        p.doorIdx = raw[i].doorIdx;
        p.cellA = raw[i].cellA;
        p.cellB = raw[i].cellB;
        p.axis = raw[i].axis;
        if (p.doorIdx != kNoSoundDoor && doors != nullptr &&
            p.doorIdx < doorCount) {
            p.centre = wrap_vec3(doors[p.doorIdx].centre);
            p.halfExtent = vec3{0.0f, 0.0f, 0.0f};
            p.openRatio = doorOpenCache[p.doorIdx];
            float maxFace = 0.0f;
            for (std::size_t k = i; k < j; ++k) maxFace += raw[k].areaM2;
            p.areaM2 = maxFace;
        } else {
            const vec3 ref = raw[i].pos;
            vec3 minD{0.0f, 0.0f, 0.0f};
            vec3 maxD{0.0f, 0.0f, 0.0f};
            float sumArea = 0.0f;
            for (std::size_t k = i; k < j; ++k) {
                const vec3 d = wrap_delta3(ref, raw[k].pos, kWorldExtent);
                minD.x = std::min(minD.x, d.x);
                minD.y = std::min(minD.y, d.y);
                minD.z = std::min(minD.z, d.z);
                maxD.x = std::max(maxD.x, d.x);
                maxD.y = std::max(maxD.y, d.y);
                maxD.z = std::max(maxD.z, d.z);
                sumArea += raw[k].areaM2;
            }
            const vec3 midD{0.5f * (minD.x + maxD.x), 0.5f * (minD.y + maxD.y),
                            0.5f * (minD.z + maxD.z)};
            p.centre = wrap_vec3(
                vec3{ref.x + midD.x, ref.y + midD.y, ref.z + midD.z});
            p.halfExtent = vec3{0.5f * (maxD.x - minD.x),
                                0.5f * (maxD.y - minD.y),
                                0.5f * (maxD.z - minD.z)};
            p.areaM2 = sumArea;
            p.openRatio = 1.0f;
        }
        out.portals.push_back(p);
        i = j;
    }

    const std::size_t P = out.portals.size();
    out.edgeOffset.assign(N + 1u, 0u);
    for (const SoundPortal& p : out.portals) {
        ++out.edgeOffset[p.nodeA + 1u];
        ++out.edgeOffset[p.nodeB + 1u];
    }
    for (std::size_t i = 1u; i <= N; ++i)
        out.edgeOffset[i] += out.edgeOffset[i - 1u];
    out.edges.resize(out.edgeOffset[N]);
    std::vector<std::uint32_t> cursor(out.edgeOffset.begin(),
                                      out.edgeOffset.end() - 1u);
    for (std::size_t pi = 0; pi < P; ++pi) {
        const SoundPortal& p = out.portals[pi];
        const std::uint16_t pidx = static_cast<std::uint16_t>(pi);
        out.edges[cursor[p.nodeA]++] = SoundEdge{p.nodeB, pidx};
        out.edges[cursor[p.nodeB]++] = SoundEdge{p.nodeA, pidx};
    }

    if (doors != nullptr && doorCount > 0u) {
        const std::size_t D = doorCount;
        out.doorPortalOffset.assign(D + 1u, 0u);
        for (const SoundPortal& p : out.portals)
            if (p.doorIdx < D) ++out.doorPortalOffset[p.doorIdx + 1u];
        for (std::size_t di = 1u; di <= D; ++di)
            out.doorPortalOffset[di] += out.doorPortalOffset[di - 1u];
        out.doorPortalIndices.resize(out.doorPortalOffset[D]);
        std::vector<std::uint32_t> dc(out.doorPortalOffset.begin(),
                                      out.doorPortalOffset.end() - 1u);
        for (std::size_t pi = 0; pi < P; ++pi) {
            const std::uint32_t di = out.portals[pi].doorIdx;
            if (di < D)
                out.doorPortalIndices[dc[di]++] = static_cast<std::uint16_t>(pi);
        }
    }

    // Index portals by 8^3 bin of cellA and cellB for O(1) dirty-cell lookup
    out.binPortalOffset.assign(kRoomBinCount + 1u, 0u);
    for (const SoundPortal& p : out.portals) {
        int x = 0, y = 0, z = 0;
        cell_coords(p.cellA, x, y, z);
        const std::size_t bA =
            room_bin_index(x >> kRoomBinShift, y >> kRoomBinShift, z >> kRoomBinShift);
        ++out.binPortalOffset[bA + 1u];
        cell_coords(p.cellB, x, y, z);
        const std::size_t bB =
            room_bin_index(x >> kRoomBinShift, y >> kRoomBinShift, z >> kRoomBinShift);
        if (bB != bA) ++out.binPortalOffset[bB + 1u];
    }
    for (std::size_t b = 1u; b <= kRoomBinCount; ++b)
        out.binPortalOffset[b] += out.binPortalOffset[b - 1u];
    out.binPortalIndices.resize(out.binPortalOffset[kRoomBinCount]);
    {
        std::vector<std::uint32_t> bc(out.binPortalOffset.begin(),
                                      out.binPortalOffset.end() - 1u);
        for (std::size_t pi = 0; pi < P; ++pi) {
            const SoundPortal& p = out.portals[pi];
            int x = 0, y = 0, z = 0;
            cell_coords(p.cellA, x, y, z);
            const std::size_t bA = room_bin_index(
                x >> kRoomBinShift, y >> kRoomBinShift, z >> kRoomBinShift);
            out.binPortalIndices[bc[bA]++] = static_cast<std::uint16_t>(pi);
            cell_coords(p.cellB, x, y, z);
            const std::size_t bB = room_bin_index(
                x >> kRoomBinShift, y >> kRoomBinShift, z >> kRoomBinShift);
            if (bB != bA)
                out.binPortalIndices[bc[bB]++] = static_cast<std::uint16_t>(pi);
        }
    }

    out.dynamicPortals.resize(kSoundDynamicPortalCap);
    out.dynamicHead.assign(N, kNoSoundPortal);
    out.dynamicTo.resize(kSoundDynamicPortalCap * 2u);
    out.dynamicPortalIdx.resize(kSoundDynamicPortalCap * 2u);
    out.dynamicNext.resize(kSoundDynamicPortalCap * 2u);

    if (!out.cache) out.cache = std::make_unique<SoundSpreadCache>();
    out.cache->init(N, out.edges.size() + kSoundDynamicPortalCap * 2u);

    if (stop()) return;
    const auto tTail = std::chrono::steady_clock::now();
    bake_node_acoustics(grid, subMat, out.cellNode.data(), N, out.acoustics);
    for (const SoundPortal& p : out.portals) {
        out.acoustics.openM2[p.nodeA] += p.areaM2 * p.openRatio;
        out.acoustics.openM2[p.nodeB] += p.areaM2 * p.openRatio;
    }
    std::uint32_t orphans = 0;
    for (std::size_t ci = 0; ci < kMacroCells; ++ci)
        if (out.cellNode[ci] == kNoSoundNode && !masks[ci].full()) ++orphans;
    report_node_tails(out, orphans, std::chrono::duration<float, std::milli>(
                               std::chrono::steady_clock::now() - tTail)
                               .count());
}

std::size_t sound_field_sync_doors(SoundField& sf, const MacroGrid& grid,
                                   const SubField<CellType>* subMat,
                                   const MaskGroup* doors,
                                   std::size_t doorCount) {
    if (!sf.built() || doors == nullptr || doorCount == 0u ||
        sf.doorPortalOffset.empty())
        return 0;
    const std::size_t D =
        std::min(doorCount, sf.doorPortalOffset.size() - 1u);
    std::size_t changed = 0;
    for (std::size_t di = 0; di < D; ++di) {
        const std::uint32_t b0 = sf.doorPortalOffset[di];
        const std::uint32_t b1 = sf.doorPortalOffset[di + 1u];
        if (b0 == b1) continue;
        const float ratio = door_open_ratio(grid, subMat, doors[di]);
        for (std::uint32_t k = b0; k < b1; ++k) {
            SoundPortal& p = sf.portals[sf.doorPortalIndices[k]];
            if (std::fabs(p.openRatio - ratio) > 1.0e-3f) {
                p.openRatio = ratio;
                ++changed;
            }
        }
    }
    if (changed > 0u) ++sf.epoch;
    return changed;
}

std::size_t sound_field_patch_cells(SoundField& sf, const MacroGrid& grid,
                                    const ClearanceField& clear,
                                    const std::uint32_t* cells, std::size_t n,
                                    const MaskGroup* doors,
                                    std::size_t doorCount,
                                    const SubField<CellType>* subMat) {
    if (!sf.built() || !clear.built() || cells == nullptr || n == 0u)
        return 0;

    std::size_t changed = 0;
    const auto& masks = grid.masks();

    // Multi-cell carve tunnels resolve in at most 2 neighbor passes without heap allocs
    for (int pass = 0; pass < 2; ++pass) {
        bool anyAdopted = false;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint32_t ci = cells[i];
            if (ci >= kMacroCells) continue;
            if (sf.cellNode[ci] != kNoSoundNode || masks[ci].full()) continue;
            int x = 0, y = 0, z = 0;
            cell_coords(ci, x, y, z);
            for (int d = 0; d < 6; ++d) {
                if (clear.at(x, y, z, d) < kAcousticClearanceSub) continue;
                const int nx = wrap_macro(x + nav::kNavDir[d][0]);
                const int ny = wrap_macro(y + nav::kNavDir[d][1]);
                const int nz = wrap_macro(z + nav::kNavDir[d][2]);
                const std::uint16_t nb = sf.cellNode[macro_index(nx, ny, nz)];
                if (nb != kNoSoundNode) {
                    sf.cellNode[ci] = nb;
                    anyAdopted = true;
                    ++changed;
                    break;
                }
            }
        }
        if (!anyAdopted) break;
    }

    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        int x = 0, y = 0, z = 0;
        cell_coords(ci, x, y, z);

        if (sf.binPortalOffset.size() == kRoomBinCount + 1u) {
            const std::size_t bin = room_bin_index(
                x >> kRoomBinShift, y >> kRoomBinShift, z >> kRoomBinShift);
            const std::uint32_t p0 = sf.binPortalOffset[bin];
            const std::uint32_t p1 = sf.binPortalOffset[bin + 1u];
            for (std::uint32_t k = p0; k < p1; ++k) {
                SoundPortal& p = sf.portals[sf.binPortalIndices[k]];
                if (p.cellA != ci && p.cellB != ci) continue;
                float nextRatio = p.openRatio;
                if (p.doorIdx != kNoSoundDoor && doors != nullptr &&
                    p.doorIdx < doorCount) {
                    nextRatio =
                        door_open_ratio(grid, subMat, doors[p.doorIdx]);
                } else {
                    const int lanes =
                        face_open_lanes(masks[p.cellA], masks[p.cellB], p.axis);
                    nextRatio = lanes > 0 ? 1.0f : 0.0f;
                }
                if (std::fabs(p.openRatio - nextRatio) > 1.0e-3f) {
                    p.openRatio = nextRatio;
                    ++changed;
                }
            }
        }

        const std::uint16_t nA = sf.cellNode[ci];
        if (nA == kNoSoundNode) continue;
        for (int d = 0; d < 6; ++d) {
            if (clear.at(x, y, z, d) < kAcousticClearanceSub) continue;
            const int nx = wrap_macro(x + nav::kNavDir[d][0]);
            const int ny = wrap_macro(y + nav::kNavDir[d][1]);
            const int nz = wrap_macro(z + nav::kNavDir[d][2]);
            const std::uint32_t nci =
                static_cast<std::uint32_t>(macro_index(nx, ny, nz));
            const std::uint16_t nB = sf.cellNode[nci];
            if (nB == kNoSoundNode || nB == nA) continue;

            const std::uint16_t lo = nA < nB ? nA : nB;
            const std::uint16_t hi = nA < nB ? nB : nA;
            bool exists = false;
            if (lo + 1u < sf.edgeOffset.size()) {
                const std::uint32_t e0 = sf.edgeOffset[lo];
                const std::uint32_t e1 = sf.edgeOffset[lo + 1u];
                for (std::uint32_t ei = e0; ei < e1; ++ei) {
                    if (sf.edges[ei].toNode == hi) {
                        SoundPortal& ep = sf.portals[sf.edges[ei].portalIdx];
                        if (ep.doorIdx == kNoSoundDoor && ep.openRatio < 1.0f) {
                            ep.openRatio = 1.0f;
                            ++changed;
                        }
                        exists = true;
                        break;
                    }
                }
            }
            if (exists) continue;

            const int axis = d >> 1;
            const int lanes = face_open_lanes(masks[ci], masks[nci], axis);
            if (lanes <= 0) continue;
            SoundPortal dp{};
            dp.nodeA = lo;
            dp.nodeB = hi;
            dp.cellA = nA < nB ? ci : nci;
            dp.cellB = nA < nB ? nci : ci;
            dp.axis = static_cast<std::uint8_t>(axis);
            dp.centre = wrap_vec3(vec3{
                (static_cast<float>(x) + 0.5f +
                 static_cast<float>(nav::kNavDir[d][0]) * 0.5f) *
                    kCellSize,
                (static_cast<float>(y) + 0.5f +
                 static_cast<float>(nav::kNavDir[d][1]) * 0.5f) *
                    kCellSize,
                (static_cast<float>(z) + 0.5f +
                 static_cast<float>(nav::kNavDir[d][2]) * 0.5f) *
                    kCellSize});
            dp.areaM2 = static_cast<float>(lanes) * kSubFaceAreaM2;
            dp.openRatio = 1.0f;
            if (add_dynamic_portal(sf, dp)) ++changed;
        }
    }

    if (changed > 0u) ++sf.epoch;
    return changed;
}

static std::uint16_t sound_field_node_at(const SoundField& sf, const vec3& pos) {
    if (!sf.built() || !std::isfinite(pos.x) || !std::isfinite(pos.y) ||
        !std::isfinite(pos.z))
        return kNoSoundNode;
    const int cx = cell_of_metres(pos.x);
    const int cy = cell_of_metres(pos.y);
    const int cz = cell_of_metres(pos.z);
    const std::uint16_t direct = sf.cellNode[macro_index(cx, cy, cz)];
    if (direct != kNoSoundNode) return direct;

    std::uint16_t best = kNoSoundNode;
    float bestD2 = kUnreachableDistM;
    for (int d = 0; d < 6; ++d) {
        const int nx = wrap_macro(cx + nav::kNavDir[d][0]);
        const int ny = wrap_macro(cy + nav::kNavDir[d][1]);
        const int nz = wrap_macro(cz + nav::kNavDir[d][2]);
        const std::uint16_t nid = sf.cellNode[macro_index(nx, ny, nz)];
        if (nid == kNoSoundNode) continue;
        const float d2 =
            wrap_dist2(pos, cell_center(nx, ny, nz), kWorldExtent);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = nid;
        }
    }
    return best;
}

namespace {

void add_eval_ns(const SoundField& sf,
                 std::chrono::steady_clock::time_point t0) noexcept {
    sf.stats.evalNs += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - t0)
            .count());
}

SoundEval eval_point_impl(const SoundField* sf, const MacroGrid& grid,
                          const SubField<CellType>* subMat,
                          const vec3& srcPos, const vec3& listenerPos,
                          float sourceDb, float lowHz, float needDb) {
    if (!(sourceDb > 0.0f)) return SoundEval{};
    if (sf != nullptr && sf->built() && sf->cache) {
        const SoundPointSlot& slot = ensure_point_spread(*sf, srcPos, sourceDb);
        return eval_with_spread(*sf, grid, subMat, srcPos, listenerPos, sourceDb, lowHz,
                                needDb, slot.srcNode, slot.table, false);
    }

    SoundEval out{};
    out.sourceDb = sourceDb;
    out.apparentPos = srcPos;
    const vec3 d = wrap_delta3(srcPos, listenerPos, kWorldExtent);
    const float direct = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    out.directDistM = direct;
    out.pathM = direct;
    if (!std::isfinite(direct)) return out;
    trace_wall(out, grid, subMat, srcPos, listenerPos,
               sourceDb - spreading_db(direct) - needDb, lowHz, nullptr,
               sf != nullptr ? &sf->stats : nullptr);
    judge_body(out, srcPos, srcPos);
    return out;
}

SoundEval eval_noise_impl(const SoundField& sf, const MacroGrid& grid,
                          const SubField<CellType>* subMat, const NoiseField& field,
                          std::size_t slot, const vec3& listenerPos, float sourceDb,
                          float lowHz, float needDb, bool memo) {
    const Noise& n = field.slot[slot];
    const vec3 srcPos{n.x, n.y, n.z};
    SoundEval out{};
    if (!sf.built() || !sf.cache) {
        out = eval_point_impl(&sf, grid, subMat, srcPos, listenerPos, sourceDb, lowHz,
                              needDb);
    } else {
        const SoundSpreadSlot& spread = ensure_noise_spread(sf, n, slot, sourceDb);
        out = eval_with_spread(sf, grid, subMat, srcPos, listenerPos, sourceDb, lowHz,
                               needDb, spread.srcNode, spread.table, memo);
    }
    ++sf.stats.evals;
    return out;
}

float noise_age_s(const Noise& n) noexcept {
    return static_cast<float>(n.lifeMs - n.ttlMs) * 0.001f;
}

float listener_db(float levelDb, float hearingMult) noexcept {
    return levelDb + 20.0f * std::log10(hearingMult);
}

} // namespace

SoundEval sound_eval_noise(const SoundField& sf, const MacroGrid& grid,
                           const SubField<CellType>* subMat,
                           const NoiseField& field, std::size_t slot,
                           const vec3& listenerPos, float hearingMult) {
    if (slot >= kNoiseCap) return SoundEval{};
    const Noise& n = field.slot[slot];
    if (n.id == 0u || !(hearingMult > 0.0f) || !(n.levelDb > 0.0f))
        return SoundEval{};
    const auto t0 = std::chrono::steady_clock::now();
    const SoundEval out = eval_noise_impl(sf, grid, subMat, field, slot, listenerPos,
                                          listener_db(n.levelDb, hearingMult), kSoundLowHz,
                                          kHearingFloorDb, false);
    add_eval_ns(sf, t0);
    return out;
}

SoundEval sound_eval_point(const SoundField* sf, const MacroGrid& grid,
                           const SubField<CellType>* subMat,
                           const vec3& srcPos, const vec3& listenerPos,
                           float levelDb, float hearingMult, float lowHz) {
    if (!(hearingMult > 0.0f)) return SoundEval{};
    const auto t0 = std::chrono::steady_clock::now();
    const SoundEval out = eval_point_impl(sf, grid, subMat, srcPos, listenerPos,
                                          listener_db(levelDb, hearingMult), lowHz,
                                          kHearingFloorDb);
    if (sf != nullptr) {
        ++sf->stats.evals;
        add_eval_ns(*sf, t0);
    }
    return out;
}

SoundFieldStats sound_field_stats_take(const SoundField& sf) {
    const SoundFieldStats out = sf.stats;
    sf.stats = SoundFieldStats{};
    return out;
}

const Noise* sound_loudest_heard(const SoundField* sf, const MacroGrid& grid,
                                 const SubField<CellType>* subMat,
                                 const NoiseField& field, LayerId layer,
                                 const vec3& pos, float hearingMult,
                                 std::uint32_t ignoreActor,
                                 SoundEval* outEval) {
    if (outEval) *outEval = SoundEval{};
    if (field.quiet() || !(hearingMult > 0.0f)) return nullptr;
    if (layer > kNoiseLayerMax) return nullptr;
    const std::uint8_t wantLayer = static_cast<std::uint8_t>(layer);
    const float multDb = listener_db(0.0f, hearingMult);

    struct Bound {
        float db;
        std::uint8_t slot;
    };
    Bound bound[kNoiseCap];
    std::size_t nb = 0;
    for (std::size_t i = 0; i < kNoiseCap; ++i) {
        const Noise& s = field.slot[i];
        if (s.id == 0u) continue;
        if (s.layer != wantLayer) continue;
        if (ignoreActor != 0u && s.actor == ignoreActor) continue;
        const float d2 = wrap_dist2(vec3{s.x, s.y, s.z}, pos, kWorldExtent);
        const float reachM = noise_age_s(s) * kMatSoundMpsMax;
        if (d2 > reachM * reachM) continue;
        const float ub = s.levelDb + multDb - 10.0f * std::log10(std::max(d2, 1.0f));
        if (!(ub > kHearingFloorDb)) continue;
        std::size_t k = nb++;
        for (; k > 0 && bound[k - 1].db < ub; --k) bound[k] = bound[k - 1];
        bound[k] = Bound{ub, static_cast<std::uint8_t>(i)};
    }

    const Noise* best = nullptr;
    SoundEval bestEval{};
    const auto t0 = std::chrono::steady_clock::now();
    for (std::size_t k = 0; k < nb; ++k) {
        const float needDb = best ? bestEval.heardDb : kHearingFloorDb;
        if (!(bound[k].db > needDb)) break;
        const std::size_t i = bound[k].slot;
        const Noise& s = field.slot[i];
        const float sourceDb = s.levelDb + multDb;
        const SoundEval ev =
            sf != nullptr
                ? eval_noise_impl(*sf, grid, subMat, field, i, pos, sourceDb, kBodyBandHz,
                                  needDb, true)
                : eval_point_impl(nullptr, grid, subMat, vec3{s.x, s.y, s.z}, pos, sourceDb,
                                  kBodyBandHz, needDb);
        if (!ev.audible || !(ev.heardDb > needDb)) continue;
        if (ev.flightS > noise_age_s(s)) continue;
        best = &s;
        bestEval = ev;
    }
    if (sf != nullptr && nb > 0) add_eval_ns(*sf, t0);
    if (best && outEval) *outEval = bestEval;
    return best;
}

} // namespace giga::game
