#ifndef GIGA_SURFACE_LIB
#define GIGA_SURFACE_LIB

const float kGamma = GIGA_GAMMA;

const uint kTorusCells = uint(GIGA_MACRO_DIM);
const uint kTorusCellMask = kTorusCells - 1u;
const uint kTorusMetersU = kTorusCells * uint(GIGA_CELL_SIZE);
const uint kTorusMeterMask = kTorusMetersU - 1u;
const float kTorusMeters = float(GIGA_MACRO_DIM) * GIGA_CELL_SIZE;

uint hash_u32(uint x) {
    x ^= x >> 15u;
    x *= 0x2c1b3c6du;
    x ^= x >> 12u;
    return x;
}

float hash21_p(ivec2 id, uint mask) {
    uvec2 u = uvec2(id) & mask;
    uint h = hash_u32(u.x ^ hash_u32(u.y + 0x9e3779b9u));
    return float(h >> 8u) * (1.0 / 16777216.0);
}

vec2 hash22_p(ivec2 id, uint mask) {
    uvec2 u = uvec2(id) & mask;
    uint h = hash_u32(u.x ^ hash_u32(u.y + 0x9e3779b9u));
    return vec2(float(h & 0xFFFFu), float(h >> 16u)) * (1.0 / 65536.0);
}

float vnoise_p(vec2 p, uint mask) {
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    uvec2 u0 = uvec2(i0) & mask;
    uvec2 u1 = (u0 + 1u) & mask;
    uint hy0 = hash_u32(u0.y + 0x9e3779b9u);
    uint hy1 = hash_u32(u1.y + 0x9e3779b9u);
    float a = float(hash_u32(u0.x ^ hy0) >> 8u);
    float b = float(hash_u32(u1.x ^ hy0) >> 8u);
    float c = float(hash_u32(u0.x ^ hy1) >> 8u);
    float d = float(hash_u32(u1.x ^ hy1) >> 8u);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y) * (1.0 / 16777216.0);
}

float vnoise3_p(vec3 p, uint mask) {
    ivec3 i0 = ivec3(floor(p));
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    uvec3 u0 = uvec3(i0) & mask;
    uvec3 u1 = (u0 + 1u) & mask;
    uint hz0 = hash_u32(u0.z + 0x9e3779b9u);
    uint hz1 = hash_u32(u1.z + 0x9e3779b9u);
    uint hy00 = hash_u32(u0.y ^ hz0);
    uint hy10 = hash_u32(u1.y ^ hz0);
    uint hy01 = hash_u32(u0.y ^ hz1);
    uint hy11 = hash_u32(u1.y ^ hz1);
    float x00 = mix(float(hash_u32(u0.x ^ hy00) >> 8u),
                    float(hash_u32(u1.x ^ hy00) >> 8u), f.x);
    float x10 = mix(float(hash_u32(u0.x ^ hy10) >> 8u),
                    float(hash_u32(u1.x ^ hy10) >> 8u), f.x);
    float x01 = mix(float(hash_u32(u0.x ^ hy01) >> 8u),
                    float(hash_u32(u1.x ^ hy01) >> 8u), f.x);
    float x11 = mix(float(hash_u32(u0.x ^ hy11) >> 8u),
                    float(hash_u32(u1.x ^ hy11) >> 8u), f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z) * (1.0 / 16777216.0);
}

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

float hash21_pn(vec2 i, vec2 per) {
    return hash21(floor(mod(i + 0.5, per)));
}

float vnoise_pn(vec2 p, vec2 per) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21_pn(i, per);
    float b = hash21_pn(i + vec2(1.0, 0.0), per);
    float c = hash21_pn(i + vec2(0.0, 1.0), per);
    float d = hash21_pn(i + vec2(1.0, 1.0), per);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float grain(vec2 uv) {
    return vnoise_p(uv * 32.0, (kTorusCells << 5u) - 1u) * 0.62
         + vnoise_p(uv * float(GIGA_MACRO_DIM), (kTorusCells * kTorusCells) - 1u) * 0.38;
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
