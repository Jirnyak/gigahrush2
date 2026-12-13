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

void spec_terms(float roughness, out float specPow, out float specIntensity) {
    float r2 = roughness * roughness;
    specPow = max(2.0 / (r2 * r2 + 1e-4) - 2.0, 1.0);
    // нормировка лобуса Блинна (p+8)/(8π); π уже в единицах диффуза (albedo·E без 1/π)
    specIntensity = kSpecF0 * (specPow + 8.0) * 0.125;
}

float material_metallic(uint mat) {
    if (mat > 74u) return 0.0;
    uint w = mat >> 5u;
    uint s = mat & 31u;
    uint anyW = w == 0u ? 0x0030FA20u : (w == 1u ? 0xF4400002u : 0x00000418u);
    if (((anyW >> s) & 1u) == 0u) return 0.0;
    uvec4 bm = w == 0u ? uvec4(0x00004A00u, 0x00208A00u, 0x00008020u, 0x00301000u)
             : (w == 1u ? uvec4(0x14000000u, 0x94000000u, 0x80400002u, 0x20000002u)
                        : uvec4(0x00000000u, 0x00000010u, 0x00000400u, 0x00000418u));
    uvec4 b = (bm >> uvec4(s)) & uvec4(1u);
    uint d = b.x | (b.y << 1u) | (b.z << 2u) | (b.w << 3u);
    return float(5u + d) * 0.05;
}

vec3 pbr_combine(vec3 albedo, vec3 n, vec3 V, float roughness, float baseMetal,
                 vec3 amb, vec3 directDiffuse, vec3 directSpec,
                 float ao, float aoDirect) {
    float metal = baseMetal * smoothstep(0.95, 0.25, roughness);
    vec3 f0 = mix(vec3(kSpecF0), max(albedo, vec3(kSpecF0)), metal);
    float ndotv = clamp(dot(n, V), 0.0, 1.0);
    float omv = 1.0 - ndotv;
    float omv2 = omv * omv;
    float fresnelPow = omv2 * omv2 * omv;
    vec3 fresnel = f0 + (max(vec3(1.0 - roughness), f0) - f0) * fresnelPow;
    vec3 specTint = fresnel / max(kSpecF0, 1e-4);
    vec3 diffAlbedo = albedo * (1.0 - 0.75 * metal);
    return diffAlbedo * (amb * ao + directDiffuse * aoDirect) +
           directSpec * specTint * aoDirect;
}

vec3 aces_filmic(vec3 lit) {
    vec3 x = clamp(mix(lit, vec3(0.0), isnan(lit)), vec3(0.0), vec3(65504.0));
    vec3 denom = max(x * (2.43 * x + 0.59) + 0.14, vec3(1e-5));
    return clamp((x * (2.51 * x + 0.03)) / denom, 0.0, 1.0);
}

// Сцена пишет линейный HDR в hdrImage; ACES + гамма выполняются в конце post_pass.frag
vec3 display_encode(vec3 lit) {
    return clamp(mix(lit, vec3(0.0), isnan(lit)), vec3(0.0), vec3(65504.0));
}

float emissive_of_byte(float b) {
    return max(b, 0.0) * (2.0 / 255.0);
}

vec3 quat_rotate(vec4 q, vec3 v) {
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

#endif // GIGA_SURFACE_LIB
