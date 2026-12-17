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
const mat3 kLmsFromRgb = mat3(17.8824, 3.4557, 0.02996,
                              43.5151, 27.1554, 0.18431,
                              4.11935, 0.96714, 1.06867);
const mat3 kRgbFromLms = mat3(0.08110903, -0.01030395, -0.00049679,
                              -0.12864111, 0.05339503, -0.00560243,
                              -0.19622756, -0.00860404, 0.94272768);

float sanitize_param(float v, float lo, float hi) {
    return (isnan(v) || isinf(v)) ? clamp(0.0, lo, hi) : clamp(v, lo, hi);
}

vec3 sanitize_color(vec3 c) {
    bvec3 bad = bvec3(isnan(c.r) || isinf(c.r),
                      isnan(c.g) || isinf(c.g),
                      isnan(c.b) || isinf(c.b));
    return clamp(mix(c, vec3(0.0), bad), vec3(0.0), vec3(64.0));
}

float ign_grain(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

vec3 filmic_scurve3(vec3 v) {
    vec3 t = v * (v + vec3(0.032)) / (v + vec3(0.040)) * 1.10;
    return t / (vec3(1.0) + max(t - vec3(0.72), vec3(0.0)) * 0.42);
}

vec3 filmic_grade(vec3 disp, float psiSevere) {
    vec3 lin = disp * disp;
    float lum = dot(lin, kRec709);
    float u = (lum + 0.032) / (lum + 0.040) * 1.10;
    float scale = u / (1.0 + max(lum * u - 0.72, 0.0) * 0.42);
    vec3 perCh = filmic_scurve3(lin);
    vec3 graded = mix(perCh, lin * scale, 0.75);

    float shW = clamp(1.0 - lum * 8.333333, 0.0, 1.0);
    float hiW = clamp((lum - 0.25) * 1.538462, 0.0, 1.0);
    vec3 tint = vec3(1.0 - 0.035 * shW + 0.035 * hiW,
                     1.0 - 0.005 * shW + 0.010 * hiW,
                     1.0 + 0.045 * shW - 0.025 * hiW);
    if (psiSevere > 0.001) {
        vec3 psiTint = vec3(1.0 + 0.06 * psiSevere * shW - 0.04 * psiSevere * hiW,
                            1.0 - 0.13 * psiSevere,
                            1.0 + 0.15 * psiSevere * (0.45 + 0.55 * shW));
        tint *= psiTint;
    }
    graded *= tint;

    float gLum = dot(graded, kRec709);
    float sat = 1.05 - 0.18 * clamp((gLum - 0.60) * 2.0, 0.0, 1.0) - 0.14 * psiSevere;
    graded = max(vec3(gLum) + (graded - vec3(gLum)) * sat, vec3(0.0));
    return sqrt(graded);
}

vec3 soft_shoulder(vec3 c) {
    return c / (1.0 + max(c - vec3(0.94), vec3(0.0)) * 0.85);
}

vec3 colorblind_correct(vec3 lin, uint mode) {
    if (mode == 1u) {
        float m = dot(lin, kRec709);
        return max(m + (lin - vec3(m)) * 1.3, vec3(0.0));
    }
    vec3 lms = kLmsFromRgb * lin;
    vec3 res = lms;
    float err = 0.0;
    if (mode == 2u) {
        res.g = 0.494207 * lms.r + 1.24827 * lms.b;
        err = 0.5 * (lms.g - res.g);
    } else {
        res.b = -0.395913 * lms.r + 0.801109 * lms.g;
        err = 0.5 * (lms.b - res.b);
    }
    res.r = max(lms.r + err, 0.0);
    return kRgbFromLms * res;
}

void main() {
    vec2 uv = vUv;
    bool crtOn = (pc.params0.z > 0.5);
    float tSec = sanitize_param(pc.params0.x, 0.0, 1e6);
    float samosbor = sanitize_param(pc.params0.y, 0.0, 1.0);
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
    float impactPulse = (safeNoFlicker || shotClean) ? 0.0 : sanitize_param(pc.style1.w, 0.0, 1.0);
    float caStrength = (crtOn && !shotClean) ? sanitize_param(pc.params0.w, 0.0, 0.25) : 0.0;
    vec2 toCenter = uv - vec2(0.5);
    float centerDist2 = dot(toCenter, toCenter);
    float samCa = (safeNoFlicker || shotClean) ? 0.0 : (samosbor * 0.012) * smoothstep(0.16, 0.50, centerDist2);
    float psiWave = 0.65 + 0.35 * sin(tSec * 2.2);
    float psiCa = psiStress * (0.008 + 0.012 * psiSevere) * psiWave
                * smoothstep(0.12, 0.55, centerDist2);
    float impactCa = impactPulse * 0.010 * smoothstep(0.10, 0.52, centerDist2);
    float caOffset = caStrength * centerDist2 + (samCa + psiCa) * min(abAmp, 1.5) + impactCa;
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

    uint cbMode = uint(sanitize_param(pc.style1.z, 0.0, 3.0) + 0.5);
    if (cbMode > 3u) cbMode = 3u;
    if (cbMode > 0u) {
        vec3 cbLin = max(color, vec3(0.0)) * max(color, vec3(0.0));
        color = sqrt(max(colorblind_correct(cbLin, cbMode), vec3(0.0)));
    }

    vec3 col = filmic_grade(color, psiSevere);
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
    } else if (shotClean) {
        float vigStrength = clamp(sanitize_param(pc.params1.z, 0.0, 1.0) * 0.30, 0.0, 0.20);
        if (vigStrength > 1e-4) {
            float vig = 1.0 - vigStrength * vigLumGuard * smoothstep(0.32, 1.25, r2);
            col *= vig;
        }
    } else {
        float vigStrength = clamp(sanitize_param(pc.params1.z, 0.0, 1.0) * 0.45, 0.0, 0.35);
        if (vigStrength > 1e-4) {
            float vig = 1.0 - vigStrength * vigLumGuard * smoothstep(0.28, 1.22, r2);
            col *= vig;
        }
    }

    if (impactPulse > 0.001) {
        float impactEdge = smoothstep(0.32, 1.18, r2);
        col *= 1.0 - 0.12 * impactPulse * impactEdge;
    }

    if (psiStress > 0.001) {
        float edgeZone = smoothstep(0.30, 1.12, r2);
        col *= 1.0 - (0.26 * psiStress + 0.16 * psiSevere) * edgeZone;
        col += vec3(0.08, 0.015, 0.13) * (psiSevere * edgeZone * 0.22) * edgeMask;
    }

    if (samosbor > 0.001) {
        float edgeZone = smoothstep(0.35, 1.15, r2);
        float pulseWave = safeNoFlicker
                              ? 0.85
                              : (0.78 + 0.22 * sin(tSec * (2.0 + 1.5 * samosbor)));
        float samVig = samosbor * pulseWave * edgeZone;
        col *= 1.0 - 0.36 * samVig;
        col += vec3(0.24, 0.02, 0.16) * (samVig * 0.32) * edgeMask;
    }

    float userGrain = sanitize_param(pc.style0.x, 0.0, 2.0);
    float baseGrain = crtOn ? 0.014 : (samosbor > 0.001 ? 0.010 * samosbor : 0.0);
    float grainAmp = (safeNoFlicker || shotClean) ? 0.0 : (baseGrain * userGrain + 0.008 * psiSevere * userGrain);
    if (grainAmp > 1e-5) {
        float framePhase = mod(floor(tSec * 24.0), 4096.0);
        float n1 = ign_grain(gl_FragCoord.xy + vec2(framePhase * 17.0, framePhase * 31.0));
        float n2 = ign_grain(gl_FragCoord.xy + vec2(framePhase * 43.0 + 7.13, framePhase * 19.0 + 13.7));
        float grainWeight = 4.0 * clamp(lum, 0.0, 1.0) * (1.0 - clamp(lum, 0.0, 1.0));
        col = max(col + vec3((n1 - n2) * grainAmp * grainWeight) * edgeMask, vec3(0.0));
    }

    vec3 outRgb = clamp(soft_shoulder(sanitize_color(col)), 0.0, 1.0);
    float dMask = step(1e-5, max(outRgb.r, max(outRgb.g, outRgb.b)));
    float d0 = ign_grain(gl_FragCoord.xy);
    float d1 = ign_grain(gl_FragCoord.xy + vec2(17.0, 31.0));
    outRgb = clamp(outRgb + vec3((d0 - d1) * (1.0 / 255.0) * dMask), 0.0, 1.0);
    outColor = vec4(outRgb, 1.0);
}
