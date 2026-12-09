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
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        ivec2 c = clamp(base + o, ivec2(0), sz - 1);
        vec4 sd = texelFetch(uHalfDiffuse, c, 0);
        if (sd.a < 0.0) continue; // полутексель промахнулся (пустота/даль)
        vec4 sp = texelFetch(uHalfSpec, c, 0);
        float bw = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        float err = abs(sd.a - d) / max(d, 1.0);
        float w = bw / (1.0 + 32.0 * err);
        accD += sd.rgb * w;
        accS += sp.rgb * w;
        accW += w;
        if (err < bestErr) { bestErr = err; bestD = sd.rgb; bestS = sp.rgb; }
    }
    if (accW > 1e-4) {
        outDiff = accD / accW;
        outSpec = accS / accW;
    } else {
        outDiff = bestD;
        outSpec = bestS;
    }
}
#endif

vec3 vWorldPos;
float vAo;

#include "eye_medium.glsl"
#ifndef GIGA_LIGHT_HALF
EyeMedium gMedium = EyeMedium(0.0, vec3(0.0), vec3(0.0), false);
bool gGlassHit = false;
float gGlassT = 0.0;
vec3 gGlassN = vec3(0.0, 0.0, 1.0);
uint gGlassMat = 0u;
#endif

const int kMacroDim = GIGA_MACRO_DIM;         // -D из CMakeLists <- world/types.h
const uint kMacroDimU = uint(kMacroDim);
const uint kBrickGridDim = kMacroDimU >> 3u;
const uint kOccSummaryOff = (kMacroDimU * kMacroDimU * kMacroDimU) >> 5u;
const float kCell = GIGA_CELL_SIZE;
const float kVoxel = kCell / float(GIGA_SUB_DIM);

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

bool march_cell_solid(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                      vec3 cellLo, float t0, float t1, int axisIn, out Hit h) {
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) / kVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    for (int i = 0; i < 32; ++i) {
        if (sub_solid(ci, s)) {
            h.t = t;
            h.n = vec3(0.0);
            if (axis >= 0) h.n[axis] = -float(stp[axis]);
            else h.n = -rd;
            h.mat = sub_mat(ci, s);
            h.ci = ci;
            h.sub = s;
            h.ok = true;
            return true;
        }
        axis = sMax.x < sMax.y ? (sMax.x < sMax.z ? 0 : 2)
                               : (sMax.y < sMax.z ? 1 : 2);
        t = sMax[axis];
        if (t > t1) return false;
        s[axis] += stp[axis];
        if (s[axis] < 0 || s[axis] > 7) return false;
        sMax[axis] += sDelta[axis];
    }
    return false;
}

bool march_cell(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp, vec3 cellLo,
                float t0, float t1, int axisIn, bool matter, bool hasLightPass,
                bool skipMed, out Hit h) {
    uint pg = uPageIdx[ci];
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) / kVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    float t = t0;
    int axis = axisIn;
    for (int i = 0; i < 32; ++i) {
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
            }
#ifndef GIGA_LIGHT_HALF
            else if (mm != 0u) {
                float tNext = min(min(min(sMax.x, sMax.y), sMax.z), t1);
                eye_medium_matter(gMedium, mm, tNext - t);
            }
#endif
        }
        if (solid) {
            if (!hasSm) sm = sub_mat_pg(ci, pg, s);
            uint smi = min(sm, kMatSurfaceCount - 1u);
#ifndef GIGA_LIGHT_HALF
            if (hasLightPass && !skipMed && eye_medium_glass_mat(smi)) {
                if (!gGlassHit) {
                    gGlassHit = true;
                    gGlassT = t;
                    gGlassMat = smi;
                    gGlassN = vec3(0.0);
                    if (axis >= 0) gGlassN[axis] = -float(stp[axis]);
                    else gGlassN = -rd;
                }
                float tNext = min(min(min(sMax.x, sMax.y), sMax.z), t1);
                eye_medium_glass(gMedium, smi, tNext - t);
            } else
#endif
            {
                h.t = t;
                h.n = vec3(0.0);
                if (axis >= 0) h.n[axis] = -float(stp[axis]);
                else h.n = -rd;
                h.mat = sm;
                h.ci = ci;
                h.sub = s;
                h.ok = true;
                return true;
            }
        }
        axis = sMax.x < sMax.y ? (sMax.x < sMax.z ? 0 : 2)
                               : (sMax.y < sMax.z ? 1 : 2);
        t = sMax[axis];
        if (t > t1) return false;
        s[axis] += stp[axis];
        if (s[axis] < 0 || s[axis] > 7) return false;
        sMax[axis] += sDelta[axis];
    }
    return false;
}

Hit march(vec3 ro, vec3 rd, float tCap) {
    const uint skip = skip_mask();
    const bool opaqueMode = pc.fog.z == kMarchOpaque || (skip & kSkipRmSub) != 0u;
    const bool skipMed = (skip & kSkipRmMed) != 0u;
    Hit h;

    // Degenerate components poison 1/rd with NaNs at exact cell boundaries.
    rd.x = abs(rd.x) < 1e-6 ? (rd.x >= 0.0 ? 1e-6 : -1e-6) : rd.x;
    rd.y = abs(rd.y) < 1e-6 ? (rd.y >= 0.0 ? 1e-6 : -1e-6) : rd.y;
    rd.z = abs(rd.z) < 1e-6 ? (rd.z >= 0.0 ? 1e-6 : -1e-6) : rd.z;
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sign(rd));

    ivec3 c = ivec3(floor(ro / kCell));
    vec3 bound = (vec3(c) + max(vec3(stp), vec3(0.0))) * kCell;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    float t = 0.0;
    int axis = -1;

    // 64-cell fog radius; sqrt(3) diagonal and slack bound the loop.
    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        if (!brick_non_empty(bi)) {
            ivec3 bc = ivec3(c.x >> 3, c.y >> 3, c.z >> 3);
            ivec3 rem = ivec3(
                stp.x > 0 ? (8 - (c.x & 7)) : ((c.x & 7) + 1),
                stp.y > 0 ? (8 - (c.y & 7)) : ((c.y & 7) + 1),
                stp.z > 0 ? (8 - (c.z & 7)) : ((c.z & 7) + 1));
            vec3 bMax = tMax + vec3(rem - 1) * tDelta;
            axis = bMax.x < bMax.y ? (bMax.x < bMax.z ? 0 : 2)
                                   : (bMax.y < bMax.z ? 1 : 2);
            t = bMax[axis];
            if (t > tCap) break;
            for (int k = 0; k < 3; ++k) {
                if (k == axis) {
                    c[k] += stp[k] * rem[k];
                    tMax[k] = bMax[k] + tDelta[k];
                } else if (t >= tMax[k]) {
                    int steps = int(floor((t - tMax[k]) / tDelta[k])) + 1;
                    int maxS = stp[k] > 0 ? (bc[k] * 8 + 7 - c[k]) : (c[k] - bc[k] * 8);
                    steps = clamp(steps, 0, maxS);
                    c[k] += stp[k] * steps;
                    tMax[k] += float(steps) * tDelta[k];
                }
            }
            continue;
        }
        if (cell_occupied(wc, bi)) {
            uint ci = uint(wc.x) | (uint(wc.y) << 7) | (uint(wc.z) << 14);
            uint clsRaw = cell_class(ci);
            uint cls = clsRaw & kClassBaseMask;
            if (cls != 0u) {
                if (opaqueMode) {
                    h.t = t;
                    h.n = vec3(0.0);
                    if (axis >= 0) h.n[axis] = -float(stp[axis]);
                    else h.n = -rd;
                    h.mat = sub_mat(ci, ivec3(4));
                    h.ci = ci;
                    h.sub = ivec3(4);
                    h.ok = true;
                    return h;
                }
                bool hasLightPass = (clsRaw & kClassLightPass) != 0u;
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                bool glassEntry = false;
                if (cls == 1u) {
                    vec3 q = ro + rd * (t + 1e-4);
                    ivec3 s = clamp(ivec3(floor((q - vec3(c) * kCell) / kVoxel)),
                                    ivec3(0), ivec3(7));
                    uint em = sub_mat(ci, s);
                    uint emi = min(em, kMatSurfaceCount - 1u);
#ifndef GIGA_LIGHT_HALF
                    glassEntry = hasLightPass && !skipMed && eye_medium_glass_mat(emi);
#endif
                    if (!glassEntry) {
                        h.t = t;
                        h.n = vec3(0.0);
                        if (axis >= 0) h.n[axis] = -float(stp[axis]);
                        else h.n = -rd;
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
#ifndef GIGA_LIGHT_HALF
                if (!skipMed && gMedium.depth > kMediumOpaque) break;
#endif
            }
        }
        axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2)
                               : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[axis];
        if (t > tCap) break;
        c[axis] += stp[axis];
        tMax[axis] += tDelta[axis];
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
                    : (s1 * wu + s2 * wv + s3 * min(wu, wv)) / 3.0;
    return 1.0 - clamp(occ, 0.0, 1.0);
}

bool shadow_cell_occluded(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                          vec3 cellLo, float t0, float t1, bool hasLightPass) {
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) / kVoxel)), ivec3(0), ivec3(7));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVoxel;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVoxel) * abs(rinv);
    for (int i = 0; i < 32; ++i) {
        if (sub_solid(ci, s) &&
            (!hasLightPass ||
             kMatLightPass[min(sub_mat(ci, s), kMatSurfaceCount - 1u)] == 0u))
            return true;
        int axis = sMax.x < sMax.y ? (sMax.x < sMax.z ? 0 : 2)
                                   : (sMax.y < sMax.z ? 1 : 2);
        if (sMax[axis] > t1) return false;
        s[axis] += stp[axis];
        if (s[axis] < 0 || s[axis] > 7) return false;
        sMax[axis] += sDelta[axis];
    }
    return false;
}

float giga_shadow(vec3 p, vec3 dirToLight, float dist) {
    if (dist <= 0.0) return 1.0;
    vec3 rd = dirToLight;
    rd.x = abs(rd.x) < 1e-6 ? (rd.x >= 0.0 ? 1e-6 : -1e-6) : rd.x;
    rd.y = abs(rd.y) < 1e-6 ? (rd.y >= 0.0 ? 1e-6 : -1e-6) : rd.y;
    rd.z = abs(rd.z) < 1e-6 ? (rd.z >= 0.0 ? 1e-6 : -1e-6) : rd.z;
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sign(rd));
    ivec3 c = ivec3(floor(p / kCell));
    vec3 bound = (vec3(c) + max(vec3(stp), vec3(0.0))) * kCell;
    vec3 tMax = (bound - p) * rinv;
    vec3 tDelta = vec3(kCell) * abs(rinv);
    float t = 0.0;
    for (int i = 0; i < 224; ++i) {
        ivec3 wc = c & (kMacroDim - 1);
        uint bi = brick_index_wrapped(wc);
        if (!brick_non_empty(bi)) {
            ivec3 bc = ivec3(c.x >> 3, c.y >> 3, c.z >> 3);
            ivec3 rem = ivec3(
                stp.x > 0 ? (8 - (c.x & 7)) : ((c.x & 7) + 1),
                stp.y > 0 ? (8 - (c.y & 7)) : ((c.y & 7) + 1),
                stp.z > 0 ? (8 - (c.z & 7)) : ((c.z & 7) + 1));
            vec3 bMax = tMax + vec3(rem - 1) * tDelta;
            int axis = bMax.x < bMax.y ? (bMax.x < bMax.z ? 0 : 2)
                                       : (bMax.y < bMax.z ? 1 : 2);
            t = bMax[axis];
            if (t > dist) return 1.0;
            for (int k = 0; k < 3; ++k) {
                if (k == axis) {
                    c[k] += stp[k] * rem[k];
                    tMax[k] = bMax[k] + tDelta[k];
                } else if (t >= tMax[k]) {
                    int steps = int(floor((t - tMax[k]) / tDelta[k])) + 1;
                    int maxS = stp[k] > 0 ? (bc[k] * 8 + 7 - c[k]) : (c[k] - bc[k] * 8);
                    steps = clamp(steps, 0, maxS);
                    c[k] += stp[k] * steps;
                    tMax[k] += float(steps) * tDelta[k];
                }
            }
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
        int axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2)
                                   : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[axis];
        if (t > dist) return 1.0;
        c[axis] += stp[axis];
        tMax[axis] += tDelta[axis];
    }
    return 1.0;
}

#ifndef GIGA_LIGHT_HALF
vec3 apply_glass_surface(vec3 lit, vec3 ro, vec3 rd) {
    if (!gGlassHit) return lit;
    vec3 gP = ro + rd * gGlassT;
    vec3 nGeom = normalize(gGlassN);
    vec3 aw = abs(nGeom);
    int domAxis = (aw.z >= aw.x && aw.z >= aw.y) ? 2 : (aw.x >= aw.y ? 0 : 1);
    vec2 uv, duvX, duvY;
    vec3 T, B;
    face_frame(domAxis, gP, nGeom, vec3(0.0), vec3(0.0), uv, duvX, duvY, T, B);

    float rough = 0.20;
    vec3 nG = nGeom;
#ifdef GIGA_ALBEDO_ARRAY
    uint gt = kMatTex[min(gGlassMat, kMatSurfaceCount - 1u)];
    if (gt != kTexNone) {
        float tile = kTexTile[gt];
        float foot = max(gGlassT * 0.0012 * tile, 1e-4);
        vec3 tuv = vec3(uv * tile, float(gt));
        vec2 gx = vec2(foot, 0.0);
        vec2 gy = vec2(0.0, foot);
        rough = textureGrad(uRoughness, tuv, gx, gy).r;
        rough = clamp(smoothstep(0.18, 0.82, rough) * 0.85 + 0.06, 0.06, 0.92);
        vec3 mapN = textureGrad(uNormal, tuv, gx, gy).xyz * 2.0 - 1.0;
        mapN.xy *= 0.85;
        mapN.z = max(mapN.z, 0.25);
        nG = normalize(T * mapN.x + B * mapN.y + nGeom * mapN.z);
    } else
#endif
    {
        float streak = vnoise(vec2(uv.x * 3.2, uv.y * 1.25)) * 0.55 + vnoise(uv * 8.5) * 0.45;
        vec2 frameE = abs(fract(uv * 2.0) - 0.5);
        float edgeDust = smoothstep(0.32, 0.49, max(frameE.x, frameE.y)) * 0.45;
        rough = clamp(mix(0.07, 0.78, clamp(streak + edgeDust, 0.0, 1.0)), 0.06, 0.90);
        vec2 wg = vec2(vnoise(uv * 3.8 + vec2(0.08, 0.0)) - vnoise(uv * 3.8),
                       vnoise(uv * 3.8 + vec2(0.0, 0.08)) - vnoise(uv * 3.8));
        nG = normalize(nGeom + (-wg.x * T + wg.y * B) * 0.38);
    }

    vec3 V = -rd;
    float ndotv = max(dot(nG, V), 0.0);
    float dust = smoothstep(0.28, 0.80, rough);
    float F = fresnel_schlick(ndotv, 0.045) * (1.0 - dust * 0.65);

    float specPow, specIntensity;
    spec_terms(rough, specPow, specIntensity);

    vec3 specSum = vec3(0.0);
    vec3 dustDiff = vec3(0.0);
    uint cellIdx = light_cell_index(gP);
    uint cellCount = min(uGridCells[cellIdx].count, min(kLightCellSlots, 4u));
    for (uint k = 0u; k < cellCount; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        vec3 toL = wrap_nearest(lt.posRadius.xyz - gP, pc.torus.x);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float distL = sqrt(max(dSq, 1e-6));
        vec3 L = toL / max(distL, 1e-3);
        float att = light_attenuation(distL, radius) * spot_factor(lt.dirCone, -L);
        vec3 lCol = lt.colorIntensity.rgb * (lt.colorIntensity.w * att);
        float frontL = max(dot(nG, L), 0.0);
        float ndotl = frontL + max(-dot(nG, L), 0.0) * 0.16;
        dustDiff += lCol * (ndotl * 0.22);
        if (frontL > 0.0) {
            vec3 hv = L + V;
            float hvLenSq = dot(hv, hv);
            if (hvLenSq > 1e-8) {
                vec3 H = hv * inversesqrt(hvLenSq);
                float ndoth = max(dot(nG, H), 0.0);
                specSum += lCol * (pow(ndoth, specPow) * specIntensity * frontL);
            }
        }
    }

    vec3 ambG = hemi_ambient(nG, pc.fog.w);
    vec3 glassTint = pow(max(kMatAlbedo[min(gGlassMat, kMatSurfaceCount - 1u)], vec3(0.0)), vec3(kGamma));
    vec3 refl = ambG * (F * 0.85) * mix(vec3(1.0), vec3(0.86, 0.96, 0.94), 0.5) +
                specSum * clamp(F / 0.045, 0.4, 5.0) * (1.0 - dust * 0.5);
    vec3 grime = glassTint * (ambG * 0.16 + dustDiff) * (dust * 0.28);
    float fogG = distance_fog(gGlassT, pc.fog.x, pc.fog.y);
    float transmit = (1.0 - F * 0.45) * (1.0 - dust * 0.30);
    return lit * mix(transmit, 1.0, fogG) + (refl + grime) * (1.0 - fogG);
}
#endif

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
        vec3 n = normalize(h.n);
        vec3 toCam = pc.camPos.xyz - P;
        float d = length(toCam);
        vec3 V = toCam / max(d, 1e-4);
        float specPow, specIntensity;
        spec_terms(0.50, specPow, specIntensity);
        vec3 dd, ss;
        surface_light(P, n, V, specPow, specIntensity, pc.torus.x, d, pc.fog.x,
                      dd, ss);
        outLightDiffuse = vec4(dd, h.t);
        outLightSpec = vec4(ss, 0.0);
    }
#else
    if (!h.ok) {
        // Past the fog radius everything is black — but среды на луче красят
        // и пустоту (взгляд сквозь толщу воды в бездну).
        vec3 miss = vec3(0.0);
        if (gMedium.depth > 0.0)
            miss = eye_medium_colour(gMedium) * (1.0 - exp(-gMedium.depth));
        if ((skip_mask() & kSkipRmMed) == 0u)
            miss = apply_glass_surface(miss, ro, rd);
        if (gMedium.depth > 0.0 || gGlassHit)
            miss = display_encode(miss);
        outColor = vec4(miss, 1.0);
        gl_FragDepth = 1.0;
        return;
    }

    const uint skip = skip_mask();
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

    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float d = length(toCam);
    vec3 V = toCam / max(d, 1e-4);

    float specPow, specIntensity;
    spec_terms(look.roughness, specPow, specIntensity);

    vec3 directDiffuse = vec3(0.0), directSpec = vec3(0.0);
    if ((skip & kSkipRmLit) == 0u) {
#ifdef GIGA_LIGHT_SAMPLED
        surface_light(vWorldPos, n, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);
        if ((skip & kSkipHalfLight) == 0u) {
            vec3 tailD, tailS;
            sample_half_light(d, tailD, tailS);
            directDiffuse += tailD;
            directSpec += tailS * smoothstep(0.95, 0.30, look.roughness);
        }
#else
        surface_light(vWorldPos, n, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);
#endif
    }

    vec3 amb = hemi_ambient(n, pc.fog.w);

    float ao = kAoFloor + (1.0 - kAoFloor) * vAo;
    float aoDirect = mix(1.0, ao, pc.torus.y);
    vec3 lit = pbr_compose(mid, albedo, n, V, look.roughness,
                           amb, directDiffuse, directSpec, ao, aoDirect);

    lit += albedo * kMatEmissive[mid];

    float samosborPulse = ub.timeParams.y;
    float timeSec = ub.timeParams.x;

    if ((skip & kSkipRmFog) == 0u)
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y,
                           gl_FragCoord.xy, samosborPulse);

    if ((skip & kSkipRmMed) == 0u) {
        lit = eye_medium_apply(lit, gMedium);
        lit = apply_glass_surface(lit, ro, rd);
    }

    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               samosborPulse, timeSec),
                    1.0);
#endif // GIGA_LIGHT_HALF else-ветка (полный кадр)
}
