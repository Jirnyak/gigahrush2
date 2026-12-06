#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3  vNormal;
layout(location = 1) in vec3  vColor;
layout(location = 2) in vec3  vWorldPos;
layout(location = 3) in float vAo;
layout(location = 4) flat in uint vMat;
layout(location = 5) flat in float vEmissive;
layout(location = 6) flat in uint  vFlags;
layout(location = 7) flat in float vAnimPhase;
layout(location = 8) in vec2  vUv;   // атлас части модели (И5в)
layout(location = 9) flat in uint vSeed; // вид: зерно палитры (id записи)
layout(location = 10) flat in uint vLook; // вид: слой атласа | фракция | возраст

#include "material_look.glsl"

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"
#include "flicker.glsl"
#include "body_look.glsl"
#include "look_palette.glsl"

layout(set = 3, binding = 0) uniform sampler2DArray uBodyAtlas;

// Настоящие тени: теневой сет вокселного зеркала через ОБЩИЙ с cube-пассом
// pipeline layout (set 2) — пропсы принимают тени мира. [ddalight.md]
#define GIGA_SHADOW_SET 2
#include "shadow_march.glsl"

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus; // w = uTime (seconds)
} pc;

layout(location = 0) out vec4 outColor;

float compute_animated_emissive(float baseEmissive, uint flickerProfile, vec3 worldPos, float phaseRad, float timeSec, float samosborPulse) {
    if (baseEmissive < 0.001) return 0.0;

    if (flickerProfile == 4u) { // crt: анимация ЭКРАНА
        float scanline = sin(vWorldPos.y * 120.0 + timeSec * 15.0) * 0.20 + 0.80;
        float staticNoise = flicker_hash11(floor(vWorldPos.y * 80.0) + floor(timeSec * 35.0 + phaseRad)) * 0.25;
        float oscWave = exp(-180.0 * pow(fract(vWorldPos.x * 2.0) - (0.5 + 0.3 * sin(vWorldPos.z * 10.0 + timeSec * 6.0)), 2.0));
        staticNoise *= (1.0 + samosborPulse * 4.5);
        oscWave *= (1.0 + samosborPulse * 3.0 * (0.5 + 0.5 * sin(timeSec * 40.0)));
        return baseEmissive * (scanline + staticNoise + oscWave * 2.5);
    }

    return baseEmissive * flicker_factor(flickerProfile, worldPos, timeSec);
}

float look_hash01(uint seed, uint salt) {
    uint h = (seed * 73856093u) ^ (salt * 19349663u) ^ (4242u * 2654435761u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h = h ^ (h >> 16);
    return float(h & 0xFFFFu) / 65535.0;
}

vec3 look_hsv(float h, float s, float v) { // colorsys.hsv_to_rgb
    vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0,
                   0.0, 1.0);
    return v * mix(vec3(1.0), k, s);
}

// Слоты: 1 кожа, 2 волосы, 3 верх, 4 низ, 5 обувь, 6 акцент, 7 глаза,
// 8 головной убор (SLOTS генератора).
vec3 look_palette(uint slot, uint seed, uint faction, float age) {
    if (slot == 1u) {
        float t = clamp(pow(look_hash01(seed, 20u), 2.6), 0.0, 1.0) *
                  float(kSkinRampCount - 1u);
        uint i = min(uint(t), kSkinRampCount - 2u);
        return mix(kSkinRamp[i], kSkinRamp[i + 1u], t - float(i));
    }
    if (slot == 2u) {
        vec3 hc = kHairSet[uint(look_hash01(seed, 21u) * float(kHairSetCount)) %
                           kHairSetCount];
        float g = age < 16.0 ? 0.0
                             : clamp((age - 30.0) / 40.0, 0.0, 1.0) *
                                   (0.4 + 0.6 * look_hash01(seed, 22u));
        return mix(hc, kGreyHair, g);
    }
    if (slot == 7u)
        return kEyeSet[uint(look_hash01(seed, 23u) * float(kEyeSetCount)) %
                       kEyeSetCount];
    uint k = slot == 8u ? 4u : slot - 3u; // верх, низ, обувь, акцент, убор
    uint idx = min(faction, kGamutFactions - 1u) * 5u + k;
    vec4 hs = kGamutHueSat[idx];
    vec2 vv = kGamutValue[idx];
    float rh = look_hash01(seed, 30u + k);
    float h = hs.x < 0.0 ? rh : mix(hs.x, hs.y, rh);
    return look_hsv(h, mix(hs.z, hs.w, look_hash01(seed, 40u + k)),
                    mix(vv.x, vv.y, look_hash01(seed, 50u + k)));
}

// Перекраска слоя (recolour генератора, дисплейное пространство):
//     rgb = pal[slot] * luma(атлас) / luma(def[слой][слот]); слот 0 — как есть.
vec3 look_albedo(uint layer) {
    vec4 t = texture(uBodyAtlas, vec3(vUv, float(layer - 1u)));
    uint slot = uint(t.a * 255.0 + 0.5) / 16u;
    if (slot == 0u || slot > 8u) return t.rgb;
    const vec3 kLuma = vec3(0.299, 0.587, 0.114);
    vec3 pal = look_palette(slot, vSeed, (vLook >> 16) & 0xFFu,
                            float(vLook >> 24));
    float ratio = dot(t.rgb, kLuma) /
                  max(dot(kAtlasDef[layer * 9u + slot], kLuma), 1e-3);
    return clamp(pal * ratio, 0.0, 1.0);
}

void main() {
    MatLook look = material_look(vMat, vColor, vWorldPos, normalize(vNormal));
    vec3 n_shading = look.n;
    vec3 albedo = look.albedo;
    uint lookLayer = vLook & 0xFFFFu;
    if (lookLayer != 0u && lookLayer <= kBodyAtlasLayers)
        albedo = pow(look_albedo(lookLayer), vec3(kGamma));

    // Lighting vectors
    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float d = length(toCam);
    vec3 V = toCam / max(d, 1e-4);

    float specPow, specIntensity;
    spec_terms(look.roughness, specPow, specIntensity);

    // Прямой свет — ЕДИНЫЙ цикл по light grid: лампы этажа, фонарик в руке (свет
    // сетки), мобы, трассеры, конусы. [volumetric_fog.glsl]
    vec3 directDiffuse, directSpec;
    surface_light(vWorldPos, n_shading, V, specPow, specIntensity, pc.torus.x,
                  d, pc.fog.x, directDiffuse, directSpec);

    float spec = 0.0;


    vec3 amb = hemi_ambient(n_shading, pc.fog.w);

    float ao = kAoFloor + (1.0 - kAoFloor) * vAo;
    float aoDirect = mix(1.0, ao, pc.torus.y);

    vec3 lit = albedo * (amb * ao + directDiffuse * aoDirect) + (directSpec + vec3(spec)) * aoDirect;

    float timeSec = pc.torus.w;
    float samosborPulse = clamp(pc.torus.z, 0.0, 1.0);

    // Volumetric fog raymarching with world-aligned light grid & Samosbor pulse
    float fogT = march_volumetric_fog(
        pc.camPos.xyz,
        normalize(vWorldPos - pc.camPos.xyz),
        min(d, pc.fog.y),
        gl_FragCoord.xy,
        samosborPulse
    );
    lit = lit * fogT;

    // Emissive term with time-based animation and Samosbor pulse scaling
    float animEmissive = compute_animated_emissive(vEmissive, vFlags & 7u, vWorldPos, vAnimPhase, timeSec, samosborPulse);

    if (animEmissive > 0.001) {
        vec3 emitCol = pow(vColor, vec3(kGamma));
        lit += emitCol * animEmissive;
    }

    float fog = distance_fog(d, pc.fog.x, pc.fog.y);
    fog = samosbor_fog_flicker(fog, samosborPulse, timeSec, vWorldPos);

    lit = mix(lit, vec3(0.0), fog);

    // Тонмап и кодирование — как у мира (дизеринг после кодирования снят:
    // у мира его нет, вид один).
    vec3 srgb = pow(aces_filmic(lit), vec3(1.0 / kGamma));
    outColor = vec4(srgb, 1.0);
}
