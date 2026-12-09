#ifndef GIGA_MATERIAL_LOOK
#define GIGA_MATERIAL_LOOK

#include "material_surface.glsl"
#include "surface_lib.glsl"

#ifdef GIGA_ALBEDO_ARRAY
layout(set = GIGA_TEX_SET, binding = 0) uniform sampler2DArray uAlbedo;
layout(set = GIGA_TEX_SET, binding = 1) uniform sampler2DArray uNormal;
layout(set = GIGA_TEX_SET, binding = 2) uniform sampler2DArray uRoughness;
#endif

const float kNormGrain = 6.413;
const float kNormNoise = 4.665;
const float kNormHash  = 3.465;
const float kNormMask  = 2.293;
const float kMeanMask  = 0.4497;
const float kNormRib   = 1.4145;
const float kNormStud  = 2.518;
const float kMeanStud  = 0.2331;
const float kNormShade = 2.448;
const float kRoughGrain = 0.18;

float seam(vec2 uv) {
    vec2 e = abs(fract(uv) - 0.5);
    float m = max(e.x, e.y);
    return smoothstep(0.44, 0.5, m);
}

float surface(uint id, vec2 uv, vec3 P, float px, float g, bool isHorizontal) {
    uint fam = kMatFamily[id];
    float sigma = kMatSurface[id].x;
    float pitch = kMatSurface[id].y;

    if (fam == kFamGeneric) {
        if (!isHorizontal) {
            float h_in_room = fract(P.z * 0.5);
            float wallGloss = h_in_room < 0.58 ? 1.25
                            : (h_in_room < 0.61 ? 0.80 : 0.90);
            float s = seam(uv);
            return ((1.0 - 0.22 * 0.5) + 0.22 * g) * (1.0 - 0.35 * s) * wallGloss;
        }
        float amount = 0.26;
        return (1.0 - amount * 0.5) + amount * g;
    }

    if (fam == kFamSmooth) {
        return mottle(sigma, (g - 0.5) * kNormGrain);
    }

    if (fam == kFamPlaster) {
        float stain = vnoise(uv * pitch);
        float n = (g - 0.5) * kNormGrain * 0.78 + (stain - 0.5) * kNormNoise * 0.62;
        if (!isHorizontal) {
            float h_in_room = fract(P.z * 0.5);
            float wallGloss = (h_in_room < 0.58) ? 1.20 : 0.90;
            return mottle(sigma, n) * (1.0 - 0.32 * seam(uv)) * wallGloss;
        }
        return mottle(sigma, n);
    }

    if (fam == kFamPlank) {
        float row = floor(uv.y * pitch);
        float along = uv.x * 5.0 + hash21(vec2(row, 7.0)) * 3.0;
        float tone = hash21(vec2(floor(along), row)) - 0.5;
        float streak = vnoise(vec2(uv.x * 40.0, uv.y * pitch * 8.0)) - 0.5;
        float n = tone * kNormHash * 0.85 + streak * kNormNoise * 0.53;
        float jAcross = smoothstep(0.42, 0.5, abs(fract(uv.y * pitch) - 0.5))
                      * resolved(px, pitch);
        float jAlong = smoothstep(0.46, 0.5, abs(fract(along) - 0.5))
                     * resolved(px, 5.0);
        return mottle(sigma, n) * (1.0 - 0.34 * jAcross - 0.20 * jAlong);
    }

    if (fam == kFamTile) {
        vec2 q = uv * pitch;
        float tone = hash21(floor(q)) - 0.5;
        vec2 e = abs(fract(q) - 0.5);
        float grout = smoothstep(0.42, 0.5, max(e.x, e.y)) * resolved(px, pitch);
        float n = tone * kNormHash * 0.88 + (g - 0.5) * kNormGrain * 0.47;
        return mottle(sigma, n) * (1.0 - 0.30 * grout);
    }

    if (fam == kFamRibbed) {
        float d = resolved(px, pitch);
        float rib = cos(uv.x * pitch * 6.2831853);
        float n = rib * kNormRib * 0.90 * d + (g - 0.5) * kNormGrain * 0.44;
        float trough = smoothstep(-0.2, -0.95, rib) * d;
        return mottle(sigma, n) * (1.0 - 0.16 * trough);
    }

    if (fam == kFamTread) {
        float d = resolved(px, pitch);
        vec2 q = uv * pitch;
        q.x += 0.5 * floor(q.y);
        vec2 f = fract(q) - 0.5;
        float stud = 1.0 - smoothstep(0.28, 0.40, abs(f.x) + abs(f.y));
        float n = (stud - kMeanStud) * kNormStud * 0.826 * d
                + (f.x + f.y) * stud * kNormShade * 0.574 * d
                + (g - 0.5) * kNormGrain * 0.550;
        return mottle(sigma, n) * (1.0 - 0.28 * (1.0 - stud) * d);
    }

    if (fam == kFamRust) {
        float lo = vnoise(uv * pitch);
        float hi = vnoise(uv * pitch * 2.85);
        float mask = smoothstep(0.42, 0.62, lo * 0.65 + hi * 0.35);
        float n = -(mask - kMeanMask) * kNormMask * 0.92
                + (g - 0.5) * kNormGrain * 0.55 * (0.45 + 0.85 * mask);
        return mottle(sigma, n);
    }

    if (fam == kFamRubble) {
        float warp = vnoise(uv * 2.3);
        vec2 q = uv * pitch + warp * 2.5;
        float chunk = hash21(floor(q)) - 0.5;
        vec2 e = abs(fract(q) - 0.5);
        float crack = smoothstep(0.36, 0.5, max(e.x, e.y)) * resolved(px, pitch);
        float n = chunk * kNormHash * 0.90 + (g - 0.5) * kNormGrain * 0.44;
        return mottle(sigma, n) * (1.0 - 0.32 * crack);
    }

    return 1.0;
}

float surface_height(uint fam, vec2 uv, vec3 P, float pitch, float g, bool isHorizontal) {
    if (fam == kFamRibbed) {
        float rib = cos(uv.x * pitch * 6.2831853);
        float trough = smoothstep(-0.2, -0.95, rib);
        return rib - 0.5 * trough;
    }
    if (fam == kFamTread) {
        vec2 q = uv * pitch;
        q.x += 0.5 * floor(q.y);
        vec2 f = fract(q) - 0.5;
        float stud = 1.0 - smoothstep(0.28, 0.40, abs(f.x) + abs(f.y));
        return stud * (1.0 + 0.3 * (f.x + f.y));
    }
    if (fam == kFamTile) {
        vec2 q = uv * pitch;
        vec2 e = abs(fract(q) - 0.5);
        float grout = smoothstep(0.42, 0.5, max(e.x, e.y));
        return -grout;
    }
    if (fam == kFamPlank) {
        float row = floor(uv.y * pitch);
        float along = uv.x * 5.0 + hash21(vec2(row, 7.0)) * 3.0;
        float jAcross = smoothstep(0.42, 0.5, abs(fract(uv.y * pitch) - 0.5));
        float jAlong = smoothstep(0.46, 0.5, abs(fract(along) - 0.5));
        float streak = vnoise(vec2(uv.x * 40.0, uv.y * pitch * 8.0));
        return -0.6 * jAcross - 0.4 * jAlong + 0.2 * streak;
    }
    if (fam == kFamPlaster) {
        float stain = vnoise(uv * pitch);
        if (isHorizontal) {
            vec2 slabDist = abs(fract(P.xy * 0.5) - 0.5);
            float slabSeam = smoothstep(0.46, 0.50, max(slabDist.x, slabDist.y));
            return stain * 0.5 + g * 0.25 - 0.5 * slabSeam;
        }
        float s = seam(uv);
        float h_in_room = fract(P.z * 0.5);
        if (h_in_room < 0.58) {
            float wearArea = smoothstep(0.42, 0.65, vnoise(uv * 1.5));
            float chipNoise = vnoise(uv * 14.0) * 0.70 + vnoise(uv * 42.0) * 0.30;
            float peeled = wearArea * smoothstep(0.55, 0.62, chipNoise);
            return peeled * 0.28 - 0.15 * peeled + (g - 0.5) * 0.16 - 0.28 * s;
        } else if (h_in_room < 0.66) {
            float trimRidge = sin((h_in_room - 0.58) / 0.08 * 3.14159265) * 0.35;
            return trimRidge - 0.20 * s;
        }
        float fineGrit = (g - 0.5) * 0.20 + vnoise(uv * 48.0) * 0.10;
        float cracks = -0.22 * smoothstep(0.46, 0.52, abs(vnoise(uv * 18.0) - 0.5));
        return fineGrit + cracks - 0.28 * s;
    }
    if (fam == kFamRust) {
        float lo = vnoise(uv * pitch);
        float hi = vnoise(uv * pitch * 2.85);
        float mask = smoothstep(0.42, 0.62, lo * 0.65 + hi * 0.35);
        return -mask + 0.3 * (g - 0.5) * mask;
    }
    if (fam == kFamRubble) {
        float warp = vnoise(uv * 2.3);
        vec2 q = uv * pitch + warp * 2.5;
        float chunk = hash21(floor(q)) - 0.5;
        vec2 e = abs(fract(q) - 0.5);
        float crack = smoothstep(0.36, 0.5, max(e.x, e.y));
        return chunk * (1.0 - crack) - 0.8 * crack;
    }
    if (fam == kFamGeneric) {
        float s = isHorizontal ? 0.0 : seam(uv);
        return -0.3 * s + 0.1 * g;
    }
    return 0.0;
}

vec3 apply_chroma(vec3 albedo, uint id, vec2 uv, float pitch) {
    float chroma_sig = kMatSurface[id].z;
    if (chroma_sig > 0.001) {
        vec3 chroma_axis = kMatChromaAxis[id];
        float n_chroma = vnoise(uv * pitch * 0.7 + vec2(17.3, 31.7));
        float z_chroma = (n_chroma - 0.5) * kNormNoise;
        vec3 chroma_mod = exp(z_chroma * chroma_sig * chroma_axis - 0.5 * chroma_sig * chroma_sig * chroma_axis * chroma_axis);
        return albedo * chroma_mod;
    }
    return albedo;
}

struct MatLook {
    vec3 albedo;
    vec3 n;
    float roughness;
};

MatLook material_look(uint mat, vec3 baseDisplay, vec3 P, vec3 nGeom) {
    uint id = min(mat, kMatSurfaceCount - 1u);
    vec3 aw = abs(nGeom);
    vec2 uv = (aw.z > 0.5 ? P.xy : (aw.x > 0.5 ? P.yz : P.xz)) / 2.0;
    vec2 duvX = dFdx(uv);
    vec2 duvY = dFdy(uv);
    vec3 dpX = dFdx(P);
    vec3 dpY = dFdy(P);
    float px = max(fwidth(uv.x), fwidth(uv.y));
    float g = grain(uv);
    bool isHorizontal = aw.z > 0.7;
    uint fam = kMatFamily[id];
    vec4 s = kMatSurface[id];

    MatLook o;
    o.n = nGeom;
    o.roughness = clamp(kMatRoughness[id] + (g - 0.5) * kRoughGrain, 0.05, 0.98);
    vec3 base = pow(max(baseDisplay, vec3(0.0)), vec3(kGamma));

#ifdef GIGA_ALBEDO_ARRAY
    uint t = kMatTex[id];
    if (t != kTexNone) {
        float tile = kTexTile[t];
        vec3 tuv = vec3(uv * tile, float(t));
        vec2 gx = duvX * tile;
        vec2 gy = duvY * tile;
        o.albedo = base * textureGrad(uAlbedo, tuv, gx, gy).rgb / max(kTexMeanLin[t], 1e-4);
        vec3 mapN = textureGrad(uNormal, tuv, gx, gy).xyz * 2.0 - 1.0;
        vec3 dp2perp = cross(dpY, nGeom);
        vec3 dp1perp = cross(nGeom, dpX);
        vec3 T = dp2perp * gx.x + dp1perp * gy.x;
        vec3 B = dp2perp * gx.y + dp1perp * gy.y;
        float invmax = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-8));
        vec3 worldN = mat3(T * invmax, B * invmax, nGeom) * mapN;
        float wnLenSq = dot(worldN, worldN);
        o.n = wnLenSq > 1e-12 ? worldN * inversesqrt(wnLenSq) : nGeom;
        o.roughness = textureGrad(uRoughness, tuv, gx, gy).r;
        return o;
    }
#endif

    if (s.w > 0.001) {
        float eps = 0.005;
        float h0 = surface_height(fam, uv, P, s.y, g, isHorizontal);
        float hu = surface_height(fam, uv + vec2(eps, 0.0), P, s.y, g, isHorizontal);
        float hv = surface_height(fam, uv + vec2(0.0, eps), P, s.y, g, isHorizontal);
        vec2 grad = vec2(hu - h0, hv - h0) / eps;
        vec3 grad_world;
        if (aw.z > 0.5) {
            grad_world = vec3(-grad.x * sign(nGeom.z), -grad.y * sign(nGeom.z), 0.0);
        } else if (aw.x > 0.5) {
            grad_world = vec3(0.0, -grad.x * sign(nGeom.x), -grad.y * sign(nGeom.x));
        } else {
            grad_world = vec3(-grad.x * sign(nGeom.y), 0.0, -grad.y * sign(nGeom.y));
        }
        vec3 tilt = s.w * grad_world;
        float tl = length(tilt);
        if (tl > 0.58) tilt *= 0.58 / tl;
        o.n = normalize(nGeom + tilt);
    }
    o.albedo = base * surface(id, uv, P, px, g, isHorizontal);
    o.albedo = apply_chroma(o.albedo, id, uv, s.y);
    return o;
}

#endif
