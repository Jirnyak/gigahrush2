#include "app/console_put.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <vector>

#include "app/app_fmt.h"
#include "core/text.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_kind.h"
#include "game/body_pose.h"
#include "game/container_kind.h"
#include "game/embody.h"
#include "game/faction.h"
#include "game/floor_crates.h"
#include "game/floor_kind.h"
#include "game/floor_stream.h"
#include "game/geom_writer.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/population.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "game/save.h"
#include "sim/physics.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/los.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

bool parse_i32(const char* s, int& out) {
    if (!s || !*s) return false;
    char* end = nullptr;
    const long long v = std::strtoll(s, &end, 10);
    if (end == s || (end && *end) || v < INT_MIN || v > INT_MAX) return false;
    out = static_cast<int>(v);
    return true;
}

namespace {

MobKind mob_kind_from_token(const char* token) {
    if (!token || !*token) return MobKind::Count;
    for (std::size_t i = 0; i < kMobKindCount; ++i)
        if (text_eq(token, kMobTokens[i])) return static_cast<MobKind>(i);
    return MobKind::Count;
}

}

bool has_player(const ConsoleContext& ctx) {
    return ctx.ecs != nullptr && ctx.player != entt::null && ctx.ecs->valid(ctx.player) &&
           ctx.ecs->all_of<Transform>(ctx.player);
}

Entity nearest_body(const ConsoleContext& ctx, const char* sel, float& dist) {
    const Registry& reg = *ctx.ecs;
    const Transform& me = reg.get<const Transform>(ctx.player);
    const bool anyNpc = text_eq(sel, "npc");
    const bool anyMob = text_eq(sel, "mob");
    const MobKind kind = anyNpc || anyMob ? MobKind::Count : mob_kind_from_token(sel);
    if (!anyNpc && !anyMob && kind == MobKind::Count) return entt::null;
    Entity best = entt::null;
    float bestD2 = 0.0f;
    auto consider = [&](Entity e, const Transform& tr) {
        if (e == ctx.player || tr.layer != me.layer || reg.any_of<Dead, Corpse>(e)) return;
        const vec3 d{wrap_delta_f(me.pos.x, tr.pos.x, kWorldExtent),
                     wrap_delta_f(me.pos.y, tr.pos.y, kWorldExtent),
                     wrap_delta_f(me.pos.z, tr.pos.z, kWorldExtent)};
        const float d2 = dot(d, d);
        if (best == entt::null || d2 < bestD2) {
            best = e;
            bestD2 = d2;
        }
    };
    for (auto [e, k, tr] : reg.view<const BodyKind, const Transform>().each())
        if (anyNpc   ? reg.all_of<NpcRef>(e)
            : anyMob ? reg.all_of<OwnSheet>(e)
                     : k.row == static_cast<std::uint8_t>(kind))
            consider(e, tr);
    dist = std::sqrt(bestD2);
    return best;
}

void describe_body(const ConsoleContext& ctx, Entity e, char* buf, std::size_t cap) {
    const Registry& reg = *ctx.ecs;
    if (const NpcRef* nr = reg.try_get<const NpcRef>(e);
        nr != nullptr && ctx.pool != nullptr && ctx.pool->valid(nr->id)) {
        std::snprintf(buf, cap, "житель #%u (%s)", static_cast<std::uint32_t>(nr->id),
                      faction_name(ctx.pool->faction(nr->id)));
    } else if (const BodyKind* k = reg.try_get<const BodyKind>(e)) {
        std::snprintf(buf, cap, "%s", mob_token(static_cast<MobKind>(k->row)));
    } else {
        std::snprintf(buf, cap, "тело");
    }
}

std::uint32_t complete_body(const char* prefix, const char** out,
                            std::uint32_t cap) {
    static const char* const kSel[] = {"self", "npc", "mob"};
    std::uint32_t n = 0;
    for (const char* s : kSel)
        if (n < cap && text_starts(s, prefix)) out[n++] = s;
    for (std::size_t i = 0; i < kMobKindCount && n < cap; ++i)
        if (text_starts(kMobTokens[i], prefix)) out[n++] = kMobTokens[i];
    return n;
}

BodySides open_sides(const World& w, const vec3& at) {
    const GravityFrame gf = steer_frame_of(&w.gravity());
    struct Side {
        std::uint8_t c[3];
        vec3 mid;
        float d2;
    };
    Side sides[4];
    for (int k = 0; k < 4; ++k) {
        Side& s = sides[k];
        macro_cell_of(at, s.c[0], s.c[1], s.c[2]);
        std::uint8_t& along = s.c[k < 2 ? gf.tanA : gf.tanB];
        along = static_cast<std::uint8_t>(wrap_macro(along + ((k & 1) ? -1 : 1)));
        s.mid = macro_cell_centre(s.c[0], s.c[1], s.c[2]);
        s.d2 = wrap_dist2(s.mid, at, kWorldExtent);
    }
    std::stable_sort(sides, sides + 4, [](const Side& a, const Side& b) { return a.d2 < b.d2; });
    BodySides out;
    for (const Side& s : sides) {
        SubRayHit wall;
        if (sub_march(w.grid(), at, at + wrap_delta3(at, s.mid, kWorldExtent), wall)) continue;
        std::copy_n(s.c, 3, out.cell[out.count++]);
    }
    return out;
}

namespace {

enum class Where : std::uint8_t { Ahead, Cell, Body };

struct PutCall {
    ConsoleContext& ctx;
    World& world;
    LayerId layer = kInvalidLayer;
    GravityFrame gf{};
    BodyFrame me{};
    Where where = Where::Ahead;
    Entity body = entt::null;
    vec3 at{};
    std::uint32_t row = 0;
    std::uint32_t count = 1;
    std::uint16_t charge = kChargeNew;
    const char* what = "";
    char* out = nullptr;
    std::size_t cap = 0;
};

bool reply(const PutCall& c, std::uint32_t done, const vec3& at, const char* tail) {
    if (done == 0) {
        std::snprintf(c.out, c.cap, "put: no free place for %s %s", c.what,
                      c.where == Where::Cell ? "in that cell" : "there - turn or step back");
        return false;
    }
    std::uint8_t cx = 0, cy = 0, cz = 0;
    macro_cell_of(at, cx, cy, cz);
    std::snprintf(c.out, c.cap, "put: %s %u of %u in cell %u %u %u (%.1f, %.1f, %.1f)%s", c.what,
                  done, c.count, static_cast<std::uint32_t>(cx), static_cast<std::uint32_t>(cy),
                  static_cast<std::uint32_t>(cz), static_cast<double>(at.x),
                  static_cast<double>(at.y), static_cast<double>(at.z), tail);
    return true;
}

bool no_floor(const PutCall& c) {
    std::snprintf(c.out, c.cap, "put: floor %d takes no bodies", c.ctx.currentFloor);
    return false;
}

int from_middle(int k) { return (k & 1) != 0 ? (k + 1) / 2 : -(k / 2); }

vec3 cell_mid(const std::uint8_t (&c)[3]) { return macro_cell_centre(c[0], c[1], c[2]); }

constexpr float kQuarterTurn = 0.5f * std::numbers::pi_v<float>;

quat orient_on_face(std::uint8_t face, float spin) {
    const int axis = anchor_face_axis(face);
    const float dir = static_cast<float>(anchor_face_dir(face));
    quat tilt{};
    if (axis == 2) {
        if (dir < 0.0f) tilt = quat{1.0f, 0.0f, 0.0f, 0.0f};
    } else {
        const float a = (axis == 0 ? dir : -dir) * kQuarterTurn * 0.5f;
        tilt = axis == 0 ? quat{0.0f, std::sin(a), 0.0f, std::cos(a)}
                         : quat{std::sin(a), 0.0f, 0.0f, std::cos(a)};
    }
    return quat_mul(tilt, quat_about_z(spin));
}

vec3 turned_half(const vec3& h, const quat& q) {
    const vec3 ex = quat_rotate(q, vec3{h.x, 0.0f, 0.0f});
    const vec3 ey = quat_rotate(q, vec3{0.0f, h.y, 0.0f});
    const vec3 ez = quat_rotate(q, vec3{0.0f, 0.0f, h.z});
    return vec3{std::fabs(ex.x) + std::fabs(ey.x) + std::fabs(ez.x),
                std::fabs(ex.y) + std::fabs(ey.y) + std::fabs(ez.y),
                std::fabs(ex.z) + std::fabs(ey.z) + std::fabs(ez.z)};
}

bool meets(const Transform& tr, const vec3& h, const vec3& pos, const vec3& half) {
    const vec3 d = wrap_delta3(pos, tr.pos, kWorldExtent);
    return std::fabs(d.x) < half.x + h.x && std::fabs(d.y) < half.y + h.y &&
           std::fabs(d.z) < half.z + h.z;
}

template <class Hit>
bool any_body(const PutCall& c, Hit&& hit) {
    const Registry& reg = *c.ctx.ecs;
    for (const auto [e, box, tr] :
         reg.view<const AABB, const Transform>(entt::exclude<PropMesh>).each())
        if (tr.layer == c.layer && hit(tr, box.half)) return true;
    return false;
}

bool body_at(const PutCall& c, const vec3& pos, const vec3& half) {
    return any_body(c, [&](const Transform& tr, const vec3& h) {
        return meets(tr, h, pos, half);
    });
}

bool thing_at(const PutCall& c, const vec3& pos, const vec3& half) {
    const Registry& reg = *c.ctx.ecs;
    for (const auto [e, m, tr] : reg.view<const PropMesh, const Transform>().each())
        if (tr.layer == c.layer && meets(tr, turned_half(m.scale * 0.5f, tr.q), pos, half))
            return true;
    return false;
}

constexpr float kPlaceGapM = 0.01f;

struct Laid {
    SubVoxelAnchor anchor{};
    vec3 pos{};
    quat q{};
    bool held = false;
};

// опору ищет спуск на одну клетку: до пола глубже вещь долетит сама
Laid lay_under(const PutCall& c, const vec3& spot, const vec3& half, const quat& q) {
    Laid l{.pos = spot, .q = q};
    const int axis = c.gf.axis;
    const float up = static_cast<float>(c.gf.upSign);
    vec3 foot = spot;
    vec_axis(foot, axis) -= up * kCellSize;
    SubRayHit hit;
    if (!sub_march(c.world.grid(), spot, foot, hit) || hit.axis != axis) return l;
    vec_axis(l.pos, axis) += up * (vec_axis(half, axis) + kPlaceGapM - hit.t * kCellSize);
    l.anchor = SubVoxelAnchor{hit.cx,
                              hit.cy,
                              hit.cz,
                              static_cast<std::uint8_t>(hit.sx),
                              static_cast<std::uint8_t>(hit.sy),
                              static_cast<std::uint8_t>(hit.sz),
                              anchor_face_pack(axis, c.gf.upSign)};
    l.held = !hit.pinned && anchor_alive(c.world, l.anchor);
    return l;
}

template <class Born>
std::uint32_t lay_things(const PutCall& c, PropId id, std::uint32_t want, Born&& born) {
    const GravityFrame& gf = c.gf;
    const std::uint8_t face = anchor_face_pack(gf.axis, gf.upSign);
    const vec3 own = prop_half(prop_def(id));
    const bool asIs = c.where == Where::Cell;
    std::uint32_t done = 0;
    const auto lay = [&](const vec3& spot, const quat& q, float lift, bool needsHold) {
        const vec3 half = turned_half(own, q);
        const vec3 rise = c.me.up * lift;
        SubRayHit wall;
        if (!asIs && sub_march(c.world.grid(), c.at, spot + rise, wall)) return;
        Laid l = lay_under(c, spot, half, q);
        if (needsHold && !l.held) return;
        l.held = l.held && lift == 0.0f;
        l.pos = wrap_pos(l.pos + rise, kWorldExtent);
        // кожа в два зазора: вещь заподлицо со стеной законна, вещь в стене — отказ
        constexpr float kSkinM = 2.0f * kPlaceGapM;
        const vec3 probe{half.x > kSkinM ? half.x - kSkinM : half.x,
                         half.y > kSkinM ? half.y - kSkinM : half.y,
                         half.z > kSkinM ? half.z - kSkinM : half.z};
        if (!asIs && (aabb_overlaps_solid(c.world, l.pos, probe) || body_at(c, l.pos, half) ||
                      thing_at(c, l.pos, half)))
            return;
        born(l);
        ++done;
    };
    const auto rows = [&](const vec3& mid, float room) {
        const quat q = orient_on_face(face, 0.0f);
        const vec3 step = turned_half(own, q) * 2.0f + vec3{kPlaceGapM, kPlaceGapM, kPlaceGapM};
        const auto slots = [&](int axis) {
            return 1 + 2 * std::max(0, static_cast<int>(room / vec_axis(step, axis) - 0.5f));
        };
        const int levels = std::max(1, static_cast<int>(kCellSize / vec_axis(step, gf.axis)));
        for (int h = 0; h < levels; ++h)
            for (int a = 0; a < slots(gf.tanA); ++a)
                for (int b = 0; b < slots(gf.tanB) && done < want; ++b) {
                    vec3 spot = mid;
                    vec_axis(spot, gf.tanA) +=
                        static_cast<float>(from_middle(a)) * vec_axis(step, gf.tanA);
                    vec_axis(spot, gf.tanB) +=
                        static_cast<float>(from_middle(b)) * vec_axis(step, gf.tanB);
                    lay(spot, q, static_cast<float>(h) * vec_axis(step, gf.axis), false);
                }
    };
    if (c.where == Where::Ahead) {
        // от ближнего к дальнему: вещь должна встать в досягаемости руки, а рука меряется от глаза
        constexpr float kAheadM[] = {1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 3.5f};
        constexpr int kSideSteps = 11;
        constexpr float kSideStepM = 2.0f * kVoxelSize;
        for (const float d : kAheadM)
            for (int k = 0; k < kSideSteps; ++k)
                for (int turn = 0; turn < 2 && done < want; ++turn)
                    lay(c.at + c.me.fwd * d -
                            c.me.left * (static_cast<float>(from_middle(k)) * kSideStepM),
                        orient_on_face(face, static_cast<float>(turn) * kQuarterTurn), 0.0f,
                        true);
        rows(c.at + c.me.fwd * kCellSize, kCellSize);
        return done;
    }
    if (c.where == Where::Body) {
        const BodySides sides = open_sides(c.world, c.at);
        for (std::uint32_t i = 0; i < sides.count; ++i)
            rows(c.at + wrap_delta3(c.at, cell_mid(sides.cell[i]), kWorldExtent),
                 0.5f * kCellSize);
    }
    rows(c.at, 0.5f * kCellSize);
    return done;
}

template <class Dress>
bool put_props_of(const PutCall& c, PropId id, Dress&& dress) {
    Registry& reg = *c.ctx.ecs;
    const bool rolls =
        static_cast<PropFallMode>(prop_def(id).fallMode) == PropFallMode::RagdollRoll;
    std::uint32_t loose = 0;
    std::uint32_t born = 0;
    vec3 first{};
    const std::uint32_t done = lay_things(c, id, c.count, [&](const Laid& l) {
        const bool stands = l.held && !rolls;
        const Entity e =
            stands ? put_prop(reg, c.layer, id, l.anchor, l.pos, l.q)
                   : spawn_prop_body(reg, c.layer, BodyState{.pos = l.pos, .q = l.q}, id, 0.0f);
        dress(e);
        if (!stands) ++loose;
        if (born++ == 0) first = l.pos;
    });
    if (done > 0) c.ctx.propsChanged = true;
    char tail[32];
    std::snprintf(tail, sizeof tail, ", %u loose", loose);
    return reply(c, done, first, tail);
}

bool put_props(const PutCall& c) {
    const PropId id = static_cast<PropId>(c.row);
    const InteractId use = interact_id_by_string(prop_id_str(id));
    return put_props_of(c, id, [&](Entity e) {
        if (interact_valid(use)) attach_prop_interact(*c.ctx.ecs, e, use);
    });
}

bool put_containers(const PutCall& c) {
    return put_props_of(c, PropId::SupplyCrate, [&](Entity e) {
        (void)attach_crate(*c.ctx.ecs, e, static_cast<ContainerKind>(c.row));
    });
}

// 64 тела на 20 клетках — до четырёх в клетке: тело 0,8 м, четверть клетки 1 м
constexpr std::uint32_t kBodiesMost = 64;
constexpr int kAheadRows = 4;
constexpr int kAheadFiles = 5;

struct BodyCells {
    std::uint8_t at[kAheadRows * kAheadFiles][3] = {};
    std::uint32_t count = 0;
};

BodyCells body_cells(const PutCall& c) {
    BodyCells out;
    const auto offer = [&](const vec3& p) {
        std::uint8_t (&cell)[3] = out.at[out.count];
        macro_cell_of(wrap_pos(p, kWorldExtent), cell[0], cell[1], cell[2]);
        for (std::uint32_t i = 0; i < out.count; ++i)
            if (std::equal(cell, cell + 3, out.at[i])) return;
        const bool lived = any_body(c, [&](const Transform& tr, const vec3&) {
            std::uint8_t in[3] = {};
            macro_cell_of(tr.pos, in[0], in[1], in[2]);
            return std::equal(cell, cell + 3, in);
        });
        if (!lived) ++out.count;
    };
    if (c.where == Where::Cell) {
        offer(c.at);
    } else if (c.where == Where::Body) {
        const BodySides sides = open_sides(c.world, c.at);
        for (std::uint32_t i = 0; i < sides.count; ++i) offer(cell_mid(sides.cell[i]));
    } else {
        for (int d = 1; d <= kAheadRows; ++d)
            for (int k = 0; k < kAheadFiles; ++k)
                offer(c.at + c.me.fwd * (static_cast<float>(d) * kCellSize) -
                      c.me.left * (static_cast<float>(from_middle(k)) * kCellSize));
    }
    return out;
}

struct BodySpots {
    vec3 at[kBodiesMost] = {};
    std::uint32_t count = 0;
};

BodySpots body_spots(const PutCall& c, const vec3& half, bool asIs) {
    const BodyCells cells = body_cells(c);
    // крупной твари хватает места на человека: теснота ей не отказ
    const vec3 person = body_half_of(mob_def(kPersonKind), 0);
    const vec3 core{std::min(half.x, person.x), std::min(half.y, person.y),
                    std::min(half.z, person.z)};
    const auto fits = [&](const vec3& spot) {
        if (body_at(c, spot, half)) return false;
        if (asIs) return true;
        if (aabb_overlaps_solid(c.world, spot, core)) return false;
        if (c.where == Where::Cell) return true;
        const MacroGrid& grid = c.world.grid();
        SubRayHit hit;
        return !sub_march(grid, c.at, c.at + wrap_delta3(c.at, spot, kWorldExtent), hit) &&
               sub_march(grid, spot, spot - c.me.up * kCellSize, hit);
    };
    const auto fill = [&](int perCell) {
        BodySpots s;
        for (int q = 0; q < perCell; ++q)
            for (std::uint32_t i = 0; i < cells.count && s.count < c.count; ++i) {
                vec3 spot = cell_mid(cells.at[i]);
                if (perCell > 1) {
                    constexpr float kQuarterM = 0.25f * kCellSize;
                    vec_axis(spot, c.gf.tanA) += (q & 1) != 0 ? kQuarterM : -kQuarterM;
                    vec_axis(spot, c.gf.tanB) += (q & 2) != 0 ? kQuarterM : -kQuarterM;
                }
                if (fits(spot)) s.at[s.count++] = spot;
            }
        return s;
    };
    const BodySpots one = fill(1);
    if (one.count == c.count || 2.0f * std::max(half.x, half.y) > 0.5f * kCellSize) return one;
    const BodySpots four = fill(4);
    return four.count > one.count ? four : one;
}

bool put_mobs(const PutCall& c) {
    const MobDef& def = mob_def(static_cast<MobKind>(c.row));
    if (has_flag(def.aiFlags, AiFlag::Recorded)) {
        std::snprintf(c.out, c.cap, "put: %s is born only from a record - put factions:<row>",
                      c.what);
        return false;
    }
    const BodySpots spots = body_spots(c, body_half_of(def, 0), c.where == Where::Cell);
    if (spots.count == 0) return reply(c, 0, vec3{}, "");
    SpawnPoint points[kBodiesMost];
    for (std::uint32_t i = 0; i < spots.count; ++i) {
        const vec3 foot = spots.at[i] - c.me.up * (0.5f * (kCellSize - kVoxelSize));
        points[i] = SpawnPoint{place_at_metres(foot.x, foot.y, foot.z),
                               static_cast<std::uint16_t>(c.row), SpawnWho::MobRow};
    }
    const std::uint32_t born =
        c.ctx.streamer->embody_live(*c.ctx.floors, *c.ctx.ecs, c.world, c.ctx.currentFloor,
                                    points, spots.count, c.ctx.tick);
    return born == 0 ? no_floor(c) : reply(c, born, spots.at[0], "");
}

bool put_residents(const PutCall& c) {
    const FloorClaimRow* claim = floor_claim(c.ctx.currentFloor);
    if (claim == nullptr) return no_floor(c);
    const BodySpots spots = body_spots(c, body_half_of(mob_def(kPersonKind), 0), false);
    if (spots.count == 0) return reply(c, 0, vec3{}, "");
    FloorClaimRow one = *claim;
    one.population = 1;
    for (std::uint8_t& m : one.mix) m = 0;
    one.mix[c.row < kSocietyCount ? c.row : 0] = 1;
    NpcPool& pool = *c.ctx.pool;
    Registry& reg = *c.ctx.ecs;
    std::uint32_t done = 0;
    NpcId firstId = kInvalidNpc;
    vec3 first{};
    for (std::uint32_t i = 0; i < spots.count; ++i) {
        const NpcId id = seed_floor(
            pool, one, (static_cast<std::uint32_t>(c.ctx.tick) * 0x9e3779b9u ^ 0x6e7063u) + i);
        if (id == kInvalidNpc) {
            if (done != 0) break;
            std::snprintf(c.out, c.cap, "put: the record pool is full");
            return false;
        }
        if (c.row >= kSocietyCount) pool.set_faction(id, static_cast<std::uint16_t>(c.row));
        macro_cell_of(spots.at[i], pool.cx(id), pool.cy(id), pool.cz(id));
        const Entity e = embody(reg, pool, id, c.layer);
        if (e == entt::null || !place_body_at(reg, c.world, e, spots.at[i], 0).ok) {
            if (e != entt::null) reg.destroy(e);
            pool.kill(id);
            continue;
        }
        c.ctx.streamer->add_body(*c.ctx.floors, c.ctx.currentFloor, e);
        if (done++ == 0) {
            firstId = id;
            first = spots.at[i];
        }
    }
    char tail[32];
    std::snprintf(tail, sizeof tail, ", record #%u", static_cast<std::uint32_t>(firstId));
    return reply(c, done, first, tail);
}

constexpr float ball_atoms(float r) {
    return 4.0f / 3.0f * std::numbers::pi_v<float> * r * r * r;
}
// шар радиуса 2 м в кубиках
constexpr std::uint32_t kBallMost = static_cast<std::uint32_t>(ball_atoms(2.0f / kVoxelSize));

bool put_matter(const PutCall& c) {
    const float r = std::cbrt(static_cast<float>(c.count) / ball_atoms(1.0f));
    vec3 mid = c.at;
    if (c.where == Where::Ahead) {
        const Look* look = c.ctx.ecs->try_get<const Look>(c.ctx.player);
        mid += (look != nullptr ? look->dir : c.me.fwd) * (1.0f + r * kVoxelSize);
    }
    const int home[3] = {atom_of_metres(mid.x), atom_of_metres(mid.y), atom_of_metres(mid.z)};
    // в шаре на атом шире кубиков заведомо не меньше заказа: обход оболочек кончается всегда
    const int span = static_cast<int>(r) + 2;
    std::vector<std::uint32_t> cells;
    bool solid = false;
    std::uint32_t tried = 0;
    std::uint32_t written = 0;
    for (int shell = 0; tried < c.count; ++shell)
        for (int i = -span; i <= span; ++i)
            for (int j = -span; j <= span; ++j)
                for (int k = -span; k <= span && tried < c.count; ++k) {
                    if (i * i + j * j + k * k != shell) continue;
                    ++tried;
                    const int a[3] = {home[0] + i, home[1] + j, home[2] + k};
                    if (write_matter_atom(c.world, a[0] >> 3, a[1] >> 3, a[2] >> 3, a[0] & 7,
                                          a[1] & 7, a[2] & 7, static_cast<CellType>(c.row),
                                          MatterWriteMode::Replace, &cells, nullptr,
                                          &solid) == MatterAtomStatus::Written)
                        ++written;
                }
    if (written == 0) {
        std::snprintf(c.out, c.cap, "put: %s 0 of %u written - shielded or already so", c.what,
                      c.count);
        return false;
    }
    const auto once = [&] {
        std::sort(cells.begin(), cells.end());
        cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
    };
    once();
    CarveResult fell;
    if (solid && detach_judge_cells(c.world, cells.data(), cells.size(), *c.ctx.carveScratch,
                                    fell) > 0) {
        cells.insert(cells.end(), fell.dirtyCells.begin(), fell.dirtyCells.end());
        once();
    }
    c.ctx.geomChanged(c.ctx.geomUser, GeomWriter::Brush, c.layer, cells,
                      static_cast<std::uint32_t>(c.ctx.tick));
    return reply(c, written, wrap_pos(mid, kWorldExtent), "");
}

bool put_items(const PutCall& c) {
    const ItemId item = item_of_row(c.row + 1);
    const std::uint16_t count = static_cast<std::uint16_t>(c.count);
    char tail[24] = "";
    if (c.charge != kChargeNew)
        std::snprintf(tail, sizeof tail, ", top charge %u", static_cast<std::uint32_t>(c.charge));
    if (c.where != Where::Body) {
        vec3 at{};
        const std::uint32_t laid =
            lay_things(c, item_def(item).prop, 1, [&](const Laid& l) {
                (void)spawn_pickup(*c.ctx.ecs, c.layer, BodyState{.pos = l.pos, .q = l.q}, item,
                                   count, c.charge);
                at = l.pos;
            });
        return reply(c, laid * c.count, at, tail);
    }
    char who[48];
    describe_body(c.ctx, c.body, who, sizeof who);
    const NpcRef* ref = c.ctx.ecs->try_get<const NpcRef>(c.body);
    if (ref == nullptr || !npc_ref_current(*c.ctx.pool, *ref)) {
        std::snprintf(c.out, c.cap, "put: %s has no record, its bag is closed to the console",
                      who);
        return false;
    }
    const std::uint32_t given =
        c.count - inventory_give(c.ctx.pool->inventory(ref->id), item, count, c.charge);
    std::snprintf(c.out, c.cap, "put: %s %u of %u into the bag: %s%s", c.what, given, c.count,
                  who, given > 0 ? tail : " - the bag is full");
    return given > 0;
}

struct PutTable {
    const char* name;
    std::uint32_t rows;
    std::uint32_t most;
    const char* (*row)(std::uint32_t);
    bool (*put)(const PutCall&);
};

constexpr std::uint32_t kThingsMost = 512;

constexpr PutTable kPutTables[] = {
    {"props", kPropCount, kThingsMost, [](std::uint32_t i) { return kPropIds[i]; }, put_props},
    {"containers", kContainerKindCount, kThingsMost,
     [](std::uint32_t i) { return kContainerDefs[i].id; }, put_containers},
    {"mobs", kMobKindCount, kBodiesMost, [](std::uint32_t i) { return kMobTokens[i]; },
     put_mobs},
    {"factions", kFactionCount, kBodiesMost,
     [](std::uint32_t i) { return faction_token(static_cast<std::uint16_t>(i)); },
     put_residents},
    {"materials", kMatCount, kBallMost, [](std::uint32_t i) { return kMatNames[i]; },
     put_matter},
    {"items", kItemCount, 0xFFFF, [](std::uint32_t i) { return kItemIdStrs[i]; }, put_items},
};

const char* row_word(const PutTable& t, const char* address) {
    const std::size_t n = std::strlen(t.name);
    return text_starts(address, t.name) && address[n] == ':' ? address + n + 1 : nullptr;
}

}

bool cmd_put(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
             std::size_t cap) {
    const auto refuse = [&](const char* why, const char* word) {
        std::snprintf(out, cap, "put: %s '%s'", why, word);
        return false;
    };
    const auto usage = [&] {
        std::snprintf(out, cap, "usage: %s", kPutUsage);
        return false;
    };
    if (argc < 2) return usage();
    const PutTable* table = nullptr;
    const char* word = nullptr;
    for (const PutTable& t : kPutTables)
        if (const char* w = row_word(t, argv[1])) {
            table = &t;
            word = w;
        }
    if (table == nullptr) {
        char found[192] = "";
        std::size_t at = 0;
        for (const PutTable& t : kPutTables)
            for (std::uint32_t i = 0; i < t.rows; ++i)
                if (text_eq(argv[1], t.row(i)))
                    app::append_fmt(found, sizeof found, at, " %s:%s", t.name, t.row(i));
        if (at == 0)
            return refuse("tables are props containers mobs factions materials items, not",
                          argv[1]);
        std::snprintf(out, cap, "put: '%s' needs a table:%s", argv[1], found);
        return false;
    }
    std::uint32_t row = 0;
    while (row < table->rows && !text_eq(word, table->row(row))) ++row;
    if (row == table->rows) return refuse("the table has no such row:", argv[1]);

    int cell[3] = {};
    const bool inCell = argc >= 5 && parse_i32(argv[2], cell[0]) &&
                        parse_i32(argv[3], cell[1]) && parse_i32(argv[4], cell[2]);
    const bool placed = !inCell && argc >= 3 && !parse_i32(argv[2], cell[0]);
    const char* const where = placed ? argv[2] : "ahead";
    const int countAt = inCell ? 5 : placed ? 3 : 2;
    const bool charged = table->put == put_items && argc == countAt + 2;
    if (argc > countAt + 1 && !charged) return usage();
    const bool ahead = !inCell && text_eq(where, "ahead");
    const bool self = !inCell && text_eq(where, "self");
    if (!inCell && !ahead && !self && !text_eq(where, "npc") && !text_eq(where, "mob") &&
        mob_kind_from_token(where) == MobKind::Count)
        return usage();
    int count = 1;
    if (argc > countAt &&
        (!parse_i32(argv[countAt], count) || count < 1 ||
         static_cast<std::uint32_t>(count) > table->most)) {
        std::snprintf(out, cap, "put: count for %s is 1..%u, not '%s'", table->name,
                      table->most, argv[countAt]);
        return false;
    }
    int charge = kChargeNew;
    if (charged) {
        const int full = item_charge_max(item_of_row(row + 1));
        if (!parse_i32(argv[countAt + 1], charge) || charge < 0 || charge > full) {
            std::snprintf(out, cap, "put: charge for %s is 0..%d, not '%s'", argv[1], full,
                          argv[countAt + 1]);
            return false;
        }
    }
    if (!has_player(ctx) || ctx.pool == nullptr || ctx.stack == nullptr ||
        ctx.floors == nullptr || ctx.streamer == nullptr || ctx.carveScratch == nullptr ||
        ctx.geomChanged == nullptr) {
        std::snprintf(out, cap, "put: no live player or floor wiring");
        return false;
    }
    const Registry& reg = *ctx.ecs;
    const Transform& me = reg.get<const Transform>(ctx.player);
    if (!ctx.stack->valid(me.layer)) {
        std::snprintf(out, cap, "put: player layer not loaded");
        return false;
    }
    char what[48];
    std::snprintf(what, sizeof what, "%s:%s", table->name, table->row(row));
    World& world = ctx.stack->layer(me.layer);
    const GravityFrame gf = steer_frame_of(&world.gravity());
    PutCall c{.ctx = ctx,
              .world = world,
              .layer = me.layer,
              .gf = gf,
              .me = carrier_frame(reg, ctx.player, gf),
              .at = me.pos,
              .row = row,
              .count = static_cast<std::uint32_t>(count),
              .charge = static_cast<std::uint16_t>(charge),
              .what = what,
              .out = out,
              .cap = cap};
    if (inCell) {
        c.where = Where::Cell;
        c.at = macro_cell_centre(static_cast<std::uint8_t>(wrap_macro(cell[0])),
                                 static_cast<std::uint8_t>(wrap_macro(cell[1])),
                                 static_cast<std::uint8_t>(wrap_macro(cell[2])));
    } else if (!ahead) {
        float dist = 0.0f;
        c.where = Where::Body;
        c.body = self ? ctx.player : nearest_body(ctx, where, dist);
        if (c.body == entt::null) return refuse("no live body on this layer:", where);
        c.at = reg.get<const Transform>(c.body).pos;
    }
    return table->put(c);
}

std::uint32_t complete_put(const ConsoleContext&, int argIndex, const char* prefix,
                           const char** out, std::uint32_t cap) {
    std::uint32_t n = 0;
    if (argIndex == 2) {
        if (cap > 0 && text_starts("ahead", prefix)) out[n++] = "ahead";
        return n + complete_body(prefix, out + n, cap - n);
    }
    if (argIndex != 1) return 0;
    // окно консоли держит указатели до 16 строк, а составного имени нет ни в одной таблице
    static char names[16][48];
    const auto offer = [&](const char* table, const char* row) {
        if (n >= cap || n >= std::size(names)) return;
        std::snprintf(names[n], sizeof names[n], "%s:%s", table, row);
        out[n] = names[n];
        ++n;
    };
    for (const PutTable& t : kPutTables) {
        const char* const word = row_word(t, prefix);
        if (word == nullptr) {
            if (text_starts(t.name, prefix)) offer(t.name, "");
            continue;
        }
        for (std::uint32_t i = 0; i < t.rows; ++i) {
            if (t.put == put_mobs && has_flag(kMobTable[i].aiFlags, AiFlag::Recorded)) continue;
            if (text_starts(t.row(i), word)) offer(t.name, t.row(i));
        }
    }
    return n;
}

}
