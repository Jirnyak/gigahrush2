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

layout(location = 0) in vec3 vColor;
layout(location = 1) in vec2 vMisc;
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec3 vWorldPos;
layout(location = 4) in float vLifeFrac;
layout(location = 0) out vec4 outColor;

const uint kSkipMeshLit = 1u << 7u;
const uint kSkipMeshFog = 1u << 8u;
const uint kSkipMeshMed = 1u << 9u;

uint verlet_cell_type(uint ci) {
    uint w = uTypes[ci >> 1u];
    return (ci & 1u) != 0u ? (w >> 16u) & 0xFFFFu : w & 0xFFFFu;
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

float henyey_greenstein(float cosTheta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-3);
    return (1.0 - g2) / (denom * sqrt(denom));
}

vec3 particle_scatter_light(vec3 P, vec3 V, float wrapPeriod) {
    uint cellIdx = light_cell_index(P);
    uint cellCount = min(uGridCells[cellIdx].count, kLightCellSlots);
    vec3 sum = vec3(0.0);
    for (uint k = 0u; k < cellCount; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float d = sqrt(max(dSq, 1e-6));
        vec3 L = toL / max(d, 1e-3);
        float att = light_attenuation(d, radius) * spot_factor(lt.dirCone, -L);
        float phase = 0.16 + 0.18 * henyey_greenstein(dot(-V, L), 0.42);
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att * phase);
    }
    return sum;
}

void main() {
    float r2 = dot(vUv, vUv);
    if (r2 >= 1.0) discard;
    float r = sqrt(r2);

    bool isEmissive = vMisc.x > 0.05;
    float coreHot = exp(-r2 * 4.2);
    float disc;
    if (isEmissive) {
        disc = 1.0 - smoothstep(0.18, 1.0, r);
    } else {
        float puff = 0.78 + 0.22 * vnoise(vUv * 2.4 + vWorldPos.xy * 1.3 +
                                          vec2(pc.torus.w * 0.35));
        float radial = clamp(1.0 - r2, 0.0, 1.0);
        disc = radial * sqrt(radial) * puff;
    }
    float alpha = clamp(vMisc.y * disc, 0.0, 1.0);
    if (alpha < 0.004) discard;

    const uint skip = uint(pc.camPos.w + 0.5);
    vec3 V = safe_normalize(pc.camPos.xyz - vWorldPos, vec3(0.0, 0.0, 1.0));
    vec3 albedo = safe_pow3(vColor, kGamma);

    vec3 irr = vec3(0.0);
    vec3 amb = vec3(0.0);
    if ((skip & kSkipMeshLit) == 0u) {
        irr = particle_scatter_light(vWorldPos, V, pc.torus.x);
        amb = bounce_light(vWorldPos, vec3(0.0), albedo, pc.torus.x);
    }

    vec3 emitCol = vec3(0.0);
    if (isEmissive) {
        float lifeScale = 0.55 + 0.45 * clamp(vLifeFrac, 0.0, 1.0);
        float boost = vMisc.x * lifeScale * (1.0 + 2.4 * coreHot);
        emitCol = min(albedo * boost + vec3(0.35, 0.16, 0.04) * boost * exp(-r2 * 6.0),
                      vec3(12.0));
    }
    vec3 lit = min(max(albedo * (amb + irr) + emitCol, vec3(0.0)), vec3(32.0));

    float samosborPulse = clamp(pc.torus.z, 0.0, 1.0);
    if ((skip & kSkipMeshFog) == 0u)
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                           samosborPulse);
    if ((skip & kSkipMeshMed) == 0u)
        lit = eye_medium_apply(lit, verlet_eye_medium(pc.camPos.xyz, vWorldPos, pc.fog.y));
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               samosborPulse, pc.torus.w),
                    alpha);
}
