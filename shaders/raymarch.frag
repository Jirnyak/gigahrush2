#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vNdc;
#ifdef GIGA_LIGHT_HALF
layout(location = 0) out vec4 outLightDiffuse;
layout(location = 1) out vec4 outLightSpec;
layout(location = 2) out vec4 outHalfVol;
#else
layout(location = 0) out vec4 outColor;
#endif

#define GIGA_TEX_SET 2
#include "material_look.glsl"

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

// --- set 0: the voxel mirror -------------------------------------------------
// Layouts mirror the CPU byte-for-byte (world/types.h macro_index, sub_bit).
layout(set = 0, binding = 0, std430) readonly buffer MaskBuf { uint uMasks[]; };     // 16 uints/cell
layout(set = 0, binding = 1, std430) readonly buffer TypeBuf { uint uTypes[]; };     // 2 cells/uint
layout(set = 0, binding = 2, std430) readonly buffer PageIdxBuf { uint uPageIdx[]; };// 1 uint/cell
layout(set = 0, binding = 3, std430) readonly buffer PoolBuf { uint uPagePool[]; };  // 256 uints/page
layout(set = 0, binding = 4, std430) readonly buffer ClassBuf { uint uClass[]; };    // 4 cells/uint
layout(set = 0, binding = 5) uniform MarchUbo {
    mat4 invViewProj;
    mat4 prevViewProj;
    vec4 timeParams;
    vec4 prevCamPos;
    vec4 eyeUvBounds;
} ub;
layout(set = 0, binding = 6, std430) readonly buffer OccBuf { uint uOcc[]; };
layout(set = 0, binding = 7, std430) readonly buffer StainIdxBuf { uint uStainIdx[]; }; // 1/cell
layout(set = 0, binding = 8, std430) readonly buffer StainPool { uint uStainPool[]; };  // 512 u32/page (RGBA8)

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;   // xyz = camera world position, w = unused (0)
    vec4 fog;      // x = fog start, y = fog end, z = marchMode (0 play, 1 opaque), w = ambient
    vec4 torus;    // x = wrap period, y = AO direct share, w = uTime
} pc;

float encode_face_normal(vec3 n) {
    vec3 a = abs(n);
    if (a.x >= a.y && a.x >= a.z) return n.x >= 0.0 ? 1.0 : 2.0;
    if (a.y >= a.z) return n.y >= 0.0 ? 3.0 : 4.0;
    return n.z >= 0.0 ? 5.0 : 6.0;
}

vec3 decode_face_normal(float code) {
    int id = int(code + 0.5);
    if (id == 1) return vec3(1.0, 0.0, 0.0);
    if (id == 2) return vec3(-1.0, 0.0, 0.0);
    if (id == 3) return vec3(0.0, 1.0, 0.0);
    if (id == 4) return vec3(0.0, -1.0, 0.0);
    if (id == 5) return vec3(0.0, 0.0, 1.0);
    if (id == 6) return vec3(0.0, 0.0, -1.0);
    return vec3(0.0);
}

#ifdef GIGA_LIGHT_HALF
layout(set = 2, binding = 0) uniform sampler2D uPrevDiffuse;
layout(set = 2, binding = 1) uniform sampler2D uPrevSpec;
layout(set = 2, binding = 2) uniform sampler2D uPrevVol;

vec4 reproject_half_vol(vec4 curVol, vec3 ro, vec3 rd, float maxDist,
                        bool hitOk, vec3 curN) {
    if (ub.prevCamPos.w < 0.5) return curVol;
    vec3 pRep = ro + rd * maxDist;
    vec3 relPrev = wrap_nearest(pRep - ub.prevCamPos.xyz, pc.torus.x);
    vec4 prevClip = ub.prevViewProj * vec4(ub.prevCamPos.xyz + relPrev, 1.0);
    if (prevClip.w <= 1e-4) return curVol;
    vec2 prevEyeUv = (prevClip.xy / prevClip.w) * 0.5 + 0.5;
    if (any(lessThan(prevEyeUv, vec2(0.0))) ||
        any(greaterThan(prevEyeUv, vec2(1.0))))
        return curVol;

    ivec2 sz = textureSize(uPrevVol, 0);
    ivec2 loC = clamp(ivec2(floor(ub.eyeUvBounds.xy * vec2(sz) + 0.01)),
                      ivec2(0), sz - 1);
    ivec2 hiC = clamp(ivec2(ceil(ub.eyeUvBounds.zw * vec2(sz) - 0.01)) - 1,
                      loC, sz - 1);
    vec2 prevUv = mix(ub.eyeUvBounds.xy, ub.eyeUvBounds.zw, prevEyeUv);
    vec2 pxy = prevUv * vec2(sz) - 0.5;
    ivec2 base = ivec2(floor(pxy));
    vec2 f = pxy - vec2(base);
    float expectedPrevT = length(relPrev);

    vec4 accV = vec4(0.0);
    vec4 minV = vec4(1e30);
    vec4 maxV = vec4(-1e30);
    float accW = 0.0;
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        ivec2 c = clamp(base + o, loC, hiC);
        vec4 pd = texelFetch(uPrevDiffuse, c, 0);
        float bw = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        float w = 0.0;
        if (hitOk) {
            if (pd.a >= 0.0) {
                float dErr = abs(pd.a - expectedPrevT) / max(expectedPrevT, 0.5);
                if (dErr < 0.16)
                    w = bw * exp(-dErr * 24.0);
            }
        } else if (pd.a < 0.0) {
            w = bw;
        }
        if (w > 1e-5) {
            vec4 pv = texelFetch(uPrevVol, c, 0);
            accV += pv * w;
            accW += w;
            minV = min(minV, pv);
            maxV = max(maxV, pv);
        }
    }
    if (accW <= 1e-4) return curVol;
    vec4 histVol = clamp(accV / accW, min(curVol, minV), max(curVol, maxV));
    float dt = abs(curVol.a - histVol.a);
    float lumScale = max(max(curVol.r, curVol.g), max(curVol.b, 0.05));
    float dl = length(curVol.rgb - histVol.rgb) / lumScale;
    float diff = clamp(dt * 3.5 + dl * 0.45, 0.0, 1.0);
    float histAlpha = mix(0.80, 0.15, diff) * ub.prevCamPos.w;
    return mix(curVol, histVol, histAlpha);
}
#endif

#ifdef GIGA_LIGHT_SAMPLED
#ifdef GIGA_ALBEDO_ARRAY
layout(set = 3, binding = 0) uniform sampler2D uHalfDiffuse;
layout(set = 3, binding = 1) uniform sampler2D uHalfSpec;
layout(set = 3, binding = 2) uniform sampler2D uHalfVol;
#else
layout(set = 2, binding = 0) uniform sampler2D uHalfDiffuse;
layout(set = 2, binding = 1) uniform sampler2D uHalfSpec;
layout(set = 2, binding = 2) uniform sampler2D uHalfVol;
#endif

void sample_half_light_and_vol(float d, vec3 geomN, out vec3 outDiff,
                               out vec3 outSpec, out vec4 outVol,
                               out bool volValid) {
    vec2 hxy = gl_FragCoord.xy * 0.5 - 0.5;
    ivec2 base = ivec2(floor(hxy));
    vec2 f = hxy - vec2(base);
    ivec2 sz = textureSize(uHalfDiffuse, 0);
    ivec2 loC = clamp(ivec2(floor(ub.eyeUvBounds.xy * vec2(sz) + 0.01)),
                      ivec2(0), sz - 1);
    ivec2 hiC = clamp(ivec2(ceil(ub.eyeUvBounds.zw * vec2(sz) - 0.01)) - 1,
                      loC, sz - 1);
    vec3 accD = vec3(0.0), accS = vec3(0.0);
    vec4 accV = vec4(0.0);
    float accW = 0.0;
    float accVolW = 0.0;
    vec3 bestD = vec3(0.0), bestS = vec3(0.0);
    vec4 bestV = vec4(0.0, 0.0, 0.0, 1.0);
    float bestErr = 1e30;
    float bestDErr = 1e30;
    float bestNAlign = 0.0;
    float bestVolDErr = 1e30;
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        ivec2 c = clamp(base + o, loC, hiC);
        vec4 sd = texelFetch(uHalfDiffuse, c, 0);
        float bw = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        if (sd.a < 0.0) {
            float missDErr = abs(pc.fog.y - d) / max(d, 0.5);
            vec4 sv = texelFetch(uHalfVol, c, 0);
            if (missDErr < 0.35) {
                float wv = bw * exp(-missDErr * 24.0);
                accV += sv * wv;
                accVolW += wv;
            }
            if (missDErr < bestVolDErr) {
                bestVolDErr = missDErr;
                bestV = sv;
            }
            continue;
        }
        vec4 sp = texelFetch(uHalfSpec, c, 0);
        vec4 sv = texelFetch(uHalfVol, c, 0);
        float dErr = abs(sd.a - d) / max(d, 0.5);
        float wv = bw * exp(-dErr * 24.0) * step(dErr, 0.35);
        accV += sv * wv;
        accVolW += wv;
        if (dErr < bestVolDErr) {
            bestVolDErr = dErr;
            bestV = sv;
        }
        vec3 tapN = decode_face_normal(sp.a);
        float nAlign = dot(tapN, tapN) > 0.5 ? max(dot(geomN, tapN), 0.0) : 1.0;
        float n2 = nAlign * nAlign;
        float nWeight = n2 * n2;
        float dWeight = exp(-dErr * 48.0) * step(dErr, 0.25);
        float w = bw * nWeight * dWeight;
        accD += sd.rgb * w;
        accS += sp.rgb * w;
        accW += w;
        float totalErr = dErr + 4.0 * (1.0 - nAlign);
        if (totalErr < bestErr) {
            bestErr = totalErr;
            bestDErr = dErr;
            bestNAlign = nAlign;
            bestD = sd.rgb;
            bestS = sp.rgb;
        }
    }
    if (accW > 1e-4) {
        outDiff = accD / accW;
        outSpec = accS / accW;
    } else if (bestDErr < 0.30 && bestNAlign > 0.4) {
        outDiff = bestD;
        outSpec = bestS;
    } else {
        outDiff = vec3(0.0);
        outSpec = vec3(0.0);
    }
    if (accVolW > 1e-4) {
        outVol = accV / accVolW;
        volValid = true;
    } else if (bestVolDErr < 0.55) {
        outVol = bestV;
        volValid = true;
    } else {
        outVol = vec4(0.0, 0.0, 0.0, 1.0);
        volValid = false;
    }
}

vec4 sample_half_vol_miss() {
    vec2 hxy = gl_FragCoord.xy * 0.5 - 0.5;
    ivec2 base = ivec2(floor(hxy));
    vec2 f = hxy - vec2(base);
    ivec2 sz = textureSize(uHalfDiffuse, 0);
    ivec2 loC = clamp(ivec2(floor(ub.eyeUvBounds.xy * vec2(sz) + 0.01)),
                      ivec2(0), sz - 1);
    ivec2 hiC = clamp(ivec2(ceil(ub.eyeUvBounds.zw * vec2(sz) - 0.01)) - 1,
                      loC, sz - 1);
    vec4 accV = vec4(0.0);
    float accW = 0.0;
    vec4 farV = vec4(0.0, 0.0, 0.0, 1.0);
    float farT = -1.0;
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        ivec2 c = clamp(base + o, loC, hiC);
        vec4 sd = texelFetch(uHalfDiffuse, c, 0);
        vec4 sv = texelFetch(uHalfVol, c, 0);
        float bw = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        if (sd.a < 0.0) {
            accV += sv * bw;
            accW += bw;
        } else if (sd.a > farT) {
            farT = sd.a;
            farV = sv;
        }
    }
    return accW > 1e-4 ? (accV / accW) : farV;
}
#endif

vec3 vWorldPos;
float vAo;

#include "eye_medium.glsl"
#ifndef GIGA_LIGHT_SAMPLED
EyeMedium gMedium = EyeMedium(0.0, vec3(0.0), false);
#endif

const int kMacroDim = GIGA_MACRO_DIM;         // -D из CMakeLists <- world/types.h
const uint kMacroDimU = uint(kMacroDim);
const uint kBrickGridDim = kMacroDimU >> 3u;
const uint kOccSummaryOff = (kMacroDimU * kMacroDimU * kMacroDimU) >> 5u;
const float kCell = GIGA_CELL_SIZE;
const float kInvCell = 1.0 / kCell;
const float kVoxel = kCell / float(GIGA_SUB_DIM);
const float kInvVoxel = 1.0 / kVoxel;

uint cell_index(ivec3 c) {
    c &= (kMacroDim - 1); // torus: power-of-two wrap is one AND per axis
    return uint(c.x) | (uint(c.y) << 7) | (uint(c.z) << 14);
}

uint brick_index_wrapped(ivec3 wc) {
    return uint(wc.x >> 3) + uint(wc.y >> 3) * kBrickGridDim +
           uint(wc.z >> 3) * (kBrickGridDim * kBrickGridDim);
}

bool brick_non_empty(uint brickIdx) {
    return ((uOcc[kOccSummaryOff + (brickIdx >> 5u)] >> (brickIdx & 31u)) & 1u) != 0u;
}

bool cell_occupied(ivec3 wc, uint brickIdx) {
    uint local = uint(wc.x & 7) | (uint(wc.y & 7) << 3u) | (uint(wc.z & 7) << 6u);
    return ((uOcc[brickIdx * 16u + (local >> 5u)] >> (local & 31u)) & 1u) != 0u;
}

uint occ_word(ivec3 wc, uint brickIdx, out uint bitShift) {
    uint local = uint(wc.x & 7) | (uint(wc.y & 7) << 3u) | (uint(wc.z & 7) << 6u);
    bitShift = local & 31u;
    return uOcc[brickIdx * 16u + (local >> 5u)];
}

bool mask_non_empty(uint ci) {
    uint b = ci * 16u;
    uint m = (uMasks[b] | uMasks[b + 1u] | uMasks[b + 2u] | uMasks[b + 3u])
           | (uMasks[b + 4u] | uMasks[b + 5u] | uMasks[b + 6u] | uMasks[b + 7u])
           | (uMasks[b + 8u] | uMasks[b + 9u] | uMasks[b + 10u] | uMasks[b + 11u])
           | (uMasks[b + 12u] | uMasks[b + 13u] | uMasks[b + 14u] | uMasks[b + 15u]);
    return m != 0u;
}

bool skip_occ_box(inout ivec3 c, inout vec3 tMax, inout float t, inout int axis,
                  vec3 tDelta, vec3 invDelta, ivec3 stp,
                  ivec3 rem, ivec3 boxMask, float tCap) {
    vec3 bMax = tMax + vec3(rem - 1) * tDelta;
    t = min(bMax.x, min(bMax.y, bMax.z));
    if (t > tCap) return true;
    bvec3 eq = equal(bMax, vec3(t));
    bvec3 hitA = bvec3(eq.x, eq.y && !eq.x, !eq.x && !eq.y);
    axis = hitA.x ? 0 : (hitA.y ? 1 : 2);
    ivec3 lo = c & ~boxMask;
    ivec3 hi = lo + boxMask;
    ivec3 maxS = mix(c - lo, hi - c, greaterThan(stp, ivec3(0)));
    ivec3 advS = clamp(ivec3(floor((vec3(t) - tMax) * invDelta)) + 1, ivec3(0), maxS);
    ivec3 nonAxisS = mix(ivec3(0), advS, greaterThanEqual(vec3(t), tMax));
    c += stp * mix(nonAxisS, rem, hitA);
    tMax = mix(tMax + vec3(nonAxisS) * tDelta, bMax + tDelta, hitA);
    return false;
}

const uint kClassBaseMask = 3u;
const uint kClassLightPass = 4u;

uint cell_class(uint ci) { // bits 0..1: 0 empty, 1 full, 2 partial, 3 partial+материя сред; bit 2: kClassLightPass
    return (uClass[ci >> 2] >> ((ci & 3u) * 8u)) & 0xFFu;
}

uint cell_type(uint ci) {
    uint w = uTypes[ci >> 1];
    return (ci & 1u) != 0u ? (w >> 16) & 0xFFFFu : w & 0xFFFFu;
}

bool sub_solid(uint ci, ivec3 s) {
    uint bit = uint(s.x) | (uint(s.y) << 3) | (uint(s.z) << 6);
    return ((uMasks[ci * 16u + (bit >> 5)] >> (bit & 31u)) & 1u) != 0u;
}

uint sub_mat_pg(uint ci, uint pg, ivec3 s) {
    if (pg == 0xFFFFFFFFu) return cell_type(ci);
    uint bit = uint(s.x) | (uint(s.y) << 3) | (uint(s.z) << 6);
    uint w = uPagePool[pg * 256u + (bit >> 1)];
    return (bit & 1u) != 0u ? (w >> 16) & 0xFFFFu : w & 0xFFFFu;
}

uint sub_mat(uint ci, ivec3 s) {
    return sub_mat_pg(ci, uPageIdx[ci], s);
}

// The stain of one sub-voxel ([world/stain.h]): additive RGB painted by
// blood/urine/scorch. RGBA8 in the pool; alpha unused.
vec3 sub_stain(uint ci, ivec3 s) {
    uint pg = uStainIdx[ci];
    if (pg == 0xFFFFFFFFu) return vec3(0.0);
    uint bit = uint(s.x) | (uint(s.y) << 3) | (uint(s.z) << 6);
    uint w = uStainPool[pg * 512u + bit];
    return vec3(float(w & 0xFFu), float((w >> 8) & 0xFFu),
                float((w >> 16) & 0xFFu)) * (1.0 / 255.0);
}

// Solidity of one sub-voxel by GLOBAL (unwrapped) sub coordinates — the AO taps.
bool sub_solid_global(ivec3 g) {
    ivec3 c = ivec3(floor(vec3(g) / 8.0));
    ivec3 wc = c & (kMacroDim - 1);
    uint bi = brick_index_wrapped(wc);
    if (!brick_non_empty(bi) || !cell_occupied(wc, bi)) return false;
    uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
    uint cls = cell_class(ci) & kClassBaseMask;
    if (cls == 0u) return false;
    if (cls == 1u) return true;
    return sub_solid(ci, g - c * 8);
}

struct Hit {
    float t;
    vec3 n;
    uint mat;
    uint ci; // wrapped macro cell index of the solid voxel, for the fluid tint
    ivec3 sub; // the solid atom's local 0..7 coords, for the stain fetch
    bool ok;
    bool sawMedium;
};

vec3 dda_face_normal(int axis, ivec3 stp, vec3 rd) {
    if (axis == 0) return vec3(-float(stp.x), 0.0, 0.0);
    if (axis == 1) return vec3(0.0, -float(stp.y), 0.0);
    if (axis == 2) return vec3(0.0, 0.0, -float(stp.z));
    return -rd;
}

const uint kSkipRmSub     = 1u << 0u;
const uint kSkipRmMed     = 1u << 1u;
const uint kSkipRmAo      = 1u << 2u;
const uint kSkipRmMat     = 1u << 3u;
const uint kSkipRmLit     = 1u << 4u;
const uint kSkipRmFog     = 1u << 5u;
const uint kSkipHalfLight = 1u << 13u;

uint skip_mask() {
    return uint(ub.timeParams.z + 0.5);
}

const float kMarchPlay = 0.0;
const float kMarchOpaque = 1.0;

bool march_cell_solid(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                      vec3 cellLo, float t0, float t1, int axisIn, out Hit h) {
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    for (int i = 0; i < 24; ++i) {
        if (sub_solid(ci, s)) {
            h.t = t;
            h.n = dda_face_normal(axis, stp, rd);
            h.mat = sub_mat(ci, s);
            h.ci = ci;
            h.sub = s;
            h.ok = true;
            return true;
        }
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        axis = xMin ? 0 : (yMin ? 1 : 2);
        t = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        if (t > t1) return false;
        bvec3 smask = bvec3(xMin, yMin, !xMin && !yMin);
        s += mix(ivec3(0), stp, smask);
        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~7u) != 0u) return false;
        sMax += mix(vec3(0.0), sDelta, smask);
    }
    return false;
}

#ifdef GIGA_LIGHT_SAMPLED
bool march_cell_sampled(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                        vec3 cellLo, float t0, float t1, int axisIn,
                        bool isCls3, bool hasLightPass, bool skipMed, out Hit h) {
    uint pg = uPageIdx[ci];
    bool hasMask = !isCls3 || hasLightPass || mask_non_empty(ci);
    if (isCls3 && !hasMask && pg == 0xFFFFFFFFu) {
        uint ct = cell_type(ci);
        if (ct == 0u || kMatPhase[min(ct, kMatSurfaceCount - 1u)] != 0u)
            return false;
        vec3 e = ro + rd * (t0 + 1e-5);
        h.t = t0;
        h.n = dda_face_normal(axisIn, stp, rd);
        h.mat = ct;
        h.ci = ci;
        h.sub = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
        h.ok = true;
        return true;
    }
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    for (int i = 0; i < 24; ++i) {
        bool solid = hasMask && sub_solid(ci, s);
        uint sm = 0u;
        bool hasSm = false;
        if (isCls3 && !solid) {
            uint mm = sub_mat_pg(ci, pg, s);
            if (mm != 0u && kMatPhase[min(mm, kMatSurfaceCount - 1u)] == 0u) {
                solid = true;
                sm = mm;
                hasSm = true;
            }
        }
        if (solid) {
            if (!hasSm) sm = sub_mat_pg(ci, pg, s);
            uint smi = min(sm, kMatSurfaceCount - 1u);
            if (!hasLightPass || skipMed || !eye_medium_glass_mat(smi)) {
                h.t = t;
                h.n = dda_face_normal(axis, stp, rd);
                h.mat = sm;
                h.ci = ci;
                h.sub = s;
                h.ok = true;
                return true;
            }
        }
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        axis = xMin ? 0 : (yMin ? 1 : 2);
        t = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        if (t > t1) return false;
        bvec3 smask = bvec3(xMin, yMin, !xMin && !yMin);
        s += mix(ivec3(0), stp, smask);
        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~7u) != 0u) return false;
        sMax += mix(vec3(0.0), sDelta, smask);
    }
    return false;
}

EyeMedium march_medium_only(vec3 ro, vec3 rd, float maxT) {
    EyeMedium m = eye_medium_none();
    if (maxT <= 1e-4) return m;
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);

    ivec3 c = ivec3(floor(ro * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    float t = 0.0;

    for (int i = 0; i < 160; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        bool xLtY = tMax.x < tMax.y;
        bool xMin = xLtY && (tMax.x < tMax.z);
        bool yMin = !xLtY && (tMax.y < tMax.z);
        float tStep = xMin ? tMax.x : (yMin ? tMax.y : tMax.z);
        if (brick_non_empty(bi) && cell_occupied(wc, bi)) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint clsRaw = cell_class(ci);
            bool matter = (clsRaw & kClassBaseMask) == 3u;
            bool hasLightPass = (clsRaw & kClassLightPass) != 0u;
            if (matter || hasLightPass) {
                float tExit = min(tStep, maxT);
                uint pg = uPageIdx[ci];
                bool hasMask = hasLightPass || mask_non_empty(ci);
                if (matter && !hasMask && pg == 0xFFFFFFFFu) {
                    uint mm = cell_type(ci);
                    if (mm != 0u && kMatPhase[min(mm, kMatSurfaceCount - 1u)] != 0u) {
                        eye_medium_matter(m, mm, max(tExit - t, 0.0));
                        if (m.depth > kMediumOpaque) return m;
                    }
                } else {
                    vec3 cellLo = vec3(c) * kCell;
                    vec3 e = ro + rd * (t + 1e-5);
                    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
                    vec3 sb = cellLo + (vec3(s) + max(sgn, vec3(0.0))) * kVoxel;
                    vec3 sMax = (sb - ro) * rinv;
                    vec3 sDelta = vec3(kVoxel) * abs(rinv);
                    float st = t;
                    for (int k = 0; k < 24; ++k) {
                        bool sxLtY = sMax.x < sMax.y;
                        bool sxMin = sxLtY && (sMax.x < sMax.z);
                        bool syMin = !sxLtY && (sMax.y < sMax.z);
                        float stStep = sxMin ? sMax.x : (syMin ? sMax.y : sMax.z);
                        float tNext = min(stStep, tExit);
                        bool solid = hasMask && sub_solid(ci, s);
                        if (matter && !solid) {
                            uint mm = sub_mat_pg(ci, pg, s);
                            if (mm != 0u && kMatPhase[min(mm, kMatSurfaceCount - 1u)] != 0u)
                                eye_medium_matter(m, mm, max(tNext - st, 0.0));
                        } else if (solid && hasLightPass) {
                            uint smi = min(sub_mat_pg(ci, pg, s), kMatSurfaceCount - 1u);
                            if (eye_medium_glass_mat(smi))
                                eye_medium_glass(m, smi, max(tNext - st, 0.0));
                        }
                        if (m.depth > kMediumOpaque) return m;
                        st = stStep;
                        if (st > tExit) break;
                        bvec3 smask = bvec3(sxMin, syMin, !sxMin && !syMin);
                        s += mix(ivec3(0), stp, smask);
                        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~7u) != 0u) break;
                        sMax += mix(vec3(0.0), sDelta, smask);
                    }
                }
            }
        }
        t = tStep;
        if (t >= maxT) return m;
        bvec3 cmask = bvec3(xMin, yMin, !xMin && !yMin);
        c += mix(ivec3(0), stp, cmask);
        tMax += mix(vec3(0.0), tDelta, cmask);
    }
    return m;
}
#else
float gas_density_noise(vec3 p) {
    vec3 q = p + vec3(0.0, 0.0, -ub.timeParams.x * 0.18);
    float n1 = vnoise(q.xy * 0.85 + vec2(q.z * 0.57, -q.z * 0.39));
    float n2 = vnoise(q.yz * 1.45 + vec2(-q.x * 0.61, q.x * 0.43));
    return 0.55 + 0.90 * (0.62 * n1 + 0.38 * n2);
}

void accum_gas_filtered(uint ci, uint pg, ivec3 wc, vec3 cellLo, vec3 pMid,
                        float segM, uint mmExact, vec3 gj, inout bool medDone) {
    vec3 u = clamp((pMid - cellLo) * kInvVoxel, vec3(0.0), vec3(7.999));
    ivec3 sGas = ivec3(floor(u + (gj - 0.5) * 1.15));
    uint mmGas = 0u;
    if (((uint(sGas.x) | uint(sGas.y) | uint(sGas.z)) & ~7u) == 0u) {
        mmGas = sub_mat_pg(ci, pg, sGas);
    } else {
        ivec3 cOff = ivec3(greaterThanEqual(sGas, ivec3(8))) - ivec3(lessThan(sGas, ivec3(0)));
        ivec3 nwc = (wc + cOff) & (kMacroDim - 1);
        uint nci = uint(nwc.x) | (uint(nwc.y) << 7) | (uint(nwc.z) << 14);
        if ((cell_class(nci) & kClassBaseMask) == 3u)
            mmGas = sub_mat(nci, sGas - cOff * 8);
    }
    bool hitGas = mmGas != 0u && kMatPhase[min(mmGas, kMatSurfaceCount - 1u)] == 2u;
    if (hitGas) {
        float w = mmExact != 0u ? 1.0 : 0.60;
        eye_medium_matter(gMedium, mmGas, segM * w * gas_density_noise(pMid));
    } else if (mmExact != 0u) {
        eye_medium_matter(gMedium, mmExact, segM * 0.40 * gas_density_noise(pMid));
    }
    if (gMedium.depth > kMediumOpaque) medDone = true;
}

bool march_cell(uint ci, ivec3 wc, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                vec3 cellLo, float t0, float t1, int axisIn, bool isCls3,
                bool hasLightPass, bool skipMed, float jitter,
                inout bool medDone, out Hit h) {
    uint pg = uPageIdx[ci];
    bool hasMask = !isCls3 || hasLightPass || mask_non_empty(ci);
    if (isCls3 && !hasMask && pg == 0xFFFFFFFFu) {
        float segLen = t1 - t0;
        if (segLen <= 1e-5) return false;
        uint mm = cell_type(ci);
        if (mm == 0u) return false;
        uint ph = kMatPhase[min(mm, kMatSurfaceCount - 1u)];
        if (ph == 0u) {
            vec3 e = ro + rd * (t0 + 1e-5);
            h.t = t0;
            h.n = dda_face_normal(axisIn, stp, rd);
            h.mat = mm;
            h.ci = ci;
            h.sub = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
            h.ok = true;
            return true;
        }
        if (!medDone) {
            float effLen = ph == 2u
                ? segLen * gas_density_noise(ro + rd * (t0 + segLen * (0.25 + 0.5 * jitter)))
                : segLen;
            eye_medium_matter(gMedium, mm, effLen);
            if (gMedium.depth > kMediumOpaque) medDone = true;
        }
        return false;
    }
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    vec3 jBase = vec3(jitter, fract(jitter * 1.61803399 + 0.37),
                      fract(jitter * 2.61803399 + 0.71));
    for (int i = 0; i < 24; ++i) {
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        float tStep = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        float tNext = min(tStep, t1);
        float segM = max(tNext - t, 0.0);
        bool solid = hasMask && sub_solid(ci, s);
        uint sm = 0u;
        bool hasSm = false;
        if (isCls3 && !solid) {
            uint mm = sub_mat_pg(ci, pg, s);
            uint ph = mm != 0u ? kMatPhase[min(mm, kMatSurfaceCount - 1u)] : 2u;
            if (mm != 0u && ph == 0u) {
                solid = true;
                sm = mm;
                hasSm = true;
            } else if (!medDone) {
                if (mm != 0u && ph == 1u) {
                    eye_medium_matter(gMedium, mm, segM);
                    if (gMedium.depth > kMediumOpaque) medDone = true;
                } else {
                    vec3 pMid = ro + rd * (0.5 * (t + tNext));
                    vec3 gj = fract(jBase + float(i) * vec3(0.75487767, 0.56984029, 0.43015971));
                    accum_gas_filtered(ci, pg, wc, cellLo, pMid, segM, mm, gj, medDone);
                }
            }
        }
        if (solid) {
            if (!hasSm) sm = sub_mat_pg(ci, pg, s);
            uint smi = min(sm, kMatSurfaceCount - 1u);
            if (hasLightPass && !skipMed && eye_medium_glass_mat(smi)) {
                if (!medDone) {
                    eye_medium_glass(gMedium, smi, segM);
                    if (gMedium.depth > kMediumOpaque) medDone = true;
                }
            } else {
                h.t = t;
                h.n = dda_face_normal(axis, stp, rd);
                h.mat = sm;
                h.ci = ci;
                h.sub = s;
                h.ok = true;
                return true;
            }
        }
        axis = xMin ? 0 : (yMin ? 1 : 2);
        t = tStep;
        if (t > t1) return false;
        bvec3 smask = bvec3(xMin, yMin, !xMin && !yMin);
        s += mix(ivec3(0), stp, smask);
        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~7u) != 0u) return false;
        sMax += mix(vec3(0.0), sDelta, smask);
    }
    return false;
}
#endif

Hit march(vec3 ro, vec3 rd, float tCap, float jitter) {
    const uint skip = skip_mask();
    const bool opaqueMode = pc.fog.z == kMarchOpaque || (skip & kSkipRmSub) != 0u;
    const bool skipMed = (skip & kSkipRmMed) != 0u;
    Hit h;
    h.sawMedium = false;

    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);
    bvec3 posStp = greaterThan(stp, ivec3(0));

    ivec3 c = ivec3(floor(ro * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    vec3 invDelta = abs(rd) * kInvCell;
    float t = 0.0;
    int axis = -1;
    uint lastBi = 0xFFFFFFFFu;
#ifndef GIGA_LIGHT_SAMPLED
    bool medDone = skipMed;
#endif

    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        if (bi != lastBi) {
            if (!brick_non_empty(bi)) {
                ivec3 c7 = c & 7;
                ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
                if (skip_occ_box(c, tMax, t, axis, tDelta, invDelta, stp, rem, ivec3(7), tCap))
                    break;
                continue;
            }
            lastBi = bi;
        }
        uint bitShift;
        uint occW = occ_word(wc, bi, bitShift);
        if (occW == 0u) {
            ivec2 cyx = c.xy & ivec2(7, 3);
            ivec3 rem = ivec3(mix(cyx + 1, ivec2(8, 4) - cyx, posStp.xy), 1);
            if (skip_occ_box(c, tMax, t, axis, tDelta, invDelta, stp, rem, ivec3(7, 3, 0), tCap))
                break;
            continue;
        }
        if (((occW >> bitShift) & 1u) != 0u) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint clsRaw = cell_class(ci);
            uint cls = clsRaw & kClassBaseMask;
            if (cls != 0u) {
                if (opaqueMode) {
                    h.t = t;
                    h.n = dda_face_normal(axis, stp, rd);
                    h.mat = sub_mat(ci, ivec3(4));
                    h.ci = ci;
                    h.sub = ivec3(4);
                    h.ok = true;
                    return h;
                }
                bool hasLightPass = (clsRaw & kClassLightPass) != 0u;
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                if (cls == 1u) {
                    vec3 q = ro + rd * (t + 1e-4);
                    ivec3 s = clamp(ivec3(floor((q - vec3(c) * kCell) * kInvVoxel)),
                                    ivec3(0), ivec3(7));
                    uint em = sub_mat(ci, s);
                    uint emi = min(em, kMatSurfaceCount - 1u);
                    bool glassEntry = hasLightPass && !skipMed && eye_medium_glass_mat(emi);
                    if (!glassEntry) {
                        h.t = t;
                        h.n = dda_face_normal(axis, stp, rd);
                        h.mat = em;
                        h.ci = ci;
                        h.sub = s;
                        h.ok = true;
                        return h;
                    }
                }
                if (cls == 3u || hasLightPass) h.sawMedium = true;
#ifdef GIGA_LIGHT_SAMPLED
                if (cls == 2u && !hasLightPass) {
                    if (march_cell_solid(ci, ro, rd, rinv, stp, vec3(c) * kCell,
                                         t, min(tExit, tCap), axis, h))
                        return h;
                } else {
                    if (march_cell_sampled(ci, ro, rd, rinv, stp, vec3(c) * kCell,
                                           t, min(tExit, tCap), axis, cls == 3u,
                                           hasLightPass, skipMed, h))
                        return h;
                }
#else
                if (cls == 2u && !hasLightPass) {
                    if (march_cell_solid(ci, ro, rd, rinv, stp, vec3(c) * kCell,
                                         t, min(tExit, tCap), axis, h))
                        return h;
                } else {
                    if (march_cell(ci, wc, ro, rd, rinv, stp, vec3(c) * kCell, t,
                                   min(tExit, tCap), axis, cls == 3u, hasLightPass,
                                   skipMed, jitter, medDone, h))
                        return h;
                }
#endif
            }
        }
        bool xLtY = tMax.x < tMax.y;
        bool xMin = xLtY && (tMax.x < tMax.z);
        bool yMin = !xLtY && (tMax.y < tMax.z);
        axis = xMin ? 0 : (yMin ? 1 : 2);
        t = xMin ? tMax.x : (yMin ? tMax.y : tMax.z);
        if (t > tCap) break;
        bvec3 cmask = bvec3(xMin, yMin, !xMin && !yMin);
        c += mix(ivec3(0), stp, cmask);
        tMax += mix(vec3(0.0), tDelta, cmask);
    }
    h.t = tCap;
    h.n = vec3(0.0, 0.0, 1.0);
    h.mat = 0u;
    h.ci = 0u;
    h.sub = ivec3(0);
    h.ok = false;
    return h;
}

float voxel_ao(vec3 hitP, vec3 n) {
    ivec3 ni = ivec3(round(n));
    ivec3 g = ivec3(floor(hitP / kVoxel - 0.5 * vec3(ni))); // the solid voxel
    ivec3 a = g + ni;                                       // its air neighbour
    ivec3 u = abs(ni.x) == 1 ? ivec3(0, 1, 0) : ivec3(1, 0, 0);
    ivec3 v = abs(ni.z) == 1 ? ivec3(0, 1, 0) : ivec3(0, 0, 1);
    vec3 f = fract(hitP / kVoxel);
    float fu = dot(f, vec3(u));
    float fv = dot(f, vec3(v));
    int du = fu > 0.5 ? 1 : -1;
    int dv = fv > 0.5 ? 1 : -1;
    float wu = abs(fu - 0.5) * 2.0;
    float wv = abs(fv - 0.5) * 2.0;
    float s1 = sub_solid_global(a + u * du) ? 1.0 : 0.0;
    float s2 = sub_solid_global(a + v * dv) ? 1.0 : 0.0;
    float s3 = sub_solid_global(a + u * du + v * dv) ? 1.0 : 0.0;
    // Both edges solid = a closed inside corner: full occlusion, like the
    // special case in corner_ao that stops seams glowing.
    float occ = (s1 > 0.5 && s2 > 0.5)
                    ? max(wu, wv)
                    : (s1 * wu + s2 * wv + s3 * min(wu, wv) * 0.75) / 2.35;
    return 1.0 - clamp(occ, 0.0, 1.0);
}

bool shadow_cell_occluded(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                          vec3 cellLo, float t0, float t1, bool hasLightPass) {
    uint pg = hasLightPass ? uPageIdx[ci] : 0xFFFFFFFFu;
    if (hasLightPass && pg == 0xFFFFFFFFu) {
        if (kMatLightPass[min(cell_type(ci), kMatSurfaceCount - 1u)] != 0u)
            return false;
        hasLightPass = false;
    }
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    for (int i = 0; i < 24; ++i) {
        if (sub_solid(ci, s) &&
            (!hasLightPass ||
             kMatLightPass[min(sub_mat_pg(ci, pg, s), kMatSurfaceCount - 1u)] == 0u))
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

float giga_shadow(vec3 p, vec3 dirToLight, float dist) {
    if (dist <= 0.0) return 1.0;
    vec3 rd = dirToLight;
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);
    bvec3 posStp = greaterThan(stp, ivec3(0));
    ivec3 c = ivec3(floor(p * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kCell;
    vec3 tMax = (bound - p) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    vec3 invDelta = abs(rd) * kInvCell;
    float t = 0.0;
    int dummyAxis = 0;
    uint lastBi = 0xFFFFFFFFu;
    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        if (bi != lastBi) {
            if (!brick_non_empty(bi)) {
                ivec3 c7 = c & 7;
                ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
                if (skip_occ_box(c, tMax, t, dummyAxis, tDelta, invDelta, stp, rem, ivec3(7), dist))
                    return 1.0;
                continue;
            }
            lastBi = bi;
        }
        uint bitShift;
        uint occW = occ_word(wc, bi, bitShift);
        if (occW == 0u) {
            ivec2 cyx = c.xy & ivec2(7, 3);
            ivec3 rem = ivec3(mix(cyx + 1, ivec2(8, 4) - cyx, posStp.xy), 1);
            if (skip_occ_box(c, tMax, t, dummyAxis, tDelta, invDelta, stp, rem, ivec3(7, 3, 0), dist))
                return 1.0;
            continue;
        }
        if (((occW >> bitShift) & 1u) != 0u) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint cls = cell_class(ci);
            if (cls == 1u) return 0.0;
            uint baseCls = cls & kClassBaseMask;
            if (baseCls != 0u && (baseCls != 3u || mask_non_empty(ci))) {
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                if (shadow_cell_occluded(ci, p, rd, rinv, stp, vec3(c) * kCell, t,
                                         min(tExit, dist),
                                         (cls & kClassLightPass) != 0u))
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

void main() {
    vec4 p0 = ub.invViewProj * vec4(vNdc, 0.0, 1.0);
    vec4 p1 = ub.invViewProj * vec4(vNdc, 1.0, 1.0);
    float w0 = abs(p0.w) > 1e-6 ? p0.w : (p0.w < 0.0 ? -1e-6 : 1e-6);
    float w1 = abs(p1.w) > 1e-6 ? p1.w : (p1.w < 0.0 ? -1e-6 : 1e-6);
    vec3 ro = pc.camPos.xyz;
    vec3 rayVec = p1.xyz / w1 - p0.xyz / w0;
    float rayLenSq = dot(rayVec, rayVec);
    vec3 rd = rayLenSq > 1e-12 ? rayVec * inversesqrt(rayLenSq) : vec3(0.0, 1.0, 0.0);

    const uint skip = skip_mask();
#ifndef GIGA_LIGHT_SAMPLED
    uint frameIdx = uint(ub.timeParams.w + 0.5);
    float jitter = temporal_ign_jitter(gl_FragCoord.xy, frameIdx);
#else
    float jitter = 0.0;
#endif
    Hit h = march(ro, rd, pc.fog.y, jitter);
#ifdef GIGA_LIGHT_HALF
    {
        float maxDist = h.ok ? min(h.t, pc.fog.y) : pc.fog.y;
        float fogT = (skip & kSkipRmFog) == 0u
                         ? march_volumetric_fog_steps(ro, rd, maxDist, jitter,
                                                      ub.timeParams.y, 6)
                         : 1.0;
        vec4 curVol = eye_medium_pack(gMedium, fogT);
        vec3 n = h.ok ? normalize(h.n) : vec3(0.0);
        outHalfVol = reproject_half_vol(curVol, ro, rd, maxDist, h.ok, n);
        if (!h.ok) {
            outLightDiffuse = vec4(0.0, 0.0, 0.0, -1.0);
            outLightSpec = vec4(0.0);
            return;
        }
        vec3 dd = vec3(0.0), ss = vec3(0.0);
        if ((skip & kSkipRmLit) == 0u) {
            vec3 P = ro + rd * h.t;
            float d = max(h.t, 0.0);
            vec3 V = -rd;
            uint mid = min(h.mat, kMatSurfaceCount - 1u);
            float specPow, specIntensity;
            spec_terms(kMatRoughness[mid], specPow, specIntensity);
            surface_light(P, n, V, specPow, specIntensity, pc.torus.x, d, pc.fog.x,
                          dd, ss);
        }
        outLightDiffuse = vec4(dd, h.t);
        outLightSpec = vec4(ss, encode_face_normal(n));
    }
#else
    if (!h.ok) {
        vWorldPos = ro + rd * pc.fog.y;
        vec3 miss = vec3(0.0);
#ifdef GIGA_LIGHT_SAMPLED
        if ((skip & kSkipHalfLight) == 0u && (skip & kSkipRmMed) == 0u) {
            vec4 hv = sample_half_vol_miss();
            miss = display_encode(hv.rgb);
        }
#else
        if (gMedium.depth > 0.0)
            miss = display_encode(eye_medium_colour(gMedium) *
                                  (1.0 - exp(-gMedium.depth)));
#endif
        outColor = vec4(miss, 1.0);
        gl_FragDepth = 1.0;
        return;
    }

    vWorldPos = ro + rd * h.t;
    uint mid = min(h.mat, kMatSurfaceCount - 1u);
    vec3 baseColor = h.mat < kMatSurfaceCount ? kMatAlbedo[mid] : vec3(1.0, 0.0, 1.0);
    vec3 stain = sub_stain(h.ci, h.sub);
    float stainAmt = max(stain.r, max(stain.g, stain.b));
    if (stainAmt > 0.0)
        baseColor = mix(baseColor, stain * 0.85, clamp(stainAmt * 1.2, 0.0, 0.92));
    vAo = (skip & kSkipRmAo) != 0u ? 1.0 : voxel_ao(vWorldPos, h.n);

    vec4 clip = pc.viewProj * vec4(vWorldPos, 1.0);
    gl_FragDepth = abs(clip.w) > 1e-6 ? clamp(clip.z / clip.w, 0.0, 1.0) : 1.0;

    vec3 geomN = normalize(h.n);
    MatLook look;
    if ((skip & kSkipRmMat) != 0u) {
        look.albedo = pow(max(baseColor, vec3(0.0)), vec3(kGamma));
        look.n = geomN;
        look.roughness = kMatRoughness[mid];
    } else {
        look = material_look(mid, baseColor, vWorldPos, geomN);
    }
    vec3 albedo = look.albedo;
    vec3 n = look.n;

    float d = max(h.t, 0.0);
    vec3 V = -rd;

    float specPow, specIntensity;
    spec_terms(look.roughness, specPow, specIntensity);

    vec3 directDiffuse = vec3(0.0), directSpec = vec3(0.0);
#ifdef GIGA_LIGHT_SAMPLED
    vec4 halfVol = vec4(0.0, 0.0, 0.0, 1.0);
    bool volValid = false;
    vec3 tailD = vec3(0.0), tailS = vec3(0.0);
    if ((skip & kSkipHalfLight) == 0u)
        sample_half_light_and_vol(d, geomN, tailD, tailS, halfVol, volValid);
    if ((skip & kSkipRmLit) == 0u) {
        surface_light(vWorldPos, n, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);
        directDiffuse += tailD;
        directSpec += tailS;
    }
#else
    if ((skip & kSkipRmLit) == 0u)
        surface_light(vWorldPos, n, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);
#endif

    vec3 amb = (skip & kSkipRmLit) == 0u ? bounce_light(vWorldPos, n, albedo, pc.torus.x)
                                         : vec3(0.0);

    float ao = kAoFloor + (1.0 - kAoFloor) * pow(clamp(vAo, 0.0, 1.0), 1.15);
    float aoDirect = mix(1.0, ao, pc.torus.y);
    vec3 lit = pbr_combine(albedo, n, V, look.roughness, material_metallic(mid),
                           amb, directDiffuse, directSpec, ao, aoDirect);

    lit += albedo * kMatEmissive[mid];

    float samosborPulse = ub.timeParams.y;
    float timeSec = ub.timeParams.x;

#ifdef GIGA_LIGHT_SAMPLED
    if ((skip & kSkipHalfLight) == 0u) {
        if (!h.sawMedium) {
            if ((skip & kSkipRmFog) == 0u) {
                bool pureFog = volValid && max(halfVol.r, max(halfVol.g, halfVol.b)) <= 1e-4;
                lit *= pureFog ? halfVol.a : volumetric_fog_fast(min(d, pc.fog.y), samosborPulse);
            }
        } else if (volValid) {
            if ((skip & (kSkipRmFog | kSkipRmMed)) != (kSkipRmFog | kSkipRmMed))
                lit = eye_medium_apply_packed(lit, halfVol);
        } else {
            if ((skip & kSkipRmFog) == 0u)
                lit *= volumetric_fog_fast(min(d, pc.fog.y), samosborPulse);
            if ((skip & kSkipRmMed) == 0u)
                lit = eye_medium_apply(lit, march_medium_only(ro, rd, d));
        }
    } else if ((skip & kSkipRmFog) == 0u) {
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y,
                           gl_FragCoord.xy, samosborPulse);
    }
#else
    if ((skip & kSkipRmFog) == 0u)
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y,
                           gl_FragCoord.xy, samosborPulse);

    if ((skip & kSkipRmMed) == 0u)
        lit = eye_medium_apply(lit, gMedium);
#endif

    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               samosborPulse, timeSec),
                    1.0);
#endif
}
