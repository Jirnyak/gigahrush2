#include "game/perceive.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/body_frame.h"
#include "game/damage.h"
#include "game/effect.h"
#include "game/event_bus.h"
#include "game/prey.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/sound_field.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

// ЕДИНСТВЕННЫЙ ЧИТАТЕЛЬ ЗАСЛОНЕНИЯ В ВОСПРИЯТИИ. Довод за дверь — в заголовке.
bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at) {
    return sight_transmittance(grid, nullptr, eye, at) <= 0.0f;
}

namespace {

constexpr float kDegToRad = 3.14159265f / 180.0f;

float fov_cos_of_deg(std::uint8_t deg) {
    if (deg == 0u) return 2.0f;
    if (deg >= 180u) return -1.0f;
    return std::cos(static_cast<float>(deg) * kDegToRad);
}

struct SenseBase {
    float sightM;
    float fovCos;
    float hearing;
    float vis;
    float dark;
};

SenseBase sense_base_of(const MobRef* mr) {
    if (mr != nullptr) {
        const MobDef& d = mob_def(static_cast<MobKind>(mr->kind));
        return SenseBase{static_cast<float>(d.sightM), fov_cos_of_deg(d.fovDeg),
                         static_cast<float>(d.hearingE3) * 0.001f,
                         static_cast<float>(d.visE3) * 0.001f,
                         static_cast<float>(d.darkPct) * 0.01f};
    }
    return SenseBase{kBodySightM, fov_cos_of_deg(kBodyFovDeg), kBodyHearing, kBodyVis,
                     kBodyDarkSight};
}

bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float effective_fov_cos(float baseFovCos, float fovMult) {
    if (baseFovCos > 1.0f || !(fovMult > 0.0f) || !std::isfinite(fovMult))
        return 2.0f;
    if (std::fabs(fovMult - 1.0f) <= 1e-5f) return baseFovCos;
    constexpr float kPi = 3.14159265f;
    const float halfRad =
        std::clamp(std::acos(std::clamp(baseFovCos, -1.0f, 1.0f)) * fovMult,
                   0.0f, kPi);
    return std::cos(halfRad);
}

constexpr int kBucketDim = 16;
constexpr int kBucketMask = kBucketDim - 1;
constexpr float kBucketM = kWorldExtent / static_cast<float>(kBucketDim);
constexpr std::size_t kBucketCount =
    static_cast<std::size_t>(kBucketDim * kBucketDim * kBucketDim);

int bucket_coord(float v) {
    return static_cast<int>(std::floor(wrapf(v, kWorldExtent) / kBucketM)) &
           kBucketMask;
}

std::uint32_t bucket_index(int bx, int by, int bz) {
    return static_cast<std::uint32_t>(((bz & kBucketMask) << 8) |
                                      ((by & kBucketMask) << 4) |
                                      (bx & kBucketMask));
}

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
                  bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) {
        // Монстр и монстр не враждуют — у монстра нет строки алайфа вовсе,
        // поэтому вопрос к нему невыразим (и это перепись, не выбор).
        if (otherIsMob) return false;
        return mob_hostile_to(pool, otherId);
    }
    if (otherIsMob) return true;  // монстр враждебен любому телу с тождеством
    return bodies_foes(foes, pool, selfId, otherId);
}

struct Body {
    Entity e;
    vec3 pos;
    const MobRef* mr;
    const NpcRef* nr;
    vec3 eye;
    float vis;
    float light;
};

struct Said {
    Entity who;
    std::uint32_t seq;
    vec3 at;
    float db;
    Deed phrase;
};

vec3 eye_of(const Registry& reg, Entity e, const vec3& pos,
            const GravityFrame& gf) {
    const AABB* box = reg.try_get<const AABB>(e);
    return (box != nullptr && finite3(box->half)) ? body_eye(pos, box->half, gf)
                                                  : pos;
}

float census_bodies(Registry& reg, LayerId layer, const GravityFrame& gf,
                    std::uint64_t tick, std::vector<Body>& out) {
    out.clear();
    float maxVis = 1.0f;
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs) {
        const Transform& tr = mobs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const MobRef* mr = &mobs.get<const MobRef>(e);
        const NpcRef* nr = reg.try_get<const NpcRef>(e);
        const float vis = std::max(
            0.0f, sense_base_of(mr).vis * body_quantity(reg, e, Quantity::Visibility, tick));
        if (vis > maxVis) maxVis = vis;
        out.push_back(Body{e, tr.pos, mr, nr, eye_of(reg, e, tr.pos, gf), vis, -1.0f});
    }
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;
        const Transform& tr = npcs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const NpcRef* nr = &npcs.get<const NpcRef>(e);
        const float vis = std::max(
            0.0f, sense_base_of(nullptr).vis * body_quantity(reg, e, Quantity::Visibility, tick));
        if (vis > maxVis) maxVis = vis;
        out.push_back(Body{e, tr.pos, nullptr, nr, eye_of(reg, e, tr.pos, gf), vis, -1.0f});
    }
    return maxVis;
}

void collect_said(const Registry& reg, const EventBus& bus, LayerId layer,
                  const GravityFrame& gf, std::uint64_t tick, std::vector<Said>& out) {
    out.clear();
    const std::uint32_t end = bus.deeds_end();
    for (std::uint32_t k = 1; k <= end && k <= EventBus::kDeedWindowCap; ++k) {
        const std::uint32_t seq = end - k;
        const Fact& f = bus.deed(seq);
        // окно читается назад с запасом в период: шина нестрого упорядочена по тику
        if (f.tick + 2u * kPerceivePeriod < tick) break;
        if (f.what.verb != kVerbSay || f.tick >= tick || f.tick + kPerceivePeriod < tick)
            continue;
        const Entity who = bus.deed_actor(seq);
        if (who == entt::null || !reg.valid(who) || reg.any_of<Dead, Corpse>(who)) continue;
        const Transform* tr = reg.try_get<const Transform>(who);
        if (tr == nullptr || tr->layer != layer || !finite3(tr->pos)) continue;
        const float db = deed_level_db(reg, who, kVerbSay, tick);
        if (!(db > 0.0f)) continue;
        out.push_back(Said{who, seq, eye_of(reg, who, tr->pos, gf), db, said_phrase(f.what)});
    }
}

struct Watcher {
    vec3 pos;
    vec3 eye;
    vec3 dir;
    float sightM;
    float fovCos;
    float dark;
    float hearing;
};

bool watcher_of(const Registry& reg, Entity e, const MobRef* mr, const vec3& pos,
                const vec3& eye, std::uint64_t tick, Watcher& out) {
    const SenseBase base = sense_base_of(mr);
    const float sightM =
        base.sightM * std::max(0.0f, body_quantity(reg, e, Quantity::SightRange, tick));
    const float dark = base.dark * body_quantity(reg, e, Quantity::DarkSight, tick);
    const float hearing = base.hearing * body_quantity(reg, e, Quantity::Hearing, tick);
    const Look* look = reg.try_get<const Look>(e);
    out = Watcher{pos,
                  eye,
                  look != nullptr ? look->dir : vec3{},
                  std::isfinite(sightM) ? sightM : 0.0f,
                  effective_fov_cos(base.fovCos,
                                    body_quantity(reg, e, Quantity::SightFov, tick)),
                  std::isfinite(dark) ? std::clamp(dark, 0.0f, 1.0f) : 0.0f,
                  std::isfinite(hearing) && hearing > 0.0f ? hearing : 0.0f};
    return look != nullptr && !(out.fovCos > 1.0f) && out.sightM > 0.0f;
}

enum class SightCut : std::uint8_t { Far, Cone, Dark, Occluded, Seen };

template <class LightOf>
SightCut sight_law(const MacroGrid& grid, const SubField<std::uint16_t>* subMat,
                   const Watcher& w, const vec3& targetPos, const vec3& targetEye,
                   float targetVis, LightOf&& light_of) {
    const float maxSight = w.sightM * targetVis;
    if (!(maxSight > 0.0f)) return SightCut::Far;
    const float d2 = wrap_dist2(w.pos, targetPos, kWorldExtent);
    if (!std::isfinite(d2) || d2 > maxSight * maxSight) return SightCut::Far;
    const vec3 delta = wrap_delta3(w.eye, targetEye, kWorldExtent);
    if (!looking_at(w.dir, delta.x, delta.y, delta.z, w.fovCos)) return SightCut::Cone;
    float effSight = maxSight;
    const float light = light_of();
    if (light >= 0.0f) {
        effSight = std::min(maxSight, std::max(maxSight * perceive_light_factor(light, w.dark),
                                               kSightCloseFloorM));
        if (d2 > effSight * effSight) return SightCut::Dark;
    }
    const vec3 at{w.eye.x + delta.x, w.eye.y + delta.y, w.eye.z + delta.z};
    if (!finite3(at)) return SightCut::Occluded;
    const float trMed = sight_transmittance(grid, subMat, w.eye, at);
    if (!(trMed > 0.0f)) return SightCut::Occluded;
    if (trMed < 1.0f && d2 > (effSight * trMed) * (effSight * trMed)) return SightCut::Occluded;
    return SightCut::Seen;
}

float body_light(const LightVisBake* vis, const LampTable* lamps, const MacroGrid& grid,
                 const vec3& pos, const vec3& eye) {
    if (vis == nullptr || lamps == nullptr || !vis->valid()) return -1.0f;
    return std::max(light_at(*vis, *lamps, grid, pos), light_at(*vis, *lamps, grid, eye));
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: мозг "
              "перезаявляет её на свежем восприятии ([look.h] Aim)");

} // namespace

bool perceive_sees(const Registry& reg, const MacroGrid& grid,
                   Entity observer, Entity target, const vec3& targetPos,
                   const vec3& targetEye, const GravityField* gravity,
                   std::uint64_t tick, const LightVisBake* lightVis,
                   const LampTable* lamps,
                   const SubField<std::uint16_t>* subMat,
                   const NpcPool*) {
    if (observer == entt::null || !reg.valid(observer)) return false;
    if (!finite3(targetPos) || !finite3(targetEye)) return false;
    const Transform* tr = reg.try_get<const Transform>(observer);
    if (tr == nullptr || !finite3(tr->pos)) return false;
    const GravityFrame gf = steer_frame_of(gravity);
    const vec3 eye = eye_of(reg, observer, tr->pos, gf);
    if (!finite3(eye)) return false;
    Watcher w;
    if (!watcher_of(reg, observer, reg.try_get<const MobRef>(observer), tr->pos, eye, tick, w))
        return false;
    float targetVis = 1.0f;
    if (target != entt::null && reg.valid(target))
        targetVis = std::max(0.0f, sense_base_of(reg.try_get<const MobRef>(target)).vis *
                                       body_quantity(reg, target, Quantity::Visibility, tick));
    return sight_law(grid, subMat, w, targetPos, targetEye, targetVis, [&] {
               return body_light(lightVis, lamps, grid, targetPos, targetEye);
           }) == SightCut::Seen;
}

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, const EventBus& bus, NpcPool& pool,
                           const FoeMasks& foes, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const SoundField* sound,
                           const SubField<std::uint16_t>* subMat,
                           const LightVisBake* lightVis,
                           const LampTable* lamps) {
    PerceiveTick out{};
    const GravityFrame gf = steer_frame_of(gravity);
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    (void)reg.storage<Senses>();
    (void)reg.storage<Offence>();
    static thread_local std::vector<Body> bodies;
    const float maxVisInLayer = census_bodies(reg, layer, gf, tick, bodies);
    static thread_local std::vector<Said> said;
    collect_said(reg, bus, layer, gf, tick, said);

    static thread_local std::uint32_t bucketHead[kBucketCount];
    static thread_local bool bucketInit = false;
    static thread_local std::vector<std::uint32_t> bucketNext;
    static thread_local std::vector<std::uint32_t> touchedBuckets;
    const bool useBuckets = bodies.size() > 32u;
    if (useBuckets) {
        if (!bucketInit) {
            std::fill_n(bucketHead, kBucketCount, ~std::uint32_t{0});
            bucketInit = true;
        }
        bucketNext.resize(bodies.size());
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const vec3& bp = bodies[i].pos;
            const std::uint32_t bi =
                bucket_index(bucket_coord(bp.x), bucket_coord(bp.y),
                             bucket_coord(bp.z));
            if (bucketHead[bi] == ~std::uint32_t{0}) touchedBuckets.push_back(bi);
            bucketNext[i] = bucketHead[bi];
            bucketHead[bi] = static_cast<std::uint32_t>(i);
        }
    }

    for (std::size_t si = 0; si < bodies.size(); ++si) {
        const Body& self = bodies[si];
        const Entity e = self.e;
        const vec3& pos = self.pos;
        const MobRef* mr = self.mr;
        const NpcRef* nr = self.nr;
        if (hash_u32(static_cast<std::uint32_t>(entt::to_integral(e))) %
                kPerceivePeriod !=
            phase)
            continue;
        ++out.bodies;

        Watcher w;
        const bool blind = !watcher_of(reg, e, mr, pos, self.eye, tick, w);
        if (blind) ++out.blind;

        Senses& sen = reg.get_or_emplace<Senses>(e);
        sen = Senses{};
        sen.blind = blind ? 1u : 0u;
        sen.tick = stamp;

        Entity offender = entt::null;
        const Offence* off = reg.try_get<const Offence>(e);
        if (off != nullptr) {
            const Transform* ot = reg.valid(off->who) ? reg.try_get<const Transform>(off->who) : nullptr;
            if (ot == nullptr || ot->layer != layer || reg.any_of<Dead, Corpse>(off->who)) {
                reg.remove<Offence>(e);
                off = nullptr;
            } else {
                offender = off->who;
                ++out.offended;
            }
        }

        float bestDist2 = 1e30f;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};

        if (!blind) {
            auto check_candidate = [&](Body& other) {
                const Entity t = other.e;
                if (t == e) return;
                ++out.scanned;
                const MobRef* tmr = other.mr;
                const NpcRef* tnr = other.nr;
                if (t != offender &&
                    !foe_pair(pool, foes, mr != nullptr,
                              nr != nullptr ? nr->id : kInvalidNpc,
                              tmr != nullptr,
                              tnr != nullptr ? tnr->id : kInvalidNpc))
                    return;
                const SightCut cut =
                    sight_law(grid, subMat, w, other.pos, other.eye, other.vis, [&] {
                        if (other.light < 0.0f)
                            other.light = body_light(lightVis, lamps, grid, other.pos, other.eye);
                        return other.light;
                    });
                if (cut == SightCut::Far) return;
                ++out.pairsNear;
                if (cut == SightCut::Cone || cut == SightCut::Dark) return;
                ++out.pairsCone;
                ++out.rays;
                if (cut == SightCut::Occluded) {
                    ++out.occluded;
                    return;
                }
                const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                const vec3 bearing = wrap_delta3(self.eye, other.eye, kWorldExtent);
                if (sen.visible < 255) ++sen.visible;
                if (sen.foe == entt::null || d2 < bestDist2 ||
                    (d2 == bestDist2 && t < sen.foe)) {
                    bestDist2 = d2;
                    bestBearing = bearing;
                    sen.foe = t;
                    sen.foeDist = std::sqrt(d2);
                }
            };

            const float searchR = w.sightM * maxVisInLayer;
            const int radCells = static_cast<int>(std::ceil(searchR / kBucketM));
            if (useBuckets && radCells < kBucketDim / 2) {
                const int cx = bucket_coord(pos.x);
                const int cy = bucket_coord(pos.y);
                const int cz = bucket_coord(pos.z);
                for (int dz = -radCells; dz <= radCells; ++dz)
                    for (int dy = -radCells; dy <= radCells; ++dy)
                        for (int dx = -radCells; dx <= radCells; ++dx) {
                            std::uint32_t idx =
                                bucketHead[bucket_index(cx + dx, cy + dy, cz + dz)];
                            while (idx != ~std::uint32_t{0}) {
                                check_candidate(bodies[idx]);
                                idx = bucketNext[idx];
                            }
                        }
            } else {
                for (Body& other : bodies) check_candidate(other);
            }
        }

        if (sen.foe != entt::null) {
            ++out.sawFoe;
            sen.foeBearing = bestBearing;
        }

        const float hearMult = w.hearing;
        if (hearMult <= 0.0f) continue;
        float saidDb = 0.0f;
        for (const Said& sd : said) {
            if (sd.who == e) continue;
            const SoundEval ev =
                sound_heard_point(sound, grid, subMat, sd.at, pos, sd.db, hearMult);
            if (!ev.audible || ev.heardDb <= saidDb) continue;
            saidDb = ev.heardDb;
            sen.speaker = sd.who;
            sen.phraseSeq = sd.seq;
            sen.phrase = sd.phrase;
        }
        const std::uint32_t listenerActor =
            noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
        SoundEval se;
        const Noise* n = sound_loudest_heard(sound, grid, subMat, noise, layer, pos,
                                             hearMult, listenerActor, &se);
        if (n == nullptr) continue;
        ++out.heard;
        sen.heardDb = static_cast<std::uint8_t>(std::clamp(std::lround(se.heardDb), 1L, 255L));
        sen.heardAt = se.apparentPos;
        sen.heardSource = vec3{n->x, n->y, n->z};
        sen.heardPathM = se.pathM;
    }
    if (useBuckets) {
        for (std::uint32_t bi : touchedBuckets) bucketHead[bi] = ~std::uint32_t{0};
        touchedBuckets.clear();
    }
    return out;
}

} // namespace giga::game
