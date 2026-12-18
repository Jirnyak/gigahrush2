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

float uv_vnoise(vec2 uv, float freq) {
    float per = max(floor(freq * float(GIGA_MACRO_DIM) + 0.5), 1.0);
    return vnoise_pn(uv * (per / float(GIGA_MACRO_DIM)), vec2(per));
}

float surface(uint id, vec2 uv, vec3 P, float px, float g, bool isHorizontal) {
    uint fam = kMatFamily[id];
    float sigma = kMatSurface[id].x;
    float pitch = kMatSurface[id].y;

    if (fam == kFamGeneric) {
        float amount = 0.24;
        float s = isHorizontal ? 0.0 : seam(uv) * resolved(px, 1.0);
        return ((1.0 - amount * 0.5) + amount * g) * (1.0 - 0.16 * s);
    }

    if (fam == kFamSmooth) {
        return mottle(sigma, (g - 0.5) * kNormGrain);
    }

    if (fam == kFamPlaster) {
        float stain = uv_vnoise(uv, pitch);
        float n = (g - 0.5) * kNormGrain * 0.78 + (stain - 0.5) * kNormNoise * 0.62;
        if (!isHorizontal) {
            return mottle(sigma, n) * (1.0 - 0.22 * seam(uv) * resolved(px, 1.0));
        }
        return mottle(sigma, n);
    }

    if (fam == kFamPlank) {
        float pRows = max(floor(pitch * float(GIGA_MACRO_DIM) + 0.5), 1.0);
        float qPitch = pRows / float(GIGA_MACRO_DIM);
        float pCols = 5.0 * float(GIGA_MACRO_DIM);
        float row = floor(uv.y * qPitch);
        float along = uv.x * 5.0 + hash21_pn(vec2(row, 7.0), vec2(pRows, 16.0)) * 3.0;
        float tone = hash21_pn(vec2(floor(along), row), vec2(pCols, pRows)) - 0.5;
        float streak = vnoise_pn(vec2(uv.x * 40.0, uv.y * qPitch * 8.0),
                                 vec2(40.0 * float(GIGA_MACRO_DIM), pRows * 8.0)) - 0.5;
        float n = tone * kNormHash * 0.85 + streak * kNormNoise * 0.53;
        float jAcross = smoothstep(0.42, 0.5, abs(fract(uv.y * qPitch) - 0.5))
                      * resolved(px, qPitch);
        float jAlong = smoothstep(0.46, 0.5, abs(fract(along) - 0.5))
                     * resolved(px, 5.0);
        return mottle(sigma, n) * (1.0 - 0.34 * jAcross - 0.20 * jAlong);
    }

    if (fam == kFamTile) {
        float pPer = max(floor(pitch * float(GIGA_MACRO_DIM) + 0.5), 1.0);
        float qPitch = pPer / float(GIGA_MACRO_DIM);
        vec2 q = uv * qPitch;
        float tone = hash21_pn(floor(q), vec2(pPer)) - 0.5;
        vec2 e = abs(fract(q) - 0.5);
        float grout = smoothstep(0.42, 0.5, max(e.x, e.y)) * resolved(px, qPitch);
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
        float lo = uv_vnoise(uv, pitch);
        float hi = uv_vnoise(uv, pitch * 2.85);
        float mask = smoothstep(0.42, 0.62, lo * 0.65 + hi * 0.35);
        float n = -(mask - kMeanMask) * kNormMask * 0.92
                + (g - 0.5) * kNormGrain * 0.55 * (0.45 + 0.85 * mask);
        return mottle(sigma, n);
    }

    if (fam == kFamRubble) {
        float warp = uv_vnoise(uv, 2.3);
        float pPer = max(floor(pitch * float(GIGA_MACRO_DIM) + 0.5), 1.0);
        float qPitch = pPer / float(GIGA_MACRO_DIM);
        vec2 q = uv * qPitch + warp * 2.5;
        float chunk = hash21_pn(floor(q), vec2(pPer)) - 0.5;
        vec2 e = abs(fract(q) - 0.5);
        float crack = smoothstep(0.36, 0.5, max(e.x, e.y)) * resolved(px, qPitch);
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
        float pRows = max(floor(pitch * float(GIGA_MACRO_DIM) + 0.5), 1.0);
        float qPitch = pRows / float(GIGA_MACRO_DIM);
        float row = floor(uv.y * qPitch);
        float along = uv.x * 5.0 + hash21_pn(vec2(row, 7.0), vec2(pRows, 16.0)) * 3.0;
        float jAcross = smoothstep(0.42, 0.5, abs(fract(uv.y * qPitch) - 0.5));
        float jAlong = smoothstep(0.46, 0.5, abs(fract(along) - 0.5));
        float streak = vnoise_pn(vec2(uv.x * 40.0, uv.y * qPitch * 8.0),
                                 vec2(40.0 * float(GIGA_MACRO_DIM), pRows * 8.0));
        return -0.6 * jAcross - 0.4 * jAlong + 0.2 * streak;
    }
    if (fam == kFamPlaster) {
        float stain = uv_vnoise(uv, pitch);
        if (isHorizontal) {
            vec2 slabDist = abs(fract(P.xy * 0.5) - 0.5);
            float slabSeam = smoothstep(0.46, 0.50, max(slabDist.x, slabDist.y));
            return stain * 0.5 + g * 0.25 - 0.5 * slabSeam;
        }
        float s = seam(uv);
        float wearArea = smoothstep(0.42, 0.65, uv_vnoise(uv, 1.5));
        float chipNoise = uv_vnoise(uv, 14.0) * 0.70 + uv_vnoise(uv, 42.0) * 0.30;
        float peeled = wearArea * smoothstep(0.55, 0.62, chipNoise);
        float fineGrit = (g - 0.5) * 0.18 + uv_vnoise(uv, 48.0) * 0.08;
        float cracks = -0.20 * smoothstep(0.46, 0.52, abs(uv_vnoise(uv, 18.0) - 0.5));
        return peeled * 0.16 + fineGrit + cracks - 0.24 * s;
    }
    if (fam == kFamRust) {
        float lo = uv_vnoise(uv, pitch);
        float hi = uv_vnoise(uv, pitch * 2.85);
        float mask = smoothstep(0.42, 0.62, lo * 0.65 + hi * 0.35);
        return -mask + 0.3 * (g - 0.5) * mask;
    }
    if (fam == kFamRubble) {
        float warp = uv_vnoise(uv, 2.3);
        float pPer = max(floor(pitch * float(GIGA_MACRO_DIM) + 0.5), 1.0);
        float qPitch = pPer / float(GIGA_MACRO_DIM);
        vec2 q = uv * qPitch + warp * 2.5;
        float chunk = hash21_pn(floor(q), vec2(pPer)) - 0.5;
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
        float per = max(floor(pitch * 0.7 * float(GIGA_MACRO_DIM) + 0.5), 1.0);
        float n_chroma = vnoise_pn(uv * (per / float(GIGA_MACRO_DIM)) + vec2(17.3, 31.7), vec2(per));
        float z_chroma = (n_chroma - 0.5) * kNormNoise;
        vec3 ex = z_chroma * chroma_sig * chroma_axis
                - 0.5 * chroma_sig * chroma_sig * chroma_axis * chroma_axis;
        vec3 chroma_mod = exp(clamp(ex, vec3(-10.0), vec3(10.0)));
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
    T = safe_normalize(tOrtho, T);
    B = safe_normalize(cross(nGeom, T), vec3(0.0, 0.0, 1.0));
}

#ifdef GIGA_ALBEDO_ARRAY
void sample_hex_tap(vec2 p, vec2 gx, vec2 gy, float layer, uvec2 cellKey,
                    uint fam, out vec3 alb, out vec3 mapN, out float rough) {
    uint ch = hash_u32(cellKey.x ^ hash_u32(cellKey.y + 0x9e3779b9u));
    vec2 rh = vec2(float(ch & 0xFFFFu), float(ch >> 16u)) * (1.0 / 65536.0);
    mat2 M = mat2(1.0, 0.0, 0.0, 1.0);
    vec2 off = vec2(0.0);
    float toneMod = 1.0;
    float roughMod = 1.0;
    if (fam == kFamPlank) {
        off.x = floor(rh.x * 4.0) * 0.25;
        toneMod = 0.95 + rh.y * 0.10;
        roughMod = 0.95 + float((ch >> 8u) & 255u) * (0.10 / 255.0);
    } else if (fam == kFamRibbed) {
        off.y = floor(rh.y * 4.0) * 0.25;
        toneMod = 0.95 + rh.x * 0.10;
        roughMod = 0.92 + float((ch >> 8u) & 255u) * (0.16 / 255.0);
    } else if (fam == kFamTile || fam == kFamTread) {
        off = floor(rh * 4.0) * 0.25;
        uint ch2 = hash_u32(ch ^ 0x85ebca6bu);
        toneMod = 0.95 + float(ch2 & 255u) * (0.10 / 255.0);
        roughMod = 0.94 + float((ch2 >> 8u) & 255u) * (0.12 / 255.0);
    } else {
        off = rh;
        uint q = hash_u32(ch ^ 0x517cc1b7u) & 7u;
        float sgn = (q & 2u) != 0u ? -1.0 : 1.0;
        float mir = (q & 4u) != 0u ? -1.0 : 1.0;
        M = (q & 1u) != 0u ? mat2(0.0, sgn, -sgn * mir, 0.0)
                           : mat2(sgn, 0.0, 0.0, sgn * mir);
    }
    vec2 uvK = M * p + off;
    vec2 gxK = M * gx;
    vec2 gyK = M * gy;
    alb = textureGrad(uAlbedo, vec3(uvK, layer), gxK, gyK).rgb * toneMod;
    mapN = textureGrad(uNormal, vec3(uvK, layer), gxK, gyK).xyz * 2.0 - 1.0;
    mapN.xy = transpose(M) * mapN.xy;
    rough = textureGrad(uRoughness, vec3(uvK, layer), gxK, gyK).r * roughMod;
}

void sample_plane_pbr(uint t, uint fam, float bumpScale, vec2 uv,
                      vec2 duvX, vec2 duvY, vec3 T, vec3 B, vec3 nGeom,
                      out vec3 texRgb, out vec3 worldN, out float rough) {
    float tile = kTexTile[t];
    float layer = float(t);
    vec2 p = uv * tile;
    vec2 gx = duvX * tile;
    vec2 gy = duvY * tile;

    vec2 h = vec2(uv.x - 0.5 * uv.y, uv.y);
    ivec2 iv = ivec2(floor(h));
    vec2 f = fract(h);
    ivec2 v0, v1, v2;
    vec3 bw;
    if (f.x + f.y < 1.0) {
        v0 = iv;
        v1 = iv + ivec2(1, 0);
        v2 = iv + ivec2(0, 1);
        bw = vec3(1.0 - f.x - f.y, f.x, f.y);
    } else {
        v0 = iv + ivec2(1, 1);
        v1 = iv + ivec2(1, 0);
        v2 = iv + ivec2(0, 1);
        bw = vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x);
    }
    bw = max(bw, vec3(0.0));
    vec3 w = bw * bw;
    bool structured = (fam == kFamTile || fam == kFamTread ||
                       fam == kFamPlank || fam == kFamRibbed);
    if (structured) w *= w;
    float wTotal = max(w.x + w.y + w.z, 1e-5);
    w /= wTotal;

    vec3 accAlb = vec3(0.0);
    vec3 accN = vec3(0.0);
    float accR = 0.0;
    vec3 wUsed = vec3(0.0);
    float wSum = 0.0;

    for (int k = 0; k < 3; ++k) {
        float wk = w[k];
        if (wk <= 0.01) continue;
        ivec2 vk = (k == 0) ? v0 : ((k == 1) ? v1 : v2);
        uvec2 ck = uvec2(uint(2 * vk.x + vk.y) & kTorusMeterMask,
                         uint(vk.y) & kTorusCellMask);
        vec3 ak, nk;
        float rk;
        sample_hex_tap(p, gx, gy, layer, ck, fam, ak, nk, rk);
        accAlb += ak * wk;
        accN += nk * wk;
        accR += rk * wk;
        wUsed[k] = wk;
        wSum += wk;
    }

    float invW = 1.0 / max(wSum, 1e-5);
    texRgb = accAlb * invW;
    vec3 mapN = accN * invW;
    rough = accR * invW;

    vec3 texMean = max(kTexMeanLin[t], vec3(1e-4));
    float wNormSq = dot(wUsed, wUsed) / max(wSum * wSum, 1e-5);
    float invVar = min(inversesqrt(max(wNormSq, 0.25)), 1.5);
    texRgb = max(texMean + (texRgb - texMean) * invVar, texRgb * 0.25);

    float nStr = clamp(0.35 + 2.3 * sqrt(max(bumpScale, 0.0)), 0.35, 1.85);
    mapN.xy *= nStr * min(invVar, 1.35);
    mapN.z = max(mapN.z, 0.25);
    worldN = safe_normalize(T * mapN.x + B * mapN.y + nGeom * mapN.z, nGeom);
}
#endif

MatLook material_look(uint mat, vec3 baseDisplay, vec3 P, vec3 nGeom) {
    uint id = min(mat, kMatSurfaceCount - 1u);
    vec3 nG = safe_normalize(nGeom, vec3(0.0, 0.0, 1.0));
    vec3 aw = abs(nG);
    const float kSubCell = GIGA_CELL_SIZE / float(GIGA_SUB_DIM);
    vec3 dpX = dFdx(P);
    vec3 dpY = dFdy(P);
    float nJumpX = abs(dot(dpX, nG));
    float nJumpY = abs(dot(dpY, nG));
    dpX -= nG * dot(dpX, nG);
    dpY -= nG * dot(dpY, nG);
    float dpX2 = dot(dpX, dpX);
    float dpY2 = dot(dpY, dpY);
    float maxX = (nJumpX > 0.05 && nJumpY <= 0.05)
                     ? min(max(sqrt(dpY2) * 2.0, 0.01), kSubCell)
                     : kSubCell;
    float maxY = (nJumpY > 0.05 && nJumpX <= 0.05)
                     ? min(max(sqrt(dpX2) * 2.0, 0.01), kSubCell)
                     : kSubCell;
    if (dpX2 > maxX * maxX) dpX *= maxX * inversesqrt(dpX2);
    if (dpY2 > maxY * maxY) dpY *= maxY * inversesqrt(dpY2);

    int domAxis = (aw.z >= aw.x && aw.z >= aw.y) ? 2 : (aw.x >= aw.y ? 0 : 1);
    vec2 uv, duvX, duvY;
    vec3 T, B;
    face_frame(domAxis, P, nG, dpX, dpY, uv, duvX, duvY, T, B);

    uint fam = kMatFamily[id];
    vec4 s = kMatSurface[id];

    MatLook o;
    o.n = nG;
    vec3 base = safe_pow3(baseDisplay, kGamma);

#ifdef GIGA_ALBEDO_ARRAY
    uint t = kMatTex[id];
    if (t != kTexNone) {
        vec3 texRgb = vec3(0.0);
        vec3 worldN = vec3(0.0);
        float rough = 0.0;
        bool singlePlane = max(aw.x, max(aw.y, aw.z)) >= 0.985;
        vec3 tw = vec3(0.0);
        if (singlePlane) {
            tw[domAxis] = 1.0;
        } else {
            tw = safe_pow3(aw, 6.0);
            tw /= max(tw.x + tw.y + tw.z, 1e-5);
        }
        float axSum = 0.0;
        for (int ax = 0; ax < 3; ++ax) {
            float wAx = tw[ax];
            if (wAx <= 0.02) continue;
            vec2 pUv = uv, pDx = duvX, pDy = duvY;
            vec3 pT = T, pB = B;
            if (ax != domAxis)
                face_frame(ax, P, nG, dpX, dpY, pUv, pDx, pDy, pT, pB);
            vec3 cA, cN;
            float cR;
            sample_plane_pbr(t, fam, s.w, pUv, pDx, pDy, pT, pB, nG,
                             cA, cN, cR);
            texRgb += cA * wAx;
            worldN += cN * wAx;
            rough += cR * wAx;
            axSum += wAx;
        }
        if (!singlePlane) {
            float invAx = 1.0 / max(axSum, 1e-5);
            texRgb *= invAx;
            rough *= invAx;
            worldN = safe_normalize(worldN, nG);
        }

        float mLo = vnoise3_p(P * 0.25, (kTorusMetersU >> 2u) - 1u) - 0.5;
        float mHi = vnoise3_p(P, kTorusMeterMask) - 0.5;
        float macro = mLo * 0.65 + mHi * 0.35;
        float albMod = 1.0 + macro * 0.30;
        vec3 weatherTint = vec3(1.0 + mLo * 0.05, 1.0 + mLo * 0.02, 1.0 - mLo * 0.05);

        vec3 texMean = max(kTexMeanLin[t], vec3(1e-4));
        o.albedo = clamp(base * (texRgb / texMean) * albMod * weatherTint, vec3(0.0), vec3(1.0));
        o.n = safe_normalize(mix(nG, worldN, clamp(0.90 + mHi * 0.24, 0.72, 1.0)), nG);
        float roughMean = max(textureLod(uRoughness, vec3(0.5, 0.5, float(t)), 16.0).r, 0.05);
        float rAmp = (fam == kFamTread || fam == kFamRibbed || fam == kFamRust) ? 0.28 : 0.16;
        float rMod = 1.0 + (mHi * 0.60 - mLo * 0.40) * rAmp;
        o.roughness = clamp(kMatRoughness[id] * (rough / roughMean) * rMod, 0.05, 0.98);
        return o;
    }
#endif

    float px = max(max(abs(duvX.x) + abs(duvY.x), abs(duvX.y) + abs(duvY.y)), 1e-5);
    float g = grain(uv);
    bool isHorizontal = aw.z > 0.7;
    o.roughness = clamp(kMatRoughness[id] + (g - 0.5) * kRoughGrain, 0.05, 0.98);

    if (s.w > 0.001) {
        float eps = 0.005;
        float hs[3];
        vec2 hOff[3] = vec2[3](vec2(0.0), vec2(eps, 0.0), vec2(0.0, eps));
        for (int k = 0; k < 3; ++k)
            hs[k] = surface_height(fam, uv + hOff[k], P, s.y, g, isHorizontal);
        vec2 grad = vec2(hs[1] - hs[0], hs[2] - hs[0]) / eps;
        vec3 grad_world = -grad.x * T + grad.y * B;
        vec3 tilt = s.w * grad_world;
        float tlSq = dot(tilt, tilt);
        if (tlSq > 0.3364) tilt *= 0.58 * inversesqrt(tlSq);
        o.n = safe_normalize(nG + tilt, nG);
    }
    o.albedo = max(base * surface(id, uv, P, px, g, isHorizontal), vec3(0.0));
    o.albedo = max(apply_chroma(o.albedo, id, uv, s.y), vec3(0.0));
    return o;
}

#endif
