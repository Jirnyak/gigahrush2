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
const float kSmInvCell = 1.0 / kSmCell;
const float kSmVoxel = kSmCell / float(GIGA_SUB_DIM);
const float kSmInvVoxel = 1.0 / kSmVoxel;
const int   kSmSubDdaMax = 3 * GIGA_SUB_DIM; // 8^3 диагональ <= 3*(N-1)+1 = 22; 3*N с запасом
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
                    ivec3 stp, vec3 cellLo, float t0, float t1, bool matter) {
    uint pg = sPageIdx[ci];
    vec3 e = ro + rd * (t0 + max(1e-5, t0 * 2e-6));
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kSmInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kSmVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kSmVoxel) * abs(rinv);
    float t = t0;
    for (int i = 0; i < kSmSubDdaMax; ++i) {
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        float tStep = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        float segM = max(min(tStep, t1) - t, 0.0);
        bool solid = sm_solid(ci, s);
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
                eye_medium_matter(m, mm, segM);
            }
        }
        if (solid) {
            if (!hasSm) sm = sm_sub_mat_pg(ci, pg, s);
            uint smi = min(sm, kMatSurfaceCount - 1u);
            if (eye_medium_glass_mat(smi)) eye_medium_glass(m, smi, segM);
        }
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
        uint ct = (ci & 1u) != 0u ? (tw >> 16) & 0xFFFFu : tw & 0xFFFFu;
        if (kMatLightPass[min(ct, kMatSurfaceCount - 1u)] != 0u)
            return false;
        hasLightPass = false;
    }
    vec3 e = ro + rd * (t0 + max(1e-5, t0 * 2e-6));
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kSmInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kSmVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kSmVoxel) * abs(rinv);
    for (int i = 0; i < kSmSubDdaMax; ++i) {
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

// 1.0 = свет виден, 0.0 = перекрыт. Смещения старта/финиша — у вызывающего
// (surface_light, единые для всех реализаций).
float giga_shadow(vec3 ro, vec3 rd, float dist) {
    if (dist <= 0.0) return 1.0;

    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);

    ivec3 c = ivec3(floor(ro * kSmInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kSmCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kSmCell) * abs(rinv);
    float t = 0.0;

    // Радиус света <= 48 м = 24 клетки; sqrt(3)-диагональ и запас держат цикл.
    for (int i = 0; i < 96; ++i) {
        ivec3 wc = c & (kSmMacroDim - 1);
        uint bi = sm_brick_index_wrapped(wc);
        if (!sm_brick_non_empty(bi)) {
            ivec3 bc = c >> 3;
            ivec3 c7 = c & 7;
            bvec3 posStp = greaterThan(stp, ivec3(0));
            ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
            vec3 bMax = tMax + vec3(rem - 1) * tDelta;
            bool bxLtY = bMax.x < bMax.y;
            bool bxMin = bxLtY && (bMax.x < bMax.z);
            bool byMin = !bxLtY && (bMax.y < bMax.z);
            t = bxMin ? bMax.x : (byMin ? bMax.y : bMax.z);
            if (t > dist) return 1.0;
            bvec3 hitA = bvec3(bxMin, byMin, !bxMin && !byMin);
            ivec3 maxS = mix(c - (bc << 3), (bc << 3) + 7 - c, posStp);
            ivec3 advS = clamp(ivec3(floor((vec3(t) - tMax) * (abs(rd) * kSmInvCell))) + 1, ivec3(0), maxS);
            ivec3 nonAxisS = mix(ivec3(0), advS, greaterThanEqual(vec3(t), tMax));
            c += stp * mix(nonAxisS, rem, hitA);
            tMax = mix(tMax + vec3(nonAxisS) * tDelta, bMax + tDelta, hitA);
            continue;
        }
        if (sm_cell_occupied(wc, bi)) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint cls = sm_class(ci);
            if (cls == 1u) return 0.0; // цельная клетка без стекла — свет не пройдёт
            float tExit = min(min(tMax.x, tMax.y), tMax.z);
            if (cls != 0u &&
                sm_cell_blocked(ci, ro, rd, rinv, stp, vec3(c) * kSmCell, t,
                                min(tExit, dist),
                                (cls & kSmClassLightPass) != 0u))
                return 0.0;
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
    float invD = inversesqrt(dSq);
    float dist = dSq * invD;
    vec3 rd = seg * invD;
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);

    ivec3 c = ivec3(floor(ro * kSmInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kSmCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kSmCell) * abs(rinv);
    float t = 0.0;

    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kSmMacroDim - 1);
        uint bi = sm_brick_index_wrapped(wc);
        if (!sm_brick_non_empty(bi)) {
            ivec3 bc = c >> 3;
            ivec3 c7 = c & 7;
            bvec3 posStp = greaterThan(stp, ivec3(0));
            ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
            vec3 bMax = tMax + vec3(rem - 1) * tDelta;
            bool bxLtY = bMax.x < bMax.y;
            bool bxMin = bxLtY && (bMax.x < bMax.z);
            bool byMin = !bxLtY && (bMax.y < bMax.z);
            t = bxMin ? bMax.x : (byMin ? bMax.y : bMax.z);
            if (t > dist) return m;
            bvec3 hitA = bvec3(bxMin, byMin, !bxMin && !byMin);
            ivec3 maxS = mix(c - (bc << 3), (bc << 3) + 7 - c, posStp);
            ivec3 advS = clamp(ivec3(floor((vec3(t) - tMax) * (abs(rd) * kSmInvCell))) + 1, ivec3(0), maxS);
            ivec3 nonAxisS = mix(ivec3(0), advS, greaterThanEqual(vec3(t), tMax));
            c += stp * mix(nonAxisS, rem, hitA);
            tMax = mix(tMax + vec3(nonAxisS) * tDelta, bMax + tDelta, hitA);
            continue;
        }
        if (sm_cell_occupied(wc, bi)) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint cls = sm_class(ci);
            bool matter = (cls & 3u) == 3u;
            if (matter || (cls & kSmClassLightPass) != 0u) {
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                sm_cell_medium(m, ci, ro, rd, rinv, stp, vec3(c) * kSmCell, t,
                               min(tExit, dist), matter);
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
