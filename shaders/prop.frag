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

float crt_screen(float timeSec, float samosborPulse) {
    float scanline = sin(vWorldPos.y * 120.0 + timeSec * 15.0) * 0.20 + 0.80;
    float staticNoise = flicker_hash11(floor(vWorldPos.y * 80.0) + floor(timeSec * 35.0)) * 0.25;
    float dOsc = fract(vWorldPos.x * 2.0) - (0.5 + 0.3 * sin(vWorldPos.z * 10.0 + timeSec * 6.0));
    float oscWave = exp(-180.0 * dOsc * dOsc);
    staticNoise *= (1.0 + samosborPulse * 4.5);
    oscWave *= (1.0 + samosborPulse * 3.0 * (0.5 + 0.5 * sin(timeSec * 40.0)));
    return scanline + staticNoise + oscWave * 2.5;
}

// Горячий плафон в линейном HDR (>1.0) для bloom; ЭЛТ-экран остаётся читаемым без засветки
const float kLampGlow = 1.85;
const float kCrtGlowScale = 0.35;

vec3 lamp_glow(float timeSec, float samosborPulse) {
    if (vLightSlot == 0xFFFFu || vLightSlot >= uPointLightCount) return vec3(0.0);
    vec4 ci = uPointLights[vLightSlot].colorIntensity;
    vec3 glow = ci.rgb * ci.w * kLampGlow;
    if ((vFlags & 7u) == GIGA_FLICKER_CRT) glow *= crt_screen(timeSec, samosborPulse) * kCrtGlowScale;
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

const uint kSkipMeshMat = 1u << 6u;
const uint kSkipMeshLit = 1u << 7u;
const uint kSkipMeshFog = 1u << 8u;
const uint kSkipMeshMed = 1u << 9u;

void main() {
    const uint skip = uint(pc.camPos.w + 0.5);
    vec3 nObj = safe_normalize(vObjNormal, vec3(0.0, 0.0, 1.0));
    vec3 nWorld = safe_normalize(quat_rotate(vRot, nObj), vec3(0.0, 0.0, 1.0));
    uint lookLayer = vLook & 0xFFFFu;
    bool hasAtlas = lookLayer != 0u && lookLayer <= kAtlasLayers;

    vec3 albedo;
    vec3 n_shading = nWorld;
    float roughness = kMatRoughness[min(vMat, kMatSurfaceCount - 1u)];
    float localAo = vAo;

    if (hasAtlas) {
        const vec3 kLuma = vec3(0.299, 0.587, 0.114);
        float layerF = float(lookLayer - 1u);
        uint layerBase = lookLayer * 9u;
        uint faction = (vLook >> 16) & 0xFFu;
        float age = float(vLook >> 24);
        vec4 tC = texture(uBodyAtlas, vec3(vUv, layerF));
        uint slotC = uint(tC.a * 255.0 + 0.5) >> 4u;
        vec3 palC = vec3(0.0);
        float invDefC = 1.0;
        vec3 atl = tC.rgb;
        if (slotC >= 1u && slotC <= 8u) {
            palC = look_palette(slotC, vSeed, faction, age);
            invDefC = 1.0 / max(dot(kAtlasDef[layerBase + slotC], kLuma), 1e-3);
            atl = clamp(palC * (dot(tC.rgb, kLuma) * invDefC), 0.0, 1.0);
        }
        albedo = safe_pow3(atl, kGamma);
        if ((skip & kSkipMeshMat) == 0u) {
            vec2 texel = 1.0 / vec2(max(textureSize(uBodyAtlas, 0).xy, ivec2(1)));
            float lC = dot(atl, kLuma);
            float tapLuma[4];
            vec2 offs[4] = vec2[4](vec2(-texel.x, 0.0), vec2(texel.x, 0.0),
                                   vec2(0.0, -texel.y), vec2(0.0, texel.y));
            for (int k = 0; k < 4; ++k) {
                vec4 tt = texture(uBodyAtlas, vec3(vUv + offs[k], layerF));
                uint sl = uint(tt.a * 255.0 + 0.5) >> 4u;
                float rawL = dot(tt.rgb, kLuma);
                if (sl == 0u || sl > 8u) {
                    tapLuma[k] = rawL;
                } else if (sl == slotC) {
                    tapLuma[k] = dot(clamp(palC * (rawL * invDefC), 0.0, 1.0), kLuma);
                } else {
                    vec3 pal = look_palette(sl, vSeed, faction, age);
                    float ratio = rawL / max(dot(kAtlasDef[layerBase + sl], kLuma), 1e-3);
                    tapLuma[k] = dot(clamp(pal * ratio, 0.0, 1.0), kLuma);
                }
            }
            float lL = tapLuma[0];
            float lR = tapLuma[1];
            float lD = tapLuma[2];
            float lU = tapLuma[3];
            vec2 grad = clamp(vec2(lR - lL, lU - lD) * 0.5, vec2(-0.35), vec2(0.35));

            vec3 dp1 = dFdx(vWorldPos);
            vec3 dp2 = dFdy(vWorldPos);
            vec2 duv1 = dFdx(vUv);
            vec2 duv2 = dFdy(vUv);
            vec3 dp2perp = cross(dp2, nWorld);
            vec3 dp1perp = cross(nWorld, dp1);
            vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
            vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
            float tMaxSq = max(dot(T, T), dot(B, B));
            if (tMaxSq > 1e-12) {
                float invMax = inversesqrt(tMaxSq);
                vec2 bump = grad * 0.28;
                n_shading = safe_normalize(nWorld - (T * bump.x + B * bump.y) * invMax,
                                           nWorld);
            }

            float contrast = clamp(abs(lR - lL) + abs(lU - lD) +
                                   abs(4.0 * lC - (lL + lR + lD + lU)),
                                   0.0, 1.0);
            float micro = (grain(vUv * 4.0) - 0.5) * 0.06;
            roughness = clamp(roughness + 0.14 * contrast - 0.08 * (lC - 0.35) + micro,
                              0.08, 0.96);
            localAo *= mix(0.82, 1.0, smoothstep(0.02, 0.35, lC));
        }
    } else if ((skip & kSkipMeshMat) != 0u) {
        albedo = safe_pow3(vColor, kGamma);
    } else {
        MatLook look = material_look(vMat, vColor, vObjPos, nObj);
        albedo = look.albedo;
        n_shading = safe_normalize(quat_rotate(vRot, look.n), vec3(0.0, 0.0, 1.0));
        roughness = look.roughness;
    }

    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float d = length(toCam);
    vec3 V = toCam / max(d, 1e-4);

    float specPow, specIntensity;
    spec_terms(roughness, specPow, specIntensity);

    vec3 directDiffuse = vec3(0.0), directSpec = vec3(0.0);
    if ((skip & kSkipMeshLit) == 0u)
        surface_light(vWorldPos, n_shading, V, specPow, specIntensity, pc.torus.x,
                      d, pc.fog.x, directDiffuse, directSpec);

    vec3 amb = (skip & kSkipMeshLit) == 0u ? bounce_light(vWorldPos, n_shading, albedo, pc.torus.x)
                                           : vec3(0.0);

    float ao = mix(0.30, 1.0, localAo);
    float aoDirect = mix(1.0, ao, clamp(pc.torus.y * 1.25, 0.0, 0.85));

    vec3 lit = pbr_combine(albedo, n_shading, V, roughness, material_metallic(vMat),
                           amb, directDiffuse, directSpec, ao, aoDirect);

    float timeSec = pc.torus.w;
    float samosborPulse = clamp(pc.torus.z, 0.0, 1.0);

    lit += lamp_glow(timeSec, samosborPulse);

    if ((skip & kSkipMeshFog) == 0u)
        lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                           samosborPulse);
    if ((skip & kSkipMeshMed) == 0u)
        lit = eye_medium_apply(lit, eye_medium_march(pc.camPos.xyz, vWorldPos));
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               samosborPulse, timeSec),
                    1.0);
}
