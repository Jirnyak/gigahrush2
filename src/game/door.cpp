#include "game/door.h"

#include <cmath>
#include <cstdio>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/fast_travel.h"
#include "game/light_table.h"
#include "game/noise.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/surface.h"
#include "world/world.h"

namespace giga::game {

namespace {

static_assert(kFastHubsPerFloor == 4,
              "Doors::lift[4] must match kFastHubsPerFloor");

bool finite_vec3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

void cell_coords(std::uint32_t ci, int& x, int& y, int& z) {
    x = static_cast<int>(ci % kMacroDim);
    y = static_cast<int>((ci / kMacroDim) % kMacroDim);
    z = static_cast<int>(ci / (kMacroDim * kMacroDim));
}

MaskGroup column_group(std::uint8_t cx, std::uint8_t cy, std::uint8_t cz,
                       std::uint8_t h, CellType mat, const SubMask& leaf) {
    MaskGroup g;
    g.mat = mat;
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int clampedH =
        static_cast<int>(h) > kMacroDim ? kMacroDim : static_cast<int>(h);
    for (int z = cz; z < cz + clampedH; ++z)
        g.cells.push_back(MaskCell{
            static_cast<std::uint32_t>(
                macro_index(wx, wy, wrap_macro(z))),
            leaf});
    g.atoms = static_cast<std::uint32_t>(leaf.count()) *
              static_cast<std::uint32_t>(g.cells.size());
    g.centre = wrap_pos(
        vec3{(static_cast<float>(wx) + 0.5f) * kCellSize,
             (static_cast<float>(wy) + 0.5f) * kCellSize,
             (static_cast<float>(cz) + static_cast<float>(clampedH) * 0.5f) *
                 kCellSize},
        kWorldExtent);
    return g;
}

bool body_in_portal(const MaskGroup& g, const Registry& reg, LayerId layer) {
    auto view = reg.view<const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || !finite_vec3(tr.pos)) continue;
        const vec3 half = view.get<const AABB>(e).half;
        if (!finite_vec3(half)) continue;
        const float p[3] = {tr.pos.x, tr.pos.y, tr.pos.z};
        const float h[3] = {half.x > 0.0f ? half.x : 0.0f,
                            half.y > 0.0f ? half.y : 0.0f,
                            half.z > 0.0f ? half.z : 0.0f};
        for (std::size_t i = 0; i < g.pocket.size(); ++i) {
            const MaskCell& mc = g.cells[i];
            if (mc.ci >= kMacroCells || g.pocket[i].empty()) continue;
            int c[3] = {0, 0, 0};
            cell_coords(mc.ci, c[0], c[1], c[2]);
            int s0[3] = {0, 0, 0}, s1[3] = {0, 0, 0};
            bool apart = false;
            for (int a = 0; a < 3 && !apart; ++a) {
                // Центр тела относительно НИЗА клетки, ближайшим образом.
                const float mid =
                    (static_cast<float>(c[a]) + 0.5f) * kCellSize;
                const float r =
                    wrap_delta_f(mid, p[a], kWorldExtent) + 0.5f * kCellSize;
                const int lo = static_cast<int>(
                    std::floor((r - h[a]) / kVoxelSize));
                const int hi = static_cast<int>(
                                   std::ceil((r + h[a]) / kVoxelSize)) - 1;
                s0[a] = lo < 0 ? 0 : lo;
                s1[a] = hi > kSubDim - 1 ? kSubDim - 1 : hi;
                apart = s0[a] > s1[a];
            }
            if (apart) continue;
            for (int sz = s0[2]; sz <= s1[2]; ++sz)
                for (int sy = s0[1]; sy <= s1[1]; ++sy)
                    for (int sx = s0[0]; sx <= s1[0]; ++sx)
                        if (g.pocket[i].test(sub_bit(sx, sy, sz))) return true;
        }
    }
    return false;
}

SubMask own_standing(const World& w, const MaskGroup& g, const MaskCell& mc) {
    SubMask own;
    if (mc.ci >= kMacroCells) return own;
    const SubMask& m = w.grid().masks()[mc.ci];
    const SubField<CellType>* f = w.cached_sub_material();
    const CellType* pg = f ? f->page(mc.ci) : nullptr;
    if (!pg && w.grid().types()[mc.ci] != g.mat) return own;
    for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
        own.words[wd] = mc.allow.words[wd] & m.words[wd];
    if (pg)
        for (int b = 0; b < kSubVoxels; ++b)
            if (own.test(b) && pg[b] != g.mat) own.clear(b);
    return own;
}

}

void door_declare(Doors& doors, const std::vector<Doorway>& ways, CellType leafMat) {
    doors.list.clear();
    doors.pocket.clear();
    for (auto& l : doors.lift) l = kNoPortal;
    if (leafMat >= kMatCount) {
        std::fprintf(stderr,
                     "[door] ДЕФЕКТ МОДУЛЯ: материал дверей этажа не найден в "
                     "materials.csv — двери не стоят\n");
        return;
    }

    std::uint32_t shapeless = 0;
    std::uint32_t strays = 0;
    const std::uint32_t count = static_cast<std::uint32_t>(ways.size());
    for (std::uint32_t i = 0; i < count; ++i) {
        const Doorway& w = ways[i];
        const CellType mat = w.mat == kFloorLeafMat ? leafMat : w.mat;
        const bool formed = !w.leaf.empty() && w.h != 0 && mat < kMatCount &&
                            material_phase(mat) == MatPhase::Solid;
        doors.list.push_back(column_group(w.cx, w.cy, w.cz, w.h, formed ? mat : leafMat, w.leaf));
        MaskGroup& g = doors.list.back();
        // пустая запись держит номер: он равен её месту в списке модуля
        if (!formed) {
            ++shapeless;
            g.cells.clear();
        }
        g.shown = w.shown;
        // хозяин — запись, которая сама себе группа: цепочки хозяев не складываются
        const bool joins = w.group < count && w.group != i && ways[w.group].group == kOwnGroup;
        if (w.group != kOwnGroup && w.group != i && !joins) ++strays;
        g.head = joins ? w.group : i;
    }
    if (shapeless != 0 || strays != 0)
        std::fprintf(stderr,
                     "[door] ДЕФЕКТ МОДУЛЯ: записей групп без формы или с нетвёрдым веществом "
                     "%u, с несуществующим хозяином %u — первые не стоят, вторые сами себе "
                     "группа\n",
                     shapeless, strays);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hcx = 0, hcy = 0;
        fast_hub_cell(hub, hcx, hcy);
        doors.lift[hub] = static_cast<std::uint32_t>(doors.list.size());
        SubMask shaftWall;
        shaftWall.set_all();
        doors.list.push_back(column_group(
            static_cast<std::uint8_t>(wrap_macro(hcx + kLiftSideStep[hub][0])),
            static_cast<std::uint8_t>(wrap_macro(hcy + kLiftSideStep[hub][1])),
            static_cast<std::uint8_t>(kFloorArrivalCoord), /*h=*/1, leafMat, shaftWall));
        doors.list.back().head = doors.lift[hub];
        doors.list.back().shown = true;
    }

    for (std::uint32_t i = 0; i < doors.list.size(); ++i) {
        MaskGroup& g = doors.list[i];
        if (g.head == i) continue;
        g.next = doors.list[g.head].next;
        doors.list[g.head].next = i;
    }
    for (const MaskGroup& g : doors.list)
        for (const MaskCell& mc : g.cells) doors.pocket.push_back(mc.allow);
    std::size_t at = 0;
    for (MaskGroup& g : doors.list) {
        g.pocket = std::span(doors.pocket).subspan(at, g.cells.size());
        at += g.cells.size();
    }
}

namespace {

bool stands(const World& w, const MaskGroup& g) {
    for (const MaskCell& mc : g.cells)
        if (!own_standing(w, g, mc).empty()) return true;
    return false;
}

bool pocketed(const MaskGroup& g) {
    for (const SubMask& m : g.pocket)
        if (!m.empty()) return true;
    return false;
}

bool pocket_put(World& w, const MaskGroup& g, std::vector<std::uint32_t>& dirty) {
    bool wrote = false;
    for (std::size_t i = 0; i < g.pocket.size(); ++i) {
        MaskCell put{g.cells[i].ci, {}};
        if (put.ci >= kMacroCells) continue;
        // Свой стоящий кубик в кармане не лежит: иначе дыра в нём заросла бы при следующем включении.
        // Место, занятое чужим твёрдым, кубика не съедает: он ждёт в кармане
        const SubMask own = own_standing(w, g, g.cells[i]);
        const SubMask& solid = w.grid().masks()[put.ci];
        for (std::size_t wd = 0; wd < kSubMaskWords; ++wd) {
            g.pocket[i].words[wd] &= ~own.words[wd];
            put.allow.words[wd] = g.pocket[i].words[wd] & ~solid.words[wd];
            g.pocket[i].words[wd] &= solid.words[wd];
        }
        if (put.allow.empty()) continue;
        write_matter_cell(w, put, g.mat, dirty);
        wrote = true;
    }
    return wrote;
}

bool pocket_take(World& w, const MaskGroup& g, std::vector<std::uint32_t>& dirty) {
    bool wrote = false;
    for (std::size_t i = 0; i < g.pocket.size(); ++i) {
        const MaskCell own{g.cells[i].ci, own_standing(w, g, g.cells[i])};
        if (own.allow.empty()) continue;
        g.pocket[i].merge(own.allow);
        write_matter_cell(w, own, kCellAir, dirty);
        wrote = true;
    }
    return wrote;
}

void door_publish_sound(const MaskGroup& g, bool closing, LayerId layer,
                        NoiseField* noise, std::uint32_t actor) {
    if (noise == nullptr) return;
    const bool heavyMetal =
        g.mat < kMatCount && kMatDensity[g.mat] >= 2500.0f;
    SoundRow row = SoundRow::Door;
    if (heavyMetal) row = closing ? SoundRow::HermeticSlam : SoundRow::SteelDoorCreak;
    noise_publish(*noise, layer, g.centre, sound_noise(row), actor);
}

}

bool group_on(const World& w, const Doors& doors, std::uint32_t group) {
    if (group >= doors.list.size()) return false;
    for (std::uint32_t i = doors.list[group].head; i != kNoPortal; i = doors.list[i].next) {
        const MaskGroup& g = doors.list[i];
        if (g.shown ? pocketed(g) && !stands(w, g) : stands(w, g)) return true;
    }
    return false;
}

DeedRefusal group_switch(World& w, const Doors& doors, std::uint32_t group, bool on,
                         const Registry& reg, LayerId layer, std::vector<std::uint32_t>& dirty,
                         NoiseField* noise, std::uint32_t actor) {
    if (group >= doors.list.size()) return DeedRefusal::Dead;
    const std::uint32_t head = doors.list[group].head;
    // встаёт запись, чьё рождение не равно биту группы; тело мешает только встающему
    for (std::uint32_t i = head; i != kNoPortal; i = doors.list[i].next)
        if (doors.list[i].shown != on && body_in_portal(doors.list[i], reg, layer))
            return DeedRefusal::Body;
    bool wrote = false;
    // Сперва уходят, потом встают: две записи одной группы вправе делить место
    for (std::uint32_t i = head; i != kNoPortal; i = doors.list[i].next)
        if (doors.list[i].shown == on) wrote = pocket_take(w, doors.list[i], dirty) || wrote;
    bool rises = false;
    bool stood = false;
    for (std::uint32_t i = head; i != kNoPortal; i = doors.list[i].next) {
        const MaskGroup& g = doors.list[i];
        if (g.shown == on) continue;
        rises = true;
        wrote = pocket_put(w, g, dirty) || wrote;
        stood = stood || stands(w, g);
    }
    if (wrote) door_publish_sound(doors.list[head], rises, layer, noise, actor);
    return !rises || stood ? DeedRefusal::None : DeedRefusal::Dead;
}

DeedRefusal switch_use(World& w, const Registry& reg, const Doors& doors, LayerId layer,
                       Entity sw, bool on, std::vector<std::uint32_t>& dirty,
                       NoiseField* noise, std::uint32_t actor) {
    const Interactable* ia = reg.valid(sw) ? reg.try_get<const Interactable>(sw) : nullptr;
    if (ia == nullptr) return DeedRefusal::Dead;
    return group_switch(w, doors, ia->group, on, reg, layer, dirty, noise, actor);
}

static Entity lift_put_on_wall(Registry& reg, const World& world, LayerId layer,
                               int wallCx, int wallCy, int wallCz,
                               std::uint8_t wallFace, PropId id) {
    if (!prop_valid(id) || wallFace >= 6) return entt::null;
    const SurfaceFace sf = surface_face_at(world.grid(), wallCx, wallCy, wallCz, wallFace);
    if (sf.columns == 0) return entt::null;
    const SubVoxelAnchor anchor = anchor_from_surface(sf);
    if (!anchor_alive(world, anchor)) return entt::null;
    const int axis = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    int at[3] = {wallCx, wallCy, wallCz};
    at[axis] += dir;
    const float thick = static_cast<float>(prop_def(id).sizeYMm) * 0.001f;
    const float slide = 0.5f * kCellSize - (0.5f * thick + 0.02f);
    const float recess =
        static_cast<float>(dir > 0 ? kSubDim - 1 - sf.layer : sf.layer) * kVoxelSize;
    vec3 pos{(static_cast<float>(at[0]) + 0.5f) * kCellSize,
             (static_cast<float>(at[1]) + 0.5f) * kCellSize,
             (static_cast<float>(at[2]) + 0.5f) * kCellSize};
    vec_axis(pos, axis) += static_cast<float>(-dir) * (slide + recess);
    const GravityFrame gf = steer_frame_of(&world.gravity());
    vec3 up{};
    if (gf.axis != axis) vec_axis(up, gf.axis) = static_cast<float>(gf.upSign);
    else vec_axis(up, axis == 2 ? 1 : 2) = 1.0f;
    vec3 back{};
    vec_axis(back, axis) = static_cast<float>(-dir);
    return put_prop(reg, layer, id, anchor, pos, quat_from_basis(cross(back, up), back, up));
}

static Entity lift_put_under_ceiling(Registry& reg, const World& world, LayerId layer,
                                     int hub, PropId id) {
    if (!prop_valid(id)) return entt::null;
    const GravityFrame gf = steer_frame_of(&world.gravity());
    const CabinCell cab = lift_cabin_cell(gf, hub, kFloorArrivalCoord);
    const int at[3] = {cab.cx, cab.cy, cab.cz};
    int sup[3] = {at[0], at[1], at[2]};
    sup[gf.axis] += gf.upSign;
    const std::uint8_t face = anchor_face_pack(gf.axis, -gf.upSign);
    const SurfaceFace sf = surface_face_at(world.grid(), sup[0], sup[1], sup[2], face);
    if (sf.columns == 0) return entt::null;
    const SubVoxelAnchor anchor = anchor_from_surface(sf);
    if (!anchor_alive(world, anchor)) return entt::null;
    const int edge = gf.upSign < 0 ? sf.layer + 1 : sf.layer;
    const float half = static_cast<float>(prop_def(id).sizeZMm) * 0.0005f;
    vec3 pos{(static_cast<float>(at[0]) + 0.5f) * kCellSize,
             (static_cast<float>(at[1]) + 0.5f) * kCellSize,
             (static_cast<float>(at[2]) + 0.5f) * kCellSize};
    vec_axis(pos, gf.axis) = static_cast<float>(sup[gf.axis]) * kCellSize +
                             static_cast<float>(edge) * kVoxelSize -
                             static_cast<float>(gf.upSign) * half;
    vec3 up{};
    vec_axis(up, gf.axis) = static_cast<float>(gf.upSign);
    vec3 fwd{};
    vec_axis(fwd, gf.tanB) = 1.0f;
    return put_prop(reg, layer, id, anchor, pos, quat_from_basis(cross(fwd, up), fwd, up));
}

void dress_lift_portals(Registry& reg, World& w, const Doors& doors, LayerId layer,
                        std::vector<std::uint32_t>& dirty, bool corridor) {
    std::uint32_t blocked = 0;
    const std::uint32_t own = doors.lift[0] < doors.list.size()
                                  ? doors.lift[0]
                                  : static_cast<std::uint32_t>(doors.list.size());
    for (std::uint32_t i = 0; corridor && i < own; ++i)
        if (doors.list[i].shown &&
            group_switch(w, doors, i, false, reg, layer, dirty) == DeedRefusal::Body)
            ++blocked;
    if (blocked != 0)
        std::fprintf(stderr, "[door] при рождении этажа %u групп не встали: в объёме тело\n",
                     blocked);
    bool dressed = false;
    for (auto e : reg.view<const CabinFixture, const Transform>())
        dressed = dressed || reg.get<const Transform>(e).layer == layer;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        if (doors.lift[hub] == kNoPortal ||
            doors.lift[hub] >= doors.list.size())
            continue;
        const MaskGroup& p = doors.list[doors.lift[hub]];
        if (p.cells.empty()) continue;
        // Створка лифта — группа из одной клетки; координаты — из ci.
        int pcx = 0, pcy = 0, pcz = 0;
        cell_coords(p.cells.front().ci, pcx, pcy, pcz);
        const int ox = kLiftSideStep[hub][0];
        const int oy = kLiftSideStep[hub][1];
        // вдоль стены кольца
        const int jx = oy != 0 ? 1 : 0;
        const int jy = ox != 0 ? 1 : 0;
        const std::uint8_t outFace = anchor_face_pack(ox != 0 ? 0 : 1, ox + oy);
        if (corridor) {
            const Entity btn = lift_put_on_wall(
                reg, w, layer, wrap_macro(pcx + jx), wrap_macro(pcy + jy), pcz,
                outFace, PropId::LiftButton);
            if (btn != entt::null) {
                attach_prop_interact(reg, btn, interact_row("lift_call"),
                                     doors.lift[hub]);
            } else {
                std::fprintf(stderr,
                             "[lift] hub %d: у косяка нет открытой грани — "
                             "кнопка не рождена (дефект геометрии обвеса)\n",
                             hub);
            }
        }
        if (!dressed) {
            std::uint8_t hcx = 0, hcy = 0;
            fast_hub_cell(hub, hcx, hcy);
            const Entity pnl = lift_put_on_wall(
                reg, w, layer, wrap_macro(hcx - ox), wrap_macro(hcy - oy), pcz,
                outFace, PropId::LiftPanel);
            if (pnl != entt::null) {
                attach_prop_interact(reg, pnl, interact_row("lift_panel"));
                reg.emplace<CabinFixture>(pnl);
            } else
                std::fprintf(stderr,
                             "[lift] hub %d: у стены кабины нет открытой "
                             "грани — панель не рождена\n",
                             hub);
            const Entity lamp = lift_put_under_ceiling(reg, w, layer, hub, PropId::BareBulb);
            if (lamp != entt::null) {
                attach_prop_light(reg, lamp, light_row("bare_bulb"));
                reg.emplace<CabinFixture>(lamp);
            } else
                std::fprintf(stderr,
                             "[lift] hub %d: у потолка кабины нет открытой "
                             "грани — лампа не рождена\n",
                             hub);
        }
        if (corridor &&
            group_switch(w, doors, doors.lift[hub], false, reg, layer, dirty) != DeedRefusal::None)
            std::fprintf(stderr,
                         "[lift] hub %d: в проёме тело — створка осталась открытой\n",
                         hub);
    }
}

}
