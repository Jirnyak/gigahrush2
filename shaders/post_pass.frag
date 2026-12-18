#version 450

layout(location = 0) in vec2 vNdc;
layout(location = 1) in vec2 vUv;

layout(location = 0) out vec4 outColor;

layout(binding = 0) uniform sampler2D sSceneColor;

layout(push_constant) uniform PostPush {
    vec4 params0;
    vec4 params1;
    vec4 resolution;
    vec4 style0;
    vec4 style1;
} pc;

const vec3 kCrtPhosphor = vec3(0.349, 0.949, 0.400);
const vec3 kRec709 = vec3(0.2126, 0.7152, 0.0722);

float sanitize_param(float v, float lo, float hi) {
    return (isnan(v) || isinf(v)) ? clamp(0.0, lo, hi) : clamp(v, lo, hi);
}

vec3 sanitize_color(vec3 c) {
    bvec3 bad = bvec3(isnan(c.r) || isinf(c.r),
                      isnan(c.g) || isinf(c.g),
                      isnan(c.b) || isinf(c.b));
    return clamp(mix(c, vec3(0.0), bad), vec3(0.0), vec3(64.0));
}

void main() {
    vec2 uv = vUv;
    bool crtOn = (pc.params0.z > 0.5);
    float tSec = sanitize_param(pc.params0.x, 0.0, 1e6);
    uint styleFlags = uint(max(pc.style0.w, 0.0) + 0.5);
    bool safeNoFlicker = (styleFlags & 1u) != 0u;
    bool shotClean = (styleFlags & 2u) != 0u;
    float psi01 = sanitize_param(pc.style0.z, 0.0, 1.0);
    float psiStress = (safeNoFlicker || shotClean) ? 0.0 : clamp((0.45 - psi01) / 0.45, 0.0, 1.0);
    float psiSevere = (safeNoFlicker || shotClean) ? 0.0 : clamp((0.25 - psi01) / 0.25, 0.0, 1.0);

    vec2 cc = uv * 2.0 - 1.0;
    float edgeMask = 1.0;
    float kCurv = (crtOn && !shotClean) ? sanitize_param(pc.params1.x, 0.0, 1.0) * 0.50 : 0.0;
    if (kCurv > 1e-5) {
        float dist = dot(cc, cc);
        cc = cc * (1.0 + kCurv * dist) / (1.0 + kCurv);
        uv = (cc + 1.0) * 0.5;

        vec2 outside = max(abs(cc) - vec2(1.0), vec2(0.0));
        edgeMask = 1.0 - smoothstep(0.0, 0.028, length(outside));
        uv = clamp(uv, vec2(0.001), vec2(0.999));
    }

    vec3 color;
    float abAmp = sanitize_param(pc.style1.y, 0.0, 2.0);
    float caStrength = (crtOn && !shotClean) ? sanitize_param(pc.params0.w, 0.0, 0.25) : 0.0;
    vec2 toCenter = uv - vec2(0.5);
    float centerDist2 = dot(toCenter, toCenter);
    float psiWave = 0.65 + 0.35 * sin(tSec * 2.2);
    float psiCa = psiStress * (0.008 + 0.012 * psiSevere) * psiWave
                * smoothstep(0.12, 0.55, centerDist2);
    float caOffset = caStrength * centerDist2 + psiCa * min(abAmp, 1.5);
    if (caOffset > 1e-6) {
        vec2 uvR = clamp(uv + toCenter * caOffset, vec2(0.001), vec2(0.999));
        vec2 uvB = clamp(uv - toCenter * caOffset, vec2(0.001), vec2(0.999));
        color.r = texture(sSceneColor, uvR).r;
        color.g = texture(sSceneColor, uv).g;
        color.b = texture(sSceneColor, uvB).b;
    } else {
        color = texture(sSceneColor, uv).rgb;
    }

    if (psiSevere > 0.01) {
        float cycle = fract(tSec * 0.071);
        float slip = smoothstep(0.0, 0.04, cycle)
                   * (1.0 - smoothstep(0.06, 0.14, cycle)) * psiSevere;
        if (slip > 0.005) {
            vec2 ghostUv = clamp(uv + vec2(0.0042 * slip, 0.0012 * slip), vec2(0.001), vec2(0.999));
            vec3 ghost = texture(sSceneColor, ghostUv).rgb;
            color = mix(color, ghost, 0.28 * slip);
        }
    }
    color = sanitize_color(color);

    vec3 col = color;
    float gammaLift = (isnan(pc.style0.y) || isinf(pc.style0.y)) ? 1.0 : clamp(pc.style0.y, 0.70, 1.45);
    if (abs(gammaLift - 1.0) > 1e-3)
        col = pow(max(col, vec3(0.0)), vec3(1.0 / gammaLift));

    float lum = dot(col, kRec709);
    float r2 = dot(cc, cc) * 0.5;
    float vigLumGuard = mix(0.55, 1.0, smoothstep(0.01, 0.18, lum));

    if (crtOn && !shotClean) {
        float scanParam = sanitize_param(pc.params1.y, 0.0, 1.0);
        if (scanParam > 1e-4) {
            float scanShadowGuard = mix(0.45, 1.0, smoothstep(0.0, 0.12, lum));
            float scanlineDepth = scanParam * clamp(1.0 - lum * 0.80, 0.03, 0.14) * scanShadowGuard;
            float scan = 1.0 - scanlineDepth * (0.5 + 0.5 * sin(gl_FragCoord.y * 3.14159265));
            col *= scan;
        }

        float triadAmp = sanitize_param(pc.style1.x, 0.0, 1.0);
        if (triadAmp > 1e-4 && scanParam > 1e-4) {
            float triadX = mod(gl_FragCoord.x, 3.0);
            vec3 triadMask = (triadX < 1.0) ? vec3(1.008, 0.996, 0.996)
                           : ((triadX < 2.0) ? vec3(0.996, 1.008, 0.996) : vec3(0.996, 0.996, 1.008));
            col *= mix(vec3(1.0), triadMask, triadAmp);
        }

        float vigStrength = clamp(sanitize_param(pc.params1.z, 0.0, 1.0) * 0.70, 0.0, 0.45);
        if (vigStrength > 1e-4) {
            float vig = 1.0 - vigStrength * vigLumGuard * smoothstep(0.25, 1.18, r2);
            col *= vig;
        }
        col *= edgeMask;

        float washParam = sanitize_param(pc.params1.w, 0.0, 1.0);
        if (washParam > 1e-4) {
            float washLum = clamp(lum, 0.0, 1.0);
            float washFactor = (washLum > 1e-6) ? pow(washLum, 0.72) : 0.0;
            col += kCrtPhosphor * (washParam * washFactor * 0.5) * edgeMask;
        }
    }

    if (psiStress > 0.001) {
        float edgeZone = smoothstep(0.30, 1.12, r2);
        col *= 1.0 - (0.26 * psiStress + 0.16 * psiSevere) * edgeZone;
        col += vec3(0.08, 0.015, 0.13) * (psiSevere * edgeZone * 0.22) * edgeMask;
    }

    outColor = vec4(clamp(sanitize_color(col), 0.0, 1.0), 1.0);
}
