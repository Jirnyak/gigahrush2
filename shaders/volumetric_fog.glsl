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

const float kAoFloor = 0.24;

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

float spot_flux_fraction(vec4 dirCone) {
    return dirCone.w <= -1.5 ? 1.0 : 0.5 * (1.0 - dirCone.w);
}

void surface_light(vec3 P, vec3 N, vec3 nGeom, vec3 viewDir, float specPow,
                   float specIntensity, float wrapPeriod,
                   float camDist, float fogStart,
                   out vec3 outDiffuse, out vec3 outSpecular,
                   out vec3 outBounce) {
    outDiffuse = vec3(0.0);
    outSpecular = vec3(0.0);
    outBounce = vec3(0.0);

    uint budget = uShadowRayOverride != 0u ? uShadowRayOverride : 0xFFFFu;

    bool faced = dot(nGeom, nGeom) > 0.25;
    vec3 pAir = faced ? (P + nGeom * 0.05) : P;
    uint cellIdx = light_cell_index(pAir);
    uint cellCount = min(uGridCells[cellIdx].count, kLightCellSlots);
#if defined(GIGA_LIGHT_HALF)
    uint kBegin = min(uint(GIGA_LIGHT_FULLRES_K), cellCount);
    uint kEnd = cellCount;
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
        float cone = spot_factor(lt.dirCone, -L, d);
        float nearRoll = (lt.dirCone.w > -1.5) ? mix(0.58, 1.0, smoothstep(0.35, 2.4, d)) : 1.0;
        float power = lt.colorIntensity.w * a * a * cone * nearRoll;
        if (power <= 0.0) continue;

        budget--;
        float vis = giga_shadow(pAir, L, d - 0.26);
        if (vis <= 0.0) continue;

        vec3 lightNdotL = lt.colorIntensity.rgb * (power * vis * ndotl);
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
#else
#if defined(GIGA_LIGHT_SAMPLED)
    uint kDirectEnd = min(uint(GIGA_LIGHT_FULLRES_K), cellCount);
    uint kEnd = min(cellCount, min(kLightCellSlots, 16u));
#else
    uint kDirectEnd = cellCount;
    uint kEnd = cellCount;
#endif
    uint kBounceEnd = min(cellCount, min(kLightCellSlots, 16u));
    uint bounceOccBudget = 3u;
    for (uint k = 0u; k < kEnd; ++k) {
        bool wantDirect = (k < kDirectEnd) && (budget > 0u);
        bool wantBounce = (k < kBounceEnd);
        if (!wantDirect && !wantBounce) break;

        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        if (lt.colorIntensity.w <= 0.0) continue;

        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;

        float ndotlGeom = faced ? dot(nGeom, toL) : 1.0;
        float ndotlRaw = dot(N, toL);
        bool canDirect = wantDirect && (ndotlGeom > 0.0) && (ndotlRaw > 0.0);

        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;

        float bAtt = 0.0;
        bool canBounce = false;
        if (wantBounce) {
            float bRadius = min(radius, 22.0);
            if (d < bRadius) {
                float ndotlB = faced ? dot(N, L) : 0.72;
                if (!faced || ndotlB > -0.55) {
                    float ba = max(1.0 - d / bRadius, 0.0);
                    float wrapB = faced ? clamp((ndotlB + 0.55) * (1.0 / 1.55), 0.0, 1.0) : 0.80;
                    float angB = faced ? (wrapB * (0.48 + 0.44 * wrapB)) : 0.72;
                    float coneB = mix(spot_flux_fraction(lt.dirCone),
                                      spot_factor(lt.dirCone, -L, d), 0.20);
                    bAtt = ba * ba * coneB * angB;
                    canBounce = (bAtt * lt.colorIntensity.w > 1e-4);
                }
            }
        }
        if (!canDirect && !canBounce) continue;

        float power = 0.0;
        if (canDirect) {
            float a = max(1.0 - d / radius, 0.0);
            float cone = spot_factor(lt.dirCone, -L, d);
            float nearRoll = (lt.dirCone.w > -1.5) ? mix(0.58, 1.0, smoothstep(0.35, 2.4, d)) : 1.0;
            power = lt.colorIntensity.w * a * a * cone * nearRoll;
            if (power <= 0.0) canDirect = false;
        }
        if (!canDirect && !canBounce) continue;

        if (canDirect) {
            budget--;
            float vis = giga_shadow(pAir, L, d - 0.26);
            if (vis <= 0.0) continue;

            float gFade = faced ? smoothstep(0.0, 0.08, ndotlGeom * invD) : 1.0;
            float ndotl = min(ndotlRaw * invD, 1.0) * gFade;
            vec3 lightNdotL = lt.colorIntensity.rgb * (power * vis * ndotl);
            outDiffuse += lightNdotL;

            vec3 hv = L + viewDir;
            float hvLenSq = dot(hv, hv);
            if (hvLenSq > 1e-8) {
                vec3 H = hv * inversesqrt(hvLenSq);
                float ndoth = max(dot(N, H), 0.0);
                if (ndoth > 0.0)
                    outSpecular += lightNdotL * (pow(ndoth, specPow) * specIntensity);
            }
            if (canBounce)
                outBounce += lt.colorIntensity.rgb * (lt.colorIntensity.w * bAtt);
        } else if (canBounce && bounceOccBudget > 0u) {
            bounceOccBudget--;
            if (giga_shadow(pAir, L, d - 0.26) <= 0.0) continue;
            outBounce += lt.colorIntensity.rgb * (lt.colorIntensity.w * bAtt);
        }
    }
#endif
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

vec3 eye_encode(vec3 lit, vec3 P, vec3 camPos, float fogStart, float fogEnd) {
    float fog = distance_fog(length(P - camPos), fogStart, fogEnd);
    return display_encode(lit * (1.0 - fog));
}
#endif // GIGA_VOLUMETRIC_GRID_BINDINGS

#endif // VOLUMETRIC_FOG_GLSL
