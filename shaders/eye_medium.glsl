#ifndef GIGA_EYE_MEDIUM
#define GIGA_EYE_MEDIUM

const float kAbsorbLiquid = 0.55;
const float kAbsorbGas = 0.35;
// exp(−0.6·0.5) ≈ 74%: стекло в 0.5 м читается тоном, а квартиры за ним видны
const float kAbsorbGlass = 0.6;
const float kLiquidSurface = 0.5;
const float kMediumOpaque = 4.6;

struct EyeMedium {
    float depth;
    vec3 tint;
    vec3 glow;
    bool liquidEntered;
};

EyeMedium eye_medium_none() {
    EyeMedium m;
    m.depth = 0.0;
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
    m.depth += wgt;
    m.tint += kMatAlbedo[smi] * wgt;
}

void eye_medium_matter(inout EyeMedium m, uint mm, float len) {
    uint mmi = min(mm, kMatSurfaceCount - 1u);
    uint phase = kMatPhase[mmi];
    float k = phase == 1u ? kAbsorbLiquid : kAbsorbGas;
    float wgt = k * max(len, 0.0);
    if (phase == 1u && !m.liquidEntered) {
        m.liquidEntered = true;
        wgt += kLiquidSurface;
    }
    m.depth += wgt;
    m.tint += kMatAlbedo[mmi] * wgt;
    m.glow += kMatAlbedo[mmi] * kMatEmissive[mmi] * wgt;
}

vec3 eye_medium_colour(EyeMedium m) {
    // Окружение (0.30 своего тона) плюс самосвечение среды.
    return (m.tint * 0.30 + m.glow) / max(m.depth, 1e-4);
}

vec3 eye_medium_apply(vec3 lit, EyeMedium m) {
    if (m.depth <= 0.0) return lit;
    return mix(eye_medium_colour(m), lit, exp(-m.depth));
}

vec4 eye_medium_pack(EyeMedium m, float fogT) {
    if (m.depth <= 0.0) return vec4(0.0, 0.0, 0.0, fogT);
    float medT = exp(-m.depth);
    return vec4(eye_medium_colour(m) * (1.0 - medT), fogT * medT);
}

vec3 eye_medium_apply_packed(vec3 lit, vec4 vol) {
    return lit * vol.a + vol.rgb;
}

#endif
