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
    uint uShadowRayOverride; // 0 = авто-ступени 4/2/1; иначе бюджет лучей surface_light
    PointLight uPointLights[];
};

layout(set = 1, binding = 1, std430) readonly buffer LightGridBuffer {
    LightGridCell uGridCells[];
};
#endif

float ign_jitter(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

float halton_radinv2(uint n) {
    n = (n << 16u) | (n >> 16u);
    n = ((n & 0x55555555u) << 1u) | ((n & 0xAAAAAAAAu) >> 1u);
    n = ((n & 0x33333333u) << 2u) | ((n & 0xCCCCCCCCu) >> 2u);
    n = ((n & 0x0F0F0F0Fu) << 4u) | ((n & 0xF0F0F0F0u) >> 4u);
    n = ((n & 0x00FF00FFu) << 8u) | ((n & 0xFF00FF00u) >> 8u);
    return float(n) * 2.3283064365386963e-10;
}

float halton_radinv3(uint n) {
    float f = 1.0 / 3.0;
    float r = 0.0;
    for (int i = 0; i < 6; ++i) {
        if (n == 0u) break;
        uint q = n / 3u;
        r += f * float(n - q * 3u);
        n = q;
        f *= (1.0 / 3.0);
    }
    return r;
}

vec2 temporal_halton23(uint frameIdx) {
    uint idx = (frameIdx & 63u) + 1u;
    return vec2(halton_radinv2(idx), halton_radinv3(idx));
}

float temporal_ign_jitter(vec2 fragCoord, uint frameIdx) {
    vec2 h = temporal_halton23(frameIdx);
    return fract(ign_jitter(fragCoord + h * 16.0) + h.x);
}

float distance_fog(float dist, float fogStart, float fogEnd) {
    if (fogEnd <= fogStart) return dist >= fogEnd ? 1.0 : 0.0;
    return smoothstep(fogStart, fogEnd, dist);
}

float samosbor_fog_flicker(float fog, float pulse, float timeSec, vec3 worldPos) {
    float f = 1.0 + pulse * 0.35 * sin(timeSec * 22.0 + worldPos.x * 0.4 + worldPos.y * 0.3);
    return clamp(fog * f, 0.0, 1.0);
}

vec3 wrap_nearest(vec3 d, float period) {
    if (period <= 0.0) return d;
    return d - period * floor((d + 0.5 * period) / period);
}

// Затухание по радиусу: квадратичный спад, тот же для дымки и поверхностей —
// один источник обязан выглядеть одинаково в воздухе и на стене.
float light_attenuation(float dist, float radius) {
    if (radius <= 0.0) return 0.0;
    float a = clamp(1.0 - dist / radius, 0.0, 1.0);
    return a * a;
}

const float kAoFloor = 0.32;

float spot_factor(vec4 dirCone, vec3 toPoint) {
    if (dirCone.w <= -1.5) return 1.0;
    float cosA = dot(dirCone.xyz, toPoint);
    float cosOuter = dirCone.w;
    float cosInner = mix(cosOuter, 1.0, 0.4);
    if (cosInner <= cosOuter) return cosA >= cosOuter ? 1.0 : 0.0;
    return smoothstep(cosOuter, cosInner, cosA);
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

        vec3 toL = wrap_nearest(lt.posRadius.xyz - P, wrapPeriod);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;

        float d = sqrt(max(dSq, 1e-6));
        vec3 L = toL / max(d, 1e-3);

        float ndotl = dot(N, L);
        if (ndotl <= 0.0) continue;

        float att = light_attenuation(d, radius) * spot_factor(lt.dirCone, -L);
        float power = lt.colorIntensity.w * att;
        if (power <= 0.0) continue;

        if (budget == 0u) continue;
        budget--;
        // Старт на ¼ атома от грани — не в своём теле; конец не доходя лампы — не в её арматуру
        float vis = giga_shadow(P + N * 0.06, L, d - 0.26);
        if (vis <= 0.0) continue;

        vec3 lightCol = lt.colorIntensity.rgb * (power * vis);
        outDiffuse += lightCol * ndotl;

        vec3 hv = L + viewDir;
        float hvLenSq = dot(hv, hv);
        if (hvLenSq > 1e-8) {
            vec3 H = hv * inversesqrt(hvLenSq);
            float ndoth = max(dot(N, H), 0.0);
            if (ndoth > 0.0)
                outSpecular += lightCol * (ndotl * pow(ndoth, specPow) * specIntensity);
        }
    }
}

float spot_flux_fraction(vec4 dirCone) {
    return dirCone.w <= -1.5 ? 1.0 : 0.5 * (1.0 - dirCone.w);
}

vec3 bounce_light(vec3 P, vec3 N, vec3 albedo, float wrapPeriod) {
    bool faced = dot(N, N) > 0.25;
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
        if (faced && dot(N, toL) <= 0.0) continue;
        float att = light_attenuation(sqrt(dSq), radius) * spot_flux_fraction(lt.dirCone);
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att);
    }
    return albedo * sum;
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
        float d = sqrt(max(dSq, 1e-6));
        vec3 L = toL / max(d, 1e-3);
        float att = light_attenuation(d, radius) * spot_factor(lt.dirCone, -L);
        float shape = mix(1.0, abs(dot(N, L)), nWeight);
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att * shape);
    }
    return sum;
}

const float kFogBaseDensity = 0.20;
float sample_volumetric_fog_density(vec3 pos) {
    float baseDensity = kFogBaseDensity;
    const float periodM = float(kLightGridDim) * kLightGridCell;
    const float cells = floor(periodM * 0.15 + 0.5);
    vec2 p = pos.xy * (cells / periodM);
    vec2 i = mod(floor(p), cells);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec2 i10 = mod(i + vec2(1.0, 0.0), cells);
    vec2 i01 = mod(i + vec2(0.0, 1.0), cells);
    vec2 i11 = mod(i + vec2(1.0, 1.0), cells);
    float a = hash21(i);
    float b = hash21(i10);
    float c = hash21(i01);
    float d = hash21(i11);
    float mistNoise = mix(mix(a, b, f.x), mix(c, d, f.x), f.y);

    return baseDensity * (0.85 + 0.30 * mistNoise);
}

float volumetric_fog_fast(float maxDist, float samosborPulse) {
    if (maxDist <= 0.0) return 1.0;
    float kAbsorption = 0.035 * (1.0 + clamp(samosborPulse, 0.0, 1.0) * 3.5);
    return exp(-kFogBaseDensity * kAbsorption * maxDist);
}

float march_volumetric_fog_steps(
    vec3 rayOrigin,
    vec3 rayDir,
    float maxDist,
    float jitter,
    float samosborPulse,
    int numSteps
) {
    if (maxDist <= 0.0) return 1.0;
    float stepSize = maxDist / float(numSteps);
    float kAbsorption = 0.035 * (1.0 + clamp(samosborPulse, 0.0, 1.0) * 3.5);
    float scale = kAbsorption * stepSize;
    float opticalDepth = 0.0;

    for (int i = 0; i < numSteps; ++i) {
        float t = (float(i) + jitter) * stepSize;
        if (t >= maxDist) break;
        opticalDepth += sample_volumetric_fog_density(rayOrigin + rayDir * t) * scale;
        if (opticalDepth >= 4.6) return 0.01;
    }
    return exp(-opticalDepth);
}

float march_volumetric_fog(
    vec3 rayOrigin,
    vec3 rayDir,
    float maxDist,
    vec2 fragCoord,
    float samosborPulse
) {
    return march_volumetric_fog_steps(rayOrigin, rayDir, maxDist,
                                      ign_jitter(fragCoord), samosborPulse, 8);
}

float march_volumetric_fog_temporal(
    vec3 rayOrigin,
    vec3 rayDir,
    float maxDist,
    vec2 fragCoord,
    float samosborPulse,
    uint frameIdx
) {
    return march_volumetric_fog_steps(rayOrigin, rayDir, maxDist,
                                      temporal_ign_jitter(fragCoord, frameIdx),
                                      samosborPulse, 6);
}

vec3 eye_transmit(vec3 lit, vec3 P, vec3 camPos, float fogEnd, vec2 fragCoord,
                  float samosborPulse) {
    vec3 v = P - camPos;
    float d = length(v);
    return lit * march_volumetric_fog(camPos, v / max(d, 1e-4), min(d, fogEnd),
                                      fragCoord, samosborPulse);
}

vec3 eye_encode(vec3 lit, vec3 P, vec3 camPos, float fogStart, float fogEnd,
                float samosborPulse, float timeSec) {
    float fog = distance_fog(length(P - camPos), fogStart, fogEnd);
    fog = samosbor_fog_flicker(fog, samosborPulse, timeSec, P);
    return display_encode(mix(lit, vec3(0.0), fog));
}
#endif // GIGA_VOLUMETRIC_GRID_BINDINGS

#endif // VOLUMETRIC_FOG_GLSL
