#include "game/antourage/antourage.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "ecs/mesh_catalog.h"
#include "sim/physics.h"
#include "world/anchor.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/world.h"

namespace giga::game {

namespace {


struct WalkCell { int x, y, z; };

int cell_axis(const WalkCell& c, int axis) {
    return axis == 0 ? c.x : axis == 1 ? c.y : c.z;
}
// One WRAPPED step along a world axis: the torus wraps all three, so no caller
// keeps an out-of-range coordinate around.
WalkCell stepped(const WalkCell& c, int axis, int d) {
    WalkCell r = c;
    if (axis == 0) r.x = wrap_macro(r.x + d);
    else if (axis == 1) r.y = wrap_macro(r.y + d);
    else r.z = wrap_macro(r.z + d);
    return r;
}
// шаг БЕЗ wrap — для пролёта: дальний конец — ближайший образ, иначе меш — призрак через шов
WalkCell offset(const WalkCell& c, int axis, int d) {
    WalkCell r = c;
    if (axis == 0) r.x += d;
    else if (axis == 1) r.y += d;
    else r.z += d;
    return r;
}
WalkCell wrap_all(const WalkCell& c) {
    return {wrap_macro(c.x), wrap_macro(c.y), wrap_macro(c.z)};
}
void vec_set(vec3& v, int axis, float s) { vec_axis(v, axis) = s; }
void vec_add(vec3& v, int axis, float s) { vec_axis(v, axis) += s; }

// The wall a run ALONG gravity hugs: a tangent axis and which side of it.
// axis < 0 means "no wall" — a vertical run with nothing to hug is not a run.
struct Wall { int axis = -1; int sign = 0; };

// Faces compare in the FRAME's terms: the smaller key is the one further DOWN,
// whichever way down happens to point.
float down_key(const GravityFrame& f, float coord) {
    return coord * static_cast<float>(f.upSign);
}

bool is_air(const MacroGrid& g, const WalkCell& c) {
    return g.cell(c.x, c.y, c.z) == kCellAir;
}

// Can a hanging thing live in this cell? Air, ceiling on the UP side, air on
// the DOWN side — the wire/cloth candidate test.
bool hug_ok(const MacroGrid& g, const GravityFrame& f, const WalkCell& c) {
    return is_air(g, c) && !is_air(g, stepped(c, f.axis, f.upSign)) &&
           is_air(g, stepped(c, f.axis, -f.upSign));
}



float ceiling_face(const MacroGrid& g, const GravityFrame& f, const WalkCell& c,
                   bool centreOnly) {
    const WalkCell cc = stepped(c, f.axis, f.upSign);
    const int s =
        g.mask(cc.x, cc.y, cc.z).face_layer(f.axis, -f.upSign, centreOnly);
    if (s < 0) return -1.0f;
    // The boundary of that sub-layer on the AIR side of the ceiling.
    const int edge = f.upSign > 0 ? s : s + 1;
    return static_cast<float>(cell_axis(cc, f.axis)) * kCellSize +
           static_cast<float>(edge) * (kCellSize / static_cast<float>(kSubDim));
}








constexpr int kPipeCellBudget = 3000;
constexpr int kPipeOutlets = 700;
// кап длины ветки за магистралью, клеток: без него первые отводы съедают весь бюджет длинными трубами
constexpr int kPipeBranchCells = 8;
// число котельных = число компонент сети: каждая растит своё дерево
constexpr int kPipeSources = 3;
constexpr int kPipeBracketEvery = 3; // cells between visible clamps
constexpr int kPipeMaxRun = 4096;    // guard on a pathological trace

struct NetNode {
    std::int32_t pred = -2;   // -2 = impossible, -3 = possible/unvisited, -1 = source, else predecessor state
    std::uint8_t inNet = 0;
    std::uint8_t axis = 0;    // move axis; 0xFF marks a same-cell face change
    std::uint8_t deg = 0;
};

WalkCell cell_of(std::size_t idx) {
    return {static_cast<int>(idx % kMacroDim),
            static_cast<int>((idx / kMacroDim) % kMacroDim),
            static_cast<int>(idx / (kMacroDim * kMacroDim))};
}

inline std::size_t state_of(std::size_t cellIdx, int face) {
    return cellIdx * 6u + static_cast<std::size_t>(face);
}

bool can_hug(const MacroGrid& g, const WalkCell& c, int face) {
    if (!is_air(g, c)) return false;
    const int ax = anchor_face_axis(static_cast<std::uint8_t>(face));
    const int dr = anchor_face_dir(static_cast<std::uint8_t>(face));
    const WalkCell anchor = stepped(c, ax, -dr);
    if (is_air(g, anchor)) return false;
    return g.mask(anchor.x, anchor.y, anchor.z).face_layer(ax, dr, true) >= 0;
}

// The world point a pipe sits at inside `c` on `face`: cell centre on the two
// free axes, the REAL surface plus a radius on the third.
vec3 pipe_point(const MacroGrid& g, const WalkCell& c, int face) {
    const int ax = anchor_face_axis(static_cast<std::uint8_t>(face));
    const int dr = anchor_face_dir(static_cast<std::uint8_t>(face));
    vec3 p{static_cast<float>(c.x) * kCellSize + 1.0f,
           static_cast<float>(c.y) * kCellSize + 1.0f,
           static_cast<float>(c.z) * kCellSize + 1.0f};
    const WalkCell anchor = stepped(c, ax, -dr);
    const int s = g.mask(anchor.x, anchor.y, anchor.z).face_layer(ax, dr, true);
    if (s < 0) return p;
    const int edge = dr < 0 ? s : s + 1;
    const float face_m =
        static_cast<float>(cell_axis(c, ax) - dr) * kCellSize +
        static_cast<float>(edge) * (kCellSize / static_cast<float>(kSubDim));
    vec_set(p, ax, face_m + static_cast<float>(dr) * (kPipeRadius + 0.04f));
    return p;
}

WalkCell face_anchor(const WalkCell& c, int face) {
    return stepped(c, anchor_face_axis(static_cast<std::uint8_t>(face)),
                   -anchor_face_dir(static_cast<std::uint8_t>(face)));
}

// Два (грань, опора) — фитинг колена честно держится за ОБЕ грани, которые
// соединяет (D.1); прямой кусок передаёт одну пару дважды.
void push_box(AntourageBake& out, vec3 pos, vec3 scale, std::uint8_t face0,
              const WalkCell& anchor0, std::uint8_t face1,
              const WalkCell& anchor1, CellType mat = material_row("pipe_metal")) {
    AntourageInstance b{};
    b.pos = pos;
    b.scale = scale;
    b.shape = static_cast<std::uint8_t>(kMeshBox);
    b.matId = static_cast<std::uint8_t>(mat);
    b.a0 = anchor_centre(anchor0.x, anchor0.y, anchor0.z, face0);
    b.a1 = anchor_centre(anchor1.x, anchor1.y, anchor1.z, face1);
    out.instances.push_back(b);
}

void bake_pipes(const World& w, const GravityFrame& f, std::uint32_t fseed,
                int budget, AntourageBake& out) {
    const MacroGrid& g = w.grid();
    std::vector<NetNode> net(kMacroCells * 6u);
    std::vector<std::uint32_t> nodes;
    nodes.reserve(1u << 15);

    const int kFaces = 5;
    const int faceOrder[kFaces] = {
        anchor_face_pack(f.axis, -f.upSign),
        anchor_face_pack(f.tanA, -1), anchor_face_pack(f.tanA, 1),
        anchor_face_pack(f.tanB, -1), anchor_face_pack(f.tanB, 1),
    };
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) {
                const WalkCell c{x, y, z};
                if (!is_air(g, c)) continue;
                const std::size_t ci = macro_index(x, y, z);
                for (int fi = 0; fi < kFaces; ++fi) {
                    const int face = faceOrder[fi];
                    if (!can_hug(g, c, face)) continue;
                    const std::size_t st = state_of(ci, face);
                    net[st].pred = -3;
                    nodes.push_back(static_cast<std::uint32_t>(st));
                }
            }
    if (nodes.size() < 64) return;

    // поворот втрое дороже прямого шага: иначе путь зигзагует между гранями внутри одной клетки
    constexpr int kStraightCost = 1;
    constexpr int kBendCost = 3;
    constexpr int kBuckets = kBendCost + 1;
    std::vector<std::uint32_t> bucket[kBuckets];
    std::vector<std::uint16_t> dist(net.size(), 0xFFFFu);
    std::vector<std::uint32_t> byBand[kPipeSources];
    {
        const int bandSpan = kMacroDim / kPipeSources;
        for (std::uint32_t st : nodes) {
            const std::size_t ci = st / 6u;
            const int cx = static_cast<int>(ci % kMacroDim);
            const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
            const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
            const int along = f.axis == 0 ? cx : f.axis == 1 ? cy : cz;
            int b = along / bandSpan;
            if (b >= kPipeSources) b = kPipeSources - 1;
            byBand[b].push_back(st);
        }
    }
    for (int s = 0; s < kPipeSources; ++s) {
        const std::uint32_t h =
            hash_u32(fseed ^ (static_cast<std::uint32_t>(s) * 0x9E3779B9u));
        const std::vector<std::uint32_t>& pool =
            byBand[s].empty() ? nodes : byBand[s];
        const std::uint32_t pick = pool[h % pool.size()];
        if (net[pick].pred != -3) continue;
        net[pick].pred = -1;
        dist[pick] = 0;
        bucket[0].push_back(pick);
    }
    bool any = false;
    for (int b = 0; b < kBuckets && !any; ++b) any = !bucket[b].empty();
    if (!any) return;
    // Dial's buckets: costs are tiny and bounded, so a ring of four lists is a
    // priority queue with no heap and no allocation per node.
    for (std::uint32_t d = 0; d < 0xFFFEu; ++d) {
        std::vector<std::uint32_t>& cur = bucket[d % kBuckets];
        for (std::size_t head = 0; head < cur.size(); ++head) {
            const std::uint32_t st = cur[head];
            if (dist[st] != d) continue;        // stale entry, already improved
            const std::size_t ci = st / 6u;
            const int face = static_cast<int>(st % 6u);
            const WalkCell c = cell_of(ci);
            const int fax = anchor_face_axis(static_cast<std::uint8_t>(face));
            auto relax = [&](std::size_t ns, std::uint32_t cost, int axis) {
                if (net[ns].pred == -2) return;             // not a place a pipe fits
                const std::uint32_t nd = d + cost;
                if (nd >= 0xFFFFu || nd >= dist[ns]) return;
                dist[ns] = static_cast<std::uint16_t>(nd);
                net[ns].pred = static_cast<std::int32_t>(st);
                net[ns].axis = static_cast<std::uint8_t>(axis);
                bucket[nd % kBuckets].push_back(static_cast<std::uint32_t>(ns));
            };
            // (a) along the surface
            for (int axis = 0; axis < 3; ++axis) {
                if (axis == fax) continue;
                for (int sgn = -1; sgn <= 1; sgn += 2) {
                    const WalkCell n = stepped(c, axis, sgn);
                    relax(state_of(macro_index(n.x, n.y, n.z), face),
                          kStraightCost, axis);
                }
            }
            // (b) around a corner, same cell — the expensive move
            for (int fi = 0; fi < kFaces; ++fi) {
                const int other = faceOrder[fi];
                if (other == face) continue;
                relax(state_of(ci, other), kBendCost, 0xFF);
            }
        }
        cur.clear();
        bool more = false;
        for (int b = 0; b < kBuckets && !more; ++b) more = !bucket[b].empty();
        if (!more) break;
    }

    std::uint32_t cells = 0;
    std::vector<std::int32_t> path;
    const int outlets = (kPipeOutlets * budget) / kPipeCellBudget > 0
                            ? (kPipeOutlets * budget) / kPipeCellBudget
                            : 1;
    for (int o = 0; o < outlets && cells < static_cast<std::uint32_t>(budget); ++o) {
        const std::uint32_t h = hash_u32(fseed ^ 0x5BD1E995u ^
                                         (static_cast<std::uint32_t>(o) * 0x9E3779B9u));
        std::int32_t cur = static_cast<std::int32_t>(nodes[h % nodes.size()]);
        if (net[cur].pred == -3) continue;      // the mains never reached it
        path.clear();
        while (!net[cur].inNet && static_cast<int>(path.size()) < kPipeMaxRun) {
            path.push_back(cur);
            if (net[cur].pred < 0) break;       // reached the plant
            cur = net[cur].pred;
        }
        if (path.empty()) continue;
        std::size_t take = path.size();
        if (take > static_cast<std::size_t>(kPipeBranchCells))
            take = static_cast<std::size_t>(kPipeBranchCells);
        for (std::size_t i = path.size() - take; i < path.size(); ++i) {
            const std::int32_t st2 = path[i];
            if (net[st2].inNet) continue;
            net[st2].inNet = 1;
            ++cells;
            const std::int32_t p = net[st2].pred;
            if (p < 0) continue;
            ++net[p].deg;
            ++net[st2].deg;
        }
    }
    out.pipeCells += cells;

    auto linked = [&](std::size_t a, std::size_t b) {
        if (!net[a].inNet || !net[b].inNet) return false;
        return net[a].pred == static_cast<std::int32_t>(b) ||
               net[b].pred == static_cast<std::int32_t>(a);
    };
    int sinceBracket = 0;
    for (std::uint32_t st : nodes) {
        const NetNode& n = net[st];
        if (!n.inNet) continue;
        const std::size_t ci = st / 6u;
        const int face = static_cast<int>(st % 6u);
        const WalkCell c = cell_of(ci);
        const int fax = anchor_face_axis(static_cast<std::uint8_t>(face));
        const vec3 a = pipe_point(g, c, face);
        const WalkCell an = face_anchor(c, face);
        const float d = 2.0f * kPipeRadius;

        // The neighbourhood: which of the four in-surface directions carry pipe.
        struct Link { int axis; int sgn; };
        Link link[4];
        int links = 0;
        for (int axis = 0; axis < 3; ++axis) {
            if (axis == fax) continue;
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                const WalkCell nb = stepped(c, axis, sgn);
                if (linked(st, state_of(macro_index(nb.x, nb.y, nb.z), face)))
                    link[links++] = Link{axis, sgn};
            }
        }
        bool bends = false;
        for (int fi = 0; fi < kFaces; ++fi) {
            const int other = faceOrder[fi];
            if (other == face) continue;
            const std::size_t os = state_of(ci, other);
            if (!linked(st, os)) continue;
            bends = true;
            if (st < os) continue;      // one fitting per pair, not two
            const vec3 b = pipe_point(g, c, other);
            vec3 lo{std::fmin(a.x, b.x), std::fmin(a.y, b.y), std::fmin(a.z, b.z)};
            vec3 hi{std::fmax(a.x, b.x), std::fmax(a.y, b.y), std::fmax(a.z, b.z)};
            push_box(out, (lo + hi) * 0.5f,
                     vec3{hi.x - lo.x + d, hi.y - lo.y + d, hi.z - lo.z + d},
                     static_cast<std::uint8_t>(face), an,
                     static_cast<std::uint8_t>(other),
                     face_anchor(c, other));
        }

        auto emit_pipe = [&](int axis, float len, vec3 pos) {
            AntourageInstance inst{};
            inst.pos = pos;
            inst.scale = vec3{d, d, d};
            vec_set(inst.scale, axis, len);
            inst.shape = static_cast<std::uint8_t>(
                axis == 0 ? kMeshCylinderX : axis == 1 ? kMeshCylinderY
                                                       : kMeshCylinderZ);
            inst.matId = static_cast<std::uint8_t>(material_row("pipe_metal"));
            inst.a0 = inst.a1 = anchor_centre(
                an.x, an.y, an.z, static_cast<std::uint8_t>(face));
            out.instances.push_back(inst);
        };

        for (int i = 0; i < links; ++i) {
            const WalkCell nb = stepped(c, link[i].axis, link[i].sgn);
            const std::size_t ns = state_of(macro_index(nb.x, nb.y, nb.z), face);
            if (ns < st) continue;                  // the other side draws it
            const vec3 nbPos = pipe_point(g, nb, face);
            const float mine = vec_axis(a, fax);
            const float theirs = vec_axis(nbPos, fax);
            const float step = theirs - mine;
            if (std::fabs(step) < 0.05f) continue;
            vec3 jog = a;
            vec_add(jog, link[i].axis,
                    static_cast<float>(link[i].sgn) * 0.5f * kCellSize);
            vec_set(jog, fax, mine + step * 0.5f);
            // A FITTING, not a run: it spans away from the surface by design,
            // so it must not be measured by the rule that says a run hugs.
            vec3 sc{d, d, d};
            vec_set(sc, fax, std::fabs(step) + d);
            push_box(out, jog, sc, static_cast<std::uint8_t>(face), an,
                     static_cast<std::uint8_t>(face), an);
        }

        const bool straight = links == 2 && !bends &&
                              link[0].axis == link[1].axis &&
                              link[0].sgn == -link[1].sgn;
        if (straight) {
            emit_pipe(link[0].axis, kCellSize + 0.1f, a);
        } else {
            // Half a cell toward each neighbour, from this cell's own centre.
            for (int i = 0; i < links; ++i) {
                vec3 pos = a;
                vec_add(pos, link[i].axis,
                        static_cast<float>(link[i].sgn) * 0.25f * kCellSize);
                emit_pipe(link[i].axis, 0.5f * kCellSize + 0.05f, pos);
            }
            // The hub: what the half-links meet in. An END (one link, or none
            // but a bend) gets a cap, a tee or a cross gets a body.
            const float hub = links >= 3 ? 2.4f * kPipeRadius
                            : links == 2 ? 2.1f * kPipeRadius
                                         : 1.8f * kPipeRadius;
            push_box(out, a, vec3{hub, hub, hub},
                     static_cast<std::uint8_t>(face), an,
                     static_cast<std::uint8_t>(face), an,
                     links >= 2 ? material_row("pipe_metal") : material_row("rust"));
            sinceBracket = 0;
            continue;
        }

        if (++sinceBracket >= kPipeBracketEvery) {
            sinceBracket = 0;
            vec3 clamp = a;
            vec_add(clamp, fax, static_cast<float>(-anchor_face_dir(static_cast<std::uint8_t>(face))) *
                                    kPipeRadius);
            push_box(out, clamp, vec3{1.5f * kPipeRadius, 1.5f * kPipeRadius,
                                      1.5f * kPipeRadius},
                     static_cast<std::uint8_t>(face), an,
                     static_cast<std::uint8_t>(face), an, material_row("rust"));
        }
    }
}

constexpr int kWireSpanMin = 3;
constexpr int kWireSpanMax = 7;
constexpr int kWireTriesPerRoomish = 12000; // draws over the whole floor

vec3 anchor_point(const GravityFrame& f, const WalkCell& c, float face,
                  float lift) {
    vec3 p{};
    vec_set(p, f.tanA,
            (static_cast<float>(cell_axis(c, f.tanA)) + 0.5f) * kCellSize);
    vec_set(p, f.tanB,
            (static_cast<float>(cell_axis(c, f.tanB)) + 0.5f) * kCellSize);
    vec_set(p, f.axis, face + static_cast<float>(f.upSign) * lift);
    return p;
}

void bake_wires(const World& w, const GravityFrame& f, std::uint32_t fseed,
                int tries, AntourageBake& out) {
    const MacroGrid& g = w.grid();
    // Air under a ceiling AND over more air (hug_ok): wires belong over walkable
    // space, not inside the one-cell crevices the attic hole-punch leaves.
    for (int t = 0; t < tries; ++t) {
        const std::uint32_t h = hash_u32(fseed ^ (static_cast<std::uint32_t>(t) *
                                             0x9E3779B9u));
        const WalkCell c0{static_cast<int>(h & 127u),
                          static_cast<int>((h >> 7) & 127u),
                          static_cast<int>((h >> 14) & 127u)};
        const int span = kWireSpanMin +
                         static_cast<int>((h >> 21) %
                                          (kWireSpanMax - kWireSpanMin + 1u));
        const int spanAxis = ((h >> 27) & 1u) ? f.tanA : f.tanB;
        const WalkCell c1 = offset(c0, spanAxis, span); // unwrapped: see offset()
        if (!hug_ok(g, f, c0)) continue;
        if (!hug_ok(g, f, c1)) continue;
        bool clear = true;
        for (int u = 1; u < span && clear; ++u)
            clear = is_air(g, offset(c0, spanAxis, u));
        if (!clear) continue;

        const float face0 = ceiling_face(g, f, c0, true);
        const float face1 = ceiling_face(g, f, c1, true);
        if (face0 < 0.0f || face1 < 0.0f) continue;

        const WalkCell h0 = wrap_all(stepped(c0, f.axis, f.upSign));
        const WalkCell h1 = wrap_all(stepped(c1, f.axis, f.upSign));
        WireChain c{};
        {
            const std::uint8_t hangFace = anchor_face_pack(f.axis, -f.upSign);
            c.a0 = anchor_centre(h0.x, h0.y, h0.z, hangFace);
            c.a1 = anchor_centre(h1.x, h1.y, h1.z, hangFace);
        }
        const vec3 a = anchor_point(f, c0, face0, 0.12f);
        const vec3 b = anchor_point(f, c1, face1, 0.12f);
        const float spanM = static_cast<float>(span) * kCellSize;
        const float sag = f.pull ? 0.15f * spanM : 0.0f;
        const float up = static_cast<float>(f.upSign);
        for (int i = 0; i < kWirePoints; ++i) {
            const float s = static_cast<float>(i) /
                            static_cast<float>(kWirePoints - 1);
            vec3 p = a + (b - a) * s;
            // parabola ≈ catenary
            vec_add(p, f.axis, -up * (sag * 4.0f * s * (1.0f - s)));
            c.p[i] = p;
        }
        c.restLen = (f.pull ? spanM * 1.02f : spanM) /
                    static_cast<float>(kWirePoints - 1);
        c.matId = static_cast<std::uint8_t>(material_row("rubber"));
        out.wires.push_back(c);
    }
}

constexpr int kClothTries = 6000;       // draws over the whole floor
constexpr float kClothWidthM = 1.8f;    // across, metres
constexpr float kClothDropM = 1.6f;     // hang, metres

void bake_cloths(const World& w, const GravityFrame& f, std::uint32_t fseed,
                 int tries, AntourageBake& out) {
    const MacroGrid& g = w.grid();
    for (int t = 0; t < tries; ++t) {
        const std::uint32_t h = hash_u32(fseed ^ (static_cast<std::uint32_t>(t) *
                                             0x9E3779B9u));
        const WalkCell c0{static_cast<int>(h & 127u),
                          static_cast<int>((h >> 7) & 127u),
                          static_cast<int>((h >> 14) & 127u)};
        const int spanAxis = ((h >> 27) & 1u) ? f.tanA : f.tanB;
        const WalkCell c1 = offset(c0, spanAxis, 1); // unwrapped: see offset()
        // Density roll: curtains are an accent, not a jungle — wires own the
        // ceilings, a sheet appears roughly once per eight candidate spots.
        if (((h >> 21) & 7u) != 0u) continue;
        // Both top-corner cells and the span between them under real ceiling.
        if (!hug_ok(g, f, c0)) continue;
        if (!hug_ok(g, f, c1)) continue;
        const float face0 = ceiling_face(g, f, c0, true);
        const float face1 = ceiling_face(g, f, c1, true);
        if (face0 < 0.0f || face1 < 0.0f) continue;

        const WalkCell h0 = wrap_all(stepped(c0, f.axis, f.upSign));
        const WalkCell h1 = wrap_all(stepped(c1, f.axis, f.upSign));
        ClothSheet s{};
        {
            const std::uint8_t hangFace = anchor_face_pack(f.axis, -f.upSign);
            s.a0 = anchor_centre(h0.x, h0.y, h0.z, hangFace);
            s.a1 = anchor_centre(h1.x, h1.y, h1.z, hangFace);
        }
        // Top edge: centred between the two cells, sunk to whichever real face
        // is further DOWN so no corner pins into air.
        const float up = static_cast<float>(f.upSign);
        const float face = down_key(f, face0) < down_key(f, face1) ? face0 : face1;
        vec3 mid = anchor_point(f, c0, face, 0.10f);
        vec_add(mid, spanAxis, 0.5f * kCellSize);
        vec3 across{};
        vec_set(across, spanAxis, 1.0f);
        s.restX = kClothWidthM / static_cast<float>(kClothW - 1);
        s.restY = kClothDropM / static_cast<float>(kClothH - 1);
        // The sheet's DROP is shape, not force: a curtain keeps the plane it was
        // hung in even with no pull (only the wire's sag is a force, above).
        for (int r = 0; r < kClothH; ++r)
            for (int c = 0; c < kClothW; ++c) {
                const float t01 = static_cast<float>(c) /
                                      static_cast<float>(kClothW - 1) -
                                  0.5f;
                vec3 p = mid + across * (t01 * kClothWidthM);
                vec_add(p, f.axis, -up * (static_cast<float>(r) * s.restY));
                s.p[r * kClothW + c] = p;
            }
        s.pinMask = 0xFFu; // the top row
        s.matId = static_cast<std::uint8_t>(material_row("fabric"));
        out.cloths.push_back(s);
    }
}

} // namespace

void bake_antourage(const World& w, int number, unsigned seed,
                    AntourageBake& out) {
    GravityFrame frames[kMaxGravityFrames];
    const int n = gravity_frames(w.gravity(), frames);
    const std::uint32_t fseed =
        giga::hash_u32(static_cast<std::uint32_t>(seed) ^
                       (static_cast<std::uint32_t>(number) * 0xA24BAED1u));
    for (int i = 0; i < n; ++i) {
        const GravityFrame& f = frames[i];
        const std::uint32_t fs =
            i == 0 ? fseed
                   : hash_u32(fseed ^ static_cast<std::uint32_t>(i) * 0x2545F491u);
        bake_pipes(w, f, fs, kPipeCellBudget / n, out);
        bake_wires(w, f, hash_u32(fs ^ 0x5A303B0Du), kWireTriesPerRoomish / n, out);
        bake_cloths(w, f, hash_u32(fs ^ 0x7C0FFEE1u), kClothTries / n, out);
    }
}

void antourage_detach_step(const World& w, std::vector<DetachedPiece>& pieces,
                           float dt) {
    if (pieces.empty() || !(dt > 0.0f) || !std::isfinite(dt)) return;
    for (std::size_t i = 0; i < pieces.size();) {
        DetachedPiece& d = pieces[i];
        d.life -= dt;
        if (d.life <= 0.0f) {           // spent: swap-erase keeps the array dense
            d = pieces.back();
            pieces.pop_back();
            continue;
        }
        d.vel = d.vel + w.gravity().at(d.pos) * dt;
        const vec3 half = d.scale * 0.5f;
        if (aabb_overlaps_solid(w, d.pos, half)) {
            d.pos = d.pos + d.vel * dt;
            d.yaw += d.spin * dt;
            ++i;
            continue;
        }
        bool grounded = false;
        for (int a = 0; a < 3; ++a) {
            vec3 next = d.pos;
            vec_add(next, a, vec_axis(d.vel, a) * dt);
            if (!aabb_overlaps_solid(w, next, half)) {
                d.pos = next;
                continue;
            }
            vec_set(d.vel, a, vec_axis(d.vel, a) * -0.18f);
            grounded = true;
        }
        if (grounded) {
            d.vel = d.vel * 0.6f;
            d.spin *= 0.5f;
        }
        d.yaw += d.spin * dt;
        ++i;
    }
}

static bool antourage_alive(const WireChain& c) { return wire_live_pins(c) != 0u; }
static bool antourage_alive(const ClothSheet& s) { return cloth_live_pins(s) != 0u; }

namespace {

std::uint32_t anchor_cell(const SubVoxelAnchor& a) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(a.cx), wrap_macro(a.cy), wrap_macro(a.cz)));
}

bool same_anchor(const SubVoxelAnchor& a, const SubVoxelAnchor& b) {
    return anchor_cell(a) == anchor_cell(b) && a.face == b.face &&
           a.subX == b.subX && a.subY == b.subY && a.subZ == b.subZ;
}

std::uint8_t& loose_of(AntourageBake& b, const AntourageEnd& e) {
    switch (e.kind) {
    case AntourageKind::Wire: return b.wires[e.index].loose;
    case AntourageKind::Cloth: return b.cloths[e.index].loose;
    case AntourageKind::Piece: break;
    }
    return b.instances[e.index].loose;
}

template <class T>
void index_pair(std::vector<AntourageEnd>& out, const std::vector<T>& rows,
                AntourageKind kind) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const T& r = rows[i];
        const std::uint32_t idx = static_cast<std::uint32_t>(i);
        if (same_anchor(r.a0, r.a1)) {
            out.push_back({anchor_cell(r.a0), idx, kind,
                           static_cast<std::uint8_t>(kLooseA0 | kLooseA1)});
            continue;
        }
        out.push_back({anchor_cell(r.a0), idx, kind, kLooseA0});
        out.push_back({anchor_cell(r.a1), idx, kind, kLooseA1});
    }
}

const SubVoxelAnchor& end_anchor(const AntourageBake& b, const AntourageEnd& e) {
    const bool first = (e.bits & kLooseA0) != 0;
    switch (e.kind) {
    case AntourageKind::Wire: return first ? b.wires[e.index].a0 : b.wires[e.index].a1;
    case AntourageKind::Cloth: return first ? b.cloths[e.index].a0 : b.cloths[e.index].a1;
    case AntourageKind::Piece: break;
    }
    return first ? b.instances[e.index].a0 : b.instances[e.index].a1;
}

static std::uint32_t atoms_of(float units) {
    return units > 1.0f ? static_cast<std::uint32_t>(std::ceil(units)) : 1u;
}

bool let_go(const World& w, AntourageBake& b, const AntourageEnd& e,
            ParticleBurstQueue* bursts, std::uint32_t seed,
            std::vector<DetachedPiece>* fell) {
    std::uint8_t& loose = loose_of(b, e);
    if ((loose & e.bits) == e.bits) return false;
    auto fall = [&](vec3 at) { return normalize(w.gravity().at(at)) * kBurstAim; };
    const std::uint32_t i = e.index;
    if (e.kind == AntourageKind::Wire) {
        WireChain& c = b.wires[i];
        const bool was = antourage_alive(c);
        loose |= e.bits;
        if (!was || antourage_alive(c)) return false;
        const vec3 mid = c.p[kWirePoints / 2];
        if (bursts != nullptr)
            push_broken(*bursts, c.matId, mid, fall(mid),
                        atoms_of(c.restLen * static_cast<float>(kWirePoints - 1) / kVoxelSize),
                        seed ^ i * 0x9E3779B9u);
        return true;
    }
    if (e.kind == AntourageKind::Cloth) {
        ClothSheet& s = b.cloths[i];
        const bool was = antourage_alive(s);
        loose |= e.bits;
        if (!was || antourage_alive(s)) return false;
        const vec3 mid = s.p[kClothPoints / 2];
        if (bursts != nullptr)
            push_broken(*bursts, s.matId, mid, fall(mid),
                        atoms_of(s.restX * static_cast<float>(kClothW - 1) * s.restY *
                                 static_cast<float>(kClothH - 1) / (kVoxelSize * kVoxelSize)),
                        seed ^ i * 0x9E3779B9u);
        return true;
    }
    AntourageInstance& it = b.instances[i];
    const bool was = antourage_alive(it);
    loose |= e.bits;
    if (!was) return false;
    if (bursts != nullptr)
        push_broken(*bursts, it.matId, it.pos, fall(it.pos),
                    atoms_of(it.scale.x * it.scale.y * it.scale.z /
                             (kVoxelSize * kVoxelSize * kVoxelSize)),
                    seed ^ i * 0x9E3779B9u);
    if (fell != nullptr) {
        const std::uint32_t h = hash_u32(seed ^ i * 0x27220A95u);
        DetachedPiece d{};
        d.pos = it.pos;
        d.scale = it.scale;
        d.vel = normalize(fall(it.pos)) * 0.6f;
        vec_add(d.vel, anchor_face_axis(it.a0.face),
                static_cast<float>(anchor_face_dir(it.a0.face)) * 0.45f);
        d.spin = (static_cast<float>(h & 255u) / 255.0f - 0.5f) * 2.4f;
        d.life = kAntourageFallSec;
        d.shape = it.shape;
        d.matId = it.matId;
        fell->push_back(d);
    }
    return true;
}

} // namespace

void antourage_index_anchors(const World& w, AntourageBake& b) {
    b.ends.clear();
    b.ends.reserve(2u * (b.instances.size() + b.wires.size() + b.cloths.size()));
    index_pair(b.ends, b.instances, AntourageKind::Piece);
    index_pair(b.ends, b.wires, AntourageKind::Wire);
    index_pair(b.ends, b.cloths, AntourageKind::Cloth);
    std::sort(b.ends.begin(), b.ends.end(),
              [](const AntourageEnd& x, const AntourageEnd& y) {
                  return x.cell < y.cell;
              });
    for (const AntourageEnd& e : b.ends)
        if (!anchor_alive(w, end_anchor(b, e))) loose_of(b, e) |= e.bits;
}

std::uint32_t antourage_anchor_step(const World& w, AntourageBake& b,
                                    std::uint32_t cell, ParticleBurstQueue* bursts,
                                    std::uint32_t seed,
                                    std::vector<DetachedPiece>* fell) {
    auto it = std::lower_bound(
        b.ends.begin(), b.ends.end(), cell,
        [](const AntourageEnd& e, std::uint32_t c) { return e.cell < c; });
    std::uint32_t dead = 0;
    for (; it != b.ends.end() && it->cell == cell; ++it) {
        if (anchor_alive(w, end_anchor(b, *it))) continue;
        if (let_go(w, b, *it, bursts, seed, fell)) ++dead;
    }
    return dead;
}

bool antourage_alive(const AntourageInstance& it) { return it.loose == 0; }

std::uint8_t wire_live_pins(const WireChain& c) {
    std::uint8_t m = c.pinMask;
    if ((c.loose & kLooseA0) != 0) m &= ~std::uint8_t{1u};
    if ((c.loose & kLooseA1) != 0)
        m &= static_cast<std::uint8_t>(~(1u << (kWirePoints - 1)));
    return m;
}

std::uint32_t cloth_live_pins(const ClothSheet& s) {
    std::uint32_t m = s.pinMask;
    constexpr std::uint32_t kLeft = (1u << (kClothW / 2)) - 1u;      // 0x0F
    constexpr std::uint32_t kRight = ((1u << kClothW) - 1u) & ~kLeft; // 0xF0
    if ((s.loose & kLooseA0) != 0) m &= ~kLeft;
    if ((s.loose & kLooseA1) != 0) m &= ~kRight;
    return m;
}

} // namespace giga::game
