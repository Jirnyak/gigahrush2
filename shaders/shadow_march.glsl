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
const float kInvSmCell = 1.0 / kSmCell;
const float kSmVoxel = kSmCell / float(GIGA_SUB_DIM);
const float kInvSmVoxel = 1.0 / kSmVoxel;
const uint  kSmClassLightPass = 4u;

uint sm_brick_index_wrapped(ivec3 wc) {
    return uint(wc.x >> 3) + uint(wc.y >> 3) * kSmBrickGridDim +
           uint(wc.z >> 3) * (kSmBrickGridDim * kSmBrickGridDim);
}

bool sm_brick_non_empty(uint brickIdx) {
    return ((sOcc[kSmOccSummaryOff + (brickIdx >> 5u)] >> (brickIdx & 31u)) & 1u) != 0u;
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
    t = min(bMax.x, min(bMax.y, bMax.z));
    if (t > dist) return true;
    bvec3 eq = equal(bMax, vec3(t));
    bvec3 hitA = bvec3(eq.x, eq.y && !eq.x, !eq.x && !eq.y);
    ivec3 lo = c & ~boxMask;
    ivec3 hi = lo + boxMask;
    ivec3 maxS = mix(c - lo, hi - c, greaterThan(stp, ivec3(0)));
    ivec3 advS = clamp(ivec3(floor((vec3(t) - tMax) * invDelta)) + 1, ivec3(0), maxS);
    ivec3 nonAxisS = mix(ivec3(0), advS, greaterThanEqual(vec3(t), tMax));
    c += stp * mix(nonAxisS, rem, hitA);
    tMax = mix(tMax + vec3(nonAxisS) * tDelta, bMax + tDelta, hitA);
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

void sm_cell_medium(inout EyeMedium m, uint ci, vec3 ro, vec3 rd, vec3 rinv,
                    ivec3 stp, vec3 cellLo, float t0, float t1, bool matter,
                    bool hasLightPass) {
    uint pg = sPageIdx[ci];
    bool hasMask = hasLightPass || sm_mask_non_empty(ci);
    if (matter && !hasMask && pg == 0xFFFFFFFFu) {
        uint tw = sTypes[ci >> 1];
        uint mm = (ci & 1u) != 0u ? (tw >> 16) & 0xFFFFu : tw & 0xFFFFu;
        if (mm != 0u && kMatPhase[min(mm, kMatSurfaceCount - 1u)] != 0u)
            eye_medium_matter(m, mm, max(t1 - t0, 0.0));
        return;
    }
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvSmVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kSmVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kSmVoxel) * abs(rinv);
    float t = t0;
    for (int i = 0; i < 24; ++i) {
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        float tStep = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        float segM = max(min(tStep, t1) - t, 0.0);
        bool solid = hasMask && sm_solid(ci, s);
        uint sm = 0u;
        bool hasSm = false;
        if (matter && !solid) {
            uint mm = sm_sub_mat_pg(ci, pg, s);
            if (mm != 0u) {
                uint mmi = min(mm, kMatSurfaceCount - 1u);
                if (kMatPhase[mmi] == 0u) {
                    solid = true;
                    sm = mm;
                    hasSm = true;
                } else {
                    eye_medium_matter(m, mm, segM);
                }
            }
        }
        if (solid) {
            if (!hasSm) sm = sm_sub_mat_pg(ci, pg, s);
            if (sm != 0u) {
                uint smi = min(sm, kMatSurfaceCount - 1u);
                if (kMatPhase[smi] != 0u) {
                    eye_medium_matter(m, sm, segM);
                } else if (hasLightPass && eye_medium_glass_mat(smi)) {
                    eye_medium_glass(m, smi, segM);
                }
            }
        }
        if (m.depth > kMediumOpaque) return;
        t = tStep;
        if (t > t1) return;
        bvec3 smask = bvec3(xMin, yMin, !xMin && !yMin);
        s += mix(ivec3(0), stp, smask);
        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~7u) != 0u) return;
        sMax += mix(vec3(0.0), sDelta, smask);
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
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvSmVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kSmVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kSmVoxel) * abs(rinv);
    for (int i = 0; i < 24; ++i) {
        if (sm_solid(ci, s) &&
            (!hasLightPass ||
             kMatLightPass[min(sm_sub_mat_pg(ci, pg, s), kMatSurfaceCount - 1u)] == 0u))
            return true;
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        float t = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        if (t > t1) return false;
        bvec3 smask = bvec3(xMin, yMin, !xMin && !yMin);
        s += mix(ivec3(0), stp, smask);
        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~7u) != 0u) return false;
        sMax += mix(vec3(0.0), sDelta, smask);
    }
    return false;
}

float giga_shadow(vec3 ro, vec3 rd, float dist) {
    if (dist <= 0.0) return 1.0;

    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);
    bvec3 posStp = greaterThan(stp, ivec3(0));

    ivec3 c = ivec3(floor(ro * kInvSmCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kSmCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kSmCell) * abs(rinv);
    vec3 invDelta = abs(rd) * kInvSmCell;
    float t = 0.0;
    uint lastBi = 0xFFFFFFFFu;

    for (int i = 0; i < 96; ++i) {
        ivec3 wc = c & (kSmMacroDim - 1);
        uint bi = sm_brick_index_wrapped(wc);
        if (bi != lastBi) {
            if (!sm_brick_non_empty(bi)) {
                ivec3 c7 = c & 7;
                ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
                if (sm_skip_box(c, tMax, t, tDelta, invDelta, stp, rem, ivec3(7), dist))
                    return 1.0;
                continue;
            }
            lastBi = bi;
        }
        uint bitShift;
        uint occW = sm_occ_word(wc, bi, bitShift);
        if (occW == 0u) {
            ivec2 cyx = c.xy & ivec2(7, 3);
            ivec3 rem = ivec3(mix(cyx + 1, ivec2(8, 4) - cyx, posStp.xy), 1);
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
        bool xLtY = tMax.x < tMax.y;
        bool xMin = xLtY && (tMax.x < tMax.z);
        bool yMin = !xLtY && (tMax.y < tMax.z);
        t = xMin ? tMax.x : (yMin ? tMax.y : tMax.z);
        if (t > dist) return 1.0;
        bvec3 cmask = bvec3(xMin, yMin, !xMin && !yMin);
        c += mix(ivec3(0), stp, cmask);
        tMax += mix(vec3(0.0), tDelta, cmask);
    }
    return 1.0;
}

EyeMedium eye_medium_march(vec3 ro, vec3 p) {
    EyeMedium m = eye_medium_none();
    vec3 seg = p - ro;
    float dSq = dot(seg, seg);
    if (dSq <= 1e-8) return m;
    float invDist = inversesqrt(dSq);
    float dist = dSq * invDist;
    vec3 rd = seg * invDist;
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);
    bvec3 posStp = greaterThan(stp, ivec3(0));

    ivec3 c = ivec3(floor(ro * kInvSmCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kSmCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kSmCell) * abs(rinv);
    vec3 invDelta = abs(rd) * kInvSmCell;
    float t = 0.0;
    uint lastBi = 0xFFFFFFFFu;

    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kSmMacroDim - 1);
        uint bi = sm_brick_index_wrapped(wc);
        if (bi != lastBi) {
            if (!sm_brick_non_empty(bi)) {
                ivec3 c7 = c & 7;
                ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
                if (sm_skip_box(c, tMax, t, tDelta, invDelta, stp, rem, ivec3(7), dist))
                    return m;
                continue;
            }
            lastBi = bi;
        }
        uint bitShift;
        uint occW = sm_occ_word(wc, bi, bitShift);
        if (occW == 0u) {
            ivec2 cyx = c.xy & ivec2(7, 3);
            ivec3 rem = ivec3(mix(cyx + 1, ivec2(8, 4) - cyx, posStp.xy), 1);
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
        bool xLtY = tMax.x < tMax.y;
        bool xMin = xLtY && (tMax.x < tMax.z);
        bool yMin = !xLtY && (tMax.y < tMax.z);
        t = xMin ? tMax.x : (yMin ? tMax.y : tMax.z);
        if (t > dist) return m;
        bvec3 cmask = bvec3(xMin, yMin, !xMin && !yMin);
        c += mix(ivec3(0), stp, cmask);
        tMax += mix(vec3(0.0), tDelta, cmask);
    }
    return m;
}

#endif // GIGA_SHADOW_SET

#endif // SHADOW_MARCH_GLSL
