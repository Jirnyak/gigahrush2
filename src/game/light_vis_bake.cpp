#include "game/light_vis_bake.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#include "core/jobs.h"
#include "world/los.h"

namespace giga::game {

namespace {

// Та же формула, что wrap_delta в light_grid.comp: оракул обязан мерить мир шейдера
inline float shader_wrap_delta(float a, float b, float L) {
    const float d = b - a;
    return d - L * std::floor((d + L * 0.5f) / L);
}

// (лампа, клетка света, вклад) — сырая пара бейка до транспонирования.
struct LampCellHit {
    std::uint32_t cell;
    std::uint32_t lamp;
    float score;
};

// Скретч лучевого бейка одной лампы; буферы переиспользуются воркером.
struct RayScratch {
    std::vector<std::uint8_t> reached; // бокс клеток светосетки: прямая видимость
    std::vector<std::uint8_t> corner;  // мемо углов: 0 не считан / 1 чист / 2 блок
};

} // namespace

bool light_ray_passes(const MacroGrid& grid, const vec3& from, const vec3& to,
                      float stopShortM) {
    vec3 rd{to.x - from.x, to.y - from.y, to.z - from.z};
    const float len = std::sqrt(rd.x * rd.x + rd.y * rd.y + rd.z * rd.z);
    const float dist = len - stopShortM;
    if (!(len > 1e-6f) || dist <= 1e-6f) return true;
    const vec3 dir{rd.x / len, rd.y / len, rd.z / len};
    const vec3 end{from.x + dir.x * dist, from.y + dir.y * dist,
                   from.z + dir.z * dist};
    const int lampC[3] = {wrap_macro(static_cast<int>(std::floor(from.x / kCellSize))),
                          wrap_macro(static_cast<int>(std::floor(from.y / kCellSize))),
                          wrap_macro(static_cast<int>(std::floor(from.z / kCellSize)))};
    vec3 a = from;
    for (int guard = 0; guard < 64; ++guard) {
        SubRayHit hit;
        if (!sub_march(grid, a, end, hit, RaySees::Matter)) return true;
        const bool ownCell =
            hit.cx == lampC[0] && hit.cy == lampC[1] && hit.cz == lampC[2];
        if (!ownCell &&
            !material_passes_light(grid.cell(hit.cx, hit.cy, hit.cz)))
            return false;
        const vec3 seg{end.x - a.x, end.y - a.y, end.z - a.z};
        const float curLen =
            std::sqrt(seg.x * seg.x + seg.y * seg.y + seg.z * seg.z);
        if (curLen <= 1e-4f) return true;
        const float adv = hit.t + 0.125f / curLen;
        if (adv >= 1.0f) return true;
        a = vec3{a.x + seg.x * adv, a.y + seg.y * adv, a.z + seg.z * adv};
    }
    return true;
}

namespace {

void rays_one_lamp(const MacroGrid& grid, const LightVisLamp& lamp,
                   std::uint32_t lampId, RayScratch& sc,
                   std::vector<LampCellHit>& out,
                   const std::atomic<bool>* cancel = nullptr) {
    const float R = lamp.radiusM;
    if (!(R > 0.0f)) return;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return;

    const int lc[3] = {
        static_cast<int>(std::floor(lamp.pos.x / kLightVisCellM)),
        static_cast<int>(std::floor(lamp.pos.y / kLightVisCellM)),
        static_cast<int>(std::floor(lamp.pos.z / kLightVisCellM))};
    const int br = static_cast<int>(std::ceil(R / kLightVisCellM)) + 1;
    const int side = 2 * br + 1;
    const int cside = side + 1;
    sc.reached.assign(static_cast<std::size_t>(side) * side * side, 0);
    sc.corner.assign(static_cast<std::size_t>(cside) * cside * cside, 0);

    auto cell_index = [side, br](int dx, int dy, int dz) {
        return static_cast<std::size_t>(dx + br) +
               static_cast<std::size_t>(dy + br) * side +
               static_cast<std::size_t>(dz + br) * side * side;
    };
    auto corner_clear = [&](int gx, int gy, int gz) {
        const std::size_t gi = static_cast<std::size_t>(gx) +
                               static_cast<std::size_t>(gy) * cside +
                               static_cast<std::size_t>(gz) * cside * cside;
        if (sc.corner[gi] == 0) {
            const vec3 p{static_cast<float>(lc[0] - br + gx) * kLightVisCellM,
                         static_cast<float>(lc[1] - br + gy) * kLightVisCellM,
                         static_cast<float>(lc[2] - br + gz) * kLightVisCellM};
            sc.corner[gi] =
                light_ray_passes(grid, lamp.pos, p, 0.05f) ? 1 : 2;
        }
        return sc.corner[gi] == 1;
    };

    for (int dz = -br; dz <= br; ++dz) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
            return;
        for (int dy = -br; dy <= br; ++dy)
            for (int dx = -br; dx <= br; ++dx) {
                const int cx = lc[0] + dx, cy = lc[1] + dy, cz = lc[2] + dz;
                if (light_cell_score(lamp.pos, R, cx, cy, cz) > 1.0f)
                    continue;
                const vec3 cpt{(static_cast<float>(cx) + 0.5f) * kLightVisCellM,
                               (static_cast<float>(cy) + 0.5f) * kLightVisCellM,
                               (static_cast<float>(cz) + 0.5f) * kLightVisCellM};
                bool ok = light_ray_passes(grid, lamp.pos, cpt, 0.0f);
                for (int k = 0; k < 8 && !ok; ++k) {
                    ok = corner_clear(dx + br + (k & 1),
                                      dy + br + ((k >> 1) & 1),
                                      dz + br + ((k >> 2) & 1));
                }
                if (ok) sc.reached[cell_index(dx, dy, dz)] = 1;
            }
    }

    for (int dz = -br; dz <= br; ++dz) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
            return;
        for (int dy = -br; dy <= br; ++dy)
            for (int dx = -br; dx <= br; ++dx) {
                const int cx = lc[0] + dx, cy = lc[1] + dy, cz = lc[2] + dz;
                const float s = light_cell_score(lamp.pos, R, cx, cy, cz);
                if (s > 1.0f) continue;
                bool lit = false;
                for (int nz = -1; nz <= 1 && !lit; ++nz)
                    for (int ny = -1; ny <= 1 && !lit; ++ny)
                        for (int nx = -1; nx <= 1 && !lit; ++nx) {
                            const int ax = dx + nx, ay = dy + ny, az = dz + nz;
                            if (ax < -br || ax > br || ay < -br || ay > br ||
                                az < -br || az > br)
                                continue;
                            lit = sc.reached[cell_index(ax, ay, az)] != 0;
                        }
                if (!lit) continue;
                const bool direct = sc.reached[cell_index(dx, dy, dz)] != 0;
                out.push_back(LampCellHit{
                    static_cast<std::uint32_t>(light_vis_index(cx, cy, cz)),
                    direct ? lampId : (lampId | kLampDilatedBit),
                    direct ? s : s + 1.0f});
            }
    }
}

} // namespace

float light_cell_score(const vec3& lampPos, float radiusM, int cx, int cy,
                       int cz) {
    if (!(radiusM > 0.0f)) return 1e30f;
    const float mn[3] = {static_cast<float>(cx) * kLightVisCellM,
                         static_cast<float>(cy) * kLightVisCellM,
                         static_cast<float>(cz) * kLightVisCellM};
    float d2 = 0.0f;
    const float p[3] = {lampPos.x, lampPos.y, lampPos.z};
    for (int a = 0; a < 3; ++a) {
        const float centre = mn[a] + kLightVisCellM * 0.5f;
        const float half = kLightVisCellM * 0.5f;
        float d = shader_wrap_delta(centre, p[a], kWorldExtent);
        d = std::fabs(d) - half;
        if (d > 0.0f) d2 += d * d;
    }
    return d2 / (radiusM * radiusM);
}

namespace {

float point_light_at(const vec3& pos, float R, const vec3& color, float level,
                     const vec3& p, vec3& toL, float& d) {
    // Rec.709 — та же яркость цвета, что в post_pass.frag
    constexpr float kLumaR = 0.2126f, kLumaG = 0.7152f, kLumaB = 0.0722f;
    if (!(R > 0.0f)) return 0.0f;
    toL = vec3{shader_wrap_delta(p.x, pos.x, kWorldExtent),
               shader_wrap_delta(p.y, pos.y, kWorldExtent),
               shader_wrap_delta(p.z, pos.z, kWorldExtent)};
    const float dSq = toL.x * toL.x + toL.y * toL.y + toL.z * toL.z;
    if (dSq >= R * R) return 0.0f;
    d = std::sqrt(dSq);
    const float a = 1.0f - d / R;
    return level * a * a * (kLumaR * color.x + kLumaG * color.y + kLumaB * color.z);
}

} // namespace

float lamp_light_at(const LightVisLamp& l, float level, const vec3& p) {
    vec3 toL;
    float d = 0.0f;
    return point_light_at(l.pos, l.radiusM, l.color, level, p, toL, d);
}

float hand_lamp_light_at(const HandLamp& h, const vec3& p) {
    vec3 toL;
    float d = 0.0f;
    const float part = point_light_at(h.pos, h.radiusM, h.color, h.level, p, toL, d);
    if (!(part > 0.0f) || h.cosOuter <= -1.5f) return part;
    // spot_factor шейдера: внутренний конус на 0,4 пути от внешнего к оси, между ними smoothstep
    const float inv = 1.0f / std::max(d, 1e-3f);
    const float cosA = -(h.dir.x * toL.x + h.dir.y * toL.y + h.dir.z * toL.z) * inv;
    const float cosInner = h.cosOuter + 0.4f * (1.0f - h.cosOuter);
    if (cosInner <= h.cosOuter) return cosA >= h.cosOuter ? part : 0.0f;
    const float t = std::clamp((cosA - h.cosOuter) / (cosInner - h.cosOuter), 0.0f, 1.0f);
    return part * t * t * (3.0f - 2.0f * t);
}

float light_at(const LightVisBake& vis, const LampTable& t, const MacroGrid& grid,
               const vec3& p) {
    float sum = 0.0f;
    for (const HandLamp& h : t.hands) {
        const float part = hand_lamp_light_at(h, p);
        if (part > 0.0f && light_ray_passes(grid, h.pos, h.pos + wrap_delta3(h.pos, p, kWorldExtent)))
            sum += part;
    }
    if (!vis.valid()) return sum;
    const std::size_t stride = 1 + vis.slots;
    const std::uint32_t* c =
        vis.cells.data() +
        light_vis_index(static_cast<int>(std::floor(p.x / kLightVisCellM)),
                        static_cast<int>(std::floor(p.y / kLightVisCellM)),
                        static_cast<int>(std::floor(p.z / kLightVisCellM))) *
            stride;
    const std::uint32_t n = std::min(c[0], vis.slots);
    const std::size_t lamps = std::min(t.lamps.size(), t.level.size());
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t id = c[1 + k] & kLampIdMask;
        if (id >= lamps) continue;
        const LightVisLamp& l = t.lamps[id];
        const float part = lamp_light_at(l, t.level[id], p);
        if (part > 0.0f && light_ray_passes(grid, l.pos, l.pos + wrap_delta3(l.pos, p, kWorldExtent)))
            sum += part;
    }
    return sum;
}

void bake_light_visibility(const MacroGrid& grid, const LightVisLamp* lamps,
                           std::size_t lampCount, std::uint32_t slots,
                           LightVisBake& out, int threads,
                           const std::atomic<bool>* cancel) {
    const auto t0 = std::chrono::steady_clock::now();
    if (lamps == nullptr) lampCount = 0u;
    const std::size_t stride = static_cast<std::size_t>(1u) + slots;

    out.slots = slots;
    out.lampCount = static_cast<std::uint32_t>(lampCount);
    out.rMaxM = 0.0f;
    out.litCells = 0;
    out.overflowCells = 0;
    out.maxPerCell = 0;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.cells.clear();
        return;
    }
    for (std::size_t i = 0; i < lampCount; ++i)
        out.rMaxM = std::max(out.rMaxM, lamps[i].radiusM);

    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    int T = threads > 0 ? threads : hw;
    if (static_cast<std::size_t>(T) > lampCount && lampCount > 0)
        T = static_cast<int>(lampCount);
    if (T < 1) T = 1;
    const std::size_t chunk =
        lampCount == 0
            ? 0
            : (lampCount + static_cast<std::size_t>(T) - 1u) /
                  static_cast<std::size_t>(T);

    std::vector<std::vector<LampCellHit>> hits(static_cast<std::size_t>(T));
    parallel_for(
        T,
        [&](int w) {
            const std::size_t lo = static_cast<std::size_t>(w) * chunk;
            const std::size_t hi = std::min(lo + chunk, lampCount);
            RayScratch sc;
            for (std::size_t i = lo; i < hi; ++i) {
                if (cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                rays_one_lamp(grid, lamps[i],
                              static_cast<std::uint32_t>(i), sc,
                              hits[static_cast<std::size_t>(w)], cancel);
            }
        },
        T);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.cells.clear();
        return;
    }

    std::vector<std::uint32_t> cellCount(kLightVisCells, 0);
    std::size_t totalHits = 0;
    for (const auto& h : hits) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            out.cells.clear();
            return;
        }
        totalHits += h.size();
        for (const LampCellHit& e : h) ++cellCount[e.cell];
    }
    std::vector<std::uint32_t> cellStart(kLightVisCells + 1, 0);
    for (std::size_t i = 0; i < kLightVisCells; ++i)
        cellStart[i + 1] = cellStart[i] + cellCount[i];
    struct IdScore {
        std::uint32_t id;
        float score;
    };
    std::vector<IdScore> csr(totalHits);
    {
        std::vector<std::uint32_t> cursor(cellStart.begin(),
                                          cellStart.end() - 1);
        for (const auto& h : hits) {
            if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                out.cells.clear();
                return;
            }
            for (const LampCellHit& e : h)
                csr[cursor[e.cell]++] = IdScore{e.lamp, e.score};
        }
    }

    out.cells.assign(kLightVisCells * stride, 0);
    std::atomic<std::uint32_t> lit{0}, overflow{0}, maxPer{0}, packed{0};
    parallel_for(
        T,
        [&](int w) {
            const std::size_t per =
                (kLightVisCells + static_cast<std::size_t>(T) - 1u) /
                static_cast<std::size_t>(T);
            const std::size_t lo = static_cast<std::size_t>(w) * per;
            const std::size_t hi = std::min(lo + per, kLightVisCells);
            std::uint32_t myLit = 0, myOver = 0, myMax = 0, myPacked = 0;
            for (std::size_t c = lo; c < hi; ++c) {
                if ((c & 255u) == 0u && cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                const std::uint32_t b = cellStart[c];
                const std::uint32_t n = cellCount[c];
                if (n == 0) continue;
                ++myLit;
                myMax = std::max(myMax, n);
                IdScore* s = csr.data() + b;
                std::sort(s, s + n, [](const IdScore& a, const IdScore& r) {
                    return a.score != r.score ? a.score < r.score
                                              : a.id < r.id;
                });
                std::uint32_t* dst = out.cells.data() + c * stride;
                const std::uint32_t keep = std::min(n, slots);
                if (n > slots) ++myOver;
                dst[0] = keep;
                for (std::uint32_t k = 0; k < keep; ++k)
                    dst[1 + k] = s[k].id;
                myPacked += dst[0];
            }
            lit.fetch_add(myLit, std::memory_order_relaxed);
            packed.fetch_add(myPacked, std::memory_order_relaxed);
            overflow.fetch_add(myOver, std::memory_order_relaxed);
            std::uint32_t prev = maxPer.load(std::memory_order_relaxed);
            while (prev < myMax &&
                   !maxPer.compare_exchange_weak(prev, myMax,
                                                 std::memory_order_relaxed)) {
            }
        },
        T);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.cells.clear();
        return;
    }
    out.litCells = lit.load(std::memory_order_relaxed);
    out.overflowCells = overflow.load(std::memory_order_relaxed);
    out.maxPerCell = maxPer.load(std::memory_order_relaxed);
    out.packedMeanPerCell =
        out.litCells > 0 ? static_cast<float>(
                               packed.load(std::memory_order_relaxed)) /
                               static_cast<float>(out.litCells)
                         : 0.0f;
    out.meanPerCell = out.litCells > 0
                          ? static_cast<float>(totalHits) /
                                static_cast<float>(out.litCells)
                          : 0.0f;
    out.bakeMs = std::chrono::duration<float, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count();
}

std::uint64_t light_vis_fnv(const LightVisBake& b) {
    // FNV-1a по словам содержимого — тот же приём, что верле-пин.
    std::uint64_t h = 1469598103934665603ull;
    for (std::uint32_t w : b.cells) {
        h ^= w;
        h *= 1099511628211ull;
    }
    return h;
}

namespace {

std::uint64_t mix_lanes(std::uint64_t seed, const void* data,
                        std::size_t len) {
    constexpr std::uint64_t kMul = 0x9E3779B97F4A7C15ull;
    std::uint64_t lane[8];
    for (int i = 0; i < 8; ++i)
        lane[i] = seed ^ (0x517C'C1B7'2722'0A95ull * static_cast<std::uint64_t>(i + 1));
    const std::uint8_t* p = static_cast<const std::uint8_t*>(data);
    std::size_t n = len;
    while (n >= 64) {
        for (int i = 0; i < 8; ++i) {
            std::uint64_t w;
            std::memcpy(&w, p + 8 * i, 8);
            lane[i] = (lane[i] ^ w) * kMul;
        }
        p += 64;
        n -= 64;
    }
    int i = 0;
    while (n >= 8) {
        std::uint64_t w;
        std::memcpy(&w, p, 8);
        lane[i & 7] = (lane[i & 7] ^ w) * kMul;
        p += 8;
        n -= 8;
        ++i;
    }
    if (n > 0) {
        std::uint64_t w = 0;
        std::memcpy(&w, p, n);
        lane[i & 7] = (lane[i & 7] ^ w) * kMul;
    }
    std::uint64_t h = seed ^ (len * kMul);
    for (int k = 0; k < 8; ++k) h = (h ^ lane[k]) * kMul;
    h ^= h >> 32;
    h *= kMul;
    h ^= h >> 29;
    return h;
}

// Версия формата кэша: менять при ЛЮБОЙ правке алгоритма бейка или кодека —
// ключ включает её, значит старые файлы просто перестают находиться.
constexpr std::uint32_t kLightVisCacheVersion = 2; // v2: + хэш нагрузки
constexpr std::uint32_t kLightVisCacheMagic = 0x3143564Cu; // "LVC1" LE

void put_u32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    const std::size_t at = v.size();
    v.resize(at + 4);
    std::memcpy(v.data() + at, &x, 4);
}
void put_u64(std::vector<std::uint8_t>& v, std::uint64_t x) {
    const std::size_t at = v.size();
    v.resize(at + 8);
    std::memcpy(v.data() + at, &x, 8);
}
void put_f32(std::vector<std::uint8_t>& v, float x) {
    const std::size_t at = v.size();
    v.resize(at + 4);
    std::memcpy(v.data() + at, &x, 4);
}

struct Reader {
    const std::uint8_t* p;
    std::size_t left;
    bool ok = true;
    std::uint32_t u32() {
        std::uint32_t x = 0;
        if (left < 4) { ok = false; return 0; }
        std::memcpy(&x, p, 4);
        p += 4;
        left -= 4;
        return x;
    }
    std::uint64_t u64() {
        std::uint64_t x = 0;
        if (left < 8) { ok = false; return 0; }
        std::memcpy(&x, p, 8);
        p += 8;
        left -= 8;
        return x;
    }
    float f32() {
        float x = 0;
        if (left < 4) { ok = false; return 0; }
        std::memcpy(&x, p, 4);
        p += 4;
        left -= 4;
        return x;
    }
};

} // namespace

std::uint64_t light_vis_cache_key(const MacroGrid& grid,
                                  const LightVisLamp* lamps,
                                  std::size_t lampCount, std::uint32_t slots) {
    static_assert(sizeof(LightVisLamp) == 7 * sizeof(float),
                  "LightVisLamp отрастил паддинг/поле — сырые байты таблицы "
                  "ламп перестали быть детерминированным входом ключа");
    std::uint64_t h = 0xC0FFEE ^ (static_cast<std::uint64_t>(
                                      kLightVisCacheVersion)
                                  << 32);
    h = mix_lanes(h, grid.types().data(),
                  grid.types().size() * sizeof(CellType));
    h = mix_lanes(h, grid.masks().data(),
                  grid.masks().size() * sizeof(SubMask));
    if (lampCount > 0)
        h = mix_lanes(h, lamps, lampCount * sizeof(LightVisLamp));
    h = (h ^ slots) * 0x9E3779B97F4A7C15ull;
    h = (h ^ lampCount) * 0x9E3779B97F4A7C15ull;
    return h;
}

void light_vis_cache_encode(const LightVisBake& b, std::uint64_t key,
                            std::vector<std::uint8_t>& out) {
    out.clear();
    const std::size_t stride = static_cast<std::size_t>(1u) + b.slots;
    if (b.slots == 0u || b.cells.size() < kLightVisCells * stride) return;
    out.reserve(64 + static_cast<std::size_t>(b.litCells) *
                         (2 + b.maxPerCell) * 4);
    put_u32(out, kLightVisCacheMagic);
    put_u64(out, key);
    const std::size_t hashAt = out.size();
    put_u64(out, 0);
    put_u32(out, b.slots);
    put_u32(out, b.lampCount);
    put_f32(out, b.rMaxM);
    put_u32(out, b.litCells);
    put_u32(out, b.overflowCells);
    put_u32(out, b.maxPerCell);
    put_f32(out, b.meanPerCell);
    put_f32(out, b.packedMeanPerCell);
    std::uint32_t entries = 0;
    const std::size_t entriesAt = out.size();
    put_u32(out, 0);
    for (std::size_t c = 0; c < kLightVisCells; ++c) {
        const std::uint32_t* src = b.cells.data() + c * stride;
        const std::uint32_t n = src[0];
        if (n == 0) continue;
        put_u32(out, static_cast<std::uint32_t>(c));
        put_u32(out, n);
        for (std::uint32_t k = 0; k < n; ++k) put_u32(out, src[1 + k]);
        ++entries;
    }
    std::memcpy(out.data() + entriesAt, &entries, 4);
    const std::uint64_t ph =
        mix_lanes(key, out.data() + hashAt + 8, out.size() - hashAt - 8);
    std::memcpy(out.data() + hashAt, &ph, 8);
}

bool light_vis_cache_decode(const std::uint8_t* bytes, std::size_t len,
                            std::uint64_t key, LightVisBake& out) {
    if (bytes == nullptr) return false;
    Reader r{bytes, len};
    if (r.u32() != kLightVisCacheMagic) return false;
    if (r.u64() != key) return false;
    const std::uint64_t ph = r.u64();
    if (!r.ok || ph != mix_lanes(key, r.p, r.left))
        return false;
    const std::uint32_t slots = r.u32();
    const std::uint32_t lampCount = r.u32();
    const float rMaxM = r.f32();
    const std::uint32_t litCells = r.u32();
    const std::uint32_t overflowCells = r.u32();
    const std::uint32_t maxPerCell = r.u32();
    const float meanPerCell = r.f32();
    const float packedMeanPerCell = r.f32();
    const std::uint32_t entries = r.u32();
    if (!r.ok || slots == 0 || slots > 1024 || entries > kLightVisCells ||
        !std::isfinite(rMaxM) || rMaxM < 0.0f ||
        !std::isfinite(meanPerCell) || !std::isfinite(packedMeanPerCell))
        return false;
    const std::size_t stride = static_cast<std::size_t>(1u) + slots;
    std::vector<std::uint32_t> cells(kLightVisCells * stride, 0);
    for (std::uint32_t e = 0; e < entries; ++e) {
        const std::uint32_t c = r.u32();
        const std::uint32_t n = r.u32();
        if (!r.ok || c >= kLightVisCells || n == 0 || n > slots)
            return false;
        std::uint32_t* dst = cells.data() + static_cast<std::size_t>(c) * stride;
        dst[0] = n;
        for (std::uint32_t k = 0; k < n; ++k) dst[1 + k] = r.u32();
    }
    if (!r.ok || r.left != 0) return false;
    out.cells = std::move(cells);
    out.slots = slots;
    out.lampCount = lampCount;
    out.rMaxM = rMaxM;
    out.litCells = litCells;
    out.overflowCells = overflowCells;
    out.maxPerCell = maxPerCell;
    out.meanPerCell = meanPerCell;
    out.packedMeanPerCell = packedMeanPerCell;
    out.bakeMs = 0.0f;
    return true;
}

void bake_light_visibility_patch(const MacroGrid& grid,
                                 const LightVisLamp* lamps,
                                 std::size_t lampCount,
                                 const std::uint32_t* carvedCells,
                                 std::size_t nCarved, LightVisPatch& out,
                                 int threads,
                                 const std::atomic<bool>* cancel) {
    const auto t0 = std::chrono::steady_clock::now();
    out.hits.clear();
    out.affectedLamps = 0;
    out.bakeMs = 0.0f;
    if (lamps == nullptr || carvedCells == nullptr || lampCount == 0 ||
        nCarved == 0)
        return;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return;

    const float kHalfDiag = 0.8660254f * kCellSize;
    std::vector<std::uint32_t> affected;
    for (std::size_t i = 0; i < lampCount; ++i) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
            return;
        const float R = lamps[i].radiusM;
        if (!(R > 0.0f)) continue;
        const float reach = R + kHalfDiag;
        const float reach2 = reach * reach;
        for (std::size_t j = 0; j < nCarved; ++j) {
            const std::uint32_t idx = carvedCells[j];
            if (idx >= kMacroCells) continue;
            const float cx =
                (static_cast<float>(idx % kMacroDim) + 0.5f) * kCellSize;
            const float cy =
                (static_cast<float>((idx / kMacroDim) % kMacroDim) + 0.5f) *
                kCellSize;
            const float cz =
                (static_cast<float>(idx / (kMacroDim * kMacroDim)) + 0.5f) *
                kCellSize;
            const float dx = shader_wrap_delta(lamps[i].pos.x, cx, kWorldExtent);
            const float dy = shader_wrap_delta(lamps[i].pos.y, cy, kWorldExtent);
            const float dz = shader_wrap_delta(lamps[i].pos.z, cz, kWorldExtent);
            if (dx * dx + dy * dy + dz * dz <= reach2) {
                affected.push_back(static_cast<std::uint32_t>(i));
                break;
            }
        }
    }
    out.affectedLamps = static_cast<std::uint32_t>(affected.size());
    if (affected.empty()) {
        out.bakeMs = std::chrono::duration<float, std::milli>(
                         std::chrono::steady_clock::now() - t0)
                         .count();
        return;
    }

    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    int T = threads > 0 ? threads : hw;
    if (static_cast<std::size_t>(T) > affected.size()) T = static_cast<int>(affected.size());
    if (T < 1) T = 1;
    const std::size_t chunk =
        (affected.size() + static_cast<std::size_t>(T) - 1u) /
        static_cast<std::size_t>(T);
    std::vector<std::vector<LampCellHit>> hits(static_cast<std::size_t>(T));
    parallel_for(
        T,
        [&](int w) {
            const std::size_t lo = static_cast<std::size_t>(w) * chunk;
            const std::size_t hi = std::min(lo + chunk, affected.size());
            RayScratch sc;
            for (std::size_t k = lo; k < hi; ++k) {
                if (cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                const std::uint32_t id = affected[k];
                rays_one_lamp(grid, lamps[id], id, sc,
                              hits[static_cast<std::size_t>(w)], cancel);
            }
        },
        T);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.hits.clear();
        out.affectedLamps = 0;
        return;
    }

    std::size_t total = 0;
    for (const auto& h : hits) total += h.size();
    out.hits.reserve(total);
    for (const auto& h : hits)
        for (const LampCellHit& e : h)
            out.hits.push_back(LightVisPatch::Hit{e.cell, e.lamp, e.score});
    std::sort(out.hits.begin(), out.hits.end(),
              [](const LightVisPatch::Hit& a, const LightVisPatch::Hit& b) {
                  return a.cell != b.cell ? a.cell < b.cell : a.lamp < b.lamp;
              });
    out.bakeMs = std::chrono::duration<float, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count();
}

std::size_t light_vis_apply_patch(LightVisBake& live,
                                  const LightVisPatch& patch,
                                  const LightVisLamp* lamps,
                                  std::size_t lampCount,
                                  std::vector<std::uint32_t>* changedCells) {
    if (changedCells) changedCells->clear();
    if (!live.valid() || patch.hits.empty()) return 0;
    const std::size_t stride = static_cast<std::size_t>(1u) + live.slots;
    std::size_t changed = 0;

    std::size_t i = 0;
    while (i < patch.hits.size()) {
        const std::uint32_t cell = patch.hits[i].cell;
        if (cell >= kLightVisCells) { ++i; continue; }
        std::uint32_t* dst =
            live.cells.data() + static_cast<std::size_t>(cell) * stride;
        std::uint32_t count = dst[0];
        const std::uint32_t wasCount = count;
        bool cellChanged = false;
        for (; i < patch.hits.size() && patch.hits[i].cell == cell; ++i) {
            const std::uint32_t id = patch.hits[i].lamp;
            bool present = false;
            for (std::uint32_t k = 0; k < count && !present; ++k) {
                if ((dst[1 + k] & kLampIdMask) != (id & kLampIdMask)) continue;
                present = true;
                if (dst[1 + k] != id) {
                    dst[1 + k] = id;
                    cellChanged = true;
                }
            }
            if (present) continue;
            if (count < live.slots) {
                dst[1 + count++] = id;
                cellChanged = true;
                continue;
            }
            const int lx = static_cast<int>(cell) & (kLightVisDim - 1);
            const int ly = (static_cast<int>(cell) / kLightVisDim) &
                           (kLightVisDim - 1);
            const int lz = static_cast<int>(cell) /
                           (kLightVisDim * kLightVisDim);
            float worstScore = patch.hits[i].score;
            std::uint32_t worstK = live.slots; // «вытеснять некого»
            for (std::uint32_t k = 0; k < count; ++k) {
                const std::uint32_t raw = dst[1 + k];
                const std::uint32_t eid = raw & kLampIdMask;
                if (eid >= lampCount) continue; // кластерная ссылка
                const float s =
                    light_cell_score(lamps[eid].pos, lamps[eid].radiusM, lx,
                                     ly, lz) +
                    ((raw & kLampDilatedBit) != 0 ? 1.0f : 0.0f);
                if (s > worstScore) {
                    worstScore = s;
                    worstK = k;
                }
            }
            ++live.overflowCells;
            if (worstK < live.slots) {
                dst[1 + worstK] = id;
                cellChanged = true;
            }
        }
        if (cellChanged) {
            dst[0] = count;
            if (wasCount == 0) ++live.litCells;
            live.maxPerCell = std::max(live.maxPerCell, count);
            ++changed;
            if (changedCells) changedCells->push_back(cell);
        }
    }
    return changed;
}

} // namespace giga::game
