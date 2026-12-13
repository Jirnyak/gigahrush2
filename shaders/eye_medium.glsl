#ifndef GIGA_EYE_MEDIUM
#define GIGA_EYE_MEDIUM

const float kAbsorbLiquid = 0.55;
// exp(-0.95*1.0) ≈ 39%: 1 м газа читается плотным объёмом, тонкие края мягко просвечивают
const float kAbsorbGas = 0.95;
// exp(−0.6·0.5) ≈ 74%: стекло в 0.5 м читается тоном, а квартиры за ним видны
const float kAbsorbGlass = 0.6;
const float kLiquidSurface = 0.5;
const float kMediumOpaque = 4.6;

struct EyeMedium {
    float depth;
    vec3 rad;
    bool liquidEntered;
};

EyeMedium eye_medium_none() {
    EyeMedium m;
    m.depth = 0.0;
    m.rad = vec3(0.0);
    m.liquidEntered = false;
    return m;
}

bool eye_medium_glass_mat(uint smi) {
    return kMatLightPass[smi] == 1u && kMatEmissive[smi] == 0.0;
}

void eye_medium_glass(inout EyeMedium m, uint smi, float len) {
    float wgt = kAbsorbGlass * max(len, 0.0);
    m.depth += wgt;
    m.rad += kMatAlbedo[smi] * (0.30 * wgt);
}

void eye_medium_matter(inout EyeMedium m, uint mm, float len) {
    uint mmi = min(mm, kMatSurfaceCount - 1u);
    uint phase = kMatPhase[mmi];
    float em = kMatEmissive[mmi];
    bool isLiq = phase == 1u;
    float k = isLiq ? kAbsorbLiquid : (kAbsorbGas * (1.0 + 1.4 * em));
    float wgt = k * max(len, 0.0);
    if (isLiq && !m.liquidEntered) {
        m.liquidEntered = true;
        wgt += kLiquidSurface;
    }
    float scatter = isLiq ? 0.30 : 0.58;
    m.depth += wgt;
    m.rad += kMatAlbedo[mmi] * ((scatter + em) * wgt);
}

vec3 eye_medium_colour(EyeMedium m) {
    return m.rad / max(m.depth, 1e-4);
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
