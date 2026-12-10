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

float sanitize_param(float v, float lo, float hi) {
    return (isnan(v) || isinf(v)) ? 0.0 : clamp(v, lo, hi);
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

    // 1. CRT Tube Curvature (gentle normalized barrel warp, soft corner feather)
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

    // 2. Radial Chromatic Aberration
    vec3 color;
    float caStrength = sanitize_param(pc.params0.w, 0.0, 0.25);
    if (crtOn && caStrength > 0.0) {
        vec2 uvCenter = vec2(0.5);
        vec2 toCenter = uv - uvCenter;
        float caDist = dot(toCenter, toCenter);
        float caOffset = caStrength * caDist;

        vec2 uvR = clamp(uv + toCenter * caOffset, vec2(0.001), vec2(0.999));
        vec2 uvB = clamp(uv - toCenter * caOffset, vec2(0.001), vec2(0.999));
        color.r = texture(sSceneColor, uvR).r;
        color.g = texture(sSceneColor, uv).g;
        color.b = texture(sSceneColor, uvB).b;
    } else {
        color = texture(sSceneColor, uv).rgb;
    }
    color = sanitize_color(color);

    // 3. High-Energy Phosphor Bloom / Halation on Lamps & Hot Highlights
    vec3 bloom = vec3(0.0);
    if (crtOn) {
        vec2 invRes = pc.resolution.zw;
        if (isnan(invRes.x) || isinf(invRes.x) || isnan(invRes.y) || isinf(invRes.y) ||
            invRes.x <= 0.0 || invRes.y <= 0.0) {
            invRes = vec2(1.0 / 1920.0, 1.0 / 1080.0);
        }

        vec2 bOffsets[8] = vec2[](
            vec2(-2.5, -2.5), vec2(2.5, -2.5), vec2(-2.5, 2.5), vec2(2.5, 2.5),
            vec2(-5.5, 0.0),  vec2(5.5, 0.0),  vec2(0.0, -5.5), vec2(0.0, 5.5)
        );
        float bWeights[8] = float[](
            0.10, 0.10, 0.10, 0.10,
            0.15, 0.15, 0.15, 0.15
        );

        for (int i = 0; i < 8; ++i) {
            vec2 tapUv = clamp(uv + bOffsets[i] * invRes, vec2(0.001), vec2(0.999));
            vec3 s = sanitize_color(texture(sSceneColor, tapUv).rgb);
            float sLum = dot(s, vec3(0.2126, 0.7152, 0.0722));
            float sBright = max(sLum - 0.38, 0.0) * 1.6;
            bloom += s * sBright * bWeights[i];
        }
    }

    vec3 col = sanitize_color(color + bloom * 0.34);

    // 5. Soviet CRT Phosphor Response & Scanlines
    float lum = dot(col, vec3(0.2126, 0.7152, 0.0722));

    if (crtOn) {
        float toeLift = smoothstep(0.0, 0.035, lum) * (1.0 - smoothstep(0.04, 0.22, lum));
        col *= 1.0 + toeLift * 0.24;

        // Dynamic Scanlines: crisp, subtle scanlines without crushing dark shadows
        float scanParam = sanitize_param(pc.params1.y, 0.0, 1.0);
        float scanShadowGuard = mix(0.45, 1.0, smoothstep(0.0, 0.12, lum));
        float scanlineDepth = scanParam * clamp(1.0 - lum * 0.80, 0.03, 0.14) * scanShadowGuard;
        float scan = 1.0 - scanlineDepth * (0.5 + 0.5 * sin(gl_FragCoord.y * 3.14159265));
        col *= scan;

        // Subpixel RGB Phosphor Triad Mask
        float triadX = mod(gl_FragCoord.x, 3.0);
        vec3 triadMask = (triadX < 1.0) ? vec3(1.008, 0.996, 0.996) : ((triadX < 2.0) ? vec3(0.996, 1.008, 0.996) : vec3(0.996, 0.996, 1.008));
        col *= triadMask;

        // Smooth Elliptical Tube Vignette (frames edges gently, never clips to black)
        float vigStrength = clamp(sanitize_param(pc.params1.z, 0.0, 1.0) * 0.70, 0.0, 0.45);
        float vigLumGuard = mix(0.55, 1.0, smoothstep(0.01, 0.18, lum));
        float r2 = dot(cc, cc) * 0.5;
        float vig = 1.0 - vigStrength * vigLumGuard * smoothstep(0.25, 1.18, r2);
        col *= vig * edgeMask;

        // Luminance-Modulated Phosphor Green Wash (preserves pitch black in shadows)
        float washLum = clamp(lum, 0.0, 1.0);
        float washFactor = (washLum > 1e-6) ? pow(washLum, 0.72) : 0.0;
        float shadowHalo = smoothstep(0.002, 0.05, washLum) * (1.0 - smoothstep(0.05, 0.24, washLum));
        float washParam = sanitize_param(pc.params1.w, 0.0, 1.0);
        col += kCrtPhosphor * (washParam * (washFactor * 0.5 + shadowHalo * 0.18)) * edgeMask;
    }

    outColor = vec4(clamp(sanitize_color(col), 0.0, 1.0), 1.0);
}
