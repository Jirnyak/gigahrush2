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
    float hemi = 0.5 + 0.5 * n.z;
    return scale * mix(vec3(0.025, 0.022, 0.018),
                       vec3(0.055, 0.048, 0.040), hemi);
}

// Вывод спекуляра из шершавости — одна формула на всех (жила 4 копиями).
void spec_terms(float roughness, out float specPow, out float specIntensity) {
    specPow = max(2.0 / (roughness * roughness * roughness * roughness + 1e-4)
                      - 2.0,
                  1.0);
    specIntensity = (1.0 - roughness) * 0.25;
}

vec3 aces_filmic(vec3 lit) {
    vec3 x = max(lit, vec3(0.0));
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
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
