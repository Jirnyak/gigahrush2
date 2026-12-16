#include "core/rng.h"
#include "game/mob_spawn.h"


#include <algorithm>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/fast_travel.h"
#include "game/npc_ref.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/wander.h"
#include "sim/physics.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/medium.h"
#include "world/surface.h"
#include "world/world.h"

namespace giga::game {

namespace {


constexpr int kPlaceTries = 24;

constexpr int kRoomTries = 24;

bool placeable(const std::uint32_t* wet, const World& w, int x, int y, int z) {
    if (!floor_standable(w, x, y, z)) return false;
    if (!wet) return true;
    const std::size_t ci =
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    return (wet[ci] & 0xFFFFu) < kWetQuanta;
}

struct LiveBodyCell {
    int c[3];
};

std::vector<LiveBodyCell> collect_live_bodies(const Registry& reg, LayerId layer) {
    std::vector<LiveBodyCell> out;
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        out.push_back(LiveBodyCell{{
            cell_of_metres(tr.pos.x),
            cell_of_metres(tr.pos.y),
            cell_of_metres(tr.pos.z),
        }});
    }
    return out;
}

bool cell_in_hub_safe_zone(const GravityFrame& gf, const int cell[3]) {
    constexpr int kR2 = kMobHubSafeRadiusCells * kMobHubSafeRadiusCells;
    const int ca = wrap_macro(cell[gf.tanA]);
    const int cb = wrap_macro(cell[gf.tanB]);
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0, hb = 0;
        fast_hub_cell(hub, ha, hb);
        const int da = wrap_delta(static_cast<int>(ha), ca, kMacroDim);
        const int db = wrap_delta(static_cast<int>(hb), cb, kMacroDim);
        if (da * da + db * db < kR2) return true;
    }
    return false;
}

bool cell_in_body_safe_zone(const std::vector<LiveBodyCell>& bodies, const int cell[3]) {
    constexpr int kR2 = kMobBodySafeRadiusCells * kMobBodySafeRadiusCells;
    const int cx = wrap_macro(cell[0]);
    const int cy = wrap_macro(cell[1]);
    const int cz = wrap_macro(cell[2]);
    for (const LiveBodyCell& b : bodies) {
        const int dx = wrap_delta(b.c[0], cx, kMacroDim);
        const int dy = wrap_delta(b.c[1], cy, kMacroDim);
        const int dz = wrap_delta(b.c[2], cz, kMacroDim);
        if (dx * dx + dy * dy + dz * dz < kR2) return true;
    }
    return false;
}

bool safe_mob_cell(const GravityFrame& gf, const std::vector<LiveBodyCell>& bodies,
                   const int cell[3]) {
    return !cell_in_hub_safe_zone(gf, cell) && !cell_in_body_safe_zone(bodies, cell);
}

struct Roster {
    std::uint8_t kind[kMobKindCount];
    std::uint32_t cum[kMobKindCount];
    std::uint32_t n = 0;
    std::uint32_t total = 0;
};

void roster_add(Roster& r, std::size_t row, std::uint32_t weight) {
    r.total += weight;
    r.kind[r.n] = static_cast<std::uint8_t>(row);
    r.cum[r.n] = r.total;
    ++r.n;
}



vec3 tier_color(MobTier tier, std::uint32_t jitterKey) {
    static const vec3 kTierHue[static_cast<std::size_t>(MobTier::Count)] = {
        {0.30f, 0.26f, 0.22f}, // Trash  — near-black; chaff should barely register
        {0.42f, 0.30f, 0.18f}, // Light  — dark olive
        {0.56f, 0.26f, 0.15f}, // Medium — dark rust
        {0.68f, 0.14f, 0.13f}, // Heavy  — deep blood
        {0.90f, 0.31f, 0.36f}, // Elite  — samosbor red (kSamosborRed)
        {1.00f, 0.58f, 0.52f}, // Boss   — red-shifted near-white, unmistakable
    };
    std::size_t i = static_cast<std::size_t>(tier);
    if (i >= static_cast<std::size_t>(MobTier::Count)) i = 0;
    vec3 c = kTierHue[i];
    std::uint32_t h = hash_u32(jitterKey);
    float j = (static_cast<float>(h & 0xFFu) / 255.0f - 0.5f) * 0.14f;
    return vec3{clamp01(c.x + j), clamp01(c.y + j), clamp01(c.z + j)};
}

FloorBit anchor_for_floor(int floorZ) {
    struct Anchor { int z; FloorBit bit; };
    static const Anchor kAnchors[] = {
        {-50, FloorBit::ZMinus50}, {-36, FloorBit::ZMinus36},
        {-26, FloorBit::ZMinus26}, {0, FloorBit::Z0},
        {14, FloorBit::ZPlus14},   {30, FloorBit::ZPlus30},
    };
    FloorBit best = FloorBit::Z0;
    int bestD = -1;
    for (const Anchor& a : kAnchors) {
        int d = floorZ - a.z;
        if (d < 0) d = -d;
        if (bestD < 0 || d < bestD) { bestD = d; best = a.bit; }
    }
    return best;
}

vec3 mob_half_extents(MobTier tier) {
    switch (tier) {
        case MobTier::Trash:  return vec3{0.30f, 0.30f, 0.35f};
        case MobTier::Light:  return vec3{0.35f, 0.35f, 0.55f};
        case MobTier::Medium: return vec3{0.42f, 0.42f, 0.80f};
        case MobTier::Heavy:  return vec3{0.55f, 0.55f, 1.00f};
        case MobTier::Elite:  return vec3{0.60f, 0.60f, 1.20f};
        case MobTier::Boss:   return vec3{0.90f, 0.90f, 1.70f};
        default:              return vec3{0.40f, 0.40f, 0.70f};
    }
}

vec3 mob_stand_pos(int cx, int cy, int cz, const vec3& half) {
    return wrap_pos(
        vec3{(static_cast<float>(wrap_macro(cx)) + 0.5f) * kCellSize,
             (static_cast<float>(wrap_macro(cy)) + 0.5f) * kCellSize,
             static_cast<float>(wrap_macro(cz)) * kCellSize + half.z},
        kWorldExtent);
}

vec3 mob_stand_pos(const World& world, int cx, int cy, int cz, const vec3& half) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    vec3 pos{(static_cast<float>(wx) + 0.5f) * kCellSize,
             (static_cast<float>(wy) + 0.5f) * kCellSize,
             (static_cast<float>(wz) + 0.5f) * kCellSize};

    const CellStep d = regime_down(world.gravity().regime);
    if (d.x == 0 && d.y == 0 && d.z == 0) return pos;

    const int upAxis = d.z != 0 ? 2 : (d.y != 0 ? 1 : 0);
    const int upSign = -(d.x + d.y + d.z);
    const int sx = wrap_macro(wx + d.x);
    const int sy = wrap_macro(wy + d.y);
    const int sz = wrap_macro(wz + d.z);
    const SurfaceFace sf = surface_face_at(
        world.grid(), sx, sy, sz, anchor_face_pack(upAxis, upSign));

    float standM = 0.0f;
    if (sf.columns > 0) {
        const int supCoord = upAxis == 0 ? sx : (upAxis == 1 ? sy : sz);
        const int edgeSub =
            upSign > 0 ? static_cast<int>(sf.layer) + 1
                       : static_cast<int>(sf.layer);
        standM = static_cast<float>(supCoord) * kCellSize +
                 static_cast<float>(edgeSub) * kVoxelSize;
    } else {
        const int cellCoord = upAxis == 0 ? wx : (upAxis == 1 ? wy : wz);
        standM = static_cast<float>(cellCoord + (upSign > 0 ? 0 : 1)) * kCellSize;
    }

    if (upAxis == 0) pos.x = standM;
    else if (upAxis == 1) pos.y = standM;
    else pos.z = standM;

    return wrap_pos(stand_centre(world, pos, half), kWorldExtent);
}

// headHash — на голову: общий хеш стаи дал бы всей комнате один цвет и один такт удара
Entity emplace_mob(Registry& reg, const World* world, LayerId layer,
                   MobKind kind, const MobDef& def, std::uint8_t level,
                   int cx, int cy, int cz, std::uint32_t headHash,
                   std::uint8_t packId, std::uint64_t tick) {
    const MobTier tier = static_cast<MobTier>(def.tier);
    const vec3 half = mob_half_extents(tier);
    const std::uint16_t hp = mob_hp_at_level(def.hp, level);

    Entity e = reg.create();
    Transform tr;
    // Centre the body on the cell and sit it on the real support surface.
    tr.pos = world ? mob_stand_pos(*world, cx, cy, cz, half)
                   : mob_stand_pos(cx, cy, cz, half);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{half});
    if (!has_flag(def.aiFlags, AiFlag::Immobile)) {
        reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
        reg.emplace<WanderTarget>(e, WanderTarget{kNoRoom, 0, packId});
    }
    reg.emplace<Renderable>(e, Renderable{tier_color(tier, headHash)});
    reg.emplace<BodyPlan>(e, BodyPlan{FormId::Humanoid});

    // Universal mass ([ecs/components.h]): the table's authored kilograms.
    reg.emplace<Mass>(e, Mass{static_cast<float>(def.massG) * 0.001f});
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(kind), level,
                                  static_cast<std::int16_t>(hp),
                                  static_cast<std::int16_t>(hp), packId});
    Acting act{};
    const std::uint32_t staggerMs = headHash % (def.attackCdMs + 1u);
    act_start(act, kActMaul, ActCarrier{.lenMs = staggerMs}, tick);
    reg.emplace<Acting>(e, act);
    return e;
}

} // namespace

Entity spawn_mob_at(Registry& reg, LayerId layer, MobKind kind,
                    std::uint8_t level, int cx, int cy, int cz,
                    std::uint32_t salt, std::uint64_t tick) {
    if (static_cast<std::size_t>(kind) >= kMobKindCount) return entt::null;
    const MobDef& def = mob_def(kind);
    const std::uint8_t lv = level < 1 ? 1 : (level > 12 ? 12 : level);
    // Same scramble family the pack placer feeds emplace_mob, so two console
    // spawns in a row do not share colour jitter or swing in lockstep.
    const std::uint32_t headHash =
        (salt ^ 0x9e3779b9u) * 0x85ebca6bu + static_cast<std::uint32_t>(kind);
    return emplace_mob(reg, /*world=*/nullptr, layer, kind, def, lv, cx, cy, cz,
                       headHash, /*packId=*/0, tick);
}

std::uint8_t danger_for_hostility(float hostility) {
    float h = hostility < 0.0f ? 0.0f : (hostility > 1.0f ? 1.0f : hostility);
    // 0..1 -> 1..5, so a spec's 0.05 hub reads danger 1 and its 0.90 derelict 5.
    int d = 1 + static_cast<int>(h * 4.0f + 0.5f);
    return static_cast<std::uint8_t>(d < 1 ? 1 : (d > 5 ? 5 : d));
}

std::uint32_t spawn_floor_mobs(Registry& reg, const World& world,
                               int floorNumber, std::uint8_t danger,
                               LayerId layer, std::uint32_t seed,
                               std::uint64_t tick, std::uint32_t cap) {
    const std::uint32_t* wet = medium_level_data(world); // resolved ONCE

    std::uint32_t want =
        static_cast<std::uint32_t>(mob_count_for_floor(floorNumber, danger));
    if (cap != 0 && want > cap) want = cap;
    if (want == 0) return 0;

    const std::uint8_t level = mob_level_for_floor(floorNumber, danger);
    const std::uint8_t floorBit =
        static_cast<std::uint8_t>(anchor_for_floor(floorNumber));

    Roster floorRoster{};
    for (std::size_t i = 0; i < kMobKindCount; ++i) {
        const MobDef& m = kMobTable[i];
        if ((m.floorMask & floorBit) == 0) continue;
        if (m.spawnWeightX10 == 0) continue;
        roster_add(floorRoster, i, m.spawnWeightX10);
    }
    if (floorRoster.n == 0 || floorRoster.total == 0) return 0;

    const FloorRooms* fr = rooms_in_ctx(reg);
    if (fr == nullptr || fr->empty()) {
        std::printf("[mobs] floor %d: no declared rooms — spawn skipped\n",
                    floorNumber);
        return 0;
    }
    // Один байт на комнату, от настоящего счёта комнат (тысячи на падике).
    std::vector<std::uint8_t> packsInRoom(fr->size() + 1, 0u);

    const GravityFrame gf = regime_frame(world.gravity().regime);
    const std::vector<LiveBodyCell> liveBodies = collect_live_bodies(reg, layer);

    std::uint32_t spawned = 0;
    std::uint32_t packSeq = 0;
    const std::uint32_t maxAttempts = want * 4u;

    for (std::uint32_t p = 0; p < maxAttempts && spawned < want; ++p) {
        const std::uint32_t r =
            hash_u32(seed ^ (p * 0x9e3779b9u) ^
                static_cast<std::uint32_t>(floorNumber) * 0x85ebca6bu);

        RoomId room = 1;
        for (int t = 0; t < kRoomTries; ++t) {
            const std::uint32_t h =
                hash_u32(r ^ (static_cast<std::uint32_t>(t) * 0x27220a95u));
            room = static_cast<RoomId>(
                1u + h % static_cast<std::uint32_t>(fr->size()));
            if (packsInRoom[room] == 0) break;
        }
        const RoomFeature& rm = fr->features[room - 1u];

        const Roster& rs = floorRoster;
        const std::uint32_t pick = hash_u32(r ^ 0x2545f491u) % rs.total;
        std::uint32_t ri = 0;
        while (ri + 1 < rs.n && pick >= rs.cum[ri]) ++ri;
        const MobKind mobKind = static_cast<MobKind>(rs.kind[ri]);
        const MobDef& def = mob_def(mobKind);

        std::uint32_t heads = 1;
        if (static_cast<MobPackMode>(def.packMode) != MobPackMode::Loner) {
            const std::uint32_t lo = def.packMin ? def.packMin : 1u;
            const std::uint32_t hi = def.packMax > lo ? def.packMax : lo;
            heads = lo + hash_u32(r ^ 0x165667b1u) % (hi - lo + 1u);
        }
        // The budget is the budget: the last pack of a floor is truncated rather
        // than allowed to overshoot it.
        if (heads > want - spawned) heads = want - spawned;

        const RoomBox& bx =
            fr->boxes[rm.boxFirst +
                      hash_u32(r ^ 0x51ed270bu) % rm.boxCount];
        const int boxOrig[3] = {bx.x, bx.y, bx.z};
        const int boxSpan[3] = {bx.sx, bx.sy, bx.sz};
        int aoA = 0, aoB = 0; // якорь в касательных осях бокса (для клампа спреда)
        int anchor[3] = {0, 0, 0};
        bool haveAnchor = false;
        for (int t = 0; t < kPlaceTries; ++t) {
            const std::uint32_t h =
                hash_u32(r ^ (static_cast<std::uint32_t>(t + 1) * 0xc2b2ae35u));
            aoA = static_cast<int>((h >> 7) %
                                   static_cast<std::uint32_t>(boxSpan[gf.tanA]));
            aoB = static_cast<int>((h >> 19) %
                                   static_cast<std::uint32_t>(boxSpan[gf.tanB]));
            const int aoH = static_cast<int>(
                hash_u32(h ^ 0xA5A5A5A5u) %
                static_cast<std::uint32_t>(boxSpan[gf.axis]));
            anchor[gf.tanA] = wrap_macro(boxOrig[gf.tanA] + aoA);
            anchor[gf.tanB] = wrap_macro(boxOrig[gf.tanB] + aoB);
            anchor[gf.axis] = wrap_macro(boxOrig[gf.axis] + aoH);
            if (placeable(wet, world, anchor[0], anchor[1], anchor[2]) &&
                safe_mob_cell(gf, liveBodies, anchor)) {
                haveAnchor = true;
                break;
            }
        }
        if (!haveAnchor) continue;  // a room filled solid with rubble or inside safe exclusion

        std::uint8_t& roomUse = packsInRoom[room];
        if (roomUse < 0xFFu) ++roomUse;

        const std::uint8_t packId =
            static_cast<std::uint8_t>(packSeq % kPackIdSpan + 1u);
        ++packSeq;

        int spread = static_cast<int>(def.packSpread);
        if (heads > 1 && spread < 1) spread = 1;  // a group needs somewhere to stand

        for (std::uint32_t k = 0; k < heads; ++k) {
            int cell[3] = {anchor[0], anchor[1], anchor[2]};
            if (k != 0) {
                bool placed = false;
                const std::uint32_t sp = static_cast<std::uint32_t>(2 * spread + 1);
                for (int t = 0; t < kPlaceTries; ++t) {
                    const std::uint32_t h =
                        hash_u32(r ^ ((k * 0x9e3779b9u + static_cast<std::uint32_t>(t)) *
                                 0x7feb352du));
                    const int da = static_cast<int>((h >> 6) % sp) - spread;
                    const int db = static_cast<int>((h >> 17) % sp) - spread;
                    cell[gf.tanA] = wrap_macro(
                        boxOrig[gf.tanA] +
                        std::clamp(aoA + da, 0, boxSpan[gf.tanA] - 1));
                    cell[gf.tanB] = wrap_macro(
                        boxOrig[gf.tanB] +
                        std::clamp(aoB + db, 0, boxSpan[gf.tanB] - 1));
                    if (placeable(wet, world, cell[0], cell[1], cell[2]) &&
                        safe_mob_cell(gf, liveBodies, cell)) {
                        placed = true;
                        break;
                    }
                }
                if (!placed) continue;
            }

            const std::uint32_t rh = hash_u32(r ^ (k * 0x9e3779b9u) ^ 0x51ed270bu);
            emplace_mob(reg, &world, layer, mobKind, def, level,
                        cell[0], cell[1], cell[2], rh, packId, tick);
            ++spawned;
        }
    }
    return spawned;
}

std::uint32_t despawn_layer_mobs(Registry& reg, LayerId layer) {
    // Collect first, then destroy: destroying while iterating a view invalidates
    // it. The list is bounded by the 4096 live-actor budget.
    std::vector<Entity> doomed;
    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) doomed.push_back(e);
    for (Entity e : doomed) reg.destroy(e);
    return static_cast<std::uint32_t>(doomed.size());
}

std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer) {
    std::uint32_t n = 0;
    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) ++n;
    return n;
}

namespace {

constexpr std::uint32_t kFogSalt = 0xF0605EEDu;

// Кольцо переписи — 47.8% квадрата 41²: 32 пробы мажут по геометрии с вероятностью ~1e-9
constexpr int kFogPlaceTries = 32;

std::uint32_t fog_phase_cleanup(Registry& reg, const SamosborTransition& tr,
                                LayerId layer) {
    if (!tr.activeEnded && !tr.warningBegan) return 0;
    return despawn_layer_fog_mobs(reg, layer);
}

} // namespace

FogRoster samosbor_fog_roster(int floorNumber, std::uint16_t samosborCount) {
    const std::uint8_t floorBit =
        static_cast<std::uint8_t>(anchor_for_floor(floorNumber));

    std::uint16_t lowest = 0xFFFFu;
    std::uint32_t habitatN = 0;
    for (std::size_t i = 0; i < kMobKindCount; ++i) {
        const MobDef& m = kMobTable[i];
        if ((m.floorMask & floorBit) == 0) continue;
        if (m.spawnWeightX10 == 0) continue;
        ++habitatN;
        const std::uint16_t need = static_cast<std::uint16_t>(m.minSamosbor);
        if (need < lowest) lowest = need;
    }

    FogRoster out;
    if (habitatN == 0) return out;  // no kind is authored for this anchor at all

    out.effCount = samosborCount >= lowest ? samosborCount : lowest;
    out.relaxed = out.effCount != samosborCount;

    for (std::size_t i = 0; i < kMobKindCount; ++i) {
        const MobDef& m = kMobTable[i];
        if ((m.floorMask & floorBit) == 0) continue;
        if (m.spawnWeightX10 == 0) continue;
        if (!samosbor_allows_kind(m, out.effCount)) continue;
        out.total += m.spawnWeightX10;
        out.kind[out.n] = static_cast<std::uint8_t>(i);
        out.cumWeight[out.n] = out.total;
        ++out.n;
    }
    return out;
}

std::uint32_t despawn_layer_fog_mobs(Registry& reg, LayerId layer) {
    // Collect first, then destroy: destroying while iterating a view invalidates it.
    std::vector<Entity> doomed;
    auto view = reg.view<const FogSpawn, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) doomed.push_back(e);
    for (Entity e : doomed) reg.destroy(e);
    return static_cast<std::uint32_t>(doomed.size());
}

std::uint32_t count_layer_fog_mobs(const Registry& reg, LayerId layer) {
    std::uint32_t n = 0;
    auto view = reg.view<const FogSpawn, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer) ++n;
    return n;
}

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around,
                             const MacroGrid* grid) {
    ThreatCensus out;
    auto view = reg.view<const MobRef, const Transform>();
    for (auto e : view) {
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        samosbor_census_add(out, around, tr.pos, grid);
    }
    return out;
}

FogTickReport samosbor_fog_tick_at(Registry& reg, const World& world,
                                   const SamosborState& st,
                                   const SamosborTransition& tr, LayerId layer,
                                   vec3 around, int floorNumber,
                                   std::uint8_t danger, std::uint64_t simTick) {
    FogTickReport out;
    out.despawned = fog_phase_cleanup(reg, tr, layer);

    if (!samosbor_active(st)) return out;

    if (!tr.activeBegan && (simTick % kFogSpawnPeriodTicks) != 0u) return out;

    const SamosborVariant variant = static_cast<SamosborVariant>(st.variant);
    const bool highRisk = danger >= kFogHighRiskDanger;

    out.census = samosbor_census(reg, layer, around);
    out.censused = true;
    out.target = samosbor_threat_target(floorNumber, variant, highRisk);
    out.headroom = samosbor_threat_headroom(out.census, highRisk);

    const FogRoster roster = samosbor_fog_roster(floorNumber, st.count);
    out.rosterN = static_cast<std::uint8_t>(roster.n);
    out.effCount = roster.effCount;
    out.relaxed = roster.relaxed;

    const std::uint8_t demand =
        out.census.withinOuter < out.target
            ? static_cast<std::uint8_t>(out.target - out.census.withinOuter)
            : static_cast<std::uint8_t>(0);
    out.wanted = std::min(demand, out.headroom);
    if (out.wanted == 0) return out;
    if (roster.n == 0 || roster.total == 0) return out;

    const std::uint32_t* wet = medium_level_data(world); // resolved ONCE
    const std::uint8_t level = mob_level_for_floor(floorNumber, danger);
    const float nearR2 = kThreatNearRadiusM * kThreatNearRadiusM;
    const float outerR2 = kThreatOuterRadiusM * kThreatOuterRadiusM;
    const GravityFrame gf = regime_frame(world.gravity().regime);
    const int anchorCell[3] = {
        cell_of_metres(around.x),
        cell_of_metres(around.y),
        cell_of_metres(around.z),
    };
    const std::uint32_t span =
        static_cast<std::uint32_t>(2 * kThreatOuterRadiusCells + 1);
    const std::uint32_t wanted = out.wanted;

    ThreatCensus live = out.census;

    for (std::uint32_t i = 0; i < wanted; ++i) {
        if (!samosbor_fog_spawn_allowed(live, highRisk)) break;
        if (live.withinOuter >= out.target) break;

        const std::uint32_t r =
            hash_u32(kFogSalt ^ (static_cast<std::uint32_t>(simTick) * 0x9e3779b9u) ^
                ((i + 1u) * 0x85ebca6bu) ^
                (static_cast<std::uint32_t>(floorNumber) * 0x27220a95u));

        const std::uint32_t pick = hash_u32(r ^ 0x2545f491u) % roster.total;
        std::uint32_t ri = 0;
        while (ri + 1 < roster.n && pick >= roster.cumWeight[ri]) ++ri;
        const MobKind kind = static_cast<MobKind>(roster.kind[ri]);
        const MobDef& def = mob_def(kind);
        const vec3 half = mob_half_extents(static_cast<MobTier>(def.tier));

        // A cell in the ANNULUS between the two census radii: 24 m..40 m from the
        // anchor, в касательной плоскости фрейма гравитации (`gf.tanA/tanB`).
        int cx = 0, cy = 0, cz = 0;
        float d2 = 0.0f;
        bool placed = false;
        for (int t = 0; t < kFogPlaceTries; ++t) {
            const std::uint32_t h =
                hash_u32(r ^ (static_cast<std::uint32_t>(t + 1) * 0xc2b2ae35u));
            int c[3] = {anchorCell[0], anchorCell[1], anchorCell[2]};
            c[gf.tanA] = wrap_macro(anchorCell[gf.tanA] +
                                    static_cast<int>((h >> 7) % span) -
                                    kThreatOuterRadiusCells);
            c[gf.tanB] = wrap_macro(anchorCell[gf.tanB] +
                                    static_cast<int>((h >> 19) % span) -
                                    kThreatOuterRadiusCells);
            if (!placeable(wet, world, c[0], c[1], c[2])) continue;

            // The census's own arithmetic, on the exact position about to be
            // written.
            const vec3 at = mob_stand_pos(world, c[0], c[1], c[2], half);
            d2 = wrap_dist2(around, at, kWorldExtent);
            if (d2 < nearR2 || d2 > outerR2) continue;
            cx = c[0];
            cy = c[1];
            cz = c[2];
            placed = true;
            break;
        }
        if (!placed) continue;

        Entity e = emplace_mob(reg, &world, layer, kind, def, level, cx, cy, cz,
                               hash_u32(r ^ 0x51ed270bu), /*packId=*/0u,
                               simTick);
        reg.emplace<FogSpawn>(e);
        ++out.spawned;

        if (live.withinOuter < 0xFFu) ++live.withinOuter;
        if (d2 <= nearR2 && live.withinNear < 0xFFu) ++live.withinNear;
    }

    return out;
}

FogTickReport samosbor_fog_tick(Registry& reg, const World& world,
                                const SamosborState& st,
                                const SamosborTransition& tr, LayerId layer,
                                Entity anchor, int floorNumber,
                                std::uint8_t danger, std::uint64_t simTick) {
    const Transform* tf =
        reg.valid(anchor) ? reg.try_get<const Transform>(anchor) : nullptr;
    if (tf == nullptr || tf->layer != layer) {
        // Якоря нет, но уборка фазы обязательна: смерть посреди самосбора оставила бы туман-мобов
        FogTickReport out;
        out.despawned = fog_phase_cleanup(reg, tr, layer);
        return out;
    }
    return samosbor_fog_tick_at(reg, world, st, tr, layer, tf->pos, floorNumber,
                                danger, simTick);
}

} // namespace giga::game
