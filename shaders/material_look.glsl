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

void face_frame(int axis, vec3 P, vec3 nGeom, vec3 dpX, vec3 dpY,
                out vec2 uv, out vec2 duvX, out vec2 duvY,
                out vec3 T, out vec3 B) {
    if (axis == 2) {
        float s = nGeom.z >= 0.0 ? 1.0 : -1.0;
        uv = vec2(P.x * s, -P.y) * 0.5;
        duvX = vec2(dpX.x * s, -dpX.y) * 0.5;
        duvY = vec2(dpY.x * s, -dpY.y) * 0.5;
        T = vec3(s, 0.0, 0.0);
    } else if (axis == 0) {
        float s = nGeom.x >= 0.0 ? 1.0 : -1.0;
        uv = vec2(P.y * s, -P.z) * 0.5;
        duvX = vec2(dpX.y * s, -dpX.z) * 0.5;
        duvY = vec2(dpY.y * s, -dpY.z) * 0.5;
        T = vec3(0.0, s, 0.0);
    } else {
        float s = nGeom.y >= 0.0 ? 1.0 : -1.0;
        uv = vec2(-P.x * s, -P.z) * 0.5;
        duvX = vec2(-dpX.x * s, -dpX.z) * 0.5;
        duvY = vec2(-dpY.x * s, -dpY.z) * 0.5;
        T = vec3(-s, 0.0, 0.0);
    }
    vec3 tOrtho = T - nGeom * dot(T, nGeom);
    float tLenSq = dot(tOrtho, tOrtho);
    T = tLenSq > 1e-10 ? tOrtho * inversesqrt(tLenSq) : T;
    B = cross(nGeom, T);
}

#ifdef GIGA_ALBEDO_ARRAY
void sample_plane_pbr(uint t, uint id, uint fam, vec2 uv, vec2 duvX, vec2 duvY,
                      vec3 T, vec3 B, vec3 nGeom,
                      out vec3 texRgb, out vec3 worldN, out float rough) {
    float tile = kTexTile[t];
    float layer = float(t);
    vec2 uvA = uv * tile;
    vec2 gxA = duvX * tile;
    vec2 gyA = duvY * tile;

    texRgb = textureGrad(uAlbedo, vec3(uvA, layer), gxA, gyA).rgb;
    vec3 mapN = textureGrad(uNormal, vec3(uvA, layer), gxA, gyA).xyz * 2.0 - 1.0;
    rough = textureGrad(uRoughness, vec3(uvA, layer), gxA, gyA).r;

    bool structuredSmooth = (id == 17u || id == 52u || // glass_wired_grimy
                             id == 20u || id == 54u || // door_steel
                             id == 21u ||              // door_hermetic_bunker
                             id == 30u || id == 57u || // cloth_vatnik_quilted
                             id == 31u || id == 58u || // tile_turquoise_soviet
                             id == 33u || id == 60u || // metal_plate_02
                             id == 38u || id == 62u);  // rubberized_track
    bool organicAntiTile = !structuredSmooth &&
                           (fam == kFamSmooth || fam == kFamPlaster ||
                            fam == kFamRust || fam == kFamRubble ||
                            fam == kFamGeneric);
    if (organicAntiTile) {
        const mat2 kAntiRot = mat2(0.8, 0.6, -0.6, 0.8);
        float tileB = tile * 0.73;
        vec2 uvB = (kAntiRot * uv) * tileB + vec2(0.37, 0.61);
        vec2 gxB = (kAntiRot * duvX) * tileB;
        vec2 gyB = (kAntiRot * duvY) * tileB;

        vec3 albB = textureGrad(uAlbedo, vec3(uvB, layer), gxB, gyB).rgb;
        vec3 mapNB = textureGrad(uNormal, vec3(uvB, layer), gxB, gyB).xyz * 2.0 - 1.0;
        float roughB = textureGrad(uRoughness, vec3(uvB, layer), gxB, gyB).r;

        float mask = smoothstep(0.24, 0.76, vnoise(uv * 0.55 + vec2(11.3, 27.1)));
        float w = clamp((mask - 0.5) * 2.0 + 0.5 + (albB.g - texRgb.g) * 1.2, 0.0, 1.0);
        mapNB.xy = kAntiRot * mapNB.xy;
        texRgb = mix(texRgb, albB, w);
        mapN = mix(mapN, mapNB, w);
        rough = mix(rough, roughB, w);
    }

    float nStr = (id == 31u || id == 58u) ? 1.48
               : ((id == 37u || id == 61u) ? 1.40
               : ((id == 39u || id == 63u) ? 0.65
               : ((id == 30u || id == 57u) ? 0.95 : 1.32)));
    mapN.xy *= nStr;
    mapN.z = max(mapN.z, 0.18);
    vec3 wn = T * mapN.x + B * mapN.y + nGeom * mapN.z;
    float wnLenSq = dot(wn, wn);
    worldN = wnLenSq > 1e-12 ? wn * inversesqrt(wnLenSq) : nGeom;
}
#endif

MatLook material_look(uint mat, vec3 baseDisplay, vec3 P, vec3 nGeom) {
    uint id = min(mat, kMatSurfaceCount - 1u);
    vec3 aw = abs(nGeom);
    vec3 dpX = dFdx(P);
    vec3 dpY = dFdy(P);

    int domAxis = (aw.z >= aw.x && aw.z >= aw.y) ? 2 : (aw.x >= aw.y ? 0 : 1);
    vec2 uv, duvX, duvY;
    vec3 T, B;
    face_frame(domAxis, P, nGeom, dpX, dpY, uv, duvX, duvY, T, B);

    float px = max(max(abs(duvX.x) + abs(duvY.x), abs(duvX.y) + abs(duvY.y)), 1e-6);
    float g = grain(uv);
    bool isHorizontal = aw.z > 0.7;
    uint fam = kMatFamily[id];
    vec4 s = kMatSurface[id];

    MatLook o;
    o.n = nGeom;
    o.roughness = clamp(kMatRoughness[id] + (g - 0.5) * kRoughGrain, 0.06, 0.98);
    vec3 base = pow(max(baseDisplay, vec3(0.0)), vec3(kGamma));

    vec2 macroCoord = P.xy + vec2(P.z * 0.73, -P.z * 0.41);
    float macroLo = vnoise(macroCoord * 0.17 + vec2(3.7, 9.1));
    float macroMid = vnoise(macroCoord * 0.53 + vec2(19.4, 5.2));
    float macroN = macroLo * 0.68 + macroMid * 0.32;
    float macroVal = mix(0.86, 1.12, macroN);
    vec3 macroTint = mix(vec3(0.96, 0.98, 1.03), vec3(1.05, 0.99, 0.92), macroLo);

#ifdef GIGA_ALBEDO_ARRAY
    uint t = kMatTex[id];
    if (t != kTexNone) {
        vec3 texRgb = vec3(0.0);
        vec3 worldN = vec3(0.0);
        float rough = 0.0;

        if (max(aw.x, max(aw.y, aw.z)) >= 0.985) {
            sample_plane_pbr(t, id, fam, uv, duvX, duvY, T, B, nGeom,
                             texRgb, worldN, rough);
        } else {
            vec3 tw = pow(aw, vec3(6.0));
            tw /= max(tw.x + tw.y + tw.z, 1e-6);
            for (int ax = 0; ax < 3; ++ax) {
                float wAx = tw[ax];
                if (wAx <= 0.02) continue;
                vec2 pUv, pDx, pDy;
                vec3 pT, pB;
                face_frame(ax, P, nGeom, dpX, dpY, pUv, pDx, pDy, pT, pB);
                vec3 cA, cN;
                float cR;
                sample_plane_pbr(t, id, fam, pUv, pDx, pDy, pT, pB, nGeom,
                                 cA, cN, cR);
                texRgb += cA * wAx;
                worldN += cN * wAx;
                rough += cR * wAx;
            }
            float wnLenSq = dot(worldN, worldN);
            worldN = wnLenSq > 1e-12 ? worldN * inversesqrt(wnLenSq) : nGeom;
        }

        const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);
        vec3 texMean = max(kTexMeanLin[t], vec3(1e-4));
        float texMeanLum = max(dot(texMean, kLuma), 1e-4);
        float baseLum = max(dot(base, kLuma), 1e-4);
        vec3 baseTint = base / baseLum;
        vec3 meanTint = texMean / texMeanLum;
        vec3 tintRatio = clamp(baseTint / max(meanTint, vec3(0.25)), vec3(0.25), vec3(3.0));
        vec3 texDetail = (id == 30u || id == 57u)
                             ? mix(texMean, texRgb, 0.72)
                             : texRgb;
        vec3 photoAtLum = texDetail * (baseLum / texMeanLum);
        o.albedo = clamp(photoAtLum * mix(vec3(1.0), tintRatio, 0.65) * macroVal * macroTint,
                         vec3(0.0), vec3(0.95));
        o.n = worldN;

        rough = clamp(rough + (macroN - 0.5) * 0.14, 0.06, 0.98);
        if (id == 31u || id == 58u) {
            float groutMask = smoothstep(0.38, 0.66, rough);
            rough = mix(clamp(rough * 0.55, 0.08, 0.22), clamp(rough * 1.25, 0.76, 0.95), groutMask);
        } else if (id == 37u || id == 61u) {
            float wetStreak = vnoise(uv * 3.8 + vec2(4.2, 8.7));
            rough = clamp(rough * mix(0.34, 0.62, wetStreak), 0.08, 0.44);
        } else if (id == 17u || id == 52u) {
            rough = clamp(smoothstep(0.18, 0.82, rough) * 0.85 + 0.06, 0.06, 0.92);
        } else if (id == 39u || id == 63u) {
            rough = clamp(mix(0.46, 0.76, rough), 0.44, 0.78);
        } else if (id == 30u || id == 57u) {
            rough = clamp(mix(0.80, 0.96, rough), 0.78, 0.97);
        } else if (id == 19u || id == 53u) {
            rough = clamp(mix(0.54, 0.92, rough), 0.50, 0.94);
        }
        o.roughness = rough;
        return o;
    }
#endif

    if (id == 31u || id == 58u) {
        vec2 q = uv * 12.0;
        vec2 e = abs(fract(q) - 0.5);
        float grout = smoothstep(0.43, 0.495, max(e.x, e.y)) * resolved(px, 12.0);
        float bevel = smoothstep(0.39, 0.48, max(e.x, e.y));
        float tileTone = (hash21(floor(q)) - 0.5) * 0.09;
        vec2 gDir = step(e.yx, e.xy) * sign(fract(q) - 0.5) * bevel;
        vec3 tilt = (-gDir.x * T + gDir.y * B) * 0.26;
        o.n = normalize(nGeom + tilt);
        o.albedo = clamp(base * (1.0 + tileTone) * mix(1.0, 0.62, grout) * mix(0.94, 1.05, macroN),
                         vec3(0.0), vec3(0.95));
        o.roughness = mix(0.13 + g * 0.06, 0.88, grout);
        return o;
    }

    if (id == 37u || id == 61u) {
        vec2 warp = vec2(vnoise(uv * 3.2), vnoise(uv * 3.2 + vec2(17.1, 29.3))) - 0.5;
        vec2 fuv = uv * 5.5 + warp * 1.4;
        float eps = 0.025;
        float f0 = vnoise(fuv) * 0.65 + vnoise(fuv * 2.7) * 0.35;
        float fu = vnoise(fuv + vec2(eps, 0.0)) * 0.65 + vnoise((fuv + vec2(eps, 0.0)) * 2.7) * 0.35;
        float fv = vnoise(fuv + vec2(0.0, eps)) * 0.65 + vnoise((fuv + vec2(0.0, eps)) * 2.7) * 0.35;
        vec2 fGrad = vec2(fu - f0, fv - f0) / eps;
        vec3 fTilt = (-fGrad.x * T + fGrad.y * B) * 0.34;
        float fLen = length(fTilt);
        if (fLen > 0.58) fTilt *= 0.58 / fLen;
        o.n = normalize(nGeom + fTilt);
        float vein = smoothstep(0.36, 0.68, f0);
        vec3 fleshTint = mix(vec3(0.68, 0.32, 0.38), vec3(1.18, 0.85, 0.72), vein);
        o.albedo = clamp(base * fleshTint * mix(0.84, 1.16, macroN), vec3(0.0), vec3(0.95));
        o.roughness = clamp(mix(0.10, 0.36, vein) + (g - 0.5) * 0.08, 0.08, 0.42);
        return o;
    }

    if (id == 17u || id == 52u) {
        float streak = vnoise(vec2(uv.x * 3.5, uv.y * 1.4)) * 0.55 + vnoise(uv * 9.0) * 0.45;
        float dust = smoothstep(0.34, 0.76, streak);
        vec2 wGrad = vec2(vnoise(uv * 4.0 + vec2(0.1, 0.0)) - vnoise(uv * 4.0),
                          vnoise(uv * 4.0 + vec2(0.0, 0.1)) - vnoise(uv * 4.0));
        o.n = normalize(nGeom + (-wGrad.x * T + wGrad.y * B) * 0.45);
        o.albedo = clamp(base * mix(0.82, 1.10, dust), vec3(0.0), vec3(0.95));
        o.roughness = mix(0.07, 0.76, dust);
        return o;
    }

    if (id == 20u || id == 21u || id == 54u) {
        float wear = vnoise(uv * 2.2) * 0.6 + vnoise(uv * 8.5) * 0.4;
        float scratch = smoothstep(0.62, 0.82, vnoise(vec2(uv.x * 18.0, uv.y * 2.5)));
        float sSeam = seam(uv);
        o.n = normalize(nGeom + (-T * (wear - 0.5) + B * (g - 0.5)) * 0.14);
        o.albedo = clamp(base * (1.0 - 0.26 * sSeam) * mix(0.88, 1.14, wear) * (1.0 + 0.15 * scratch),
                         vec3(0.0), vec3(0.95));
        o.roughness = clamp(mix(0.58, 0.24, max(scratch, smoothstep(0.55, 0.85, wear))), 0.18, 0.72);
        return o;
    }

    if (s.w > 0.001) {
        float eps = 0.005;
        float h0 = surface_height(fam, uv, P, s.y, g, isHorizontal);
        float hu = surface_height(fam, uv + vec2(eps, 0.0), P, s.y, g, isHorizontal);
        float hv = surface_height(fam, uv + vec2(0.0, eps), P, s.y, g, isHorizontal);
        vec2 grad = vec2(hu - h0, hv - h0) / eps;
        vec3 grad_world = -grad.x * T + grad.y * B;
        vec3 tilt = s.w * grad_world;
        float tl = length(tilt);
        if (tl > 0.58) tilt *= 0.58 / tl;
        o.n = normalize(nGeom + tilt);
    }
    o.albedo = base * surface(id, uv, P, px, g, isHorizontal) * mix(0.91, 1.09, macroN);
    o.albedo = clamp(apply_chroma(o.albedo, id, uv, s.y), vec3(0.0), vec3(0.95));
    o.roughness = clamp(o.roughness + (macroN - 0.5) * 0.12, 0.06, 0.98);
    return o;
}

#endif
