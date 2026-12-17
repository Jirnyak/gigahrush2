#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3  vObjNormal;
layout(location = 1) in vec3  vColor;
layout(location = 2) in vec3  vWorldPos;
layout(location = 3) in float vAo;
layout(location = 4) flat in uint vMat;
layout(location = 5) flat in uint  vLightSlot;
layout(location = 6) flat in uint  vFlags;
layout(location = 7) in vec3  vObjPos;
layout(location = 11) flat in vec4 vRot;
layout(location = 8) in vec2  vUv;   // атлас части модели (И5в)
layout(location = 9) flat in uint vSeed; // вид: зерно палитры (id записи)
layout(location = 10) flat in uint vLook; // вид: слой атласа | фракция | возраст

#ifndef GIGA_TEX_SET
#define GIGA_TEX_SET 0
#endif
#include "material_look.glsl"

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"
#include "flicker.glsl"
#include "body_look.glsl"
#include "look_palette.glsl"

layout(set = 3, binding = 0) uniform sampler2DArray uBodyAtlas;

#define GIGA_SHADOW_SET 2
#include "shadow_march.glsl"

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus; // w = uTime (seconds)
} pc;

layout(location = 0) out vec4 outColor;

float crt_screen(float timeSec, float samosborPulse, bool safeNoFlicker) {
    if (safeNoFlicker) {
        float scanline = sin(vWorldPos.y * 120.0) * 0.12 + 0.88;
        return scanline + 0.25;
    }
    float scanline = sin(vWorldPos.y * 120.0 + timeSec * 15.0) * 0.20 + 0.80;
    float staticNoise = flicker_hash11(floor(vWorldPos.y * 80.0) + floor(timeSec * 35.0)) * 0.25;
    float oscWave = exp(-180.0 * pow(fract(vWorldPos.x * 2.0) - (0.5 + 0.3 * sin(vWorldPos.z * 10.0 + timeSec * 6.0)), 2.0));
    staticNoise *= (1.0 + samosborPulse * 4.5);
    oscWave *= (1.0 + samosborPulse * 1.5 * (0.5 + 0.5 * sin(timeSec * 3.1)));
    return scanline + staticNoise + oscWave * 2.5;
}

// Прежнее свечение уличного фонаря к силе его света: 1.57 / 2.6
const float kLampGlow = 0.6;

vec3 lamp_glow(float timeSec, float samosborPulse, bool safeNoFlicker) {
    if (vLightSlot == 0xFFFFu || vLightSlot >= uPointLightCount) return vec3(0.0);
    vec4 ci = uPointLights[vLightSlot].colorIntensity;
    vec3 glow = ci.rgb * ci.w * kLampGlow;
    if ((vFlags & 7u) == GIGA_FLICKER_CRT) glow *= crt_screen(timeSec, samosborPulse, safeNoFlicker);
    return glow;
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
vec3 look_albedo(uint layer, out uint outSlot) {
    vec4 t = texture(uBodyAtlas, vec3(vUv, float(layer - 1u)));
    uint slot = uint(t.a * 255.0 + 0.5) / 16u;
    outSlot = slot;
    if (slot == 0u || slot > 8u) return t.rgb;
    const vec3 kLuma = vec3(0.299, 0.587, 0.114);
    float defLuma = dot(kAtlasDef[layer * 9u + slot], kLuma);
    if (defLuma < 0.02) return t.rgb;
    vec3 pal = look_palette(slot, vSeed, (vLook >> 16) & 0xFFu,
                            float(vLook >> 24));
    float ratio = clamp(dot(t.rgb, kLuma) / defLuma, 0.0, 2.25);
    vec3 recolored = pal * ratio;
    float peak = max(recolored.r, max(recolored.g, recolored.b));
    if (peak > 1.0)
        recolored = mix(recolored / peak, min(recolored, vec3(1.0)), 0.35);
    return clamp(recolored, 0.0, 1.0);
}

const float kSlotRough[9] = float[9](0.50, 0.62, 0.72, 0.85, 0.87, 0.46, 0.28, 0.14, 0.54);
const float kSlotMetal[9] = float[9](0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.65, 0.00, 0.15);

const uint kSkipMeshMat = 1u << 6u;
const uint kSkipMeshLit = 1u << 7u;
const uint kSkipMeshFog = 1u << 8u;
const uint kSkipMeshMed = 1u << 9u;

void main() {
    const uint skip = uint(pc.camPos.w + 0.5);
    vec3 nObj = safe_normalize(vObjNormal, vec3(0.0, 0.0, 1.0));
    MatLook look;
    if ((skip & kSkipMeshMat) != 0u) {
        look.albedo = safe_pow3(vColor, kGamma);
        look.n = nObj;
        look.roughness = kMatRoughness[min(vMat, kMatSurfaceCount - 1u)];
    } else {
        look = material_look(vMat, vColor, vObjPos, nObj);
    }
    vec3 n_shading = safe_normalize(quat_rotate(vRot, look.n), vec3(0.0, 0.0, 1.0));
    vec3 albedo = look.albedo;
    uint lookLayer = vLook & 0xFFFFu;
    uint lookSlot = 0u;
    bool hasAtlas = (lookLayer != 0u && lookLayer <= kAtlasLayers);
    if (hasAtlas)
        albedo = safe_pow3(look_albedo(lookLayer, lookSlot), kGamma);

    float roughness = look.roughness;
    float metalness = smoothstep(0.38, 0.22, roughness) * 0.40;
    if (hasAtlas) {
        if (lookSlot >= 1u && lookSlot <= 8u) {
            roughness = kSlotRough[lookSlot];
            metalness = kSlotMetal[lookSlot];
        } else {
            float albL = clamp(dot(albedo, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
            roughness = clamp(look.roughness * mix(1.15, 0.85, sqrt(albL)), 0.14, 0.96);
            metalness = smoothstep(0.40, 0.24, roughness) * 0.45;
        }
    }

    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float dSq = dot(toCam, toCam);
    float invD = inversesqrt(max(dSq, 1e-8));
    float d = dSq * invD;
    vec3 V = toCam * invD;

    float ndotv = clamp(dot(n_shading, V), 0.0, 1.0);
    float oneMinusV = 1.0 - ndotv;
    float rimPow = oneMinusV * oneMinusV * oneMinusV;
    float fresnel5 = rimPow * oneMinusV * oneMinusV;

    float specPow, specIntensity;
    spec_terms(roughness, specPow, specIntensity);
    float fresnelSpec = 1.0 + fresnel5 * mix(1.4, 0.25, roughness);
    vec3 specTint = mix(vec3(1.0), albedo * 1.45 + vec3(0.10), metalness);

    vec3 directDiffuse = vec3(0.0), directSpec = vec3(0.0);
    if ((skip & kSkipMeshLit) == 0u)
        surface_light(vWorldPos, n_shading, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);

    vec3 amb = (skip & kSkipMeshLit) == 0u
                   ? bounce_light(vWorldPos, n_shading, albedo, pc.torus.x, pc.fog.w)
                   : vec3(0.0);

    float ao = kAoFloor + (1.0 - kAoFloor) * vAo;
    float aoDirect = mix(1.0, ao, pc.torus.y);
    float upFactor = clamp(n_shading.z * 0.5 + 0.5, 0.0, 1.0);
    float hemi = 0.78 + 0.22 * upFactor;
    vec3 ambHemi = amb * (ao * hemi);

    vec3 irr = ambHemi + directDiffuse * aoDirect;
    float irrLum = dot(irr, vec3(0.2126, 0.7152, 0.0722));
    float irrRef = max(irrLum, max(irr.r, max(irr.g, irr.b)) * 0.72);
    irr *= 1.0 / (1.0 + max(irrRef - 1.8, 0.0) * 0.30);
    float diffKeep = 1.0 - metalness * 0.55;
    vec3 lit = albedo * (irr * diffKeep)
             + directSpec * specTint * (aoDirect * fresnelSpec);

    if ((skip & kSkipMeshLit) == 0u) {
        vec3 envEnergy = min(ambHemi + directDiffuse * (0.45 * aoDirect), vec3(1.6));
        float rimStrength = mix(0.26, 0.10, roughness);
        vec3 rimColor = mix(albedo + vec3(0.12), vec3(1.0), 0.35 + 0.35 * metalness);
        float envGloss = (1.0 - roughness * 0.72) * (0.20 + 0.45 * metalness);
        lit += envEnergy * (rimColor * (rimPow * rimStrength) + specTint * (fresnel5 * envGloss));
        if (hasAtlas && lookSlot == 1u)
            lit += min(directDiffuse, vec3(1.2)) * (vec3(0.14, 0.045, 0.025) * aoDirect * (0.35 + 0.65 * oneMinusV));
        {
            float envLum = dot(envEnergy, vec3(0.2126, 0.7152, 0.0722));
            float darkNeed = 1.0 - smoothstep(0.02, 0.18, envLum);
            float distFade = mix(1.0, 0.35, smoothstep(12.0, 36.0, d));
            vec3 bodyRimTint = mix(vec3(0.14, 0.17, 0.19) * fog_biome_tint(pc.fog.w),
                                   albedo * 0.55 + vec3(0.08), 0.42);
            float rimK = (pc.fog.z > 0.5) ? 0.125 : 0.078;
            float rimUp = 0.58 + 0.42 * upFactor;
            lit += bodyRimTint * (rimPow * darkNeed * distFade * ao * rimK * rimUp);
        }
    }

    float timeSec = pc.torus.w;
    float samosborPulse = clamp(pc.torus.z, 0.0, 1.0);
    bool safeNoFlicker = fog_safe_no_flicker(pc.fog.w);

    lit += lamp_glow(timeSec, samosborPulse, safeNoFlicker);

    if ((skip & kSkipMeshFog) == 0u)
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                           samosborPulse, pc.torus.x, pc.fog.w);
    if ((skip & kSkipMeshMed) == 0u)
        lit = eye_medium_apply(lit, eye_medium_march(pc.camPos.xyz, vWorldPos), amb);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               samosborPulse, timeSec, pc.fog.w),
                    1.0);
}
