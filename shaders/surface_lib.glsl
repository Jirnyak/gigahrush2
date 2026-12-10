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

vec3 hemi_ambient(vec3 n, float scale) {
    float nz = isnan(n.z) ? 0.0 : n.z;
    float hemi = clamp(0.5 + 0.5 * nz, 0.0, 1.0);
    return max(scale, 0.0) * mix(vec3(0.025, 0.022, 0.018),
                                 vec3(0.055, 0.048, 0.040), hemi);
}

// Вывод спекуляра из шершавости — одна формула на всех (жила 4 копиями).
void spec_terms(float roughness, out float specPow, out float specIntensity) {
    float r = clamp(isnan(roughness) ? 0.50 : roughness, 0.06, 0.98);
    float r2 = r * r;
    float a2 = r2 * r2;
    specPow = clamp(2.0 / max(a2, 1e-4) - 2.0, 1.0, 512.0);
    specIntensity = clamp(0.045 * (specPow + 8.0) / 25.1327412, 0.015, 0.65);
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
