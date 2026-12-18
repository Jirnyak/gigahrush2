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

layout(location = 0) flat in vec3 vColor;
layout(location = 1) flat in vec4 vMisc;
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec3 vWorldPos;
layout(location = 4) flat in uint vKind;
layout(location = 5) flat in vec3 vRight;
layout(location = 6) flat in vec3 vUp;
layout(location = 0) out vec4 outColor;

const float kParticleNearFade = 0.35;

void main() {
    vec3 toCam = wrap_nearest(pc.camPos.xyz - vWorldPos, pc.torus.x);
    float camDist = length(toCam);
    float nearFade = smoothstep(0.0, kParticleNearFade, camDist);
    vec3 viewDir = camDist > 1e-5 ? (toCam * (1.0 / camDist)) : vec3(0.0, 0.0, 1.0);

    float r = length(vUv);
    float alpha = 0.0;
    vec3 albedo = safe_pow3(vColor, kGamma);
    vec3 lightN = viewDir;
    float nWeight = 0.4;
    float bounceW = 0.50;
    float irrW = kSphereAvg;
    vec3 extraLit = vec3(0.0);

    if (vKind == 1u) {
        float sr = length(vec2(vUv.x * 1.15, vUv.y));
        float disc = 1.0 - smoothstep(0.12, 1.0, sr);
        alpha = vMisc.y * disc * nearFade;
        if (alpha < 0.004) discard;

        lightN = vec3(0.0);
        nWeight = 0.0;
        bounceW = 0.35;
        float t = vMisc.z;
        vec3 cEmber = mix(vec3(0.06, 0.01, 0.005), vec3(0.85, 0.14, 0.015), smoothstep(0.0, 0.35, t));
        vec3 cOrange = mix(cEmber, vec3(1.0, 0.50, 0.10), smoothstep(0.25, 0.70, t));
        vec3 bbColor = mix(cOrange, vec3(1.0, 0.95, 0.80), smoothstep(0.65, 1.0, t));
        float hotCore = (1.0 - smoothstep(0.0, 0.55, sr)) * smoothstep(0.15, 0.85, t);
        vec3 sparkTint = mix(bbColor, vec3(1.0, 0.98, 0.90), hotCore * 0.65);
        float coolEm = vMisc.x * (t * t) * smoothstep(0.02, 0.18, t);
        extraLit = sparkTint * (coolEm * (0.85 + 1.15 * hotCore));
    } else if (vKind == 2u) {
        vec2 dUv = vec2(vUv.x / mix(0.75, 1.0, smoothstep(-1.0, 0.5, vUv.y)), vUv.y);
        float r2 = dot(dUv, dUv);
        if (r2 >= 1.0) discard;
        float disc = 1.0 - smoothstep(0.62, 1.0, sqrt(r2));
        alpha = vMisc.y * disc * nearFade;
        if (alpha < 0.004) discard;

        float nz = sqrt(max(1.0 - r2, 0.0));
        lightN = safe_normalize(vRight * dUv.x + vUp * dUv.y + viewDir * nz, viewDir);
        albedo = vec3(0.08, 0.002, 0.002);
        nWeight = 1.0;
        bounceW = 0.35;
        irrW = 1.0;

        float specPow, specIntensity;
        spec_terms(0.08, specPow, specIntensity);
        uint cellIdx = light_cell_index(vWorldPos);
        uint nSpec = min(uGridCells[cellIdx].count, min(kLightCellSlots, 6u));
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
            float ndotl = max(dot(lightN, L), 0.0);
            if (ndotl <= 1e-4) continue;
            float a = max(1.0 - d / radius, 0.0);
            float att = a * a * spot_factor(lt.dirCone, -L, d);
            vec3 H = safe_normalize(L + viewDir, lightN);
            float ndoth = max(dot(lightN, H), 0.0);
            if (ndoth > 0.0) {
                extraLit += lt.colorIntensity.rgb
                          * (lt.colorIntensity.w * att * ndotl * pow(ndoth, specPow) * specIntensity);
            }
        }
    } else if (vKind == 0u) {
        if (r >= 1.0) discard;
        float wisp = vnoise3_p(vWorldPos * 4.0, (kTorusMetersU << 2u) - 1u) * 0.60
                   + vnoise_p(vUv * 2.0 + vec2(vMisc.w * 29.0, vMisc.w * 47.0), 63u) * 0.40;
        float rPert = r + (wisp - 0.5) * 0.55;
        float puff = (1.0 - smoothstep(0.15, 0.92, rPert)) * (0.65 + 0.55 * wisp);
        alpha = vMisc.y * clamp(puff, 0.0, 1.0) * nearFade;
        if (alpha < 0.004) discard;

        lightN = safe_normalize(viewDir + vRight * (vUv.x * 0.45) + vUp * (vUv.y * 0.45), viewDir);
        nWeight = 0.55;
        bounceW = 0.55;
        irrW = 0.65;
    } else {
        float disc = 1.0 - smoothstep(0.50, 1.0, r);
        alpha = vMisc.y * disc * nearFade;
        if (alpha < 0.004) discard;
    }

    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, lightN, nWeight, albedo, pc.torus.x, irr, bounce);
    vec3 lit = albedo * (bounce * bounceW + irr * irrW) + extraLit;
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y),
                    alpha);
}
