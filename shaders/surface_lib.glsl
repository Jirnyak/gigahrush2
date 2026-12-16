#ifndef GIGA_SURFACE_LIB
#define GIGA_SURFACE_LIB

const float kGamma = GIGA_GAMMA;

float hash21(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

vec2 hash22(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.xx + q.yz) * q.zy);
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
    return exp(clamp(sigma * n - 0.5 * sigma * sigma, -10.0, 10.0));
}

float resolved(float px, float freq) {
    return clamp(1.0 - px * freq * 2.2, 0.0, 1.0);
}

vec3 safe_normalize(vec3 v, vec3 fallback) {
    float lenSq = dot(v, v);
    return (lenSq > 1e-10 && !isinf(lenSq))
               ? v * inversesqrt(max(lenSq, 1e-10))
               : fallback;
}

vec3 safe_pow3(vec3 x, float e) {
    vec3 c = max(mix(x, vec3(0.0), isnan(x)), vec3(0.0));
    return mix(vec3(0.0), pow(max(c, vec3(1e-7)), vec3(e)),
               greaterThan(c, vec3(0.0)));
}

const float kIorDielectric = 1.5;
const float kSpecF0 = ((kIorDielectric - 1.0) / (kIorDielectric + 1.0)) *
                      ((kIorDielectric - 1.0) / (kIorDielectric + 1.0));

const float kCylinderAvg = 0.31831; // 1/π — средний |cos| по цилиндру: провода, осколки
const float kSphereAvg = 0.25;      // средний |cos| по сфере: частицы

void spec_terms(float roughness, out float specPow, out float specIntensity) {
    specPow = max(2.0 / (roughness * roughness * roughness * roughness + 1e-4)
                      - 2.0,
                  1.0);
    // нормировка лобуса Блинна (p+8)/(8π); π уже в единицах диффуза (albedo·E без 1/π)
    specIntensity = kSpecF0 * (specPow + 8.0) / 8.0;
}

vec3 aces_filmic(vec3 lit) {
    vec3 x = clamp(mix(lit, vec3(0.0), isnan(lit)), vec3(0.0), vec3(65504.0));
    vec3 denom = max(x * (2.43 * x + 0.59) + 0.14, vec3(1e-5));
    return clamp((x * (2.51 * x + 0.03)) / denom, 0.0, 1.0);
}

vec3 display_encode(vec3 lit) {
    return safe_pow3(aces_filmic(lit), 1.0 / max(kGamma, 1e-5));
}

float emissive_of_byte(float b) {
    return max(b, 0.0) / 255.0 * 2.0;
}

vec3 quat_rotate(vec4 q, vec3 v) {
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

#endif // GIGA_SURFACE_LIB
