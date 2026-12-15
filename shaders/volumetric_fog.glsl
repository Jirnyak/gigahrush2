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

// Interleaved Gradient Noise for screen-space ray jittering (prevents banding with 8-16 steps).
float ign_jitter(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

float distance_fog(float dist, float fogStart, float fogEnd) {
    if (fogEnd <= fogStart) return dist >= fogEnd ? 1.0 : 0.0;
    return smoothstep(fogStart, fogEnd, dist);
}

float samosbor_fog_flicker(float fog, float pulse, float timeSec, vec3 worldPos) {
    float p = clamp(pulse, 0.0, 1.0);
    float amp = mix(0.25, 0.45, smoothstep(0.35, 0.90, p));
    float f = 1.0 + p * amp * sin(timeSec * 22.0 + worldPos.x * 0.4 + worldPos.y * 0.3);
    return clamp(fog * f, 0.0, 1.0);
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

float spot_factor(vec4 dirCone, vec3 toPoint) {
    if (dirCone.w <= -1.5) return 1.0;
    float cosA = dot(dirCone.xyz, toPoint);
    float cosOuter = dirCone.w;
    float span = 0.4 * (1.0 - cosOuter);
    if (span <= 1e-6) return cosA >= cosOuter ? 1.0 : 0.0;
    float u = clamp((cosA - cosOuter) / span, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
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

        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;

        float ndotl = dot(N, L);
        if (ndotl <= 0.0) continue;

        float a = max(1.0 - d / radius, 0.0);
        float att = a * a * spot_factor(lt.dirCone, -L);
        float power = lt.colorIntensity.w * att;
        if (power <= 0.0) continue;

        budget--;
        // Старт на ¼ атома от грани — не в своём теле; конец не доходя лампы — не в её арматуру
        float vis = giga_shadow(P + N * 0.06, L, d - 0.26);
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
}

float spot_flux_fraction(vec4 dirCone) {
    return dirCone.w <= -1.5 ? 1.0 : 0.5 * (1.0 - dirCone.w);
}

vec3 bounce_light(vec3 P, vec3 N, vec3 albedo, float wrapPeriod) {
    bool faced = dot(N, N) > 0.25;
    uint cellIdx = light_cell_index(P);
    uint n = min(uGridCells[cellIdx].count, min(kLightCellSlots, 24u));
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
        float ndotl = faced ? dot(N, L) : 0.72;
        float a = max(1.0 - d / radius, 0.0);
        float ang = faced ? (0.45 + 0.55 * max(ndotl, 0.0)) : 0.72;
        float att = a * a * spot_flux_fraction(lt.dirCone) * ang;
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att);
    }
    return max(sum, vec3(0.015, 0.016, 0.018)) + albedo * 0.0;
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
        float att = a * a * spot_factor(lt.dirCone, -L);
        float shape = mix(1.0, abs(dot(N, L)), nWeight);
        sum += lt.colorIntensity.rgb * (lt.colorIntensity.w * att * shape);
    }
    return sum;
}

void dressing_light_with_bounce(vec3 P, vec3 N, float nWeight, vec3 albedo,
                                float wrapPeriod, out vec3 outIrr,
                                out vec3 outBounce) {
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
        irrSum += rad * (spot_factor(lt.dirCone, -L) * shape);
        bounceSum += rad * spot_flux_fraction(lt.dirCone);
    }
    outIrr = irrSum;
    outBounce = max(bounceSum, vec3(0.015, 0.016, 0.018)) + albedo * 0.0;
}

const float kFogBaseDensity = 0.20;
float sample_volumetric_fog_noise(vec2 posXY) {
    const float periodM = float(kLightGridDim) * kLightGridCell;
    const float cells = floor(periodM * 0.15 + 0.5);
    const float invCells = 1.0 / cells;
    vec2 p = posXY * (cells / periodM);
    vec2 i0 = floor(p);
    vec2 f = p - i0;
    f = f * f * (3.0 - 2.0 * f);
    i0 -= cells * floor(i0 * invCells);
    vec2 i1 = i0 + 1.0;
    i1 = mix(i1, vec2(0.0), greaterThanEqual(i1, vec2(cells)));
    float a = hash21(i0);
    float b = hash21(vec2(i1.x, i0.y));
    float c = hash21(vec2(i0.x, i1.y));
    float d = hash21(i1);
    float mistNoise = mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
    return 0.85 + 0.30 * mistNoise;
}

float sample_volumetric_fog_density(vec3 pos) {
    return kFogBaseDensity * sample_volumetric_fog_noise(pos.xy);
}

float march_volumetric_fog(
    vec3 rayOrigin,
    vec3 rayDir,
    float maxDist,
    vec2 fragCoord,
    float samosborPulse
) {
    if (maxDist <= 0.0) return 1.0;
    const int kNumSteps = 12;
    const float kFogOpaqueDepth = 4.6051702; // -ln(0.01): порог пропускания < 1%
    float jitter = ign_jitter(fragCoord);
    float stepSize = maxDist / float(kNumSteps);
    // Dynamic extinction scaling when Samosbor hazard strikes (samosbor.pulse)
    float kAbsorption = 0.035 * (1.0 + clamp(samosborPulse, 0.0, 1.0) * 3.5);
    float scale = kFogBaseDensity * kAbsorption * stepSize;
    float rawCap = kFogOpaqueDepth / max(scale, 1e-6);
    float rawDepth = 0.0;
    vec2 stepXY = rayDir.xy * stepSize;
    vec2 curXY = rayOrigin.xy + rayDir.xy * (jitter * stepSize);

    for (int i = 0; i < kNumSteps; ++i) {
        rawDepth += sample_volumetric_fog_noise(curXY);
        if (rawDepth > rawCap) break;
        curXY += stepXY;
    }
    return exp(-rawDepth * scale);
}

vec3 volumetric_inscatter(vec3 rayOrigin, vec3 rayDir, float maxDist,
                            float jitter, float samosborPulse) {
    const int kScatterSteps = 4;
    float d = min(maxDist, 36.0);
    if (d <= 0.25) return vec3(0.0);
    float stepSize = d / float(kScatterSteps);
    vec3 acc = vec3(0.0);
    float densBoost = 1.0 + clamp(samosborPulse, 0.0, 1.0) * 1.4;
    for (int i = 0; i < kScatterSteps; ++i) {
        vec3 sp = rayOrigin + rayDir * ((float(i) + jitter) * stepSize);
        uint cellIdx = light_cell_index(sp);
        uint n = min(uGridCells[cellIdx].count, 4u);
        for (uint k = 0u; k < n; ++k) {
            uint lightIdx = uGridCells[cellIdx].lightIndices[k];
            if (lightIdx >= uPointLightCount) continue;
            PointLight lt = uPointLights[lightIdx];
            vec3 toL = lt.posRadius.xyz - sp;
            float r = lt.posRadius.w;
            float dSq = dot(toL, toL);
            if (r <= 0.0 || dSq >= r * r) continue;
            float invD = inversesqrt(max(dSq, 1e-4));
            float dist = dSq * invD;
            float a = max(1.0 - dist / r, 0.0);
            float cone = spot_factor(lt.dirCone, -toL * invD);
            float coneScale = (lt.dirCone.w > -1.5) ? 0.032 : 0.008;
            acc += lt.colorIntensity.rgb * (lt.colorIntensity.w * a * a * cone * coneScale);
        }
    }
    return acc * (stepSize * 0.14 * densBoost);
}

vec3 eye_transmit(vec3 lit, vec3 P, vec3 camPos, float fogEnd, vec2 fragCoord,
                  float samosborPulse) {
    vec3 v = P - camPos;
    float dSq = dot(v, v);
    if (dSq <= 1e-8) return lit;
    float invD = inversesqrt(dSq);
    float d = min(dSq * invD, fogEnd);
    vec3 rd = v * invD;
    float tr = march_volumetric_fog(camPos, rd, d, fragCoord, samosborPulse);
    vec3 insc = volumetric_inscatter(camPos, rd, d, ign_jitter(fragCoord), samosborPulse);
    return lit * tr + insc;
}

vec3 eye_fog_color(float samosborPulse) {
    float p = clamp(samosborPulse, 0.0, 1.0);
    return mix(vec3(0.0), vec3(0.14, 0.02, 0.19), p);
}

vec3 eye_encode(vec3 lit, vec3 P, vec3 camPos, float fogStart, float fogEnd,
                float samosborPulse, float timeSec) {
    float fog = distance_fog(length(P - camPos), fogStart, fogEnd);
    fog = samosbor_fog_flicker(fog, samosborPulse, timeSec, P);
    return display_encode(mix(lit, eye_fog_color(samosborPulse), fog));
}
#endif // GIGA_VOLUMETRIC_GRID_BINDINGS

#endif // VOLUMETRIC_FOG_GLSL
