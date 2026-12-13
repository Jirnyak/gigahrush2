#version 450
#extension GL_GOOGLE_include_directive : require

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
} pc;

layout(set = 0, binding = 3, std430) readonly buffer VerletMaskBuf { uint uMasks[]; };
layout(set = 0, binding = 5, std430) readonly buffer VerletTypeBuf { uint uTypes[]; };

#include "material_surface.glsl"
#include "eye_medium.glsl"
#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

layout(location = 1) in vec3 vWorldPos;
layout(location = 2) flat in vec3 vColor;
layout(location = 3) in vec3 vTangent;
layout(location = 4) in float vAcross;
layout(location = 5) flat in uint vMat;
layout(location = 6) in float vCov;
layout(location = 0) out vec4 outColor;

const uint kSkipMeshLit = 1u << 7u;
const uint kSkipMeshFog = 1u << 8u;
const uint kSkipMeshMed = 1u << 9u;

bool verlet_solid_sub(uint ci, ivec3 s) {
    uint bit = uint(s.x) | (uint(s.y) << 3u) | (uint(s.z) << 6u);
    return ((uMasks[ci * 16u + (bit >> 5u)] >> (bit & 31u)) & 1u) != 0u;
}

uint verlet_cell_type(uint ci) {
    uint w = uTypes[ci >> 1u];
    return (ci & 1u) != 0u ? (w >> 16u) & 0xFFFFu : w & 0xFFFFu;
}

bool verlet_cell_blocked(uint ci, vec3 ro, vec3 rd, vec3 rinv, ivec3 stp,
                         vec3 cellLo, float t0, float t1) {
    const float kVox = GIGA_CELL_SIZE / float(GIGA_SUB_DIM);
    const float kInvVox = 1.0 / kVox;
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) * kInvVox)), ivec3(0), ivec3(GIGA_SUB_DIM - 1));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVox;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVox) * abs(rinv);
    for (int i = 0; i < 24; ++i) {
        if (verlet_solid_sub(ci, s)) return true;
        bool xLtY = sMax.x < sMax.y;
        bool xMin = xLtY && (sMax.x < sMax.z);
        bool yMin = !xLtY && (sMax.y < sMax.z);
        float t = xMin ? sMax.x : (yMin ? sMax.y : sMax.z);
        if (t > t1) return false;
        bvec3 smask = bvec3(xMin, yMin, !xMin && !yMin);
        s += mix(ivec3(0), stp, smask);
        if (((uint(s.x) | uint(s.y) | uint(s.z)) & ~uint(GIGA_SUB_DIM - 1)) != 0u) return false;
        sMax += mix(vec3(0.0), sDelta, smask);
    }
    return false;
}

float giga_shadow(vec3 ro, vec3 rd, float dist) {
    if (dist <= 0.0) return 1.0;
    const float kInvCell = 1.0 / GIGA_CELL_SIZE;
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);
    ivec3 c = ivec3(floor(ro * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * GIGA_CELL_SIZE;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(GIGA_CELL_SIZE) * abs(rinv);
    float t = 0.0;
    for (int i = 0; i < 40; ++i) {
        ivec3 wc = c & (GIGA_MACRO_DIM - 1);
        uint ci = uint(wc.x) | (uint(wc.y) << 7u) | (uint(wc.z) << 14u);
        uint b = ci * 16u;
        uint anyM = 0u;
        uint allM = 0xFFFFFFFFu;
        for (uint w = 0u; w < 16u; ++w) {
            uint mw = uMasks[b + w];
            anyM |= mw;
            allM &= mw;
        }
        if (anyM != 0u) {
            uint mt = min(verlet_cell_type(ci), kMatSurfaceCount - 1u);
            if (kMatLightPass[mt] == 0u) {
                if (allM == 0xFFFFFFFFu) return 0.0;
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                if (verlet_cell_blocked(ci, ro, rd, rinv, stp,
                                        vec3(c) * GIGA_CELL_SIZE, t, min(tExit, dist)))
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

EyeMedium verlet_eye_medium(vec3 ro, vec3 p, float maxDist) {
    EyeMedium m = eye_medium_none();
    vec3 seg = p - ro;
    float segLenSq = dot(seg, seg);
    if (segLenSq <= 1e-8) return m;
    float invLen = inversesqrt(segLenSq);
    float dist = min(segLenSq * invLen, maxDist);
    if (dist <= 1e-4) return m;
    vec3 rd = seg * invLen;
    vec3 sgn = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(rd, vec3(0.0)));
    rd = mix(rd, sgn * 1e-6, lessThan(abs(rd), vec3(1e-6)));
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sgn);
    const float kInvCell = 1.0 / GIGA_CELL_SIZE;
    ivec3 c = ivec3(floor(ro * kInvCell));
    vec3 bound = (vec3(c) + max(sgn, vec3(0.0))) * GIGA_CELL_SIZE;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(GIGA_CELL_SIZE) * abs(rinv);
    float t = 0.0;
    for (int i = 0; i < 48; ++i) {
        ivec3 wc = c & (GIGA_MACRO_DIM - 1);
        uint ci = uint(wc.x) | (uint(wc.y) << 7u) | (uint(wc.z) << 14u);
        bool xLtY = tMax.x < tMax.y;
        bool xMin = xLtY && (tMax.x < tMax.z);
        bool yMin = !xLtY && (tMax.y < tMax.z);
        float tExit = xMin ? tMax.x : (yMin ? tMax.y : tMax.z);
        float segLen = max(min(tExit, dist) - t, 0.0);
        uint mm = verlet_cell_type(ci);
        if (mm != 0u && segLen > 0.0) {
            uint mmi = min(mm, kMatSurfaceCount - 1u);
            if (kMatPhase[mmi] != 0u) {
                eye_medium_matter(m, mm, segLen);
            } else if (eye_medium_glass_mat(mmi)) {
                uint b = ci * 16u;
                uint anyBit = uMasks[b] | uMasks[b + 1u] | uMasks[b + 2u] | uMasks[b + 3u]
                            | uMasks[b + 4u] | uMasks[b + 5u] | uMasks[b + 6u] | uMasks[b + 7u]
                            | uMasks[b + 8u] | uMasks[b + 9u] | uMasks[b + 10u] | uMasks[b + 11u]
                            | uMasks[b + 12u] | uMasks[b + 13u] | uMasks[b + 14u] | uMasks[b + 15u];
                if (anyBit != 0u) eye_medium_glass(m, mmi, segLen * 0.25);
            }
            if (m.depth > kMediumOpaque) return m;
        }
        t = tExit;
        if (t >= dist) return m;
        bvec3 cmask = bvec3(xMin, yMin, !xMin && !yMin);
        c += mix(ivec3(0), stp, cmask);
        tMax += mix(vec3(0.0), tDelta, cmask);
    }
    return m;
}

void main() {
    const uint skip = uint(pc.camPos.w + 0.5);
    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float camDistSq = dot(toCam, toCam);
    vec3 V = camDistSq > 1e-8 ? toCam * inversesqrt(camDistSq) : vec3(0.0, 0.0, 1.0);

    vec3 T = safe_normalize(vTangent, vec3(0.0, 0.0, 1.0));
    vec3 B = safe_normalize(cross(T, V), vec3(1.0, 0.0, 0.0));
    vec3 F = safe_normalize(cross(B, T), V);
    float u = clamp(vAcross, -1.0, 1.0);
    float zCyl = sqrt(max(1.0 - u * u, 0.0));
    vec3 N = safe_normalize(B * u + F * zCyl, F);
    float cylShade = 0.52 + 0.48 * zCyl;

    uint matId = min(vMat, kMatSurfaceCount - 1u);
    float along = dot(vWorldPos, T);
    float micro = grain(vec2(along * 2.5, u * 0.6)) - 0.5;
    vec3 albedo = safe_pow3(vColor, kGamma) * mottle(0.10, micro) * (cylShade * mix(0.70, 1.0, vCov));
    float roughness = clamp(kMatRoughness[matId] * 0.85 + micro * 0.06, 0.22, 0.88);
    float specPow, specIntensity;
    spec_terms(roughness, specPow, specIntensity);
    vec3 shiftedT = safe_normalize(T + N * 0.08, T);

    vec3 directDiffuse = vec3(0.0);
    vec3 directSpec = vec3(0.0);
    vec3 amb = vec3(0.0);
    if ((skip & kSkipMeshLit) == 0u) {
        uint cellIdx = light_cell_index(vWorldPos);
        uint cellCount = min(uGridCells[cellIdx].count, kLightCellSlots);
        uint budget = uShadowRayOverride != 0u ? uShadowRayOverride : 0xFFFFu;
        for (uint k = 0u; k < cellCount && budget > 0u; ++k) {
            uint lightIdx = uGridCells[cellIdx].lightIndices[k];
            if (lightIdx >= uPointLightCount) continue;
            PointLight lt = uPointLights[lightIdx];
            vec3 toL = wrap_nearest(lt.posRadius.xyz - vWorldPos, pc.torus.x);
            float dSq = dot(toL, toL);
            float radius = lt.posRadius.w;
            if (radius <= 0.0 || dSq >= radius * radius) continue;
            float invD = inversesqrt(max(dSq, 1e-6));
            float d = dSq * invD;
            vec3 L = toL * invD;
            float tdotl = dot(T, L);
            float sinTL = sqrt(max(1.0 - tdotl * tdotl, 0.0));
            float nlRaw = dot(N, L);
            float ndotl = clamp(max(nlRaw, 0.0) * 0.72 + 0.28 * sinTL, 0.0, 1.0);
            if (ndotl <= 0.0) continue;
            float a = max(1.0 - d / radius, 0.0);
            float att = a * a * spot_factor(lt.dirCone, -L);
            float power = lt.colorIntensity.w * att;
            if (power <= 0.0) continue;
            budget--;
            float vis = giga_shadow(vWorldPos + N * 0.05, L, d - 0.26);
            if (vis <= 0.0) continue;
            vec3 lightCol = lt.colorIntensity.rgb * (power * vis);
            directDiffuse += lightCol * ndotl;

            vec3 H = safe_normalize(L + V, N);
            float tdoth = dot(shiftedT, H);
            float sinTH = sqrt(max(1.0 - tdoth * tdoth, 0.0));
            float specLobe = pow(max(sinTH, 1e-4), specPow) * specIntensity;
            float rimGate = clamp(nlRaw * 0.5 + 0.5, 0.0, 1.0);
            directSpec += lightCol * (specLobe * sinTL * rimGate * vCov);
        }
        amb = bounce_light(vWorldPos, N, albedo, pc.torus.x);
    }

    vec3 lit = pbr_combine(albedo, N, V, roughness, material_metallic(matId),
                           amb, directDiffuse, directSpec, 1.0, 1.0);
    lit = max(lit, vec3(0.0));

    float samosborPulse = clamp(pc.torus.z, 0.0, 1.0);
    if ((skip & kSkipMeshFog) == 0u)
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                           samosborPulse);
    if ((skip & kSkipMeshMed) == 0u)
        lit = eye_medium_apply(lit, verlet_eye_medium(pc.camPos.xyz, vWorldPos, pc.fog.y));
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               samosborPulse, pc.torus.w),
                    1.0);
}
