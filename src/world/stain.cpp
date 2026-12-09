#include "world/stain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/los.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga {

namespace {

constexpr int kSubGrid = kMacroDim * kSubDim;
constexpr int kSubGridMask = kSubGrid - 1;

std::uint8_t sat_add(std::uint8_t a, std::uint8_t b) {
    const int s = static_cast<int>(a) + static_cast<int>(b);
    return static_cast<std::uint8_t>(s > 255 ? 255 : s);
}

std::uint8_t sat_sub(std::uint8_t a, std::uint8_t b) {
    return a > b ? static_cast<std::uint8_t>(a - b) : std::uint8_t{0};
}

float u01(std::uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

void push_dirty(std::vector<std::uint32_t>* dirty, std::uint32_t ci) {
    if (dirty) dirty->push_back(ci);
}

}

std::uint32_t stain_paint(World& w, int gx, int gy, int gz, StainRGB add) {
    if (add.r == 0 && add.g == 0 && add.b == 0) return UINT32_MAX;
    gx &= kSubGridMask;
    gy &= kSubGridMask;
    gz &= kSubGridMask;
    const int cx = gx / kSubDim, cy = gy / kSubDim, cz = gz / kSubDim;
    const int bit = sub_bit(gx % kSubDim, gy % kSubDim, gz % kSubDim);
    if (!w.grid().mask(cx, cy, cz).test(bit)) return UINT32_MAX;

    auto& field = w.subfields().get_or_create<StainRGB>(kStainFieldName);
    const std::size_t ci = macro_index(cx, cy, cz);
    if (!field.paged(ci) && field.pages_in_use() >= kStainPageBudget) {
        (void)stain_reclaim_empty(w);
        if (field.pages_in_use() >= kStainPageBudget) return UINT32_MAX;
    }
    StainRGB* page = field.ensure_page(ci, StainRGB{});
    StainRGB& s = page[bit];
    s.r = sat_add(s.r, add.r);
    s.g = sat_add(s.g, add.g);
    s.b = sat_add(s.b, add.b);
    return static_cast<std::uint32_t>(ci);
}

std::int32_t stain_splat(World& w, vec3 origin, vec3 bias, float reach,
                         int rays, StainRGB colour, std::uint32_t seed,
                         std::vector<std::uint32_t>& dirty) {
    if (rays < 0 || !(reach > 0.0f) || !std::isfinite(reach) ||
        !std::isfinite(origin.x) || !std::isfinite(origin.y) ||
        !std::isfinite(origin.z) || !std::isfinite(bias.x) ||
        !std::isfinite(bias.y) || !std::isfinite(bias.z)) {
        std::fprintf(
            stderr,
            "[stain] stain_splat: invalid input (rays=%d reach=%.3f "
            "origin=(%.2f,%.2f,%.2f) bias=(%.2f,%.2f,%.2f)) — rejected\n",
            rays, static_cast<double>(reach), static_cast<double>(origin.x),
            static_cast<double>(origin.y), static_cast<double>(origin.z),
            static_cast<double>(bias.x), static_cast<double>(bias.y),
            static_cast<double>(bias.z));
        return -1;
    }
    if (rays == 0 || (colour.r == 0 && colour.g == 0 && colour.b == 0)) return 0;
    origin = wrap_pos(origin, kWorldExtent);
    reach = std::min(reach, kWorldExtent);
    std::int32_t painted = 0;

    for (int i = 0; i < rays; ++i) {
        const std::uint32_t h =
            hash_u32(seed ^ (0x9e3779b9u * static_cast<std::uint32_t>(i + 1)));
        const float z = u01(h) * 2.0f - 1.0f;
        const float a = u01(hash_u32(h)) * 6.2831853f;
        const float rxy = std::sqrt(std::max(0.0f, 1.0f - z * z));
        vec3 dir{rxy * std::cos(a), rxy * std::sin(a), z};
        dir += bias;
        const float len = std::sqrt(dot(dir, dir));
        if (len <= 1e-4f) continue;
        dir = dir * (1.0f / len);

        SubRayHit hit;
        if (!sub_march(w.grid(), origin, origin + dir * reach, hit,
                       RaySees::Matter))
            continue;
        const float k = 1.0f - 0.75f * std::clamp(hit.t, 0.0f, 1.0f);
        const StainRGB scaled{
            static_cast<std::uint8_t>(static_cast<float>(colour.r) * k),
            static_cast<std::uint8_t>(static_cast<float>(colour.g) * k),
            static_cast<std::uint8_t>(static_cast<float>(colour.b) * k)};
        const std::uint32_t ci = stain_paint(
            w, hit.cx * kSubDim + hit.sx, hit.cy * kSubDim + hit.sy,
            hit.cz * kSubDim + hit.sz, scaled);
        if (ci != UINT32_MAX) {
            ++painted;
            bool seen = false;
            for (std::uint32_t d : dirty)
                if (d == ci) { seen = true; break; }
            if (!seen) dirty.push_back(ci);
        }
    }
    return painted;
}

std::size_t stain_live_pages(const World& w) {
    const SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    return f ? f->pages_in_use() : 0u;
}

std::size_t stain_page_slots(const World& w) {
    const SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    return f ? f->page_count() : 0u;
}

bool stain_clear_atom(World& w, int gx, int gy, int gz,
                      std::vector<std::uint32_t>* dirty) {
    SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    if (!f || f->pages_in_use() == 0u) return false;
    gx &= kSubGridMask;
    gy &= kSubGridMask;
    gz &= kSubGridMask;
    const std::size_t ci = macro_index(gx / kSubDim, gy / kSubDim, gz / kSubDim);
    StainRGB* page = f->page(ci);
    if (!page) return false;
    const int bit = sub_bit(gx % kSubDim, gy % kSubDim, gz % kSubDim);
    if (page[bit] == StainRGB{}) return false;
    page[bit] = StainRGB{};
    if (page[0] == StainRGB{} && f->collapse_if_uniform(ci, nullptr) &&
        f->pages_in_use() == 0u) {
        f->compact();
    }
    push_dirty(dirty, static_cast<std::uint32_t>(ci));
    return true;
}

bool stain_clear_cell(World& w, std::uint32_t ci,
                      std::vector<std::uint32_t>* dirty) {
    if (ci >= kMacroCells) return false;
    SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    if (!f || !f->paged(ci)) return false;
    f->drop_page(ci);
    if (f->pages_in_use() == 0u) f->compact();
    push_dirty(dirty, ci);
    return true;
}

std::size_t stain_clear_all(World& w, std::vector<std::uint32_t>* dirty) {
    SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    if (!f) return 0u;
    const std::size_t live = f->pages_in_use();
    if (dirty && live > 0u) {
        const std::uint32_t* tab = f->page_table();
        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci)
            if (tab[ci] != SubField<StainRGB>::kNoPage) dirty->push_back(ci);
    }
    f->clear();
    return live;
}

std::size_t stain_fade(World& w, std::uint8_t delta, std::size_t& cursor,
                       std::size_t cellsToScan,
                       std::vector<std::uint32_t>* dirty) {
    if (delta == 0u || cellsToScan == 0u) return 0u;
    if (cellsToScan > kMacroCells) cellsToScan = kMacroCells;
    if (cursor >= kMacroCells) cursor %= kMacroCells;

    SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    if (!f || f->pages_in_use() == 0u) {
        cursor = (cursor + cellsToScan) % kMacroCells;
        return 0u;
    }

    std::size_t reclaimed = 0u;
    std::size_t ci = cursor;
    for (std::size_t k = 0; k < cellsToScan; ++k) {
        if (StainRGB* sp = f->page(ci)) {
            bool changed = false;
            bool any = false;
            for (int b = 0; b < kSubVoxels; ++b) {
                StainRGB& s = sp[b];
                if (s.r == 0u && s.g == 0u && s.b == 0u) continue;
                s.r = sat_sub(s.r, delta);
                s.g = sat_sub(s.g, delta);
                s.b = sat_sub(s.b, delta);
                changed = true;
                if (s.r != 0u || s.g != 0u || s.b != 0u) any = true;
            }
            if (!any) {
                f->drop_page(ci);
                ++reclaimed;
                push_dirty(dirty, static_cast<std::uint32_t>(ci));
            } else if (changed) {
                push_dirty(dirty, static_cast<std::uint32_t>(ci));
            }
        }
        if (++ci == kMacroCells) ci = 0u;
    }
    cursor = ci;
    if (reclaimed > 0u && f->pages_in_use() == 0u) f->compact();
    return reclaimed;
}

std::size_t stain_reclaim_empty(World& w, std::vector<std::uint32_t>* dirty,
                                bool compact) {
    SubField<StainRGB>* f = w.subfields().find<StainRGB>(kStainFieldName);
    if (!f) return 0u;
    std::size_t reclaimed = 0u;
    if (f->pages_in_use() > 0u) {
        for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
            const StainRGB* sp = f->page(ci);
            if (!sp) continue;
            if (*sp == StainRGB{} && SubField<StainRGB>::is_page_uniform(sp)) {
                f->drop_page(ci);
                ++reclaimed;
                push_dirty(dirty, static_cast<std::uint32_t>(ci));
            }
        }
    }
    if (compact || f->pages_in_use() == 0u) f->compact();
    return reclaimed;
}

}
