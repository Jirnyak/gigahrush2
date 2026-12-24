#include "game/door.h"

#include <algorithm>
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
        for (const MaskCell& mc : g.cells) {
            if (mc.ci >= kMacroCells) continue;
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
                        if (mc.allow.test(sub_bit(sx, sy, sz))) return true;
        }
    }
    return false;
}

bool door_in_hermetic_zone(const World& w, const MaskGroup& g) {
    const FloorMasks& fm = w.masks();
    for (const MaskCell& mc : g.cells)
        if (mc.ci < kMacroCells && fm.shield_overlap(mc.ci, mc.allow.words))
            return true;
    return false;
}

}

void door_declare(Doors& doors, const std::vector<Doorway>& ways,
                  const LiftEntrances& lifts, CellType leafMat) {
    doors.list.clear();
    doors.cells.clear();
    for (auto& l : doors.lift) l = kNoPortal;
    if (leafMat >= kMatCount) {
        std::fprintf(stderr,
                     "[door] ДЕФЕКТ МОДУЛЯ: материал дверей этажа не найден в "
                     "materials.csv — двери не стоят\n");
        return;
    }

    std::uint32_t shapeless = 0;
    for (const Doorway& w : ways) {
        if (w.leaf.empty() || w.h == 0) {
            ++shapeless;
            // пустая группа держит номер: он равен порядку проёма в списке модуля
            doors.list.push_back(column_group(w.cx, w.cy, w.cz, w.h, leafMat, w.leaf));
            doors.list.back().cells.clear();
            continue;
        }
        doors.list.push_back(column_group(w.cx, w.cy, w.cz, w.h, leafMat, w.leaf));
    }
    if (shapeless != 0)
        std::fprintf(stderr,
                     "[door] ДЕФЕКТ МОДУЛЯ: %u проёмов объявлены без формы "
                     "полотна (Doorway::leaf пуст) — двери в них не стоят\n",
                     shapeless);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hcx = 0, hcy = 0;
        fast_hub_cell(hub, hcx, hcy);
        const LiftEntrance& e = lifts[static_cast<std::size_t>(hub)];
        if (e.side < 0 || e.side > 3) continue;
        const int dx = e.side == 0 ? 1 : e.side == 1 ? -1 : 0;
        const int dy = e.side == 2 ? 1 : e.side == 3 ? -1 : 0;
        doors.lift[hub] = static_cast<std::uint32_t>(doors.list.size());
        SubMask shaftWall;
        shaftWall.set_all();
        doors.list.push_back(column_group(
            static_cast<std::uint8_t>(wrap_macro(hcx + dx)),
            static_cast<std::uint8_t>(wrap_macro(hcy + dy)),
            static_cast<std::uint8_t>(wrap_macro(e.h)), /*h=*/1, leafMat, shaftWall));
    }

    for (std::size_t gi = 0; gi < doors.list.size(); ++gi)
        for (const MaskCell& mc : doors.list[gi].cells)
            doors.cells.push_back(DoorCell{mc.ci, static_cast<std::uint32_t>(gi)});
    std::sort(doors.cells.begin(), doors.cells.end(),
              [](const DoorCell& a, const DoorCell& b) {
                  return a.ci != b.ci ? a.ci < b.ci : a.group < b.group;
              });
}

void group_strike(Doors& doors, const CarveResult& carved) {
    if (doors.cells.empty()) return;
    for (const auto* atoms : {&carved.destroyed, &carved.detached}) {
        for (const CarvedVoxel& v : *atoms) {
            auto it = std::lower_bound(
                doors.cells.begin(), doors.cells.end(), v.cell,
                [](const DoorCell& a, std::uint32_t ci) { return a.ci < ci; });
            for (; it != doors.cells.end() && it->ci == v.cell; ++it) {
                MaskGroup& g = doors.list[it->group];
                // без сверки вещества выстрел по куче или косяку в открытом проёме дырявил бы убранное полотно
                if (v.mat != g.mat) continue;
                for (MaskCell& mc : g.cells)
                    if (mc.ci == v.cell) mc.allow.clear(v.bit);
            }
        }
    }
}

bool door_closed(const World& w, const MaskGroup& g) {
    const SubField<CellType>* f = w.cached_sub_material();
    const bool hermetic = door_in_hermetic_zone(w, g);
    bool hasLeaf = false;
    for (const MaskCell& mc : g.cells) {
        if (mc.ci >= kMacroCells) continue;
        const SubMask& m = w.grid().masks()[mc.ci];
        if (hermetic) {
            for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
                if ((mc.allow.words[wd] & ~m.words[wd]) != 0ull) return false;
        }
        if (m.empty()) continue;
        const CellType* pg = f ? f->page(mc.ci) : nullptr;
        if (!pg) {
            if (w.grid().types()[mc.ci] != g.mat) continue;
            for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
                if (m.words[wd] & mc.allow.words[wd]) {
                    if (!hermetic) return true;
                    hasLeaf = true;
                    break;
                }
            continue;
        }
        for (int b = 0; b < kSubVoxels; ++b)
            if (mc.allow.test(b) && m.test(b) && pg[b] == g.mat) {
                if (!hermetic) return true;
                hasLeaf = true;
                break;
            }
    }
    return hasLeaf;
}

namespace {

// Закрыть: материя полотна в каждый СВОБОДНЫЙ субвоксель ФОРМЫ (allow) —
// чужая материя (косяки, вода) не трогается, полотно обтекает её честно.
bool stamp_group(World& w, const MaskGroup& g,
                 std::vector<std::uint32_t>& dirty) {
    const bool hermetic = door_in_hermetic_zone(w, g);
    const SubField<CellType>* f = w.cached_sub_material();
    bool anyWrote = false;
    for (const MaskCell& mc : g.cells) {
        if (mc.ci >= kMacroCells) continue;
        const SubMask& m = w.grid().masks()[mc.ci];
        const CellType* pg = f ? f->page(mc.ci) : nullptr;
        const bool cellMedium = !pg && m.empty() &&
                                material_is_medium(w.grid().types()[mc.ci]);
        if (!hermetic && cellMedium) continue;
        MaskCell pick{mc.ci, {}};
        for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
            pick.allow.words[wd] = mc.allow.words[wd] & ~m.words[wd];
        if (!hermetic && pg) {
            for (int b = 0; b < kSubVoxels; ++b)
                if (pick.allow.test(b) && pg[b] != kCellAir) pick.allow.clear(b);
        }
        if (pick.allow.empty()) continue;
        write_matter_cell(w, pick, g.mat, dirty);
        anyWrote = true;
    }
    return anyWrote;
}

bool clear_group(World& w, const MaskGroup& g,
                 std::vector<std::uint32_t>& dirty) {
    const SubField<CellType>* f = w.cached_sub_material();
    bool anyWrote = false;
    for (const MaskCell& mc : g.cells) {
        if (mc.ci >= kMacroCells) continue;
        const SubMask& m = w.grid().masks()[mc.ci];
        const CellType* pg = f ? f->page(mc.ci) : nullptr;
        if (!pg && w.grid().types()[mc.ci] != g.mat) continue;
        MaskCell pick{mc.ci, {}};
        for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
            pick.allow.words[wd] = mc.allow.words[wd] & m.words[wd];
        if (pg) {
            for (int b = 0; b < kSubVoxels; ++b)
                if (pick.allow.test(b) && pg[b] != g.mat) pick.allow.clear(b);
        }
        if (pick.allow.empty()) continue;
        write_matter_cell(w, pick, kCellAir, dirty);
        anyWrote = true;
    }
    return anyWrote;
}

void door_publish_sound(const World& w, const MaskGroup& g, bool closing,
                        LayerId layer, NoiseField* noise,
                        std::uint32_t actor) {
    if (noise == nullptr) return;
    const bool hermetic = door_in_hermetic_zone(w, g);
    const bool heavyMetal =
        g.mat < kMatCount && kMatDensity[g.mat] >= 2500.0f;
    SoundRow row = SoundRow::Door;
    if (hermetic)
        row = closing ? SoundRow::HermeticSlam : SoundRow::SteelDoorCreak;
    else if (heavyMetal && !closing)
        row = SoundRow::SteelDoorCreak;
    noise_publish(*noise, layer, g.centre, sound_noise(row), actor);
}

}

bool group_switch(World& w, const MaskGroup& g, bool open, const Registry& reg,
                  LayerId layer, std::vector<std::uint32_t>& dirty,
                  NoiseField* noise, std::uint32_t actor) {
    if (!open && body_in_portal(g, reg, layer)) return false;
    if (open ? clear_group(w, g, dirty) : stamp_group(w, g, dirty))
        door_publish_sound(w, g, !open, layer, noise, actor);
    return true;
}

DeedRefusal switch_use(World& w, const Registry& reg, const Doors& doors, LayerId layer,
                       Entity sw, bool on, std::vector<std::uint32_t>& dirty,
                       NoiseField* noise, std::uint32_t actor) {
    const Interactable* ia = reg.valid(sw) ? reg.try_get<const Interactable>(sw) : nullptr;
    if (ia == nullptr || ia->group >= doors.list.size()) return DeedRefusal::Dead;
    return group_switch(w, doors.list[ia->group], on, reg, layer, dirty, noise, actor)
               ? DeedRefusal::None
               : DeedRefusal::Body;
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
                                     int hub, int coord, PropId id) {
    if (!prop_valid(id)) return entt::null;
    const GravityFrame gf = steer_frame_of(&world.gravity());
    const CabinCell cab = lift_cabin_cell(gf, hub, coord);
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

void dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                        const LiftEntrances& lifts, LayerId layer,
                        std::vector<std::uint32_t>& dirty, bool corridor) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        if (doors.lift[hub] == kNoPortal ||
            doors.lift[hub] >= doors.list.size())
            continue;
        const MaskGroup& p = doors.list[doors.lift[hub]];
        if (p.cells.empty()) continue;
        // Створка лифта — группа из одной клетки; координаты — из ci.
        int pcx = 0, pcy = 0, pcz = 0;
        cell_coords(p.cells.front().ci, pcx, pcy, pcz);
        const LiftEntrance& le = lifts[static_cast<std::size_t>(hub)];
        if (le.side < 0 || le.side > 3) continue;
        const int ox = le.side == 0 ? 1 : le.side == 1 ? -1 : 0;
        const int oy = le.side == 2 ? 1 : le.side == 3 ? -1 : 0;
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
        const Entity lamp =
            lift_put_under_ceiling(reg, w, layer, hub, le.h, PropId::BareBulb);
        if (lamp != entt::null) {
            attach_prop_light(reg, lamp, light_row("bare_bulb"));
            reg.emplace<CabinFixture>(lamp);
        } else
            std::fprintf(stderr,
                         "[lift] hub %d: у потолка кабины нет открытой "
                         "грани — лампа не рождена\n",
                         hub);
        if (corridor) group_switch(w, p, false, reg, layer, dirty);
    }
}

}
