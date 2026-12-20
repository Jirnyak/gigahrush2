#ifndef VOLUMETRIC_FOG_GLSL
#define VOLUMETRIC_FOG_GLSL

#include "surface_lib.glsl"

struct PointLight {
    vec4 posRadius;      // xyz = world position (m), w = radius (m)
    vec4 colorIntensity; // rgb = linear color (0..1), w = effective intensity
    vec4 dirCone;        // xyz = spot direction (unit), w = cos(outer half-angle); w <= -1.5 — омни
};

// Байты клетки — из gpu_light_grid.h через -D: слоты = байты/4 минус слово счётчика
const uint kLightCellSlots = uint(GIGA_LIGHT_CELL_BYTES) / 4u - 1u;

struct LightGridCell {
    uint count;                         // intersecting lights (max kLightCellSlots)
    uint lightIndices[kLightCellSlots]; // indices into uPointLights array
};

const int   kLightGridDim  = GIGA_LIGHT_GRID_DIM;  // -D из CMakeLists <- gpu_light_grid.h
const float kLightGridCell = GIGA_LIGHT_GRID_CELL;

#ifdef GIGA_VOLUMETRIC_GRID_BINDINGS
layout(set = 1, binding = 0, std430) readonly buffer PointLightBuffer {
    uint uPointLightCount;
    uint uCellOverflow;   // атомарный счёт переливших клеток пишет light_grid.comp
    uint uReserved1;
    uint uShadowRayOverride; // 0 = все лампы клетки; иначе бюджет лучей surface_light
    PointLight uPointLights[];
};

layout(set = 1, binding = 1, std430) readonly buffer LightGridBuffer {
    LightGridCell uGridCells[];
};
#endif

float distance_fog(float dist, float fogStart, float fogEnd) {
    if (fogEnd <= fogStart) return dist >= fogEnd ? 1.0 : 0.0;
    return smoothstep(fogStart, fogEnd, dist);
}

bool fog_safe_no_flicker(float fogFlags) {
    return (uint(max(fogFlags, 0.0) + 0.5) & 1u) != 0u;
}

vec3 wrap_nearest(vec3 d, float period) {
    if (period <= 0.0) return d;
    return d - period * floor(d * (1.0 / period) + 0.5);
}

// Затухание по радиусу: квадратичный спад, тот же для дымки и поверхностей —
// один источник обязан выглядеть одинаково в воздухе и на стене.
float light_attenuation(float dist, float radius) {
    if (radius <= 0.0) return 0.0;
    float a = clamp(1.0 - dist / radius, 0.0, 1.0);
    return a * a;
}

const float kAoFloor = 0.32;

float spot_factor(vec4 dirCone, vec3 toPoint, float dist) {
    if (dirCone.w <= -1.5) return 1.0;
    float cosA = dot(dirCone.xyz, toPoint);
    float cosOuter = dirCone.w;
    float span = 0.4 * (1.0 - cosOuter);
    float spot;
    if (span <= 1e-6) {
        spot = cosA >= cosOuter ? 1.0 : 0.0;
    } else {
        float u = clamp((cosA - cosOuter) / span, 0.0, 1.0);
        spot = u * u * (3.0 - 2.0 * u);
    }
    float su = max(1.0 - dist * (1.0 / 1.5), 0.0);
    return max(spot, 0.45 * su * su);
}

#ifdef GIGA_VOLUMETRIC_GRID_BINDINGS
uint light_cell_index(vec3 p) {
    ivec3 c = ivec3(floor(p / kLightGridCell)) & (kLightGridDim - 1);
    return uint(c.x) | (uint(c.y) << 6) | (uint(c.z) << 12);
}

float giga_shadow(vec3 p, vec3 dirToLight, float dist);

void surface_light(vec3 P, vec3 N, vec3 viewDir, float specPow,
                   float specIntensity, float wrapPeriod,
                   float camDist, float fogStart,
                   out vec3 outDiffuse, out vec3 outSpecular) {
    outDiffuse = vec3(0.0);
    outSpecular = vec3(0.0);

    uint budget = uShadowRayOverride != 0u ? uShadowRayOverride : 0xFFFFu;
    vec3 pBias = P + N * 0.06;

    // Прямая индексация, НЕ копия структа: `LightGridCell c = ...` грузит всю
    // клетку (kGridCellBytes), здесь читаются только count и индексы бюджета.
    uint cellIdx = light_cell_index(P);
    uint cellCount = min(uGridCells[cellIdx].count, kLightCellSlots);
#if defined(GIGA_LIGHT_HALF)
    uint kBegin = min(uint(GIGA_LIGHT_FULLRES_K), cellCount);
    uint kEnd = cellCount;
#elif defined(GIGA_LIGHT_SAMPLED)
    uint kBegin = 0u;
    uint kEnd = min(uint(GIGA_LIGHT_FULLRES_K), cellCount);
#else
    uint kBegin = 0u;
    uint kEnd = cellCount;
#endif
    for (uint k = kBegin; k < kEnd && budget > 0u; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        if (lt.colorIntensity.w <= 0.0) continue;

        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;

        float ndotlRaw = dot(N, toL);
        if (ndotlRaw <= 0.0) continue;

        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float ndotl = min(ndotlRaw * invD, 1.0);

        float a = max(1.0 - d / radius, 0.0);
        float power = lt.colorIntensity.w * a * a;
        if (lt.dirCone.w > -1.5)
            power *= spot_factor(lt.dirCone, -L, d) * mix(0.58, 1.0, smoothstep(0.35, 2.4, d));
        if (power <= 0.0) continue;

        budget--;
        // Старт на ¼ атома от грани — не в своём теле; конец не доходя лампы — не в её арматуру
        if (giga_shadow(pBias, L, d - 0.26) <= 0.0) continue;

        vec3 lightNdotL = lt.colorIntensity.rgb * (power * ndotl);
        outDiffuse += lightNdotL;

        vec3 hv = L + viewDir;
        float hvLenSq = dot(hv, hv);
        if (hvLenSq > 1e-8) {
            vec3 H = hv * inversesqrt(hvLenSq);
            float ndoth = max(dot(N, H), 0.0);
            if (ndoth > 0.0)
                outSpecular += lightNdotL * (pow(ndoth, specPow) * specIntensity);
        }
    }
}

float spot_flux_fraction(vec4 dirCone) {
    return dirCone.w <= -1.5 ? 1.0 : 0.5 * (1.0 - dirCone.w);
}

vec3 bounce_light(vec3 P, vec3 N, vec3 albedo, float wrapPeriod) {
    bool faced = dot(N, N) > 0.25;
    vec3 pSample = faced ? (P + N * 0.35) : P;
    uint cellIdx = light_cell_index(pSample);
    uint n = min(uGridCells[cellIdx].count, min(kLightCellSlots, 16u));
    vec3 sum = vec3(0.0);
    uint occBudget = 3u;
    for (uint k = 0u; k < n; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        if (lt.colorIntensity.w <= 0.0) continue;
        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = min(lt.posRadius.w, 22.0);
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float ndotl = faced ? dot(N, L) : 0.72;
        if (faced && ndotl <= -0.35) continue;
        float a = max(1.0 - d / radius, 0.0);
        float ang = faced
                        ? (ndotl >= 0.0 ? (0.18 + 0.82 * ndotl)
                                        : (0.18 * clamp(1.0 + ndotl * 2.85, 0.0, 1.0)))
                        : 0.72;
        float coneB = lt.dirCone.w <= -1.5
                          ? 1.0
                          : mix(0.5 * (1.0 - lt.dirCone.w),
                                spot_factor(lt.dirCone, -L, d), 0.20);
        float att = a * a * coneB * ang;
        if (occBudget > 0u && att * lt.colorIntensity.w > 1e-3) {
            occBudget--;
            if (giga_shadow(pSample, L, d - 0.26) <= 0.0) continue;
        }
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att);
    }
    return sum;
}

vec3 dressing_light(vec3 P, vec3 N, float nWeight, float wrapPeriod) {
    uint cellIdx = light_cell_index(P);
    uint n = min(uGridCells[cellIdx].count, kLightCellSlots);
    vec3 sum = vec3(0.0);
    for (uint k = 0u; k < n; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float a = max(1.0 - d / radius, 0.0);
        float att = a * a * spot_factor(lt.dirCone, -L, d);
        float shape = mix(1.0, abs(dot(N, L)), nWeight);
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att * shape);
    }
    return sum;
}

void dressing_light_with_bounce(vec3 P, vec3 N, float nWeight, vec3 albedo,
                                float wrapPeriod,
                                out vec3 outIrr, out vec3 outBounce) {
    uint cellIdx = light_cell_index(P);
    uint n = min(uGridCells[cellIdx].count, kLightCellSlots);
    vec3 irrSum = vec3(0.0);
    vec3 bounceSum = vec3(0.0);
    for (uint k = 0u; k < n; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float a = max(1.0 - d / radius, 0.0);
        vec3 rad = lt.colorIntensity.rgb * (lt.colorIntensity.w * a * a);
        float shape = mix(1.0, abs(dot(N, L)), nWeight);
        irrSum += rad * (spot_factor(lt.dirCone, -L, d) * shape);
        bounceSum += rad * spot_flux_fraction(lt.dirCone);
    }
    outIrr = irrSum;
    outBounce = bounceSum;
}

vec3 eye_encode_dist(vec3 lit, float dist, float fogStart, float fogEnd) {
    float fog = distance_fog(dist, fogStart, fogEnd);
    return display_encode(lit * (1.0 - fog));
}

vec3 eye_encode(vec3 lit, vec3 P, vec3 camPos, float fogStart, float fogEnd) {
    return eye_encode_dist(lit, length(P - camPos), fogStart, fogEnd);
}
#endif // GIGA_VOLUMETRIC_GRID_BINDINGS

#endif // VOLUMETRIC_FOG_GLSL
