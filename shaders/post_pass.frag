#version 450
#extension GL_GOOGLE_include_directive : require
#include "surface_lib.glsl"

layout(location = 0) in vec2 vNdc;
layout(location = 1) in vec2 vUv;

layout(location = 0) out vec4 outColor;

layout(binding = 0) uniform sampler2D sSceneColor;

layout(push_constant) uniform PostPush {
    vec4 params0;
    // params1: x = curvature (e.g. 0.035), y = scanlineIntensity (e.g. 0.35), z = vignettePower (e.g. 0.40), w = phosphorWash (e.g. 0.04)
    vec4 params1;
    // resolution: x = width, y = height, z = 1.0/width, w = 1.0/height
    vec4 resolution;
} pc;

const vec3 kCrtPhosphor = vec3(0.349, 0.949, 0.400);

float sanitize_param(float v, float lo, float hi) {
    return (isnan(v) || isinf(v)) ? 0.0 : clamp(v, lo, hi);
}

vec3 sanitize_color(vec3 c) {
    bvec3 bad = bvec3(isnan(c.r) || isinf(c.r),
                      isnan(c.g) || isinf(c.g),
                      isnan(c.b) || isinf(c.b));
    return clamp(mix(c, vec3(0.0), bad), vec3(0.0), vec3(64.0));
}

vec3 hdr_bloom_sample(vec3 s) {
    float lum = dot(s, vec3(0.2126, 0.7152, 0.0722));
    float peak = max(lum, max(s.r, max(s.g, s.b)) * 0.75);
    const float kThreshold = 0.80;
    const float kKnee = 0.40;
    float rq = clamp(peak - kThreshold + kKnee, 0.0, 2.0 * kKnee);
    float soft = (rq * rq) / (4.0 * kKnee + 1e-5);
    float contrib = max(soft, peak - kThreshold);
    float compressed = contrib / (1.0 + contrib * 0.125);
    return s * (compressed / max(peak, 1e-4));
}

float karis_weight(vec3 c) {
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return 1.0 / (1.0 + luma);
}

void main() {
    vec2 uv = vUv;
    bool crtOn = (pc.params0.z > 0.5);

    vec2 cc = uv * 2.0 - 1.0;
    float edgeMask = 1.0;
    if (crtOn) {
        float k = sanitize_param(pc.params1.x, 0.0, 1.0) * 0.50;
        float dist = dot(cc, cc);
        cc = cc * (1.0 + k * dist) / (1.0 + k);
        uv = (cc + 1.0) * 0.5;

        vec2 outside = max(abs(cc) - vec2(1.0), vec2(0.0));
        edgeMask = 1.0 - smoothstep(0.0, 0.028, length(outside));
        uv = clamp(uv, vec2(0.001), vec2(0.999));
    }

    vec3 cCenter = sanitize_color(texture(sSceneColor, uv).rgb);
    vec3 color = cCenter;
    float caStrength = sanitize_param(pc.params0.w, 0.0, 0.25);
    if (crtOn && caStrength > 0.0) {
        vec2 uvCenter = vec2(0.5);
        vec2 toCenter = uv - uvCenter;
        float caDist = dot(toCenter, toCenter);
        float caOffset = caStrength * caDist * 0.55;

        vec2 uvR = clamp(uv + toCenter * caOffset, vec2(0.001), vec2(0.999));
        vec2 uvB = clamp(uv - toCenter * caOffset, vec2(0.001), vec2(0.999));
        vec3 cR = sanitize_color(texture(sSceneColor, uvR).rgb);
        vec3 cB = sanitize_color(texture(sSceneColor, uvB).rgb);
        float lC = dot(cCenter, vec3(0.2126, 0.7152, 0.0722));
        float lR = dot(cR, vec3(0.2126, 0.7152, 0.0722));
        float lB = dot(cB, vec3(0.2126, 0.7152, 0.0722));
        float lMin = min(lC, min(lR, lB));
        float lMax = max(lC, max(lR, lB));
        float caFade = smoothstep(0.015, 0.08, lMin) * (1.0 - smoothstep(2.0, 5.0, lMax / max(lMin, 0.02)));
        color.r = mix(cCenter.r, cR.r, caFade);
        color.b = mix(cCenter.b, cB.b, caFade);
    }

    vec3 bloom = vec3(0.0);
    {
        vec2 invRes = pc.resolution.zw;
        if (isnan(invRes.x) || isinf(invRes.x) || isnan(invRes.y) || isinf(invRes.y) ||
            invRes.x <= 0.0 || invRes.y <= 0.0) {
            invRes = vec2(1.0 / 1920.0, 1.0 / 1080.0);
        }
        float resY = (isnan(pc.resolution.y) || isinf(pc.resolution.y) || pc.resolution.y <= 0.0)
                     ? 1080.0 : pc.resolution.y;
        vec2 pxStep = invRes * max(resY / 720.0, 1.0);

        vec2 kRing0[4] = vec2[](
            vec2(-1.25, -1.25), vec2(1.25, -1.25),
            vec2(-1.25,  1.25), vec2(1.25,  1.25)
        );
        vec3 sum0 = vec3(0.0);
        float wSum0 = 0.0;
        for (int i = 0; i < 4; ++i) {
            vec2 tapUv = clamp(uv + kRing0[i] * pxStep, vec2(0.001), vec2(0.999));
            vec3 c = hdr_bloom_sample(sanitize_color(texture(sSceneColor, tapUv).rgb));
            float kw = karis_weight(c);
            sum0 += c * kw;
            wSum0 += kw;
        }
        vec3 ring0 = sum0 / max(wSum0, 1e-4);

        vec2 kRing1[8] = vec2[](
            vec2(-3.5,  0.0), vec2( 3.5,  0.0), vec2( 0.0, -3.5), vec2( 0.0,  3.5),
            vec2(-2.5, -2.5), vec2( 2.5, -2.5), vec2(-2.5,  2.5), vec2( 2.5,  2.5)
        );
        vec3 sum1 = vec3(0.0);
        float wSum1 = 0.0;
        for (int i = 0; i < 8; ++i) {
            vec2 tapUv = clamp(uv + kRing1[i] * pxStep, vec2(0.001), vec2(0.999));
            vec3 c = hdr_bloom_sample(sanitize_color(texture(sSceneColor, tapUv).rgb));
            float kw = karis_weight(c);
            sum1 += c * kw;
            wSum1 += kw;
        }
        vec3 ring1 = sum1 / max(wSum1, 1e-4);

        vec2 kRing2[8] = vec2[](
            vec2(-7.5,  0.0), vec2( 7.5,  0.0), vec2( 0.0, -7.5), vec2( 0.0,  7.5),
            vec2(-5.5, -5.5), vec2( 5.5, -5.5), vec2(-5.5,  5.5), vec2( 5.5,  5.5)
        );
        vec3 sum2 = vec3(0.0);
        float wSum2 = 0.0;
        for (int i = 0; i < 8; ++i) {
            vec2 tapUv = clamp(uv + kRing2[i] * pxStep, vec2(0.001), vec2(0.999));
            vec3 c = hdr_bloom_sample(sanitize_color(texture(sSceneColor, tapUv).rgb));
            float kw = karis_weight(c);
            sum2 += c * kw;
            wSum2 += kw;
        }
        vec3 ring2 = sum2 / max(wSum2, 1e-4);

        bloom = ring0 * 0.44 + ring1 * 0.36 + ring2 * 0.20;
    }

    float bloomStrength = crtOn ? 0.50 : 0.42;
    vec3 hdr = sanitize_color(color + bloom * bloomStrength);
    vec3 col = safe_pow3(aces_filmic(hdr), 1.0 / max(kGamma, 1e-5));
    float lum = dot(col, vec3(0.2126, 0.7152, 0.0722));

    if (crtOn) {
        float scanParam = sanitize_param(pc.params1.y, 0.0, 1.0);
        float scanShadowGuard = mix(0.45, 1.0, smoothstep(0.0, 0.12, lum));
        float scanlineDepth = scanParam * clamp(1.0 - lum * 0.80, 0.03, 0.14) * scanShadowGuard;
        float scan = 1.0 - scanlineDepth * (0.5 + 0.5 * sin(gl_FragCoord.y * 3.14159265));
        col *= scan;

        float triadX = mod(gl_FragCoord.x, 3.0);
        vec3 triadMask = (triadX < 1.0) ? vec3(1.008, 0.996, 0.996) : ((triadX < 2.0) ? vec3(0.996, 1.008, 0.996) : vec3(0.996, 0.996, 1.008));
        col *= triadMask;

        float vigStrength = clamp(sanitize_param(pc.params1.z, 0.0, 1.0) * 0.70, 0.0, 0.45);
        float vigLumGuard = mix(0.55, 1.0, smoothstep(0.01, 0.18, lum));
        float r2 = dot(cc, cc) * 0.5;
        float vig = 1.0 - vigStrength * vigLumGuard * smoothstep(0.25, 1.18, r2);
        col *= vig * edgeMask;

        float washLum = clamp(lum, 0.0, 1.0);
        float washFactor = (washLum > 1e-6) ? pow(washLum, 0.72) : 0.0;
        float washParam = sanitize_param(pc.params1.w, 0.0, 1.0);
        col += kCrtPhosphor * (washParam * washFactor * 0.5) * edgeMask;
    }

    col = clamp(sanitize_color(col), 0.0, 1.0);
    float dIgn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float dOrig = dIgn * 2.0 - 1.0;
    float dTpdf = sign(dOrig) * (1.0 - sqrt(max(1.0 - abs(dOrig), 0.0))) * (0.5 / 255.0);
    float dMask = step(1e-5, max(col.r, max(col.g, col.b)));
    outColor = vec4(clamp(col + vec3(dTpdf * dMask), 0.0, 1.0), 1.0);
}
