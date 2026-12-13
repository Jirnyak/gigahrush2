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
    vec3 e = ro + rd * (t0 + 1e-5);
    ivec3 s = clamp(ivec3(floor((e - cellLo) / kVox)), ivec3(0), ivec3(GIGA_SUB_DIM - 1));
    vec3 bound = cellLo + (vec3(s) + max(vec3(stp), vec3(0.0))) * kVox;
    vec3 sMax = (bound - ro) * rinv;
    vec3 sDelta = vec3(kVox) * abs(rinv);
    for (int i = 0; i < 24; ++i) {
        if (verlet_solid_sub(ci, s)) return true;
        int axis = sMax.x < sMax.y ? (sMax.x < sMax.z ? 0 : 2)
                                   : (sMax.y < sMax.z ? 1 : 2);
        if (sMax[axis] > t1) return false;
        s[axis] += stp[axis];
        if (s[axis] < 0 || s[axis] >= GIGA_SUB_DIM) return false;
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
    ivec3 c = ivec3(floor(ro / GIGA_CELL_SIZE));
    vec3 bound = (vec3(c) + max(vec3(stp), vec3(0.0))) * GIGA_CELL_SIZE;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(GIGA_CELL_SIZE) * abs(rinv);
    float t = 0.0;
    for (int i = 0; i < 40; ++i) {
        ivec3 wc = c & (GIGA_MACRO_DIM - 1);
        uint ci = uint(wc.x) | (uint(wc.y) << 7u) | (uint(wc.z) << 14u);
        uint b = ci * 16u;
        uint m0 = uMasks[b] | uMasks[b + 1u] | uMasks[b + 2u] | uMasks[b + 3u];
        uint m1 = uMasks[b + 4u] | uMasks[b + 5u] | uMasks[b + 6u] | uMasks[b + 7u];
        uint m2 = uMasks[b + 8u] | uMasks[b + 9u] | uMasks[b + 10u] | uMasks[b + 11u];
        uint m3 = uMasks[b + 12u] | uMasks[b + 13u] | uMasks[b + 14u] | uMasks[b + 15u];
        if ((m0 | m1 | m2 | m3) != 0u) {
            uint mt = min(verlet_cell_type(ci), kMatSurfaceCount - 1u);
            if (kMatLightPass[mt] == 0u) {
                uint a0 = uMasks[b] & uMasks[b + 1u] & uMasks[b + 2u] & uMasks[b + 3u];
                uint a1 = uMasks[b + 4u] & uMasks[b + 5u] & uMasks[b + 6u] & uMasks[b + 7u];
                uint a2 = uMasks[b + 8u] & uMasks[b + 9u] & uMasks[b + 10u] & uMasks[b + 11u];
                uint a3 = uMasks[b + 12u] & uMasks[b + 13u] & uMasks[b + 14u] & uMasks[b + 15u];
                if ((a0 & a1 & a2 & a3) == 0xFFFFFFFFu) return 0.0;
                float tExit = min(min(tMax.x, tMax.y), tMax.z);
                if (verlet_cell_blocked(ci, ro, rd, rinv, stp,
                                        vec3(c) * GIGA_CELL_SIZE, t, min(tExit, dist)))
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

EyeMedium verlet_eye_medium(vec3 ro, vec3 p, float maxDist) {
    EyeMedium m = eye_medium_none();
    vec3 seg = p - ro;
    float dist = min(length(seg), maxDist);
    if (dist <= 1e-4) return m;
    vec3 rd = seg / max(length(seg), 1e-4);
    rd.x = abs(rd.x) < 1e-6 ? (rd.x >= 0.0 ? 1e-6 : -1e-6) : rd.x;
    rd.y = abs(rd.y) < 1e-6 ? (rd.y >= 0.0 ? 1e-6 : -1e-6) : rd.y;
    rd.z = abs(rd.z) < 1e-6 ? (rd.z >= 0.0 ? 1e-6 : -1e-6) : rd.z;
    vec3 rinv = 1.0 / rd;
    ivec3 stp = ivec3(sign(rd));
    ivec3 c = ivec3(floor(ro / GIGA_CELL_SIZE));
    vec3 bound = (vec3(c) + max(vec3(stp), vec3(0.0))) * GIGA_CELL_SIZE;
    vec3 tMax = (bound - ro) * rinv;
    vec3 tDelta = vec3(GIGA_CELL_SIZE) * abs(rinv);
    float t = 0.0;
    for (int i = 0; i < 48; ++i) {
        ivec3 wc = c & (GIGA_MACRO_DIM - 1);
        uint ci = uint(wc.x) | (uint(wc.y) << 7u) | (uint(wc.z) << 14u);
        float tExit = min(min(tMax.x, tMax.y), tMax.z);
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
        int axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2)
                                   : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[axis];
        if (t >= dist) return m;
        c[axis] += stp[axis];
        tMax[axis] += tDelta[axis];
    }
    return m;
}

void main() {
    const uint skip = uint(pc.camPos.w + 0.5);
    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float camDist = length(toCam);
    vec3 V = toCam / max(camDist, 1e-4);

    vec3 T = safe_normalize(vTangent, vec3(0.0, 0.0, 1.0));
    vec3 B = safe_normalize(cross(T, V), vec3(1.0, 0.0, 0.0));
    vec3 F = safe_normalize(cross(B, T), V);
    float u = clamp(vAcross, -0.96, 0.96);
    vec3 N = safe_normalize(B * u + F * sqrt(max(1.0 - u * u, 0.04)), F);

    uint matId = min(vMat, kMatSurfaceCount - 1u);
    float along = dot(vWorldPos, T);
    float micro = grain(vec2(along * 2.5, u * 0.6)) - 0.5;
    vec3 albedo = safe_pow3(vColor, kGamma) * mottle(0.10, micro);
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
            float d = sqrt(max(dSq, 1e-6));
            vec3 L = toL / max(d, 1e-3);
            float tdotl = dot(T, L);
            float sinTL = sqrt(max(1.0 - tdotl * tdotl, 0.0));
            float ndotl = clamp(max(dot(N, L), 0.0) * 0.72 + 0.28 * sinTL, 0.0, 1.0);
            if (ndotl <= 0.0) continue;
            float att = light_attenuation(d, radius) * spot_factor(lt.dirCone, -L);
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
            float rimGate = clamp(dot(N, L) * 0.5 + 0.5, 0.0, 1.0);
            directSpec += lightCol * (specLobe * sinTL * rimGate);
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
