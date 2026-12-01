#version 450
#extension GL_GOOGLE_include_directive : require
// prop.frag — ЕДИНСТВЕННАЯ фрагментная стадия прохода мешей: оба набора
// PropPass (статика — пропы и антураж, динамика — тела и сорванные пропы,
// [render/prop_pass.h] MeshSet) шейдятся здесь. Шаг 2в «Одной системы мешей»
// ([markoaudit/plans/bodies.md], решение владельца 2026-12-01: «один вид всех
// мешей — как мир»): поверхность материала (шершавость, бамп, эмиссив) — своя,
// спекуляр, ambient, туман с дрожью самосбора и тонмап ACES — общие с миром
// (raymarch.frag) функциями surface_lib.glsl / volumetric_fog.glsl. До шага у
// тел был свой cube.frag (ACES), у пропов — sRGB без тонмапа: сорванный проп
// менял тон, переезжая из статики в динамику. У материала 0 (тела) поверхность
// тождественна единице, бампа нет, эмиссива нет.

layout(location = 0) in vec3  vNormal;
layout(location = 1) in vec3  vColor;
layout(location = 2) in vec3  vWorldPos;
layout(location = 3) in float vAo;
layout(location = 4) flat in uint vMat;
layout(location = 5) flat in float vEmissive;
layout(location = 6) flat in uint  vFlags;
layout(location = 7) flat in float vAnimPhase;
layout(location = 8) in vec2  vUv;   // атлас части модели (И5в)
layout(location = 9) flat in uint vSeed; // вид: зерно палитры (id записи)
layout(location = 10) flat in uint vLook; // вид: слой атласа | фракция | возраст

#include "material_surface.glsl"
#include "surface_lib.glsl" // общие шум/ambient/spec (дедуп К5)

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"
#include "flicker.glsl" // единое мерцание: та же функция, что у света (CPU)
#include "body_look.glsl"    // авторские цвета слотов слоёв атласа (кодоген)
#include "look_palette.glsl" // наборы и гаммы палитры вида (кодоген)

// ВИД ТЕЛА (И5в+г, CANON S28.8): атлас нарядов и причёсок, маска слотов в A
// ([render/body_atlas.h]). Сет 3.
layout(set = 3, binding = 0) uniform sampler2DArray uBodyAtlas;

// Настоящие тени: теневой сет вокселного зеркала через ОБЩИЙ с cube-пассом
// pipeline layout (set 2) — пропсы принимают тени мира. [ddalight.md]
#define GIGA_SHADOW_SET 2
#include "shadow_march.glsl"

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus; // w = uTime (seconds)
} pc;

layout(location = 0) out vec4 outColor;

const float kGamma = 2.2;

const uint kFamGeneric = 0u;
const uint kFamPlaster = 1u;
const uint kFamPlank   = 2u;
const uint kFamTile    = 3u;
const uint kFamRibbed  = 4u;
const uint kFamTread   = 5u;
const uint kFamRust    = 6u;
const uint kFamRubble  = 7u;
const uint kFamSmooth  = 8u;

const float kNormGrain = 6.413;
const float kNormMask  = 2.293;
const float kMeanMask  = 0.4497;
const float kNormRib   = 1.4145;

float surface(uint id, vec2 uv, vec3 aw, float px, float g) {
    uint fam   = kMatFamily[min(id, kMatSurfaceCount - 1u)];
    float amp  = kMatSurface[min(id, kMatSurfaceCount - 1u)].x;
    float pitch= kMatSurface[min(id, kMatSurfaceCount - 1u)].y;

    if (fam == kFamSmooth || id >= 3u) {
        float n = (g - 0.5) * kNormGrain;
        return mottle(amp * 0.5, n);
    }
    if (fam == kFamRibbed) {
        float freq = pitch;
        float rib  = cos(uv.x * freq * 6.2831853) * resolved(px, freq);
        float z    = rib * kNormRib;
        return mottle(amp, z);
    }
    if (fam == kFamRust) {
        float lo = vnoise(uv * pitch);
        float hi = vnoise(uv * pitch * 2.85);
        float raw = lo * 0.65 + hi * 0.35;
        float mask = smoothstep(0.42, 0.62, raw);
        float z = (mask - kMeanMask) * kNormMask;
        return mottle(amp, z);
    }
    float n = (g - 0.5) * kNormGrain;
    return mottle(amp, n);
}

// Derivative Normal Perturbation & Bump Mapping
vec3 construct_perturbed_normal(vec3 n_geom, uint mat_id, vec2 uv, vec3 aw, float px, float g_center) {
    uint mid = min(mat_id, kMatSurfaceCount - 1u);
    float bumpScale = kMatSurface[mid].w;

    if (bumpScale < 0.001) {
        return n_geom;
    }

    vec3 up = abs(n_geom.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, n_geom));
    vec3 B = cross(n_geom, T);

    const float eps = 0.002;
    // Grain's finest octave (~2 cm period) is far below the 4 mm tap spacing:
    // differencing across it decorrelates the shading normal from geometry
    // (58 deg median tilt — single-pixel specular sparks). Hold grain constant
    // across the taps so that octave cancels, exactly as the world pass's
    // compute_grad_uv already does.
    float g0 = grain(uv);
    float s_right = surface(mat_id, uv + vec2(eps, 0.0), aw, px, g0);
    float s_left  = surface(mat_id, uv - vec2(eps, 0.0), aw, px, g0);
    float s_top   = surface(mat_id, uv + vec2(0.0, eps), aw, px, g0);
    float s_bot   = surface(mat_id, uv - vec2(0.0, eps), aw, px, g0);

    float dSdu = (s_right - s_left) / (2.0 * eps);
    float dSdv = (s_top - s_bot)   / (2.0 * eps);

    // Residual step discontinuities (floor/fract families in surface()) still
    // divide by 0.004; cap the tilt so no tap can flip the normal past ~30 deg.
    vec3 tilt = bumpScale * (dSdu * T + dSdv * B);
    float tl = length(tilt);
    if (tl > 0.58) tilt *= 0.58 / tl;
    vec3 n_perturbed = n_geom - tilt;
    return normalize(n_perturbed);
}

// Material-Driven Roughness & Specular Variation
float compute_prop_roughness(uint mat_id, float g_noise) {
    uint mid = min(mat_id, kMatSurfaceCount - 1u);
    uint fam = kMatFamily[mid];
    float sigma = kMatSurface[mid].x;

    float baseRoughness = 0.50;
    // Порог `|| mat_id >= 3u` ВЫРЕЗАН (аудит 2026-08-25, К1-3): остаток
    // таблицы из четырёх материалов — он перехватывал ВСЕ материалы с
    // id >= 3, и три семейства ниже были недостижимы (трубы/ржавчина/рубл
    // считались формулой гладкой поверхности).
    if (fam == kFamSmooth) {
        baseRoughness = 0.22 + sigma * 1.5;
    } else if (fam == kFamRibbed) {
        baseRoughness = 0.42 + sigma;
    } else if (fam == kFamRust || fam == kFamRubble) {
        baseRoughness = 0.82 + sigma * 0.3;
    } else if (fam == kFamPlaster || fam == kFamPlank) {
        baseRoughness = 0.65;
    }

    float microVariation = (g_noise - 0.5) * 0.18;
    return clamp(baseRoughness + microVariation, 0.05, 0.98);
}

// Emissive носителя: профиль мерцания — из ЕГО СТРОКИ props.csv (биты 0..2
// vFlags), формула — та же единая функция, что красит ЕГО СВЕТ на CPU
// ([game/flicker.h]): плафон и свет пульсируют синхронно по построению.
// Бывший зоопарк Case A-D с ветками по mat_id и порогам baseEmissive умер —
// семантика через магические диапазоны числа против законов проекта.
// CRT (профиль 4) — не мерцание, а поверхностная анимация экрана: скан-линии
// и осциллограф, взвинчиваемые самосбором.
float compute_animated_emissive(float baseEmissive, uint flickerProfile, vec3 worldPos, float phaseRad, float timeSec, float samosborPulse) {
    if (baseEmissive < 0.001) return 0.0;

    if (flickerProfile == 4u) { // crt: анимация ЭКРАНА
        float scanline = sin(vWorldPos.y * 120.0 + timeSec * 15.0) * 0.20 + 0.80;
        float staticNoise = flicker_hash11(floor(vWorldPos.y * 80.0) + floor(timeSec * 35.0 + phaseRad)) * 0.25;
        float oscWave = exp(-180.0 * pow(fract(vWorldPos.x * 2.0) - (0.5 + 0.3 * sin(vWorldPos.z * 10.0 + timeSec * 6.0)), 2.0));
        staticNoise *= (1.0 + samosborPulse * 4.5);
        oscWave *= (1.0 + samosborPulse * 3.0 * (0.5 + 0.5 * sin(timeSec * 40.0)));
        return baseEmissive * (scanline + staticNoise + oscWave * 2.5);
    }

    return baseEmissive * flicker_factor(flickerProfile, worldPos, timeSec);
}

// ---- ВИД ТЕЛА: палитра — чистая функция записи, считается здесь ----------
// Эталон — palette_of генератора моделей (assets/models/src/build_models.py);
// данные — data/palette_sets.csv и data/faction_gamut.csv. Хеш — hash01(a, b,
// 0, 4242) генератора, бит-в-бит в uint32 (тот же у игры, look_hash01).
float look_hash01(uint seed, uint salt) {
    uint h = (seed * 73856093u) ^ (salt * 19349663u) ^ (4242u * 2654435761u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h = h ^ (h >> 16);
    return float(h & 0xFFFFu) / 65535.0;
}

vec3 look_hsv(float h, float s, float v) { // colorsys.hsv_to_rgb
    vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0,
                   0.0, 1.0);
    return v * mix(vec3(1.0), k, s);
}

// Слоты: 1 кожа, 2 волосы, 3 верх, 4 низ, 5 обувь, 6 акцент, 7 глаза,
// 8 головной убор (SLOTS генератора).
vec3 look_palette(uint slot, uint seed, uint faction, float age) {
    if (slot == 1u) {
        float t = clamp(pow(look_hash01(seed, 20u), 2.6), 0.0, 1.0) *
                  float(kSkinRampCount - 1u);
        uint i = min(uint(t), kSkinRampCount - 2u);
        return mix(kSkinRamp[i], kSkinRamp[i + 1u], t - float(i));
    }
    if (slot == 2u) {
        vec3 hc = kHairSet[uint(look_hash01(seed, 21u) * float(kHairSetCount)) %
                           kHairSetCount];
        float g = age < 16.0 ? 0.0
                             : clamp((age - 30.0) / 40.0, 0.0, 1.0) *
                                   (0.4 + 0.6 * look_hash01(seed, 22u));
        return mix(hc, kGreyHair, g);
    }
    if (slot == 7u)
        return kEyeSet[uint(look_hash01(seed, 23u) * float(kEyeSetCount)) %
                       kEyeSetCount];
    uint k = slot == 8u ? 4u : slot - 3u; // верх, низ, обувь, акцент, убор
    uint idx = min(faction, kGamutFactions - 1u) * 5u + k;
    vec4 hs = kGamutHueSat[idx];
    vec2 vv = kGamutValue[idx];
    float rh = look_hash01(seed, 30u + k);
    float h = hs.x < 0.0 ? rh : mix(hs.x, hs.y, rh);
    return look_hsv(h, mix(hs.z, hs.w, look_hash01(seed, 40u + k)),
                    mix(vv.x, vv.y, look_hash01(seed, 50u + k)));
}

// Перекраска слоя (recolour генератора, дисплейное пространство):
//     rgb = pal[slot] * luma(атлас) / luma(def[слой][слот]); слот 0 — как есть.
vec3 look_albedo(uint layer) {
    vec4 t = texture(uBodyAtlas, vec3(vUv, float(layer - 1u)));
    uint slot = uint(t.a * 255.0 + 0.5) / 16u;
    if (slot == 0u || slot > 8u) return t.rgb;
    const vec3 kLuma = vec3(0.299, 0.587, 0.114);
    vec3 pal = look_palette(slot, vSeed, (vLook >> 16) & 0xFFu,
                            float(vLook >> 24));
    float ratio = dot(t.rgb, kLuma) /
                  max(dot(kAtlasDef[layer * 9u + slot], kLuma), 1e-3);
    return clamp(pal * ratio, 0.0, 1.0);
}

void main() {
    vec3 n_geom = normalize(vNormal);

    // Triplanar UV from world position
    vec3 aw = abs(n_geom);
    vec2 uv = aw.z > 0.5 ? vWorldPos.xy
            : (aw.x > 0.5 ? vWorldPos.yz : vWorldPos.xz);
    uv /= 2.0;

    float g  = grain(uv);
    float px = max(fwidth(uv.x), fwidth(uv.y));
    uint  mid = min(vMat, kMatSurfaceCount - 1u);

    // Apply procedural derivative normal perturbation
    vec3 n_shading = construct_perturbed_normal(n_geom, vMat, uv, aw, px, g);

    // Procedural albedo
    vec3 albedo;
    uint lookLayer = vLook & 0xFFFFu;
    if (lookLayer != 0u && lookLayer <= kBodyAtlasLayers) {
        albedo = pow(look_albedo(lookLayer), vec3(kGamma)); // вид тела (И5в+г)
    } else {
        albedo = pow(vColor, vec3(kGamma));
        albedo *= surface(vMat, uv, aw, px, g);
    }

    // Lighting vectors
    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float d = length(toCam);
    vec3 V = toCam / max(d, 1e-4);

    // Calibrated material roughness & Blinn-Phong specular
    float roughness = compute_prop_roughness(vMat, g);
    // Вывод спекуляра — та же формула, что у мира и тел (spec_terms). Здесь
    // жила своя копия с вдвое большей интенсивностью (0.5 против 0.25 мира) —
    // дрейф копии, не решение; снят шагом 2в.
    float specPow, specIntensity;
    spec_terms(roughness, specPow, specIntensity);

    // Прямой свет — ЕДИНЫЙ цикл по light grid: лампы этажа, фонарик в руке (свет
    // сетки), мобы, трассеры, конусы. [volumetric_fog.glsl]
    vec3 directDiffuse, directSpec;
    surface_light(vWorldPos, n_shading, V, specPow, specIntensity, pc.torus.x,
                  d, pc.fog.x, directDiffuse, directSpec);

    float spec = 0.0;
    // Солнечный спекуляр и fill ВЫРЕЗАНЫ 2026-08-25 — солнца нет (S15).
    // Анизотропный блик «для труб и металла» ВЫРЕЗАН (аудит 2026-08-25,
    // К1-3): ветка держалась за id 3/4 СТАРОЙ таблицы материалов — после
    // роста до 38 строк это ВОДА и бежевая плита; настоящие трубы
    // (pipe_metal=19) блика не имели давно. Вернётся data-driven колонкой
    // materials.csv, если нужен по вкусу владельца.


    // ЕДИНАЯ шкала ambient (К5, аудит 2026-08-25): прежние числа были в
    // 4 РАЗА ярче стен без строки обоснования — дрейф копии, не решение.
    // Пропы теперь живут в той же полусфере, что мир и тела.
    vec3 amb = hemi_ambient(n_shading, pc.fog.w);

    float ao = kAoFloor + (1.0 - kAoFloor) * vAo;
    float aoDirect = mix(1.0, ao, pc.torus.y);

    vec3 lit = albedo * (amb * ao + directDiffuse * aoDirect) + (directSpec + vec3(spec)) * aoDirect;

    float timeSec = pc.torus.w;
    // torus.z IS the pulse: the CPU computes it every frame (main.cpp
    // `push.torus = {kWorldExtent, kAoDirect, samosborPulse, time}`) and 0 is
    // a legal value, not "unset". The old `> 0.0 ? : ` fallback re-derived the
    // pulse from pc.fog.x against a hand-computed 76.8 where the CPU passes
    // 64, so every prop pulsed at ~0.25 with no samosbor active — the bug
    // cube.frag already had fixed ([problems.md] §20) and this file did not.
    float samosborPulse = clamp(pc.torus.z, 0.0, 1.0);

    // Volumetric fog raymarching with world-aligned light grid & Samosbor pulse
    float fogT = march_volumetric_fog(
        pc.camPos.xyz,
        normalize(vWorldPos - pc.camPos.xyz),
        min(d, pc.fog.y),
        gl_FragCoord.xy,
        samosborPulse
    );
    lit = lit * fogT;

    // Emissive term with time-based animation and Samosbor pulse scaling
    float animEmissive = compute_animated_emissive(vEmissive, vFlags & 7u, vWorldPos, vAnimPhase, timeSec, samosborPulse);

    if (animEmissive > 0.001) {
        vec3 emitCol = pow(vColor, vec3(kGamma));
        lit += emitCol * animEmissive;
    }

    float fog = distance_fog(d, pc.fog.x, pc.fog.y);
    fog = samosbor_fog_flicker(fog, samosborPulse, timeSec, vWorldPos);

    lit = mix(lit, vec3(0.0), fog);

    // Тонмап и кодирование — как у мира (дизеринг после кодирования снят:
    // у мира его нет, вид один).
    vec3 srgb = pow(aces_filmic(lit), vec3(1.0 / kGamma));
    outColor = vec4(srgb, 1.0);
}
