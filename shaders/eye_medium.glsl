#ifndef GIGA_EYE_MEDIUM
#define GIGA_EYE_MEDIUM

const float kAbsorbLiquid = 1.45;
const float kAbsorbGasDark = 0.76;
const float kAbsorbGasClear = 0.22;
// exp(−0.6·0.5) ≈ 74%: стекло в 0.5 м читается тоном, а квартиры за ним видны
const float kAbsorbGlass = 0.6;
const float kLiquidSurface = 0.06;
const float kMediumOpaque = 5.6;
const float kSigmaOpaque = 1.85;
const float kSigmaClear = 0.45;
const float kDensNorm = 0.001;
const float kDensBase = 0.55;
const float kDensSlope = 0.45;
const float kDensScaleMin = 0.75;
const float kDensScaleMax = 1.45;

struct EyeMedium {
    float depth;
    vec3 od;
    vec3 tint;
    vec3 glow;
    bool liquidEntered;
};

EyeMedium eye_medium_none() {
    EyeMedium m;
    m.depth = 0.0;
    m.od = vec3(0.0);
    m.tint = vec3(0.0);
    m.glow = vec3(0.0);
    m.liquidEntered = false;
    return m;
}

bool eye_medium_glass_mat(uint smi) {
    return kMatLightPass[smi] == 1u && kMatEmissive[smi] == 0.0;
}

void eye_medium_glass(inout EyeMedium m, uint smi, float len) {
    float wgt = kAbsorbGlass * max(len, 0.0);
    vec3 linAlb = kMatAlbedo[smi] * kMatAlbedo[smi];
    m.depth += wgt;
    m.od += wgt * mix(vec3(kSigmaOpaque), vec3(kSigmaClear), linAlb);
    m.tint += linAlb * wgt;
}

void eye_medium_matter(inout EyeMedium m, uint mm, float len) {
    uint mmi = min(mm, kMatSurfaceCount - 1u);
    uint phase = kMatPhase[mmi];
    vec3 linAlb = kMatAlbedo[mmi] * kMatAlbedo[mmi];
    float k = kAbsorbLiquid;
    if (phase != 1u) {
        float linLum = dot(linAlb, vec3(0.2126, 0.7152, 0.0722));
        k = mix(kAbsorbGasDark, kAbsorbGasClear, smoothstep(0.05, 0.28, linLum));
    } else {
        k *= clamp(kDensBase + kDensSlope * kMatDensity[mmi] * kDensNorm,
                   kDensScaleMin, kDensScaleMax);
    }
    float segLen = max(len, 0.0);
    float wgt = k * segLen;
    if (phase == 1u && !m.liquidEntered) {
        m.liquidEntered = true;
        wgt += kLiquidSurface;
    }
    m.depth += wgt;
    m.od += wgt * mix(vec3(kSigmaOpaque), vec3(kSigmaClear), linAlb);
    m.tint += linAlb * wgt;
    float emitScale = (phase == 2u) ? (segLen * 0.55) : (wgt * 0.95);
    m.glow += linAlb * (kMatEmissive[mmi] * emitScale);
}

vec3 eye_medium_colour(EyeMedium m, vec3 envLight) {
    float invD = 1.0 / max(m.depth, 1e-4);
    vec3 avgAlb = m.tint * invD;
    vec3 emitOut = m.glow / (vec3(1.0) + m.glow * 0.55);
    return avgAlb * (envLight * 0.62 + vec3(0.012)) + emitOut;
}

vec3 eye_medium_colour(EyeMedium m) {
    return eye_medium_colour(m, vec3(0.08));
}

vec3 eye_medium_apply(vec3 lit, EyeMedium m, vec3 envLight) {
    if (m.depth <= 0.0) return lit;
    float invD = 1.0 / max(m.depth, 1e-4);
    vec3 avgAlb = m.tint * invD;
    vec3 trans = exp(-m.od);
    vec3 scatterCol = avgAlb * (envLight * 0.62 + vec3(0.012));
    vec3 emitOut = m.glow / (vec3(1.0) + m.glow * 0.55);
    return lit * trans + scatterCol * (vec3(1.0) - trans) + emitOut;
}

vec3 eye_medium_apply(vec3 lit, EyeMedium m) {
    return eye_medium_apply(lit, m, vec3(0.08));
}

#endif
