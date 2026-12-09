#ifndef GIGA_SURFACE_LIB
#define GIGA_SURFACE_LIB

const float kGamma = GIGA_GAMMA;

float hash21(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float grain(vec2 uv) {
    return vnoise(uv * 26.0) * 0.62 + vnoise(uv * 97.0) * 0.38;
}

float mottle(float sigma, float n) {
    return exp(sigma * n - 0.5 * sigma * sigma);
}

float resolved(float px, float freq) {
    return clamp(1.0 - px * freq * 2.2, 0.0, 1.0);
}

vec3 hemi_ambient(vec3 n, float scale) {
    float hemi = clamp(0.5 + 0.5 * n.z, 0.0, 1.0);
    // Subtle cross-axis cue preserves 3D corners and normal-mapped PBR relief
    // inside unlit rooms and shadowed facades without washing out dark moods.
    float sideCue = clamp(0.88 + 0.16 * (0.65 * n.x + 0.55 * n.y), 0.76, 1.06);
    return scale * mix(vec3(0.82, 0.78, 0.72),
                       vec3(1.80, 1.72, 1.58), hemi) * sideCue;
}

// Вывод спекуляра из шершавости — одна формула на всех (жила 4 копиями).
void spec_terms(float roughness, out float specPow, out float specIntensity) {
    float r = clamp(roughness, 0.06, 0.98);
    float a = r * r;
    specPow = clamp(2.0 / max(a * a, 1e-4) - 2.0, 2.0, 512.0);
    specIntensity = min(0.04 * (specPow + 8.0) * 0.125, 2.8) * (1.0 - r * 0.45);
}

float fresnel_schlick(float ndotv, float f0) {
    float x = clamp(1.0 - ndotv, 0.0, 1.0);
    float x2 = x * x;
    return f0 + (1.0 - f0) * (x2 * x2 * x);
}

vec3 fresnel_schlick3(float ndotv, vec3 f0) {
    float x = clamp(1.0 - ndotv, 0.0, 1.0);
    float x2 = x * x;
    return f0 + (vec3(1.0) - f0) * (x2 * x2 * x);
}

vec3 pbr_compose(uint mat, vec3 albedo, vec3 n, vec3 V, float roughness,
                 vec3 amb, vec3 directDiffuse, vec3 directSpec,
                 float ao, float aoDirect) {
    float r = clamp(roughness, 0.06, 0.98);
    float ndotv = max(dot(n, V), 0.0);
    float smooth1 = 1.0 - r;
    float omv = clamp(1.0 - ndotv, 0.0, 1.0);
    float omv2 = omv * omv;
    float omv5 = omv2 * omv2 * omv;

    bool isFlesh = (mat == 37u || mat == 61u);
    bool isSkin = (mat == 39u || mat == 63u);
    bool isFabric = (mat == 30u || mat == 57u);
    bool isCeramic = (mat == 31u || mat == 58u);
    bool isGlass = (mat == 17u || mat == 52u);
    bool isBareMetal = (mat == 20u || mat == 21u || mat == 54u ||
                        mat == 12u || mat == 48u || mat == 33u ||
                        mat == 60u || mat == 15u || mat == 50u);
    bool isPaintedMetal = (mat == 9u || mat == 45u || mat == 11u || mat == 47u);

    float metal = 0.0;
    if (isBareMetal) {
        metal = (1.0 - smoothstep(0.32, 0.72, r)) * 0.82;
    } else if (isPaintedMetal) {
        metal = (1.0 - smoothstep(0.28, 0.62, r)) * 0.35;
    }

    float f0Base = isCeramic ? 0.048
                 : (isGlass ? 0.045
                 : (isFlesh ? 0.032
                 : (isSkin ? 0.028
                 : (isFabric ? 0.025 : 0.04))));
    vec3 f0 = mix(vec3(f0Base), max(albedo, vec3(0.18)), metal);
    vec3 F = f0 + (vec3(1.0) - f0) * omv5;
    vec3 fRough = f0 + (max(vec3(smooth1), f0) - f0) * omv5;

    vec3 specScale = clamp(fRough / 0.04, vec3(0.35), vec3(6.0));
    if (isFabric) specScale *= 0.22;
    else if (isSkin) specScale *= 0.65;
    vec3 kd = (vec3(1.0) - F) * (1.0 - metal * 0.72);
    float envGain = isGlass ? 2.4
                  : (isCeramic ? 1.85
                  : (isBareMetal ? 1.75
                  : (isFabric ? 0.28 : 1.15)));
    vec3 envRefl = amb * fRough * (smooth1 * smooth1 * envGain);
    if (isFabric) {
        // Soft grazing cloth sheen for vatniks/mattresses without wet gloss.
        envRefl += albedo * amb * (0.10 * omv2 * omv);
    }

    vec3 sss = vec3(0.0);
    if (isFlesh) {
        float wetF = (0.038 + 0.962 * omv5) * smoothstep(0.54, 0.08, r);
        envRefl += amb * (wetF * 2.2) * vec3(1.15, 0.88, 0.85);
        float lumDiff = dot(directDiffuse, vec3(0.2126, 0.7152, 0.0722));
        float wrapZone = smoothstep(0.0, 0.45, lumDiff) * (1.0 - smoothstep(0.35, 1.4, lumDiff));
        float rimSss = pow(omv, 1.6);
        sss = vec3(0.55, 0.035, 0.028) *
              (directDiffuse * (0.28 + 0.35 * rimSss) + amb * (0.24 * rimSss)) *
              (0.55 + 0.75 * wrapZone);
    } else if (isSkin) {
        float lumDiff = dot(directDiffuse, vec3(0.2126, 0.7152, 0.0722));
        float wrapZone = smoothstep(0.0, 0.55, lumDiff) * (1.0 - smoothstep(0.45, 1.8, lumDiff));
        float rimSss = pow(omv, 1.8);
        sss = vec3(0.34, 0.09, 0.05) *
              (directDiffuse * (0.14 + 0.16 * rimSss) + amb * (0.10 * rimSss)) *
              (0.45 + 0.65 * wrapZone);
    }

    return albedo * kd * (amb * ao + directDiffuse * aoDirect) +
           (directSpec * specScale) * aoDirect +
           envRefl * ao +
           sss * aoDirect;
}

vec3 aces_filmic(vec3 lit) {
    vec3 x = max(lit, vec3(0.0));
    // Softened dark toe (0.10 vs 0.03): preserves f(0) == 0 for black fog/void
    // while keeping low-luminance PBR shadows legible instead of crushing to #000.
    return clamp((x * (2.51 * x + 0.10)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

vec3 display_encode(vec3 lit) {
    return pow(max(aces_filmic(lit), vec3(0.0)), vec3(1.0 / kGamma));
}

float emissive_of_byte(float b) {
    return b / 255.0 * 2.0;
}

vec3 quat_rotate(vec4 q, vec3 v) {
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

#endif // GIGA_SURFACE_LIB
