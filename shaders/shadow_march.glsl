#ifndef SHADOW_MARCH_GLSL
#define SHADOW_MARCH_GLSL

#ifdef GIGA_SHADOW_SET

#include "eye_medium.glsl"

layout(set = GIGA_SHADOW_SET, binding = 0, std430) readonly buffer ShadowMaskBuf {
    uint sMasks[]; // 16 uints на клетку — суб-воксельная занятость
};
layout(set = GIGA_SHADOW_SET, binding = 1, std430) readonly buffer ShadowClassBuf {
    uint sClass[]; // 4 клетки на uint: биты 0..1 — 0 пусто, 1 цельно, 2 частично, 3 со средой; бит 2 — стекло
};
layout(set = GIGA_SHADOW_SET, binding = 2, std430) readonly buffer ShadowOccBuf {
    uint sOcc[]; // 256 KiB брик-биты 8³ + 512 Б summary 16³ (Ход D)
};
layout(set = GIGA_SHADOW_SET, binding = 3, std430) readonly buffer ShadowTypeBuf {
    uint sTypes[];
};
layout(set = GIGA_SHADOW_SET, binding = 4, std430) readonly buffer ShadowPageIdxBuf {
    uint sPageIdx[];
};
layout(set = GIGA_SHADOW_SET, binding = 5, std430) readonly buffer ShadowPoolBuf {
    uint sPagePool[];
};

const int   kSmMacroDim = GIGA_MACRO_DIM; // -D из CMakeLists <- world/types.h
const uint  kSmMacroDimU = uint(kSmMacroDim);
const uint  kSmBrickGridDim = kSmMacroDimU >> 3u;
const uint  kSmOccSummaryOff = (kSmMacroDimU * kSmMacroDimU * kSmMacroDimU) >> 5u;
const float kSmCell = GIGA_CELL_SIZE;
const float kSmVoxel = kSmCell / float(GIGA_SUB_DIM);
const uint  kSmClassLightPass = 4u;

uint sm_cell_index(ivec3 c) {
    c &= (kSmMacroDim - 1); // тор: врап на битовом И
    return uint(c.x) | (uint(c.y) << 7) | (uint(c.z) << 14);
}

uint sm_brick_index_wrapped(ivec3 wc) {
    return uint(wc.x >> 3) + uint(wc.y >> 3) * kSmBrickGridDim +
           uint(wc.z >> 3) * (kSmBrickGridDim * kSmBrickGridDim);
}

bool sm_brick_non_empty(uint brickIdx) {
    return ((sOcc[kSmOccSummaryOff + (brickIdx >> 5u)] >> (brickIdx & 31u)) & 1u) != 0u;
}

bool sm_cell_occupied(ivec3 wc, uint brickIdx) {
    uint local = uint(wc.x & 7) | (uint(wc.y & 7) << 3u) | (uint(wc.z & 7) << 6u);
    return ((sOcc[brickIdx * 16u + (local >> 5u)] >> (local & 31u)) & 1u) != 0u;
}

uint sm_occ_word(ivec3 wc, uint brickIdx, out uint bitShift) {
    uint local = uint(wc.x & 7) | (uint(wc.y & 7) << 3u) | (uint(wc.z & 7) << 6u);
    bitShift = local & 31u;
    return sOcc[brickIdx * 16u + (local >> 5u)];
}

bool sm_mask_non_empty(uint ci) {
    uint b = ci * 16u;
    uint m = (sMasks[b] | sMasks[b + 1u] | sMasks[b + 2u] | sMasks[b + 3u])
           | (sMasks[b + 4u] | sMasks[b + 5u] | sMasks[b + 6u] | sMasks[b + 7u])
           | (sMasks[b + 8u] | sMasks[b + 9u] | sMasks[b + 10u] | sMasks[b + 11u])
           | (sMasks[b + 12u] | sMasks[b + 13u] | sMasks[b + 14u] | sMasks[b + 15u]);
    return m != 0u;
}

bool sm_skip_box(inout ivec3 c, inout vec3 tMax, inout float t,
                 vec3 tDelta, vec3 invDelta, ivec3 stp,
                 ivec3 rem, ivec3 boxMask, float dist) {
    vec3 bMax = tMax + vec3(rem - 1) * tDelta;
    int axis = bMax.x < bMax.y ? (bMax.x < bMax.z ? 0 : 2)
                               : (bMax.y < bMax.z ? 1 : 2);
    t = bMax[axis];
    if (t > dist) return true;
    ivec3 lo = c & ~boxMask;
    ivec3 hi = lo + boxMask;
    for (int k = 0; k < 3; ++k) {
        if (k == axis) {
            c[k] += stp[k] * rem[k];
            tMax[k] = bMax[k] + tDelta[k];
        } else if (t >= tMax[k]) {
            int steps = int(floor((t - tMax[k]) * invDelta[k])) + 1;
            int maxS = stp[k] > 0 ? (hi[k] - c[k]) : (c[k] - lo[k]);
            steps = clamp(steps, 0, maxS);
            c[k] += stp[k] * steps;
            tMax[k] += float(steps) * tDelta[k];
        }
    }
    return false;
}

uint sm_class(uint ci) {
    return (sClass[ci >> 2] >> ((ci & 3u) * 8u)) & 0xFFu;
}

bool sm_solid(uint ci, ivec3 s) {
    uint bit = uint(s.x) | (uint(s.y) << 3) | (uint(s.z) << 6);
    return ((sMasks[ci * 16u + (bit >> 5)] >> (bit & 31u)) & 1u) != 0u;
}

uint sm_sub_mat_pg(uint ci, uint pg, ivec3 s) {
    if (pg == 0xFFFFFFFFu) {
        uint t = sTypes[ci >> 1];
        return (ci & 1u) != 0u ? (t >> 16) & 0xFFFFu : t & 0xFFFFu;
    }
    uint bit = uint(s.x) | (uint(s.y) << 3) | (uint(s.z) << 6);
    uint w = sPagePool[pg * 256u + (bit >> 1)];
    return (bit & 1u) != 0u ? (w >> 16) & 0xFFFFu : w & 0xFFFFu;
}

uint sm_sub_mat(uint ci, ivec3 s) {
    return sm_sub_mat_pg(ci, sPageIdx[ci], s);
}

void sm_cell_medium(inout EyeMedium m, uint ci, vec3 ro, vec3 rd, vec3 rinv,
                    ivec3 stp, vec3 cellLo, float t0, float t1, bool matter,
                    bool hasLightPass) {
    uint pg = sPageIdx[ci];
    bool hasMask = hasLightPass || sm_mask_non_empty(ci);
    if (matter && !hasMask && pg == 0xFFFFFFFFu) {
        uint tw = sTypes[ci >> 1];
        uint mm = (ci & 1u) != 0u ? (tw >> 16) & 0xFFFFu : tw & 0xFFFFu;
        if (mm != 0u) {
            uint mmi = min(mm, kMatSurfaceCount - 1u);
            if (kMatPhase[mmi] != 0u) eye_medium_matter(m, mm, t1 - t0);
        }
        return;
    }
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) / kSmVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kSmVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kSmVoxel) * abs(rinv);
    float t = t0;
    for (int i = 0; i < 32; ++i) {
        float tNext = min(min(min(sMax.x, sMax.y), sMax.z), t1);
        bool solid = hasMask && sm_solid(ci, s);
        uint sm = 0u;
        bool hasSm = false;
        if (matter && !solid) {
            uint mm = sm_sub_mat_pg(ci, pg, s);
            uint mmi = min(mm, kMatSurfaceCount - 1u);
            if (mm != 0u && kMatPhase[mmi] == 0u) {
                solid = true;
                sm = mm;
                hasSm = true;
            } else if (mm != 0u) {
                eye_medium_matter(m, mm, tNext - t);
            }
        }
        if (solid && hasLightPass) {
            if (!hasSm) sm = sm_sub_mat_pg(ci, pg, s);
            uint smi = min(sm, kMatSurfaceCount - 1u);
            if (eye_medium_glass_mat(smi)) eye_medium_glass(m, smi, tNext - t);
        }
        int axis = sMax.x < sMax.y ? (sMax.x < sMax.z ? 0 : 2)
                                   : (sMax.y < sMax.z ? 1 : 2);
        t = sMax[axis];
        if (t > t1) return;
        s[axis] += stp[axis];
        if (s[axis] < 0 || s[axis] > 7) return;
        sMax[axis] += sDelta[axis];
    }
}

bool sm_cell_blocked(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                     vec3 cellLo, float t0, float t1, bool hasLightPass) {
    uint pg = hasLightPass ? sPageIdx[ci] : 0xFFFFFFFFu;
    if (hasLightPass && pg == 0xFFFFFFFFu) {
        uint tw = sTypes[ci >> 1];
        uint mt = (ci & 1u) != 0u ? (tw >> 16) & 0xFFFFu : tw & 0xFFFFu;
        if (kMatLightPass[min(mt, kMatSurfaceCount - 1u)] != 0u) return false;
        hasLightPass = false;
    }
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) / kSmVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kSmVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kSmVoxel) * abs(rinv);
    for (int i = 0; i < 32; ++i) {
        if (sm_solid(ci, s) &&
            (!hasLightPass ||
             kMatLightPass[min(sm_sub_mat_pg(ci, pg, s), kMatSurfaceCount - 1u)] == 0u))
            return true;
        int axis = sMax.x < sMax.y ? (sMax.x < sMax.z ? 0 : 2)
                                   : (sMax.y < sMax.z ? 1 : 2);
        float t = sMax[axis];
        if (t > t1) return false;
        s[axis] += stp[axis];
        if (s[axis] < 0 || s[axis] > 7) return false;
        sMax[axis] += sDelta[axis];
    }
    return false;
}

float giga_shadow(vec3 ro, vec3 rd, float dist) {
    if (dist <= 0.0) return 1.0;

    rd.x = abs(rd.x) < 1e-6 ? (rd.x >= 0.0 ? 1e-6 : -1e-6) : rd.x;
    rd.y = abs(rd.y) < 1e-6 ? (rd.y >= 0.0 ? 1e-6 : -1e-6) : rd.y;
    rd.z = abs(rd.z) < 1e-6 ? (rd.z >= 0.0 ? 1e-6 : -1e-6) : rd.z;
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sign(rd));

    ivec3 c = ivec3(floor(ro / kSmCell));
    vec3 bound = (vec3(c) + max(vec3(stp), vec3(0.0))) * kSmCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kSmCell) * abs(rinv);
    vec3 invDelta = abs(rd) * (1.0 / kSmCell);
    float t = 0.0;
    uint lastBi = 0xFFFFFFFFu;

    for (int i = 0; i < 96; ++i) {
        ivec3 wc = c & (kSmMacroDim - 1);
        uint bi = sm_brick_index_wrapped(wc);
        if (bi != lastBi) {
            if (!sm_brick_non_empty(bi)) {
                ivec3 rem = ivec3(
                    stp.x > 0 ? (8 - (c.x & 7)) : ((c.x & 7) + 1),
                    stp.y > 0 ? (8 - (c.y & 7)) : ((c.y & 7) + 1),
                    stp.z > 0 ? (8 - (c.z & 7)) : ((c.z & 7) + 1));
                if (sm_skip_box(c, tMax, t, tDelta, invDelta, stp, rem, ivec3(7), dist))
                    return 1.0;
                continue;
            }
            lastBi = bi;
        }
        uint bitShift;
        uint occW = sm_occ_word(wc, bi, bitShift);
        if (occW == 0u) {
            ivec3 rem = ivec3(
                stp.x > 0 ? (8 - (c.x & 7)) : ((c.x & 7) + 1),
                stp.y > 0 ? (4 - (c.y & 3)) : ((c.y & 3) + 1),
                1);
            if (sm_skip_box(c, tMax, t, tDelta, invDelta, stp, rem, ivec3(7, 3, 0), dist))
                return 1.0;
            continue;
        }
        if (((occW >> bitShift) & 1u) != 0u) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint cls = sm_class(ci);
            if (cls == 1u) return 0.0;
            uint baseCls = cls & 3u;
            if (baseCls != 0u && (baseCls != 3u || sm_mask_non_empty(ci))) {
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                if (sm_cell_blocked(ci, ro, rd, rinv, stp, vec3(c) * kSmCell, t,
                                    min(tExit, dist),
                                    (cls & kSmClassLightPass) != 0u))
                    return 0.0;
            }
        }
        int axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2)
                                   : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[axis];
        if (t > dist) return 1.0;
        c[axis] += stp[axis];
        tMax[axis] += tDelta[axis];
    }
    return 1.0;
}

EyeMedium eye_medium_march(vec3 ro, vec3 p) {
    EyeMedium m = eye_medium_none();
    vec3 seg = p - ro;
    float dist = length(seg);
    if (dist <= 1e-4) return m;
    vec3 rd = seg / dist;
    rd.x = abs(rd.x) < 1e-6 ? (rd.x >= 0.0 ? 1e-6 : -1e-6) : rd.x;
    rd.y = abs(rd.y) < 1e-6 ? (rd.y >= 0.0 ? 1e-6 : -1e-6) : rd.y;
    rd.z = abs(rd.z) < 1e-6 ? (rd.z >= 0.0 ? 1e-6 : -1e-6) : rd.z;
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sign(rd));

    ivec3 c = ivec3(floor(ro / kSmCell));
    vec3 bound = (vec3(c) + max(vec3(stp), vec3(0.0))) * kSmCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kSmCell) * abs(rinv);
    vec3 invDelta = abs(rd) * (1.0 / kSmCell);
    float t = 0.0;
    uint lastBi = 0xFFFFFFFFu;

    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kSmMacroDim - 1);
        uint bi = sm_brick_index_wrapped(wc);
        if (bi != lastBi) {
            if (!sm_brick_non_empty(bi)) {
                ivec3 rem = ivec3(
                    stp.x > 0 ? (8 - (c.x & 7)) : ((c.x & 7) + 1),
                    stp.y > 0 ? (8 - (c.y & 7)) : ((c.y & 7) + 1),
                    stp.z > 0 ? (8 - (c.z & 7)) : ((c.z & 7) + 1));
                if (sm_skip_box(c, tMax, t, tDelta, invDelta, stp, rem, ivec3(7), dist))
                    return m;
                continue;
            }
            lastBi = bi;
        }
        uint bitShift;
        uint occW = sm_occ_word(wc, bi, bitShift);
        if (occW == 0u) {
            ivec3 rem = ivec3(
                stp.x > 0 ? (8 - (c.x & 7)) : ((c.x & 7) + 1),
                stp.y > 0 ? (4 - (c.y & 3)) : ((c.y & 3) + 1),
                1);
            if (sm_skip_box(c, tMax, t, tDelta, invDelta, stp, rem, ivec3(7, 3, 0), dist))
                return m;
            continue;
        }
        if (((occW >> bitShift) & 1u) != 0u) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint cls = sm_class(ci);
            bool matter = (cls & 3u) == 3u;
            bool hasLightPass = (cls & kSmClassLightPass) != 0u;
            if (matter || hasLightPass) {
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                sm_cell_medium(m, ci, ro, rd, rinv, stp, vec3(c) * kSmCell, t,
                               min(tExit, dist), matter, hasLightPass);
                if (m.depth > kMediumOpaque) return m;
            }
        }
        int axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2)
                                   : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[axis];
        if (t > dist) return m;
        c[axis] += stp[axis];
        tMax[axis] += tDelta[axis];
    }
    return m;
}

#endif // GIGA_SHADOW_SET

#endif // SHADOW_MARCH_GLSL
