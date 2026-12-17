#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vNdc;
#ifdef GIGA_LIGHT_HALF
layout(location = 0) out vec4 outLightDiffuse; // rgb = диффуз до альбедо, a = t (м; <0 = промах)
layout(location = 1) out vec4 outLightSpec;    // rgb = спекуляр (окрашен светом)
#else
layout(location = 0) out vec4 outColor;
#endif

#define GIGA_TEX_SET 2
#include "material_look.glsl"

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#define GIGA_BOUNCE_OCCLUDER 1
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
    vec4 timeParams; // x = timeSec, y = samosborPulse, z = GIGA_SKIP mask
} ub;
layout(set = 0, binding = 6, std430) readonly buffer OccBuf { uint uOcc[]; };
layout(set = 0, binding = 7, std430) readonly buffer StainIdxBuf { uint uStainIdx[]; }; // 1/cell
layout(set = 0, binding = 8, std430) readonly buffer StainPool { uint uStainPool[]; };  // 512 u32/page (RGBA8)
layout(set = 0, binding = 9, std430) readonly buffer ShieldBuf { uint uShield[]; };

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;   // xyz = camera world position, w = unused (0)
    vec4 fog;      // x = fog start, y = fog end, z = marchMode (0 play, 1 opaque), w = ambient
    vec4 torus;    // x = wrap period, y = AO direct share, w = uTime
} pc;

#ifdef GIGA_LIGHT_SAMPLED
#ifdef GIGA_ALBEDO_ARRAY
layout(set = 3, binding = 0) uniform sampler2D uHalfDiffuse;
layout(set = 3, binding = 1) uniform sampler2D uHalfSpec;
#else
layout(set = 2, binding = 0) uniform sampler2D uHalfDiffuse;
layout(set = 2, binding = 1) uniform sampler2D uHalfSpec;
#endif

void sample_half_light(float d, out vec3 outDiff, out vec3 outSpec) {
    vec2 hxy = gl_FragCoord.xy * 0.5 - 0.5;
    ivec2 base = ivec2(floor(hxy));
    vec2 f = hxy - vec2(base);
    ivec2 sz = textureSize(uHalfDiffuse, 0);
    vec3 accD = vec3(0.0), accS = vec3(0.0);
    float accW = 0.0;
    vec3 bestD = vec3(0.0), bestS = vec3(0.0);
    float bestErr = 1e30;
    float invDenom = 1.0 / max(d, 1.0);
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        ivec2 c = clamp(base + o, ivec2(0), sz - 1);
        vec4 sd = texelFetch(uHalfDiffuse, c, 0);
        if (sd.a < 0.0 || isnan(sd.a)) continue; // полутексель промахнулся (пустота/даль)
        vec4 sp = texelFetch(uHalfSpec, c, 0);
        vec3 dCol = max(mix(sd.rgb, vec3(0.0), isnan(sd.rgb)), vec3(0.0));
        vec3 sCol = max(mix(sp.rgb, vec3(0.0), isnan(sp.rgb)), vec3(0.0));
        float bw = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        float err = abs(sd.a - d) * invDenom;
        float w = bw / (1.0 + 32.0 * err);
        accD += dCol * w;
        accS += sCol * w;
        accW += w;
        if (err < bestErr) { bestErr = err; bestD = dCol; bestS = sCol; }
    }
    if (bestErr < 1e20) {
        float depthTrust = 1.0 / (1.0 + 3.5 * bestErr * bestErr);
        if (accW > 1e-4) {
            float invW = depthTrust / accW;
            outDiff = accD * invW;
            outSpec = accS * invW;
        } else {
            outDiff = bestD * depthTrust;
            outSpec = bestS * depthTrust;
        }
    } else {
        outDiff = vec3(0.0);
        outSpec = vec3(0.0);
    }
}
#endif

vec3 vWorldPos;
float vAo;

#include "eye_medium.glsl"
EyeMedium gMedium = EyeMedium(0.0, vec3(0.0), vec3(0.0), vec3(0.0), false);
bool  gGlassHit = false;
float gGlassT = 0.0;
float gGlassDepth = 0.0;
vec3  gGlassN = vec3(0.0, 0.0, 1.0);
uint  gGlassMat = 0u;
bool  gLiqHit = false;
float gLiqT = 0.0;
vec3  gLiqN = vec3(0.0, 0.0, 1.0);
float gGasT = -1.0;

const int kMacroDim = GIGA_MACRO_DIM;         // -D из CMakeLists <- world/types.h
const uint kMacroDimU = uint(kMacroDim);
const uint kBrickGridDim = kMacroDimU >> 3u;
const uint kOccSummaryOff = (kMacroDimU * kMacroDimU * kMacroDimU) >> 5u;
const float kCell = GIGA_CELL_SIZE;
const float kInvCell = 1.0 / kCell;
const float kVoxel = kCell / float(GIGA_SUB_DIM);
const float kInvVoxel = 1.0 / kVoxel;
const int kSubDdaMax = 3 * GIGA_SUB_DIM; // 8^3 диагональ <= 3*(N-1)+1 = 22; 3*N с запасом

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

const uint kRmCells = kMacroDimU * kMacroDimU * kMacroDimU;
const uint kShieldBitsWords = kRmCells >> 5u;
const uint kShieldIdxOff = kShieldBitsWords;
const uint kShieldPoolOff = kShieldIdxOff + (kRmCells >> 1u);
const uint kShieldNone = 0xFFFFu;
const uint kShieldFull = 0xFFFEu;

bool sub_shielded(uint ci, ivec3 s) {
    if (((uShield[ci >> 5u] >> (ci & 31u)) & 1u) == 0u) return false;
    uint w = uShield[kShieldIdxOff + (ci >> 1u)];
    uint slot = (ci & 1u) != 0u ? (w >> 16u) & 0xFFFFu : w & 0xFFFFu;
    if (slot == kShieldNone) return false;
    if (slot == kShieldFull) return true;
    uint bit = uint(s.x) | (uint(s.y) << 3u) | (uint(s.z) << 6u);
    return ((uShield[kShieldPoolOff + slot * 16u + (bit >> 5u)] >> (bit & 31u)) & 1u) != 0u;
}

// Solidity of one sub-voxel by GLOBAL (unwrapped) sub coordinates — the AO taps.
bool sub_solid_global(ivec3 g) {
    ivec3 wc = (g >> 3) & (kMacroDim - 1);
    uint bi = brick_index_wrapped(wc);
    if (!brick_non_empty(bi) || !cell_occupied(wc, bi)) return false;
    uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
    uint cls = cell_class(ci) & kClassBaseMask;
    if (cls == 0u) return false;
    if (cls == 1u) return true;
    return sub_solid(ci, g & 7);
}

struct Hit {
    float t;
    vec3 n;
    uint mat;
    uint ci; // wrapped macro cell index of the solid voxel, for the fluid tint
    ivec3 sub; // the solid atom's local 0..7 coords, for the stain fetch
    bool ok;
};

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

vec3 dda_face_normal(int axis, ivec3 stp, vec3 rd) {
    if (axis == 0) return vec3(-float(stp.x), 0.0, 0.0);
    if (axis == 1) return vec3(0.0, -float(stp.y), 0.0);
    if (axis == 2) return vec3(0.0, 0.0, -float(stp.z));
    return -rd;
}

bool march_cell_solid(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                      vec3 cellLo, float t0, float t1, int axisIn, out Hit h) {
    vec3 e = ro + rd * (t0 + max(1e-5, t0 * 2e-6));
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    for (int i = 0; i < kSubDdaMax; ++i) {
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

bool march_cell(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp, vec3 cellLo,
                float t0, float t1, int axisIn, bool matter, bool hasLightPass,
                bool skipMed, out Hit h) {
    uint pg = uPageIdx[ci];
    vec3 e = ro + rd * (t0 + max(1e-5, t0 * 2e-6));
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    for (int i = 0; i < kSubDdaMax; ++i) {
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        float tStep = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        float segM = max(min(tStep, t1) - t, 0.0);
        bool solid = sub_solid(ci, s);
        uint sm = 0u;
        bool hasSm = false;
        if (matter && !solid) {
            uint mm = sub_mat_pg(ci, pg, s);
            uint mmi = min(mm, kMatSurfaceCount - 1u);
            if (mm != 0u && kMatPhase[mmi] == 0u) {
                solid = true;
                sm = mm;
                hasSm = true;
            } else if (mm != 0u) {
#ifdef GIGA_LIGHT_HALF
                float kH = kMatPhase[mmi] == 1u ? kAbsorbLiquid : kAbsorbGasClear;
                gMedium.depth += kH * max(segM, 0.0);
#else
                if (kMatPhase[mmi] == 1u) {
                    if (!gLiqHit) {
                        gLiqHit = true;
                        gLiqT = t;
                        gLiqN = dda_face_normal(axis, stp, rd);
                    }
                } else if (gGasT < 0.0) {
                    gGasT = t;
                }
                eye_medium_matter(gMedium, mm, segM);
#endif
            }
        }
        if (solid) {
            if (!hasSm) sm = sub_mat_pg(ci, pg, s);
            uint smi = min(sm, kMatSurfaceCount - 1u);
            if (hasLightPass && !skipMed && eye_medium_glass_mat(smi)) {
#ifndef GIGA_LIGHT_HALF
                if (!gGlassHit) {
                    gGlassHit = true;
                    gGlassT = t;
                    gGlassN = dda_face_normal(axis, stp, rd);
                    gGlassMat = smi;
                }
                gGlassDepth += kAbsorbGlass * max(segM, 0.0);
#endif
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

Hit march(vec3 ro, vec3 rd, float tCap) {
    const uint skip = skip_mask();
    const bool opaqueMode = pc.fog.z == kMarchOpaque || (skip & kSkipRmSub) != 0u;
    const bool skipMed = (skip & kSkipRmMed) != 0u;
    Hit h;

    // Degenerate components poison 1/rd with NaNs at exact cell boundaries.
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);

    ivec3 c = ivec3(floor(ro * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    float t = 0.0;
    int axis = -1;

    // 64-cell fog radius; sqrt(3) diagonal and slack bound the loop.
    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        if (!brick_non_empty(bi)) {
            ivec3 bc = c >> 3;
            ivec3 c7 = c & 7;
            bvec3 posStp = greaterThan(stp, ivec3(0));
            ivec3 rem = mix(c7 + 1, 8 - c7, posStp);
            vec3 bMax = tMax + vec3(rem - 1) * tDelta;
            bool bxLtY = bMax.x < bMax.y;
            bool bxMin = bxLtY && (bMax.x < bMax.z);
            bool byMin = !bxLtY && (bMax.y < bMax.z);
            axis = bxMin ? 0 : (byMin ? 1 : 2);
            t = bxMin ? bMax.x : (byMin ? bMax.y : bMax.z);
            if (t > tCap) break;
            bvec3 hitA = bvec3(bxMin, byMin, !bxMin && !byMin);
            ivec3 maxS = mix(c - (bc << 3), (bc << 3) + 7 - c, posStp);
            ivec3 advS = clamp(ivec3(floor((vec3(t) - tMax) * (abs(rd) * kInvCell))) + 1, ivec3(0), maxS);
            ivec3 nonAxisS = mix(ivec3(0), advS, greaterThanEqual(vec3(t), tMax));
            c += stp * mix(nonAxisS, rem, hitA);
            tMax = mix(tMax + vec3(nonAxisS) * tDelta, bMax + tDelta, hitA);
            continue;
        }
        if (cell_occupied(wc, bi)) {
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
                if (cls == 2u && !hasLightPass) {
                    if (march_cell_solid(ci, ro, rd, rinv, stp, vec3(c) * kCell,
                                         t, min(tExit, tCap), axis, h))
                        return h;
                } else {
                    if (march_cell(ci, ro, rd, rinv, stp, vec3(c) * kCell, t,
                                   min(tExit, tCap), axis, cls == 3u && !skipMed,
                                   hasLightPass, skipMed, h))
                        return h;
                }
                if (!skipMed && gMedium.depth > kMediumOpaque) {
                    h.t = min(tExit, tCap);
                    h.n = vec3(0.0, 0.0, 1.0);
                    h.mat = 0u;
                    h.ci = 0u;
                    h.sub = ivec3(0);
                    h.ok = false;
                    return h;
                }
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
    vec3 pVox = hitP * kInvVoxel;
    ivec3 g = ivec3(floor(pVox - 0.5 * vec3(ni)));
    ivec3 a = g + ni;
    ivec3 u = abs(ni.x) == 1 ? ivec3(0, 1, 0) : ivec3(1, 0, 0);
    ivec3 v = abs(ni.z) == 1 ? ivec3(0, 1, 0) : ivec3(0, 0, 1);
    vec3 f = fract(pVox);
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
                    : (s1 * wu + s2 * wv + s3 * min(wu, wv)) / 3.0;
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
    vec3 e = ro + rd * (t0 + max(1e-5, t0 * 2e-6));
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    for (int i = 0; i < kSubDdaMax; ++i) {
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
    ivec3 c = ivec3(floor(p * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * kCell;
    vec3 tMax = (bound - p) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    float t = 0.0;
    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        if (!brick_non_empty(bi)) {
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
            ivec3 advS = clamp(ivec3(floor((vec3(t) - tMax) * (abs(rd) * kInvCell))) + 1, ivec3(0), maxS);
            ivec3 nonAxisS = mix(ivec3(0), advS, greaterThanEqual(vec3(t), tMax));
            c += stp * mix(nonAxisS, rem, hitA);
            tMax = mix(tMax + vec3(nonAxisS) * tDelta, bMax + tDelta, hitA);
            continue;
        }
        if (cell_occupied(wc, bi)) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint cls = cell_class(ci);
            // Полная клетка без light-pass материалов (cls == 1u) перекрыта без
            // бит-тестов; полная со стеклом/неоном (cls == 5u) идёт в sub-DDA.
            if (cls == 1u) return 0.0;
            if (cls != 0u) {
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

void surface_env_and_spec(vec3 P, vec3 N, vec3 V, float specPow,
                          float wrapPeriod, float fogFlags,
                          out vec3 outEnv, out vec3 outSpec) {
    uint cellIdx = light_cell_index(P + N * 0.35);
    uint n = min(uGridCells[cellIdx].count, 6u);
    vec3 envSum = vec3(0.0);
    vec3 specSum = vec3(0.0);
    for (uint k = 0u; k < n; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = min(lt.posRadius.w, 22.0);
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float ndotl = dot(N, L);
        if (ndotl <= -0.25) continue;
        float a = max(1.0 - d / radius, 0.0);
        float cone = spot_factor(lt.dirCone, -L, d);
        float ang = ndotl >= 0.0 ? (0.20 + 0.80 * ndotl) : 0.20 * clamp(1.0 + ndotl * 4.0, 0.0, 1.0);
        vec3 rad = lt.colorIntensity.rgb * (lt.colorIntensity.w * a * a);
        envSum += rad * (mix(spot_flux_fraction(lt.dirCone), cone, 0.45) * ang);
        if (ndotl > 0.0 && cone > 1e-4) {
            vec3 hv = L + V;
            float hvLenSq = dot(hv, hv);
            if (hvLenSq > 1e-8) {
                vec3 H = hv * inversesqrt(hvLenSq);
                float ndoth = max(dot(N, H), 0.0);
                if (ndoth > 0.0)
                    specSum += rad * (cone * ndotl * pow(ndoth, specPow));
            }
        }
    }
    vec3 floorTint = vec3(0.036, 0.039, 0.044) * fog_biome_tint(fogFlags);
    outEnv = max(envSum, floorTint);
    outSpec = specSum;
}

vec3 shade_glass(vec3 bgLit, vec3 rd, vec3 pGlass, vec3 nGlass, uint glassMat,
                 float glassT, float glassDepth, uint skip) {
    vec3 aw = abs(nGlass);
    int domAxis = (aw.z >= aw.x && aw.z >= aw.y) ? 2 : (aw.x >= aw.y ? 0 : 1);
    vec2 gUv;
    vec3 T;
    if (domAxis == 2) {
        float s = nGlass.z >= 0.0 ? 1.0 : -1.0;
        gUv = vec2(pGlass.x * s, -pGlass.y) * 0.5;
        T = vec3(s, 0.0, 0.0);
    } else if (domAxis == 0) {
        float s = nGlass.x >= 0.0 ? 1.0 : -1.0;
        gUv = vec2(pGlass.y * s, -pGlass.z) * 0.5;
        T = vec3(0.0, s, 0.0);
    } else {
        float s = nGlass.y >= 0.0 ? 1.0 : -1.0;
        gUv = vec2(-pGlass.x * s, -pGlass.z) * 0.5;
        T = vec3(-s, 0.0, 0.0);
    }
    vec3 B = safe_normalize(cross(nGlass, T), vec3(0.0, 0.0, 1.0));

    vec3 glassAlb = safe_pow3(kMatAlbedo[glassMat], kGamma);
    vec3 glassN = nGlass;
    float grimeMask = 0.0;
#ifdef GIGA_ALBEDO_ARRAY
    uint gt = kMatTex[glassMat];
    if (gt != kTexNone) {
        vec2 p = gUv * kTexTile[gt];
        float lod = clamp(log2(max(glassT * 0.45, 1.0)), 0.0, 5.0);
        vec3 texAlb = textureLod(uAlbedo, vec3(p, float(gt)), lod).rgb;
        vec3 mapN = textureLod(uNormal, vec3(p, float(gt)), lod).xyz * 2.0 - 1.0;
        vec3 texMean = max(kTexMeanLin[gt], vec3(1e-4));
        vec3 rel = texAlb / texMean;
        glassAlb = clamp(glassAlb * rel, vec3(0.0), vec3(1.0));
        float relLum = dot(rel, vec3(0.2126, 0.7152, 0.0722));
        grimeMask = clamp((1.0 - relLum) * 1.4, 0.0, 1.0);
        glassN = safe_normalize(T * (mapN.x * 0.6) + B * (mapN.y * 0.6) + nGlass * max(mapN.z, 0.4), nGlass);
    }
#else
    {
        vec2 wg = abs(fract(gUv * 6.0) - 0.5);
        float wire = 1.0 - smoothstep(0.04, 0.09, min(wg.x, wg.y));
        float dust = vnoise(gUv * 3.0);
        grimeMask = clamp(wire * 0.65 + smoothstep(0.45, 0.85, dust) * 0.35, 0.0, 1.0);
        glassAlb *= mix(1.0, 0.45, grimeMask);
    }
#endif
    vec2 cellEdge = abs(fract(gUv) - 0.5);
    float frameRim = smoothstep(0.42, 0.50, max(cellEdge.x, cellEdge.y));
    float ndotv = clamp(dot(glassN, -rd), 0.0, 1.0);
    float oneMinusV = 1.0 - ndotv;
    float fresnel = 0.04 + 0.96 * (oneMinusV * oneMinusV * oneMinusV * oneMinusV * oneMinusV);
    float trans = clamp(exp(-glassDepth * 0.42) * mix(1.0, 0.62, grimeMask) * (1.0 - 0.50 * frameRim), 0.20, 0.94);
    vec3 glassEnv = vec3(0.08);
    vec3 glassSpec = vec3(0.0);
    if ((skip & kSkipRmLit) == 0u)
        surface_env_and_spec(pGlass, glassN, -rd, 72.0, pc.torus.x, pc.fog.w,
                             glassEnv, glassSpec);
    vec3 paneLit = glassAlb * (glassEnv * 0.52 + vec3(0.004)) * mix(1.0, 0.18, frameRim);
    vec3 reflCol = ((glassEnv * 0.65 + vec3(0.006, 0.009, 0.011)) * fresnel
                   + glassSpec * (0.48 * (0.35 + 0.65 * fresnel)))
                   * (1.0 - 0.55 * grimeMask) * (1.0 - 0.70 * frameRim);
    vec3 sodaTint = mix(vec3(1.0), vec3(0.91, 0.98, 0.95), 1.0 - trans * 0.75);
    return bgLit * (trans * sodaTint) + paneLit * (1.0 - trans) + reflCol;
}

vec3 gas_volume_light(vec3 P, vec3 rd, float wrapPeriod, float fogFlags) {
    uint cellIdx = light_cell_index(P);
    uint n = min(uGridCells[cellIdx].count, 4u);
    vec3 sum = vec3(0.0);
    for (uint k = 0u; k < n; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = min(lt.posRadius.w, 24.0);
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float a = max(1.0 - d / radius, 0.0);
        float cone = spot_factor(lt.dirCone, -L, d);
        if (cone <= 1e-4) continue;
        float fwd = 0.58 + 0.42 * max(dot(rd, L), 0.0);
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * a * a * cone * fwd);
    }
    vec3 floorTint = vec3(0.036, 0.039, 0.044) * fog_biome_tint(fogFlags);
    return max(sum, floorTint);
}

vec3 shade_medium_and_liquid(vec3 lit, EyeMedium m, vec3 ro, vec3 rd,
                             bool liqHit, float liqT, vec3 liqN,
                             float gasT, float timeSec, uint skip,
                             vec3 fallbackEnv) {
    if (m.depth <= 0.0 && !liqHit) return lit;
    vec3 envLight = fallbackEnv;
    vec3 liqSpec = vec3(0.0);
    float fresnel = 0.0;
    if (liqHit && (skip & kSkipRmLit) == 0u) {
        vec3 pLiq = ro + rd * liqT;
        vec2 rp = abs(liqN.z) > 0.5 ? pLiq.xy : (abs(liqN.x) > 0.5 ? pLiq.yz : pLiq.xz);
        float animT = fog_safe_no_flicker(pc.fog.w) ? 0.0 : timeSec;
        float d1 = rp.x * 0.72 + rp.y * 0.69;
        float d2 = rp.x * 0.65 - rp.y * 0.76;
        float w1 = sin(d1 * 11.5 + animT * 2.1 + cos(d2 * 8.5 - animT * 1.6));
        float w2 = cos(d2 * 13.5 - animT * 2.6 + sin(d1 * 9.0 + animT * 1.9));
        vec3 t1 = abs(liqN.z) > 0.5 ? vec3(1.0, 0.0, 0.0)
                : (abs(liqN.x) > 0.5 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
        vec3 t2 = cross(liqN, t1);
        vec3 nLiq = safe_normalize(liqN + t1 * (w1 * 0.068) + t2 * (w2 * 0.068), liqN);
        float ndotv = clamp(dot(nLiq, -rd), 0.0, 1.0);
        float oneMinus = 1.0 - ndotv;
        fresnel = 0.025 + 0.975 * (oneMinus * oneMinus * oneMinus * oneMinus * oneMinus);
        surface_env_and_spec(pLiq, nLiq, -rd, 112.0, pc.torus.x, pc.fog.w,
                             envLight, liqSpec);
    } else if (gasT >= 0.0 && (skip & kSkipRmLit) == 0u) {
        vec3 pGas = ro + rd * (gasT + 0.35);
        envLight = max(fallbackEnv * 0.45, gas_volume_light(pGas, rd, pc.torus.x, pc.fog.w));
    }
    vec3 outCol = eye_medium_apply(lit, m, envLight);
    if (liqHit && (skip & kSkipRmLit) == 0u) {
        outCol += (envLight * 0.44 + vec3(0.006, 0.008, 0.010)) * fresnel
                + liqSpec * (0.64 * (0.28 + 0.72 * fresnel));
    }
    return outCol;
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

    Hit h = march(ro, rd, pc.fog.y);
#ifdef GIGA_LIGHT_HALF
    if (!h.ok) {
        outLightDiffuse = vec4(0.0, 0.0, 0.0, -1.0);
        outLightSpec = vec4(0.0);
        return;
    }
    {
        vec3 P = ro + rd * h.t;
        vec3 n = h.n;
        float d = max(h.t, 0.0);
        vec3 V = -rd;
        float specPow, specIntensity;
        spec_terms(0.50, specPow, specIntensity);
        vec3 dd, ss;
        surface_light(P, n, V, specPow, specIntensity, pc.torus.x, d, pc.fog.x,
                      dd, ss);
        dd = clamp(mix(dd, vec3(0.0), isnan(dd)), vec3(0.0), vec3(65000.0));
        ss = clamp(mix(ss, vec3(0.0), isnan(ss)), vec3(0.0), vec3(65000.0));
        outLightDiffuse = vec4(dd, h.t);
        outLightSpec = vec4(ss, 0.0);
    }
#else
    const uint skip = skip_mask();
    if (!h.ok) {
        float samosborPulse = ub.timeParams.y;
        float timeSec = ub.timeParams.x;
        vec3 miss = eye_fog_color(samosborPulse);
        if (gMedium.depth > 0.0) {
            miss = shade_medium_and_liquid(miss, gMedium, ro, rd,
                                           gLiqHit && (skip & kSkipRmMed) == 0u,
                                           gLiqT, gLiqN, gGasT, timeSec, skip,
                                           vec3(0.04));
            if (gMedium.depth > kMediumOpaque) {
                vec3 pOp = ro + rd * h.t;
                vec4 clipOp = pc.viewProj * vec4(pOp, 1.0);
                gl_FragDepth = abs(clipOp.w) > 1e-6
                                   ? clamp(clipOp.z / clipOp.w, 0.0, 1.0)
                                   : 1.0;
                if ((skip & kSkipRmFog) == 0u)
                    miss = eye_transmit(miss, pOp, pc.camPos.xyz, pc.fog.y,
                                        gl_FragCoord.xy, samosborPulse,
                                        pc.torus.x, pc.fog.w);
                outColor = vec4(eye_encode(miss, pOp, pc.camPos.xyz, pc.fog.x,
                                           pc.fog.y, samosborPulse, timeSec,
                                           pc.fog.w),
                                1.0);
                return;
            }
            if (!gGlassHit) miss = display_encode(miss);
        }
        if (gGlassHit && (skip & kSkipRmMed) == 0u) {
            vec3 pGlass = ro + rd * gGlassT;
            miss = shade_glass(miss, rd, pGlass, gGlassN, gGlassMat, gGlassT,
                               gGlassDepth, skip);
            if ((skip & kSkipRmFog) == 0u)
                miss = eye_transmit(miss, pGlass, pc.camPos.xyz, pc.fog.y,
                                    gl_FragCoord.xy, samosborPulse,
                                    pc.torus.x, pc.fog.w);
            outColor = vec4(eye_encode(miss, pGlass, pc.camPos.xyz, pc.fog.x,
                                       pc.fog.y, samosborPulse, timeSec,
                                       pc.fog.w),
                            1.0);
            gl_FragDepth = 1.0;
            return;
        }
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

    MatLook look;
    if ((skip & kSkipRmMat) != 0u) {
        look.albedo = pow(max(baseColor, vec3(0.0)), vec3(kGamma));
        look.n = normalize(h.n);
        look.roughness = kMatRoughness[mid];
    } else {
        look = material_look(mid, baseColor, vWorldPos, normalize(h.n));
    }
    vec3 albedo = look.albedo;
    vec3 n = look.n;
    float surfRough = look.roughness;
    bool shielded = (skip & kSkipRmMat) == 0u && sub_shielded(h.ci, h.sub);
    if (shielded) {
        vec3 awS = abs(h.n);
        vec2 sp = awS.z > 0.5 ? vWorldPos.xy : (awS.x > 0.5 ? vWorldPos.yz : vWorldPos.xz);
        vec2 plateE = abs(fract(sp * 0.5) - 0.5);
        float shFade = 1.0 - smoothstep(10.0, 26.0, h.t);
        float weld = smoothstep(0.460, 0.496, max(plateE.x, plateE.y)) * shFade;
        float bevel = smoothstep(0.425, 0.460, max(plateE.x, plateE.y)) * (1.0 - weld) * shFade;
        albedo = mix(albedo, albedo * vec3(0.86, 0.90, 0.94), 0.18)
               * (1.0 - 0.22 * weld) * (1.0 + 0.14 * bevel);
        surfRough = min(surfRough, mix(0.46, 0.30, bevel));
    }

    float d = max(h.t, 0.0);
    vec3 V = -rd;

    float specPow, specIntensity;
    spec_terms(surfRough, specPow, specIntensity);
    if (shielded) specIntensity *= 1.35;

    vec3 directDiffuse = vec3(0.0), directSpec = vec3(0.0);
    if ((skip & kSkipRmLit) == 0u) {
#ifdef GIGA_LIGHT_SAMPLED
        surface_light(vWorldPos, n, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);
        if ((skip & kSkipHalfLight) == 0u) {
            vec3 tailD, tailS;
            sample_half_light(d, tailD, tailS);
            float tailSpecK = clamp(1.45 - surfRough * 1.15, 0.20, 1.25);
            directDiffuse += tailD;
            directSpec += tailS * tailSpecK;
        }
#else
        surface_light(vWorldPos, n, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);
#endif
    }

    vec3 amb = (skip & kSkipRmLit) == 0u
                   ? bounce_light(vWorldPos, n, albedo, pc.torus.x, pc.fog.w)
                   : vec3(0.0);

    float ao = kAoFloor + (1.0 - kAoFloor) * vAo;
    float aoDirect = mix(1.0, ao, pc.torus.y);
    vec3 irr = amb * ao + directDiffuse * aoDirect;
    float irrLum = dot(irr, vec3(0.2126, 0.7152, 0.0722));
    float irrRef = max(irrLum, max(irr.r, max(irr.g, irr.b)) * 0.72);
    irr *= 1.0 / (1.0 + max(irrRef - 1.8, 0.0) * 0.30);
    vec3 lit = albedo * irr + directSpec * aoDirect;
    if (shielded && (skip & kSkipRmLit) == 0u) {
        float shNdotV = clamp(dot(n, V), 0.0, 1.0);
        float shRim = (1.0 - shNdotV) * (1.0 - shNdotV) * (1.0 - shNdotV);
        lit += (amb * ao + directDiffuse * (0.35 * aoDirect))
             * vec3(0.10, 0.12, 0.15) * shRim;
    }

    lit += albedo * kMatEmissive[mid];

    if ((skip & kSkipRmLit) == 0u) {
        float ndv = clamp(dot(n, V), 0.0, 1.0);
        float rimW = (1.0 - ndv) * (1.0 - ndv);
        lit += vec3(0.016, 0.020, 0.026) * fog_biome_tint(pc.fog.w) * (rimW * ao);
    }

    float samosborPulse = ub.timeParams.y;
    float timeSec = ub.timeParams.x;
    bool safeNoFlicker = fog_safe_no_flicker(pc.fog.w);

    if (gGlassHit && (skip & kSkipRmMed) == 0u) {
        vec3 pGlass = ro + rd * gGlassT;
        if ((skip & kSkipRmFog) == 0u)
            lit = eye_transmit(lit, vWorldPos, pGlass, max(pc.fog.y - gGlassT, 0.0),
                               gl_FragCoord.xy, samosborPulse, pc.torus.x, pc.fog.w);
        float bgFog = distance_fog(length(vWorldPos - pc.camPos.xyz), pc.fog.x, pc.fog.y);
        bgFog = samosbor_fog_flicker(bgFog, samosborPulse, timeSec, vWorldPos, safeNoFlicker);
        lit = mix(lit, eye_fog_color(samosborPulse), bgFog);
        lit = shade_medium_and_liquid(lit, gMedium, ro, rd, gLiqHit, gLiqT, gLiqN,
                                      gGasT, timeSec, skip, amb);
        lit = shade_glass(lit, rd, pGlass, gGlassN, gGlassMat, gGlassT,
                           gGlassDepth, skip);
        if ((skip & kSkipRmFog) == 0u)
            lit = eye_transmit(lit, pGlass, pc.camPos.xyz, pc.fog.y,
                               gl_FragCoord.xy, samosborPulse, pc.torus.x, pc.fog.w);
        outColor = vec4(eye_encode(lit, pGlass, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                                   samosborPulse, timeSec, pc.fog.w),
                        1.0);
    } else {
        if ((skip & kSkipRmFog) == 0u)
            lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y,
                               gl_FragCoord.xy, samosborPulse, pc.torus.x, pc.fog.w);

        if ((skip & kSkipRmMed) == 0u) {
            lit = shade_medium_and_liquid(lit, gMedium, ro, rd, gLiqHit, gLiqT, gLiqN,
                                          gGasT, timeSec, skip, amb);
        }

        outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                                   samosborPulse, timeSec, pc.fog.w),
                        1.0);
    }
#endif // GIGA_LIGHT_HALF else-ветка (полный кадр)
}
