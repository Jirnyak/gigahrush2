#version 450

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
const vec3 kRec709 = vec3(0.2126, 0.7152, 0.0722);

float sanitize_param(float v, float lo, float hi) {
    return (isnan(v) || isinf(v)) ? 0.0 : clamp(v, lo, hi);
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

float filmic_scurve(float v) {
    float t = v * (v + 0.026) / (v + 0.040) * 1.12;
    return t / (1.0 + max(t - 0.72, 0.0) * 0.42);
}

vec3 filmic_grade(vec3 disp) {
    vec3 lin = disp * disp;
    float lum = dot(lin, kRec709);
    float scale = (lum > 1e-6) ? (filmic_scurve(lum) / lum) : 0.0;
    vec3 perCh = vec3(filmic_scurve(lin.r), filmic_scurve(lin.g), filmic_scurve(lin.b));
    vec3 graded = mix(perCh, lin * scale, 0.75);

    float shW = clamp(1.0 - lum * 8.333333, 0.0, 1.0);
    float hiW = clamp((lum - 0.25) * 1.538462, 0.0, 1.0);
    vec3 tint = vec3(1.0 - 0.035 * shW + 0.035 * hiW,
                     1.0 - 0.005 * shW + 0.010 * hiW,
                     1.0 + 0.045 * shW - 0.025 * hiW);
    graded *= tint;

    float gLum = dot(graded, kRec709);
    float sat = 1.05 - 0.18 * clamp((gLum - 0.60) * 2.0, 0.0, 1.0);
    graded = max(vec3(gLum) + (graded - vec3(gLum)) * sat, vec3(0.0));
    return sqrt(graded);
}

vec3 soft_shoulder(vec3 c) {
    return c / (1.0 + max(c - vec3(0.94), vec3(0.0)) * 0.85);
}

void main() {
    vec2 uv = vUv;
    bool crtOn = (pc.params0.z > 0.5);
    float tSec = sanitize_param(pc.params0.x, 0.0, 1e6);
    float samosbor = sanitize_param(pc.params0.y, 0.0, 1.0);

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

    vec3 color;
    float caStrength = crtOn ? sanitize_param(pc.params0.w, 0.0, 0.25) : 0.0;
    vec2 toCenter = uv - vec2(0.5);
    float centerDist2 = dot(toCenter, toCenter);
    float samCa = samosbor * 0.014 * smoothstep(0.16, 0.50, centerDist2);
    float caOffset = caStrength * centerDist2 + samCa;
    if (caOffset > 1e-6) {
        vec2 uvR = clamp(uv + toCenter * caOffset, vec2(0.001), vec2(0.999));
        vec2 uvB = clamp(uv - toCenter * caOffset, vec2(0.001), vec2(0.999));
        color.r = texture(sSceneColor, uvR).r;
        color.g = texture(sSceneColor, uv).g;
        color.b = texture(sSceneColor, uvB).b;
    } else {
        color = texture(sSceneColor, uv).rgb;
    }
    color = sanitize_color(color);

    vec3 col = filmic_grade(color);
    float lum = dot(col, kRec709);

    float r2 = dot(cc, cc) * 0.5;
    float vigLumGuard = mix(0.55, 1.0, smoothstep(0.01, 0.18, lum));

    if (crtOn) {
        float scanParam = sanitize_param(pc.params1.y, 0.0, 1.0);
        float scanShadowGuard = mix(0.45, 1.0, smoothstep(0.0, 0.12, lum));
        float scanlineDepth = scanParam * clamp(1.0 - lum * 0.80, 0.03, 0.14) * scanShadowGuard;
        float scan = 1.0 - scanlineDepth * (0.5 + 0.5 * sin(gl_FragCoord.y * 3.14159265));
        col *= scan;

        float triadX = mod(gl_FragCoord.x, 3.0);
        vec3 triadMask = (triadX < 1.0) ? vec3(1.008, 0.996, 0.996)
                       : ((triadX < 2.0) ? vec3(0.996, 1.008, 0.996) : vec3(0.996, 0.996, 1.008));
        col *= triadMask;

        float vigStrength = clamp(sanitize_param(pc.params1.z, 0.0, 1.0) * 0.70, 0.0, 0.45);
        float vig = 1.0 - vigStrength * vigLumGuard * smoothstep(0.25, 1.18, r2);
        col *= vig * edgeMask;

        float washLum = clamp(lum, 0.0, 1.0);
        float washFactor = (washLum > 1e-6) ? pow(washLum, 0.72) : 0.0;
        float washParam = sanitize_param(pc.params1.w, 0.0, 1.0);
        col += kCrtPhosphor * (washParam * washFactor * 0.5) * edgeMask;
    }

    if (samosbor > 0.001) {
        float edgeZone = smoothstep(0.35, 1.15, r2);
        float pulseWave = 0.75 + 0.25 * sin(tSec * (4.0 + 6.0 * samosbor));
        float samVig = samosbor * pulseWave * edgeZone;
        col *= 1.0 - 0.36 * samVig;
        col += vec3(0.24, 0.02, 0.16) * (samVig * 0.32) * edgeMask;
    }

    float grainAmp = crtOn ? 0.014 : (samosbor > 0.001 ? 0.010 * samosbor : 0.0);
    if (grainAmp > 0.0) {
        float framePhase = mod(floor(tSec * 24.0), 4096.0);
        float n1 = ign_grain(gl_FragCoord.xy + vec2(framePhase * 17.0, framePhase * 31.0));
        float n2 = ign_grain(gl_FragCoord.xy + vec2(framePhase * 43.0 + 7.13, framePhase * 19.0 + 13.7));
        float grainWeight = 4.0 * clamp(lum, 0.0, 1.0) * (1.0 - clamp(lum, 0.0, 1.0));
        col = max(col + vec3((n1 - n2) * grainAmp * grainWeight) * edgeMask, vec3(0.0));
    }

    outColor = vec4(clamp(soft_shoulder(sanitize_color(col)), 0.0, 1.0), 1.0);
}
