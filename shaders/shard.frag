#version 450
#extension GL_GOOGLE_include_directive : require

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
} pc;

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

layout(location = 1) in vec3 vWorldPos;
layout(location = 2) flat in vec3 vColor;
layout(location = 3) flat in vec3 vNormal;
layout(location = 4) in vec2 vLocal;
layout(location = 5) flat in float vSeed;
layout(location = 0) out vec4 outColor;

void main() {
    float cutAng = vSeed * 6.2831853;
    float proj = vLocal.x * cos(cutAng) + vLocal.y * sin(cutAng);
    if (proj > 0.72 + 0.14 * fract(vSeed * 7.13)) discard;

    vec3 V = safe_normalize(wrap_nearest(pc.camPos.xyz - vWorldPos, pc.torus.x),
                            vec3(0.0, 0.0, 1.0));
    vec3 N = safe_normalize(vNormal, vec3(0.0, 0.0, 1.0));
    if (dot(N, V) < 0.0) N = -N;

    float isGlass = step(0.55, vColor.g) * step(0.06, vColor.b - vColor.r)
                  * step(0.04, vColor.g - vColor.r);
    float grit = 0.86 + 0.22 * fract(vSeed * 13.37);
    vec3 rawAlb = safe_pow3(vColor, kGamma) * grit;
    vec3 glassAlb = vec3(0.032, 0.068, 0.056) * (0.85 + 0.30 * vSeed);
    vec3 albedo = mix(rawAlb, glassAlb, isGlass);
    float roughness = mix(0.55, 0.09, isGlass);
    float specPow, specIntensity;
    spec_terms(roughness, specPow, specIntensity);

    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, N, 1.0, albedo, pc.torus.x,
                               irr, bounce);

    vec3 specSum = vec3(0.0);
    uint cellIdx = light_cell_index(vWorldPos);
    uint nSpec = min(uGridCells[cellIdx].count, min(kLightCellSlots, 8u));
    for (uint k = 0u; k < nSpec; ++k) {
        uint lightIdx = uGridCells[cellIdx].lightIndices[k];
        if (lightIdx >= uPointLightCount) continue;
        PointLight lt = uPointLights[lightIdx];
        if (lt.colorIntensity.w <= 0.0) continue;
        vec3 toL = wrap_nearest(lt.posRadius.xyz - vWorldPos, pc.torus.x);
        float dSq = dot(toL, toL);
        float radius = lt.posRadius.w;
        if (radius <= 0.0 || dSq >= radius * radius) continue;
        float invD = inversesqrt(max(dSq, 1e-6));
        float d = dSq * invD;
        vec3 L = toL * invD;
        float ndotl = max(dot(N, L), 0.0);
        if (ndotl <= 1e-4) continue;
        float a = max(1.0 - d / radius, 0.0);
        float att = a * a * spot_factor(lt.dirCone, -L, d);
        vec3 H = safe_normalize(L + V, N);
        float ndoth = max(dot(N, H), 0.0);
        if (ndoth > 0.0) {
            specSum += lt.colorIntensity.rgb
                     * (lt.colorIntensity.w * att * ndotl * pow(ndoth, specPow) * specIntensity);
        }
    }

    float nv = clamp(dot(N, V), 0.0, 1.0);
    float fresnelBoost = mix(1.0, 1.0 + 4.0 * pow(1.0 - nv, 4.0), isGlass);
    float bounceW = mix(0.55, 0.25, isGlass);
    vec3 lit = albedo * (bounce * bounceW + irr) + specSum * fresnelBoost;
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y),
                    1.0);
}
