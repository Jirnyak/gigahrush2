#include "sim/physics.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/drag.h"
#include "world/medium.h" // liquid_frac_at — плавучесть из агрегата S16.4
#include "world/world.h"

namespace giga {

namespace {

// Total voxels per axis across the whole world (wraps as a torus).

int floor_div(float v, float s) {
    return static_cast<int>(std::floor(v / s));
}

} // namespace

bool aabb_overlaps_solid(const World& world, vec3 pos, vec3 half) {
    return aabb_overlaps_solid(world.grid(), pos, half);
}

bool aabb_overlaps_solid(const MacroGrid& grid, vec3 pos, vec3 half) {
    // Voxel range the box covers on each axis.
    const int x0 = floor_div(pos.x - half.x, kVoxelSize);
    const int x1 = floor_div(pos.x + half.x, kVoxelSize);
    const int y0 = floor_div(pos.y - half.y, kVoxelSize);
    const int y1 = floor_div(pos.y + half.y, kVoxelSize);
    const int z0 = floor_div(pos.z - half.z, kVoxelSize);
    const int z1 = floor_div(pos.z + half.z, kVoxelSize);

    const int cx0 = floor_div(static_cast<float>(x0), static_cast<float>(kSubDim));
    const int cx1 = floor_div(static_cast<float>(x1), static_cast<float>(kSubDim));
    const int cy0 = floor_div(static_cast<float>(y0), static_cast<float>(kSubDim));
    const int cy1 = floor_div(static_cast<float>(y1), static_cast<float>(kSubDim));
    const int cz0 = floor_div(static_cast<float>(z0), static_cast<float>(kSubDim));
    const int cz1 = floor_div(static_cast<float>(z1), static_cast<float>(kSubDim));

    for (int cz = cz0; cz <= cz1; ++cz) {
        const int mcz = wrap_macro(cz);
        const int sz0 = std::max(0, z0 - cz * kSubDim);
        const int sz1 = std::min(kSubDim - 1, z1 - cz * kSubDim);

        for (int cy = cy0; cy <= cy1; ++cy) {
            const int mcy = wrap_macro(cy);
            const int sy0 = std::max(0, y0 - cy * kSubDim);
            const int sy1 = std::min(kSubDim - 1, y1 - cy * kSubDim);

            for (int cx = cx0; cx <= cx1; ++cx) {
                const int mcx = wrap_macro(cx);
                const SubMask& mask = grid.mask(mcx, mcy, mcz);
                if (mask.empty()) continue;

                const int sx0 = std::max(0, x0 - cx * kSubDim);
                const int sx1 = std::min(kSubDim - 1, x1 - cx * kSubDim);

                const int xSpan = sx1 - sx0 + 1;
                const std::uint64_t rowBits = (xSpan >= kSubDim)
                    ? 0xFFULL
                    : (((1ULL << xSpan) - 1ULL) << sx0);

                std::uint64_t xyMask = 0;
                for (int sy = sy0; sy <= sy1; ++sy) {
                    xyMask |= (rowBits << (sy * kSubDim));
                }

                for (int sz = sz0; sz <= sz1; ++sz) {
                    if (mask.words[sz] & xyMask) return true;
                }
            }
        }
    }
    return false;
}

namespace {

// Плита подошвы — один субвоксель толщиной, шириной в тело, на `layer` слоёв
// ниже подошвы вдоль низа фрейма `d`. Общая для `stand_probe` и
// `support_gap_sub`: «стоит» и «просвет ноль» обязаны быть ОДНИМ вопросом.
bool foot_slab_solid(const MacroGrid& grid, vec3 centre, vec3 half, CellStep d,
                     int layer) {
    const vec3 down{static_cast<float>(d.x), static_cast<float>(d.y),
                    static_cast<float>(d.z)};
    const float along = d.x != 0 ? half.x : d.y != 0 ? half.y : half.z;
    const float thin = kVoxelSize * 0.5f;
    const vec3 slabHalf{d.x != 0 ? thin : half.x, d.y != 0 ? thin : half.y,
                        d.z != 0 ? thin : half.z};
    const vec3 slab = centre + down * (along + thin +
                                       static_cast<float>(layer) * kVoxelSize);
    return aabb_overlaps_solid(grid, slab, slabHalf);
}

bool frame_has_down(CellStep d) { return d.x != 0 || d.y != 0 || d.z != 0; }

} // namespace

StandProbe stand_probe(const World& world, vec3 centre, vec3 half) {
    StandProbe out;
    out.fits = !aabb_overlaps_solid(world, centre, half);
    if (!out.fits) return out;
    const CellStep d = regime_down(world.gravity().regime);
    out.supported =
        !frame_has_down(d) || foot_slab_solid(world.grid(), centre, half, d, 0);
    return out;
}

vec3 stand_centre(const World& world, vec3 foot, vec3 half) {
    const CellStep d = regime_down(world.gravity().regime);
    if (!frame_has_down(d)) return foot;
    const float along = d.x != 0 ? half.x : d.y != 0 ? half.y : half.z;
    const vec3 up{static_cast<float>(-d.x), static_cast<float>(-d.y),
                  static_cast<float>(-d.z)};
    return foot + up * (along + kContactSkin);
}

int support_gap_sub(const MacroGrid& grid, CellStep down, vec3 centre,
                    vec3 half, int maxLayers) {
    if (!frame_has_down(down)) return 0; // падать некуда
    for (int gap = 0; gap <= maxLayers; ++gap)
        if (foot_slab_solid(grid, centre, half, down, gap)) return gap;
    return kNoSupportSub;
}

int support_gap_sub(const World& world, vec3 centre, vec3 half) {
    constexpr int kAxisSub = kMacroDim * kSubDim; // вся ось тора в субвокселях
    return support_gap_sub(world.grid(), regime_down(world.gravity().regime),
                           centre, half, kAxisSub - 1);
}

namespace {

// Move `pos` along one axis by `delta`, backing out of any solid overlap. The
// axis is selected by `comp` (0=x,1=y,2=z). Returns true if a collision on this
// axis stopped the motion (used to zero the matching velocity component).
bool sweep_axis(const World& w, vec3& pos, vec3 half, int comp, float delta) {
    if (delta == 0.0f) return false;
    float* p = (comp == 0) ? &pos.x : (comp == 1) ? &pos.y : &pos.z;
    const float old = *p;
    const float dist = std::fabs(delta);

    // СУБСЭМПЛИРОВАНИЕ (из аудита форка, e462579b): раньше проверялась только
    // конечная точка — быстрый снаряд/рэгдолл проскакивал субвоксельную стену
    // целиком за шаг. Теперь шаг ограничен kVoxelSize: вдоль оси проскочить
    // нечего. Заодно бинарный поиск сужен до [t_prev, t_curr]: старый искал в
    // [0, delta] и мог схлопнуться к ДАЛЬНЕМУ препятствию, пропустив ближнее.
    // (Диагональные углы это не закрывает — оси по-прежнему раздельны; честный
    // slab-sweep — отдельное решение, если угол когда-нибудь стрельнёт.)
    const int numSteps = (dist <= kVoxelSize)
        ? 1
        : std::max(1, static_cast<int>(std::ceil(dist / kVoxelSize)));
    const float stepDelta = delta / static_cast<float>(numSteps);

    for (int step = 1; step <= numSteps; ++step) {
        const float tCurr =
            (step == numSteps) ? delta : (static_cast<float>(step) * stepDelta);
        *p = old + tCurr;
        if (aabb_overlaps_solid(w, pos, half)) {
            // Collided: binary-search back to the last non-overlapping position
            // so the box rests flush against the sub-voxel surface.
            float lo = static_cast<float>(step - 1) * stepDelta, hi = tCurr;
            for (int i = 0; i < 12; ++i) {
                const float mid = 0.5f * (lo + hi);
                *p = old + mid;
                if (aabb_overlaps_solid(w, pos, half)) hi = mid; else lo = mid;
            }
            *p = old + lo;
            return true;
        }
    }
    *p = old + delta;
    return false;
}

float axis_of(const vec3& v, int comp) {
    return comp == 0 ? v.x : comp == 1 ? v.y : v.z;
}

// One sub-voxel atom of smooth step-up, plus the skin that lets the retried
// sweep clear the step's top surface exactly. The manifest's rule: a single
// 0.25 m atom is walkable without a jump; two atoms are a wall.
constexpr float kStepRise = kVoxelSize + kContactSkin;
constexpr float kStepGainEps = 1e-4f;

// Sweep one axis with auto-step. A grounded walker blocked on a non-up axis
// retries the same move lifted one atom, keeps it only if it actually gains
// ground (a real wall gains nothing), then settles flush onto the step top.
// Universal: `upComp/upSign` come from the gravity vector's dominant axis, so
// walkers on regional/inverted gravity step the same way; flyers and
// projectiles never pass `canStep` and keep the plain sweep.
bool sweep_axis_walk(const World& w, vec3& pos, vec3 half, int comp,
                     float delta, bool canStep, int upComp, float upSign) {
    vec3 flush = pos;
    const bool hit = sweep_axis(w, flush, half, comp, delta);
    if (!hit || !canStep || comp == upComp) {
        pos = flush;
        return hit;
    }

    vec3 lifted = pos;
    if (sweep_axis(w, lifted, half, upComp, kStepRise * upSign)) {
        pos = flush; // no headroom above — nothing to step onto
        return true;
    }
    const bool hitLifted = sweep_axis(w, lifted, half, comp, delta);
    const float dir = delta > 0.0f ? 1.0f : -1.0f;
    const float gain =
        (axis_of(lifted, comp) - axis_of(flush, comp)) * dir;
    if (gain <= kStepGainEps) {
        pos = flush; // a real wall, not a one-atom step
        return true;
    }
    // Settle flush onto the step; the landing is this sweep's own clamp.
    sweep_axis(w, lifted, half, upComp, -kStepRise * upSign);
    pos = lifted;
    return hitLifted;
}

// КАСАНИЕ ПО КАСАТЕЛЬНОЙ — вход лазанья по шагу «вверх» (CANON S30): тело
// вплотную к миру хоть одной боковой гранью. Ось «вверх» исключена — опора под
// ногами касанием стены не считается. Зонд — две кожи: свип оставляет тело у
// поверхности ближе одной (бинарный поиск до 1/4096 атома).
bool touching_tangential(const World& w, const vec3& pos, const vec3& half,
                         int upComp) {
    constexpr float kProbe = 2.0f * kContactSkin;
    for (int comp = 0; comp < 3; ++comp) {
        if (comp == upComp) continue;
        for (int side = -1; side <= 1; side += 2) {
            vec3 p = pos;
            float& c = comp == 0 ? p.x : comp == 1 ? p.y : p.z;
            c += static_cast<float>(side) * kProbe;
            if (aabb_overlaps_solid(w, p, half)) return true;
        }
    }
    return false;
}

// ШАГ НОГИ (CANON S30): подъём не выше ОДНОГО атома берут ноги.
// Это тот же рубеж, что держал мгновенную ступеньку («атом проходим без прыжка,
// два — стена»), только теперь подъём на него платит вес, как и любой другой.
constexpr int kStepAtoms = 1;

// ДО КРАЯ (CANON S30): сколько атомов подъёма отделяет тело от края преграды,
// в которую оно ударилось. Спрашивается один раз, на фронте удара: поднимаясь
// прямо вверх атом за атомом, тело не бьётся головой (потолок — края нет) и на
// какой-то высоте k может сделать СВОЙ задуманный ход подшага — это край.
//
// Ход — тот, что тело задумало в этом подшаге: край там, где поднятое тело
// может его сделать. Длина пробы на исход не влияет — тело стоит вплотную, и
// даже целый атом ложится на проступь в атом ровно до следующей подступёнки
// (мутация «целый атом» выживает гейт, и это ответ, а не дыра). Скользящее
// вдоль высокой стены тело края не находит само: в его ходе есть доля В стену.
//
// Дальность — два своих роста вдоль «вверх», и не дальше счёта байта. Ноль —
// края нет.
std::uint8_t ledge_atoms(const World& w, const vec3& pos, const vec3& half,
                         const vec3& up, int upComp, const vec3& move) {
    if (dot(move, move) <= 1e-12f) return 0;
    const float upHalf = axis_of(half, upComp);
    const int reach = std::min(
        255, static_cast<int>(std::ceil(4.0f * upHalf / kVoxelSize)));
    for (int k = 1; k <= reach; ++k) {
        const vec3 lifted = pos + up * (static_cast<float>(k) * kVoxelSize +
                                        kContactSkin);
        if (aabb_overlaps_solid(w, lifted, half)) return 0; // потолок
        if (!aabb_overlaps_solid(w, lifted + move, half))
            return static_cast<std::uint8_t>(k);
    }
    return 0;
}

// ВЫТАЛКИВАНИЕ ИЗ ТВЕРДИ (владелец 2026-12-01/02: «лайтово — если рядом есть
// свободный субвоксель, выталкивать через связность; нету — прям жёстко
// застрял»; «если части тела торчат в пустоте — та же проверка через
// субвоксели, что попадание и дыхание — выталкивает оттуда, где застряло; это
// O(1)»). Тело, чья коробка УЖЕ пересекает твердь (осели обломки, сомкнулась
// материя), иначе стоит намертво: `sweep_axis` с перекрытием на старте
// откатывает любой ход к нулю, по всем осям, и вверх тоже.
//
// ВЫБОРКА — точки САМОГО тела: по одной у каждой из шести граней его коробки
// (на 0.9 полугабарита внутрь), каждая отвечает ОДНИМ атомом — твердь или
// пусто. Коробка, а не поза частей: поза — производная для глаза и в решения
// симуляции не входит ([ecs/components.h] `BodyParts`). Тело выскальзывает на
// ОДИН атом за тик в сторону торчащих в пустоту точек (сумма их сдвигов, по
// главной оси; поровну — «вверх» против тяжести первым), пока не освободится —
// и только если выход наружу в этом направлении не дальше своего габарита;
// все шесть в тверди или выхода рядом нет — застряло по-настоящему. Урона здесь нет: застрявший в
// тверди задыхается законом ДЫХАНИЯ (атом у головы).
static bool atom_solid_at(const MacroGrid& g, const vec3& p) {
    const int cx = static_cast<int>(std::floor(p.x / kCellSize));
    const int cy = static_cast<int>(std::floor(p.y / kCellSize));
    const int cz = static_cast<int>(std::floor(p.z / kCellSize));
    auto sub = [](float v, int c) {
        const int s = static_cast<int>(
            std::floor((v - static_cast<float>(c) * kCellSize) / kVoxelSize));
        return std::clamp(s, 0, kSubDim - 1);
    };
    return g.solid(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz), sub(p.x, cx),
                   sub(p.y, cy), sub(p.z, cz));
}

enum class Unstick : std::uint8_t { Slid, Stuck };
constexpr int kUnstickMaxAtoms = 8;  // выход не дальше 2 м — габарит тела в рост

Unstick unstick_step(const World& w, vec3& pos, const vec3& half,
                     const vec3& up) {
    constexpr float kProbeFrac = 0.9f; // точка — на 0.9 полугабарита от центра
    const MacroGrid& g = w.grid();
    float dir[3] = {0.0f, 0.0f, 0.0f};
    bool anyFree = false;
    for (int axis = 0; axis < 3; ++axis) {
        const float h = axis == 0 ? half.x : axis == 1 ? half.y : half.z;
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            vec3 p = pos;
            const float d = static_cast<float>(sgn) * kProbeFrac * h;
            if (axis == 0) p.x += d; else if (axis == 1) p.y += d; else p.z += d;
            if (atom_solid_at(g, p)) continue;
            anyFree = true;
            dir[axis] += static_cast<float>(sgn);
        }
    }
    if (!anyFree) return Unstick::Stuck;
    // Главная ось суммы; поровну (свободны обе стороны оси) — ось «вверх».
    int best = -1;
    float bestMag = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
        if (std::fabs(dir[axis]) > bestMag) {
            bestMag = std::fabs(dir[axis]);
            best = axis;
        }
    vec3 step{0.0f, 0.0f, 0.0f};
    if (best >= 0) {
        const float sgn = dir[best] > 0.0f ? 1.0f : -1.0f;
        if (best == 0) step.x = sgn; else if (best == 1) step.y = sgn; else step.z = sgn;
    } else {
        step = up;  // свободные точки уравновесились — выходим против тяжести
    }
    // ВЫХОД ОБЯЗАН БЫТЬ РЯДОМ: точка может торчать в тонкий воздушный канал
    // ВНУТРИ стены, куда тело не пролезет, и тогда шаг за шагом оно скользило бы
    // сквозь твердь (поймано тестом сейва: 4.5 м вверх внутри стены). Поэтому
    // тело трогается, только если коробка целиком выходит наружу в этом
    // направлении не дальше СВОЕГО ГАБАРИТА вдоль него: часть торчит в пустоту —
    // вытаскивается, даже если в тверди больше половины (≤ 8 атомов) — иначе
    // застряло и стоит. Проверки коробки — только у застрявших.
    const float hAlong = std::fabs(step.x) * half.x + std::fabs(step.y) * half.y +
                         std::fabs(step.z) * half.z;
    const int reach = std::clamp(
        static_cast<int>(std::ceil(2.0f * hAlong / kVoxelSize)), 1, kUnstickMaxAtoms);
    for (int k = 1; k <= reach; ++k)
        if (!aabb_overlaps_solid(w, pos + step * (static_cast<float>(k) * kVoxelSize),
                                 half)) {
            pos = pos + step * kVoxelSize;  // выскальзывает на атом за тик
            return Unstick::Slid;
        }
    return Unstick::Stuck;
}

} // namespace

void physics_step(Registry& reg, LevelStack& stack, float dt,
                  const PhysicsParams& params) {
    if (dt <= 0.0f) return;
    int steps = std::clamp(
        static_cast<int>(std::ceil(dt / params.maxStep)), 1, params.maxSubsteps);
    float h = dt / static_cast<float>(steps);

    // Excludes anything that integrates its own motion. Projectiles do, and until
    // this exclusion existed they were moved twice per tick — double speed, double
    // gravity, every shot in the game. [components.h SelfIntegrating]
    auto view = reg.view<Transform, Velocity>(entt::exclude<SelfIntegrating>);
    for (int s = 0; s < steps; ++s) {
        for (auto e : view) {
            auto& tr = view.get<Transform>(e);
            auto& vel = view.get<Velocity>(e);
            if (!stack.valid(tr.layer)) continue;
            World& w = stack.layer(tr.layer);

            // Noclip: integrate + wrap, nothing else. No gravity, no jump, no
            // sweep — the body passes through geometry by design (debug console
            // toggles the tag; [components.h NoClip]).
            if (reg.all_of<NoClip>(e)) {
                if (auto* g = reg.try_get<GravityAffected>(e))
                    g->grounded = false;
                tr.pos += vel.v * h;
                tr.pos.x = wrapf(tr.pos.x, kWorldExtent);
                tr.pos.y = wrapf(tr.pos.y, kWorldExtent);
                tr.pos.z = wrapf(tr.pos.z, kWorldExtent);
                continue;
            }

            vec3 half = reg.all_of<AABB>(e) ? reg.get<AABB>(e).half
                                            : vec3{0.4f, 0.4f, 0.4f};

            // ВЫТАЛКИВАНИЕ ИЗ ТВЕРДИ — раз в тик, до хода (закон выше, O(1)).
            if (s == 0 && aabb_overlaps_solid(w, tr.pos, half)) {
                const vec3 gHere = w.gravity().at(tr.pos);
                const float g2 = dot(gHere, gHere);
                const vec3 upHere = g2 > 1e-8f ? gHere * (-1.0f / std::sqrt(g2))
                                               : vec3{0.0f, 0.0f, 1.0f};
                // Пока тело в тверди, ход и падение не копятся: выскальзывает
                // на атом за тик или стоит (застряло), sweep этого тика не нужен.
                (void)unstick_step(w, tr.pos, half, upHere);
                vel.v = vec3{0.0f, 0.0f, 0.0f};
                continue;
            }

            // Gravity + jump (only if the entity opts in).
            vec3 up{0, 0, 1};
            bool hasGravity = false;
            float gMag = 0.0f; // |g| тела — знаменатель веса в законе подъёма
            if (auto* g = reg.try_get<GravityAffected>(e)) {
                vec3 accel = w.gravity().at(tr.pos) * g->scale;
                hasGravity = dot(accel, accel) > 1e-8f;
                if (hasGravity) {
                    up = normalize(accel * -1.0f);
                    gMag = std::sqrt(dot(accel, accel));
                }
                vel.v += accel * h;

                // ПЛАВУЧЕСТЬ + ВЯЗКОСТЬ ВОДЫ (CANON S16.4, инкремент 4):
                // тело читает агрегат СВОЕЙ клетки — вопрос «в чём я»
                // макроскопический (тело 4×4×7 субвокселей само размером с
                // клетку). Один член силы: толчок ПРОТИВ гравитации фрейма,
                // пропорциональный погружённости; никакой оси Z — вектор.
                // kBuoyancy = ρ_воды/ρ_тела = 1000/985 (человек с воздухом в
                // лёгких — слегка положительная плавучесть, как в жизни).
                // kWaterDrag: терминальная скорость погружённого тела ~2 м/с
                // при g 9.8 → линейная вязкость 9.8/2 ≈ 4.9 1/с.
                const float frac = liquid_frac_at(
                    w, macro_index(
                           wrap_macro(static_cast<int>(
                               std::floor(tr.pos.x / kCellSize))),
                           wrap_macro(static_cast<int>(
                               std::floor(tr.pos.y / kCellSize))),
                           wrap_macro(static_cast<int>(
                               std::floor(tr.pos.z / kCellSize)))));
                if (frac > 0.0f) {
                    constexpr float kBuoyancy = 1000.0f / 985.0f;
                    constexpr float kWaterDrag = 4.9f;
                    vel.v = vel.v - accel * (frac * kBuoyancy * h);
                    const float damp = frac * kWaterDrag * h;
                    vel.v = vel.v * (damp < 1.0f ? 1.0f - damp : 0.0f);
                }

                if (auto* j = reg.try_get<Jump>(e)) {
                    if (j->wants_jump && g->grounded) {
                        vel.v += up * j->impulse;
                        g->grounded = false;
                    }
                    j->wants_jump = false;
                }
            }

            // ТРЕНИЕ ВОЗДУХА — универсальный квадратичный закон ([sim/drag.h]),
            // безусловно для всего, что дошло сюда: у ходока на 6 м/с это
            // 0.1 м/с^2 (неощутимо), у падающего в шахте тора тела это кап на
            // ~55 м/с вместо вечного разгона. После гравитации, а не до —
            // тогда неподвижная точка пары «+g*h, затем трение» есть точно
            // v_t = sqrt(g/q), и тест может пинить равенство, а не полосу.
            // Mass — через тот же фолбэк-паттерн, что AABB строкой выше:
            // компонента нет — действует её собственный дефолт (70 кг).
            // Масса живая: тело плюс ноша ([game/encumbrance.h]). Её читают и
            // трение, и вес в законе подъёма ниже.
            const float kg =
                reg.all_of<Mass>(e) ? reg.get<Mass>(e).kg : Mass{}.kg;
            air_drag_step(vel.v, drag_q(half, kg), h);

            // The dominant axis of "up", shared by the auto-step, the climb
            // and the ground check below.
            float ax = std::fabs(up.x), ay = std::fabs(up.y),
                  az = std::fabs(up.z);
            int upComp = (az >= ax && az >= ay) ? 2 : (ay >= ax) ? 1 : 0;
            float upSign = axis_of(up, upComp) >= 0.0f ? 1.0f : -1.0f;

            // ХОД ПРОТИВ ВЕСА (CANON S30) — после гравитации и трения, потому
            // что подъём их ОТМЕНЯЕТ по оси «вверх»: поднимающееся тело не
            // падает и не разгоняется, а поднимается ровно со скоростью закона.
            // Касательная скорость остаётся — она и переносит тело за край.
            //
            // Входа два, и оба — только по замыслу писателя этого тика (`drive`):
            //  * удар по касательной в прошлом подшаге, у которого есть край.
            //    Сила НОГ, если край не выше шага ноги, — при любом ударе: нога
            //    берёт ступень и у тела, идущего к ней наискосок. Иначе сила
            //    ХВАТА, и только при упоре: скольжение вдоль стены лазаньем не
            //    считается;
            //  * шаг нава вверх и касание стены — вис, сила ХВАТА.
            // Скорость = drive · min(1, F/(m·|g|)). Ноль силы — подъёма нет.
            Climb* climb = reg.try_get<Climb>(e);
            bool climbNow = false;
            if (climb != nullptr) {
                if (s == 0) climb->rate = 0.0f;
                float force = 0.0f;
                if (hasGravity && climb->drive > 0.0f) {
                    if (climb->hit && climb->ledge > 0) {
                        if (climb->ledge <= kStepAtoms)
                            force = climb->legs;
                        if (force <= 0.0f && climb->pressed) force = climb->grip;
                    }
                    if (force <= 0.0f && climb->up &&
                        touching_tangential(w, tr.pos, half, upComp))
                        force = climb->grip;
                }
                const float weight = kg * gMag;
                if (force > 0.0f && weight > 0.0f) {
                    const float rate =
                        climb->drive * std::min(1.0f, force / weight);
                    climbNow = true;
                    vel.v = vel.v - up * dot(vel.v, up) + up * rate;
                    climb->rate = rate;
                } else if (climb->rising) {
                    // Подъём кончился — без баллистики: тело перестало
                    // толкаться, и скорость подъёма не уносит его вверх.
                    const float vu = dot(vel.v, up);
                    if (vu > 0.0f) vel.v = vel.v - up * vu;
                }
                climb->rising = climbNow;
            }

            // Whether the entity was moving "downward" (against up) this step,
            // captured before collisions zero the velocity. После лазанья:
            // лезущее тело движется вверх и опорой ничего не считает.
            bool movingDown = dot(vel.v, up) <= 0.0f;

            // Мгновенная ступенька — только у тела БЕЗ закона хода: у тела с
            // `Climb` подъём на атом платит вес, как любой другой (S30 п.3).
            auto* g = reg.try_get<GravityAffected>(e);
            const bool canStep = g && g->grounded && climb == nullptr;

            // Касательный ход, который тело ХОТЕЛО сделать в этом подшаге, —
            // мера упора лазанья ниже (до свипов: удар обнулит скорость).
            const vec3 posBefore = tr.pos;
            const vec3 wishTan = (vel.v - up * dot(vel.v, up)) * h;

            // Integrate + collide, one axis at a time; grounded walkers step
            // over single sub-voxel atoms instead of snagging on them.
            bool hitX = sweep_axis_walk(w, tr.pos, half, 0, vel.v.x * h,
                                        canStep, upComp, upSign);
            bool hitY = sweep_axis_walk(w, tr.pos, half, 1, vel.v.y * h,
                                        canStep, upComp, upSign);
            bool hitZ = sweep_axis_walk(w, tr.pos, half, 2, vel.v.z * h,
                                        canStep, upComp, upSign);
            // Impact report BEFORE zeroing: the killed velocity is the impact
            // speed the game layer's universal law (E = m*v^2/2 over Mass)
            // consumes. 4 m/s floor keeps ordinary walking/jump landings from
            // churning components (a jump lands at ~5 m/s and the damage law
            // has its own free band on top).
            {
                const float kx = hitX ? vel.v.x : 0.0f;
                const float ky = hitY ? vel.v.y : 0.0f;
                const float kz = hitZ ? vel.v.z : 0.0f;
                const float killed = std::sqrt(kx * kx + ky * ky + kz * kz);
                if (killed > 4.0f) {
                    Impact& im = reg.get_or_emplace<Impact>(e);
                    if (killed > im.speed) im.speed = killed;
                }
            }
            if (hitX) vel.v.x = 0.0f;
            if (hitY) vel.v.y = 0.0f;
            if (hitZ) vel.v.z = 0.0f;

            // УДАР ПО КАСАТЕЛЬНОЙ — вход подъёма СЛЕДУЮЩЕГО подшага. Замысел
            // гаснет после последнего подшага тика — писатель ставит его заново.
            //
            // УПОР — когда мир СЪЕЛ ход, а не когда тело задело стену: идущее
            // вдоль стены тело бьёт её одной осью и скользит другой. Упор ⟺
            // удар И сделано меньше половины задуманного касательного хода.
            // Половина — граница, на которой скользящее под 45° тело
            // (cos 45° ≈ 0.71 хода) ещё идёт, а упёршееся почти в лоб — лезет.
            if (climb != nullptr) {
                const bool tx = upComp != 0 && hitX;
                const bool ty = upComp != 1 && hitY;
                const bool tz = upComp != 2 && hitZ;
                const bool tanHit = tx || ty || tz;
                const vec3 moved{wrap_delta_f(posBefore.x, tr.pos.x, kWorldExtent),
                                 wrap_delta_f(posBefore.y, tr.pos.y, kWorldExtent),
                                 wrap_delta_f(posBefore.z, tr.pos.z, kWorldExtent)};
                const vec3 movedTan = moved - up * dot(moved, up);
                const bool wasHit = climb->hit;
                climb->hit = tanHit;
                climb->pressed = tanHit && dot(movedTan, movedTan) <
                                               0.25f * dot(wishTan, wishTan);
                // Край меряется на ФРОНТЕ удара и держится, пока удар длится:
                // поднимающееся тело его не перемеряет.
                if (!tanHit)
                    climb->ledge = 0;
                else if (!wasHit)
                    climb->ledge =
                        ledge_atoms(w, tr.pos, half, up, upComp, wishTan);
                if (s == steps - 1) {
                    climb->drive = 0.0f;
                    climb->up = false;
                }
            }

            // Ground check: a collision on the axis most aligned with "up",
            // while descending under active gravity, means we stand on solid.
            if (g) {
                bool upAxisHit = upComp == 2 ? hitZ : upComp == 1 ? hitY : hitX;
                g->grounded = hasGravity && upAxisHit && movingDown;
            }

            // Toroidal world: wrap the entity's position back into [0, extent)
            // on every axis. This is what makes the torus real for the *agent*,
            // not just for collision queries — walk or fall off any face and
            // you seamlessly re-enter from the opposite one (top<->bottom,
            // left<->right, front<->back). Isotropy by construction.
            tr.pos.x = wrapf(tr.pos.x, kWorldExtent);
            tr.pos.y = wrapf(tr.pos.y, kWorldExtent);
            tr.pos.z = wrapf(tr.pos.z, kWorldExtent);

            // Косметика качения (ω=n×v/r на DynamicBodyTag) и интеграция
            // AngularVelocity УМЕРЛИ (рагдолл-эпик, инкремент 6, 2026-08-21):
            // сорванные пропы, трупы и стендовые тела несут RigidBody +
            // SelfIntegrating и живут в rigid_body_step (src/sim/rigid.cpp) —
            // качение там ВОЗНИКАЕТ из трения через точку контакта, а не
            // подкручивается по латеральной скорости. physics_step остался
            // тем, чем был всегда: свепт-AABB агентов (ходьба игрока и NPC).
        }
    }
}


} // namespace giga
