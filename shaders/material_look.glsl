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
vec2 rot90(vec2 a, uint q) {
    if (q == 1u) return vec2(-a.y, a.x);
    if (q == 2u) return -a;
    if (q == 3u) return vec2(a.y, -a.x);
    return a;
}

void sample_hex_tap(vec2 p, vec2 gx, vec2 gy, float layer, vec2 cellId,
                    uint fam, out vec3 alb, out vec3 mapN, out float rough) {
    vec2 uvK;
    vec2 gxK;
    vec2 gyK;
    if (fam == kFamPlank) {
        float sx = hash21(cellId + vec2(13.7, 41.3)) < 0.5 ? 1.0 : -1.0;
        float ox = hash21(cellId);
        uvK = vec2(sx * p.x + ox, p.y);
        gxK = vec2(sx * gx.x, gx.y);
        gyK = vec2(sx * gy.x, gy.y);
        alb = textureGrad(uAlbedo, vec3(uvK, layer), gxK, gyK).rgb;
        mapN = textureGrad(uNormal, vec3(uvK, layer), gxK, gyK).xyz * 2.0 - 1.0;
        mapN.x *= sx;
        rough = textureGrad(uRoughness, vec3(uvK, layer), gxK, gyK).r;
    } else if (fam == kFamRibbed) {
        float sy = hash21(cellId + vec2(13.7, 41.3)) < 0.5 ? 1.0 : -1.0;
        float oy = hash21(cellId);
        uvK = vec2(p.x, sy * p.y + oy);
        gxK = vec2(gx.x, sy * gx.y);
        gyK = vec2(gy.x, sy * gy.y);
        alb = textureGrad(uAlbedo, vec3(uvK, layer), gxK, gyK).rgb;
        mapN = textureGrad(uNormal, vec3(uvK, layer), gxK, gyK).xyz * 2.0 - 1.0;
        mapN.y *= sy;
        rough = textureGrad(uRoughness, vec3(uvK, layer), gxK, gyK).r;
    } else if (fam == kFamTile || fam == kFamTread) {
        vec2 rh = hash22(cellId + vec2(17.3, 53.9));
        vec2 sg = vec2(rh.x < 0.5 ? 1.0 : -1.0, rh.y < 0.5 ? 1.0 : -1.0);
        uvK = p * sg;
        gxK = gx * sg;
        gyK = gy * sg;
        alb = textureGrad(uAlbedo, vec3(uvK, layer), gxK, gyK).rgb;
        mapN = textureGrad(uNormal, vec3(uvK, layer), gxK, gyK).xyz * 2.0 - 1.0;
        mapN.xy *= sg;
        rough = textureGrad(uRoughness, vec3(uvK, layer), gxK, gyK).r;
    } else {
        vec2 off = hash22(cellId);
        uint q = uint(floor(hash21(cellId + vec2(37.1, 91.7)) * 4.0)) & 3u;
        uvK = rot90(p, q) + off;
        gxK = rot90(gx, q);
        gyK = rot90(gy, q);
        alb = textureGrad(uAlbedo, vec3(uvK, layer), gxK, gyK).rgb;
        mapN = textureGrad(uNormal, vec3(uvK, layer), gxK, gyK).xyz * 2.0 - 1.0;
        mapN.xy = rot90(mapN.xy, q);
        rough = textureGrad(uRoughness, vec3(uvK, layer), gxK, gyK).r;
    }
}

void sample_plane_pbr(uint t, uint fam, float bumpScale, vec2 uv,
                      vec2 duvX, vec2 duvY, vec3 T, vec3 B, vec3 nGeom,
                      out vec3 texRgb, out vec3 worldN, out float rough) {
    float tile = kTexTile[t];
    float layer = float(t);
    vec2 p = uv * tile;
    vec2 gx = duvX * tile;
    vec2 gy = duvY * tile;

    const mat2 kToHex = mat2(1.0, 0.0, -0.57735027, 1.15470054);
    vec2 h = kToHex * (p * 1.15);
    vec2 i = floor(h);
    vec2 f = fract(h);
    vec2 v0, v1, v2;
    vec3 bw;
    if (f.x + f.y < 1.0) {
        v0 = i;
        v1 = i + vec2(1.0, 0.0);
        v2 = i + vec2(0.0, 1.0);
        bw = vec3(1.0 - f.x - f.y, f.x, f.y);
    } else {
        v0 = i + vec2(1.0, 1.0);
        v1 = i + vec2(1.0, 0.0);
        v2 = i + vec2(0.0, 1.0);
        bw = vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x);
    }
    bw = max(bw, vec3(0.0));
    vec3 w = bw * bw;
    w *= w;
    float wTotal = max(w.x + w.y + w.z, 1e-5);
    w /= wTotal;

    vec3 accAlb = vec3(0.0);
    vec3 accN = vec3(0.0);
    float accR = 0.0;
    vec3 wUsed = vec3(0.0);
    float wSum = 0.0;

    if (w.x > 0.004) {
        vec3 a0, n0;
        float r0;
        sample_hex_tap(p, gx, gy, layer, v0, fam, a0, n0, r0);
        accAlb += a0 * w.x;
        accN += n0 * w.x;
        accR += r0 * w.x;
        wUsed.x = w.x;
        wSum += w.x;
    }
    if (w.y > 0.004) {
        vec3 a1, n1;
        float r1;
        sample_hex_tap(p, gx, gy, layer, v1, fam, a1, n1, r1);
        accAlb += a1 * w.y;
        accN += n1 * w.y;
        accR += r1 * w.y;
        wUsed.y = w.y;
        wSum += w.y;
    }
    if (w.z > 0.004) {
        vec3 a2, n2;
        float r2;
        sample_hex_tap(p, gx, gy, layer, v2, fam, a2, n2, r2);
        accAlb += a2 * w.z;
        accN += n2 * w.z;
        accR += r2 * w.z;
        wUsed.z = w.z;
        wSum += w.z;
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
    vec3 dpX = dFdx(P);
    vec3 dpY = dFdy(P);

    int domAxis = (aw.z >= aw.x && aw.z >= aw.y) ? 2 : (aw.x >= aw.y ? 0 : 1);
    vec2 uv, duvX, duvY;
    vec3 T, B;
    face_frame(domAxis, P, nG, dpX, dpY, uv, duvX, duvY, T, B);

    float px = max(max(abs(duvX.x) + abs(duvY.x), abs(duvX.y) + abs(duvY.y)), 1e-5);
    float g = grain(uv);
    bool isHorizontal = aw.z > 0.7;
    uint fam = kMatFamily[id];
    vec4 s = kMatSurface[id];

    MatLook o;
    o.n = nG;
    o.roughness = clamp(kMatRoughness[id] + (g - 0.5) * kRoughGrain, 0.05, 0.98);
    vec3 base = safe_pow3(baseDisplay, kGamma);

#ifdef GIGA_ALBEDO_ARRAY
    uint t = kMatTex[id];
    if (t != kTexNone) {
        vec3 texRgb = vec3(0.0);
        vec3 worldN = vec3(0.0);
        float rough = 0.0;

        if (max(aw.x, max(aw.y, aw.z)) >= 0.985) {
            sample_plane_pbr(t, fam, s.w, uv, duvX, duvY, T, B, nG,
                             texRgb, worldN, rough);
        } else {
            vec3 tw = safe_pow3(aw, 6.0);
            tw /= max(tw.x + tw.y + tw.z, 1e-5);
            float axSum = 0.0;
            for (int ax = 0; ax < 3; ++ax) {
                float wAx = tw[ax];
                if (wAx <= 0.02) continue;
                vec2 pUv, pDx, pDy;
                vec3 pT, pB;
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
            float invAx = 1.0 / max(axSum, 1e-5);
            texRgb *= invAx;
            rough *= invAx;
            worldN = safe_normalize(worldN, nG);
        }

        vec3 texMean = max(kTexMeanLin[t], vec3(1e-4));
        o.albedo = clamp(base * (texRgb / texMean), vec3(0.0), vec3(1.0));
        o.n = worldN;
        float roughMean = max(textureLod(uRoughness, vec3(0.5, 0.5, float(t)), 16.0).r, 0.05);
        o.roughness = clamp(kMatRoughness[id] * (rough / roughMean), 0.05, 0.98);
        return o;
    }
#endif

    if (s.w > 0.001) {
        float eps = 0.005;
        float h0 = surface_height(fam, uv, P, s.y, g, isHorizontal);
        float hu = surface_height(fam, uv + vec2(eps, 0.0), P, s.y, g, isHorizontal);
        float hv = surface_height(fam, uv + vec2(0.0, eps), P, s.y, g, isHorizontal);
        vec2 grad = vec2(hu - h0, hv - h0) / eps;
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
