#include "app/app_light_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "app/app_prof_stats.h"
#include "app/settings_ui.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/flicker.h"
#include "game/geom_writer.h"
#include "game/interactor.h"
#include "game/light_table.h"
#include "game/network.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "sim/presence.h"
#include "world/world.h"

namespace giga::app {

namespace {

// Мёртвый слот отдаётся новой лампе лишь после свапа бейка видимости, иначе светит в чужие клетки
constexpr std::uint32_t kSlotAlive = 0xFFFFFFFFu;

bool is_priority_beacon(std::uint16_t lightId) noexcept {
    static const std::uint16_t kLiftRed =
        static_cast<std::uint16_t>(game::light_row("lift_beacon_red"));
    static const std::uint16_t kLiftCyan =
        static_cast<std::uint16_t>(game::light_row("lift_beacon_cyan"));
    static const std::uint16_t kEmergRed =
        static_cast<std::uint16_t>(game::light_row("emergency_red_plafon"));
    return lightId == kLiftRed || lightId == kLiftCyan || lightId == kEmergRed;
}

static_assert(gpu::kGridDimX == game::kLightVisDim &&
                  gpu::kGridDimY == game::kLightVisDim &&
                  gpu::kGridDimZ == game::kLightVisDim,
              "бейк видимости и светосетка рендера обязаны жить в одной сетке");
static_assert(gpu::kGridCellMeters == game::kLightVisCellM,
              "клетка светосетки: рендер и бейк разошлись");
static_assert(game::kNoLightSlot == gpu::kNoLightSlot,
              "сентинель «нет слота» обязан быть одним значением");

} // namespace

void LightBridgeState::rebuild_static_light_table(
    Registry& reg, LayerId layer, bool reset, const game::NetworkField* net,
    std::uint64_t simTick) {
    static const std::uint32_t kBudget = [] {
        const char* e = std::getenv("GIGA_LIGHT_BUDGET");
        const long v = e ? std::atol(e) : 0;
        return (v > 0 && v < static_cast<long>(gpu::kRootLights))
                   ? static_cast<std::uint32_t>(v)
                   : gpu::kRootLights;
    }();
    if (reset) {
        lampTable.lamps.clear();
        lampTable.base.clear();
        lampTable.hands.clear();
        staticLightBase_.clear();
        bakedSlotById_.clear();
        slotDeadGen_.clear();
        prevTopDynCount_ = 0u;
    }
    slotDeadGen_.resize(lampTable.lamps.size(), kSlotAlive);
    bakedLightSlots.clear();
    bakedLightSlots.reserve(bakedFloorLights.size());
    confirmedScratch_.assign(lampTable.lamps.size(), 0u);
    std::uint32_t budgetDropped = 0;
    std::uint32_t recycleCursor = 0;
    const auto take_dead_slot = [&]() -> std::uint32_t {
        for (; recycleCursor < lampTable.lamps.size(); ++recycleCursor) {
            const std::uint32_t i = recycleCursor;
            if (confirmedScratch_[i] || slotDeadGen_[i] == kSlotAlive) continue;
            if (slotDeadGen_[i] >= lightVisTableGen) continue;
            ++recycleCursor;
            return i;
        }
        return game::kNoLightSlot;
    };
    const auto put_lamp = [&](std::uint32_t slot, const vec3& pos,
                              float radiusM, const vec3& color,
                              float baseLevel) -> std::uint32_t {
        if (slot >= lampTable.lamps.size()) slot = take_dead_slot();
        if (slot >= lampTable.lamps.size()) {
            if (lampTable.lamps.size() >= kBudget) {
                ++budgetDropped;
                return game::kNoLightSlot;
            }
            slot = static_cast<std::uint32_t>(lampTable.lamps.size());
            lampTable.lamps.emplace_back();
            lampTable.base.push_back(0.0f);
            staticLightBase_.emplace_back();
            slotDeadGen_.push_back(kSlotAlive);
            confirmedScratch_.push_back(0u);
        }
        lampTable.lamps[slot] = {pos, radiusM, color};
        lampTable.base[slot] = baseLevel;
        gpu::GpuPointLight& base = staticLightBase_[slot];
        base.posRadius = vec4{pos.x, pos.y, pos.z, radiusM};
        base.colorIntensity = vec4{color.x, color.y, color.z, 0.0f};
        // w = -2: сентинель «омни» (0 означал бы конус 90 градусов)
        base.dirCone = vec4{0.0f, 0.0f, 1.0f, -2.0f};
        confirmedScratch_[slot] = 1u;
        slotDeadGen_[slot] = kSlotAlive;
        return slot;
    };
    auto lampView = reg.view<const Transform, game::PropLight>();
    for (int pass = 0; pass < 2; ++pass) {
        for (auto e : lampView) {
            const Transform& tr = lampView.get<const Transform>(e);
            game::PropLight& pl = lampView.get<game::PropLight>(e);
            if (tr.layer != layer || !reg.all_of<game::StaticPropTag>(e)) {
                if (pass == 0) pl.slot = game::kNoLightSlot;
                continue;
            }
            const bool beacon = is_priority_beacon(pl.lightId);
            if ((pass == 0) != beacon) continue;
            pl.slot = put_lamp(pl.slot, game::lamp_point(reg, e, tr.pos, pl),
                               pl.radiusM, pl.color, 0.0f);
        }
    }
    byIdScratch_.clear();
    byIdScratch_.swap(bakedSlotById_);
    std::sort(byIdScratch_.begin(), byIdScratch_.end());
    bakedSlotById_.reserve(bakedFloorLights.size());
    for (const game::BakedLight& bl : bakedFloorLights) {
        std::uint32_t slot = game::kNoLightSlot;
        const auto it = std::lower_bound(
            byIdScratch_.begin(), byIdScratch_.end(),
            std::pair<std::uint32_t, std::uint32_t>{bl.id, 0u});
        if (it != byIdScratch_.end() && it->first == bl.id) slot = it->second;
        slot = put_lamp(slot, bl.pos, bl.radiusM, bl.color, bl.intensity);
        bakedLightSlots.push_back(slot);
        if (slot != game::kNoLightSlot) bakedSlotById_.emplace_back(bl.id, slot);
    }
    std::uint32_t tombstoned = 0;
    for (std::size_t i = 0; i < lampTable.lamps.size(); ++i) {
        if (confirmedScratch_[i]) continue;
        if (lampTable.lamps[i].radiusM == 0.0f) continue;
        lampTable.lamps[i].radiusM = 0.0f;
        lampTable.base[i] = 0.0f;
        staticLightBase_[i].posRadius.w = 0.0f;
        staticLightBase_[i].colorIntensity.w = 0.0f;
        slotDeadGen_[i] = staticTableGen;
        ++tombstoned;
    }
    if (tombstoned > 0) {
        light_log("[slots] %u lamps died -> tombstones; table %zu slots\n",
                  tombstoned, lampTable.lamps.size());
        std::fprintf(stderr,
                     "[light-grid] %u lamps died -> tombstones (slots stay, ids "
                     "of the rest do not move; recycled after the next full "
                     "light bake)\n",
                     tombstoned);
    }
    if (budgetDropped > 0) {
        std::fprintf(stderr,
                     "[light-grid] GIGA_LIGHT_BUDGET=%u: %u static lamps cut\n",
                     kBudget, budgetDropped);
    }
    light_log("[slots] table rebuilt: %zu slots, %zu baked clusters, gen %u "
              "(recycle allowed below gen %u)\n",
              lampTable.lamps.size(), bakedLightSlots.size(),
              staticTableGen + 1u, lightVisTableGen);
    ++staticTableGen;
    game::lamp_levels_step(reg, layer, lampTable, net, simTick);
}

void LightBridgeState::collect_scene_lights(gpu::GpuLightGrid& grid,
                                            const vec3& camPos, float timeSec,
                                            const Registry& reg,
                                            LayerId activeLayer,
                                            std::uint64_t simTick) {
    // Safe Mode (GH2-0836): мерцание света глушится — все профили дают нейтральную 1.0.
    const bool safeNoFlicker = ui_runtime_config().safeNoFlicker;
    if (lightTableUploadedGen_ != staticTableGen) {
        grid.set_static_table(
            staticLightBase_.data(),
            static_cast<std::uint32_t>(staticLightBase_.size()));
        lightTableUploadedGen_ = staticTableGen;
    }
    grid.clear_lights();

    static const giga::PresenceId kLightPresence = giga::presence_register({
        "light:dynamic-emitters",
        giga::PresenceLevel::kVisible,
        giga::PresenceClass::kCoarsen,
        0.54f,
        0.234f,
        "problems.md §78 (:4804-4806): rebuild_emitter_field, обход 2 097 152 "
        "клеток, 324-491 мс на входе этажа => 0.155-0.234 мкс/клетка; берём "
        "худшее 0.234. ТА ЖЕ работа после распараллеливания §78.1 (:4848) "
        "стоит 31.0 мс => 0.0148 мкс, то есть 0.234 консервативна в 15.8 раза. "
        "ШТУКА ЗДЕСЬ ДРУГАЯ (клетка, не лампа) — опровергается скобкой prof "
        "вокруг самого предиката, и тогда N пересчитывается",
    });
    const float kFogRadius = giga::presence_radius(kLightPresence);
    std::uint32_t lrvTested = 0, lrvPassed = 0;
    auto light_reaches_view = [&](const vec3& pos, float radius,
                                  float& outDistSq) {
        ++lrvTested;
        const float dx = wrap_delta_f(camPos.x, pos.x, kWorldExtent);
        const float dy = wrap_delta_f(camPos.y, pos.y, kWorldExtent);
        const float dz = wrap_delta_f(camPos.z, pos.z, kWorldExtent);
        const float d2 = dx * dx + dy * dy + dz * dz;
        const float reach = kFogRadius + radius;
        const bool in = d2 <= reach * reach;
        if (in) {
            ++lrvPassed;
            outDistSq = d2;
        }
        return in;
    };

    auto was_prev_top = [&](std::uint64_t key) noexcept {
        for (std::uint32_t i = 0; i < prevTopDynCount_; ++i)
            if (prevTopDynKeys_[i] == key) return true;
        return false;
    };

    dynCandidatesScratch_.clear();
    auto push_dyn = [&](std::uint8_t tier, std::uint64_t key, const vec3& pos,
                        float radiusM, const vec3& color, float intensity,
                        float distSq, const vec3& dir = vec3{0.0f, 0.0f, 1.0f},
                        float cosOuter = -2.0f) {
        if (!(radiusM > 0.0f) || !(intensity > gpu::kTombstoneIntensity)) return;
        const float invR2 = 1.0f / std::max(radiusM * radiusM, 1.0f);
        float sc = (distSq * invR2 + 0.04f) / std::max(intensity, 0.05f);
        if (was_prev_top(key)) sc *= 0.88f;
        dynCandidatesScratch_.push_back(DynLightCandidate{
            pos, radiusM, color, intensity, dir, cosOuter, sc, key, tier});
    };

    for (std::size_t hi = 0; hi < lampTable.hands.size(); ++hi) {
        const game::HandLamp& h = lampTable.hands[hi];
        float d2 = 0.0f;
        if (!light_reaches_view(h.pos, h.radiusM, d2)) continue;
        const float intensity =
            h.level *
            (safeNoFlicker
                 ? 1.0f
                 : game::flicker_factor(
                       static_cast<game::FlickerProfile>(h.flicker), h.pos,
                       timeSec));
        const bool isSpot = h.cosOuter > -1.5f;
        const std::uint8_t tier = isSpot ? 0u : 1u;
        const std::uint64_t key =
            (static_cast<std::uint64_t>(tier) << 56u) |
            (static_cast<std::uint64_t>(hi) & 0xFFFFFFFFu);
        push_dyn(tier, key, h.pos, h.radiusM, h.color, intensity, d2,
                 isSpot ? h.dir : vec3{0.0f, 0.0f, 1.0f},
                 isSpot ? h.cosOuter : -2.0f);
    }

    for (auto e : reg.view<const game::Projectile, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != activeLayer) continue;
        const game::Projectile& proj = reg.get<const game::Projectile>(e);
        if (proj.ttlMs == 0 || !game::light_valid(proj.light)) continue;
        const game::LightDef& ld = game::light_def(proj.light);
        const float radiusM = static_cast<float>(ld.radiusMm) * 0.001f;
        float d2 = 0.0f;
        if (!light_reaches_view(tr.pos, radiusM, d2)) continue;
        const float intensity =
            static_cast<float>(ld.intensityE3) * 0.001f *
            (safeNoFlicker
                 ? 1.0f
                 : game::flicker_factor(
                       static_cast<game::FlickerProfile>(ld.flicker), tr.pos,
                       timeSec));
        const std::uint64_t key =
            (1ull << 56u) | (1ull << 48u) |
            static_cast<std::uint64_t>(entt::to_integral(e));
        push_dyn(1u, key, tr.pos, radiusM, game::light_color(ld), intensity, d2);
    }

    if (simTick > 0u) {
        auto shootView = reg.view<const game::Acting, const Transform>(
            entt::exclude<game::Dead, game::Corpse>);
        for (auto e : shootView) {
            const Transform& tr = shootView.get<const Transform>(e);
            if (tr.layer != activeLayer) continue;
            const game::Acting& act = shootView.get<const game::Acting>(e);
            for (int h = 0; h < 2; ++h) {
                const game::ActWindow& w =
                    game::act_slot(act, h == 0 ? game::ActSlot::HandL : game::ActSlot::HandR);
                if (!game::act_busy(w, simTick) || w.action != game::kActShoot) continue;
                const std::uint64_t el = game::act_elapsed(w, simTick);
                if (el > 6u) continue;
                const float f = 1.0f - static_cast<float>(el) / 7.0f;
                const float fade = safeNoFlicker ? (0.55f * f) : (f * f);
                float energyScale = 1.0f;
                if (const game::RangedDef* rd = game::ranged_for_item(w.item)) {
                    const float eTot = static_cast<float>(rd->dmg) *
                                       static_cast<float>(rd->pellets > 0u ? rd->pellets : 1u);
                    energyScale = std::clamp(std::sqrt(std::max(eTot, 1.0f)) * 0.16f, 0.70f, 1.65f);
                }
                const Look* lk = reg.try_get<const Look>(e);
                const vec3 fwd = (lk != nullptr && dot(lk->dir, lk->dir) > 1e-6f)
                                     ? normalize(lk->dir)
                                     : vec3{1.0f, 0.0f, 0.0f};
                vec3 muzzlePos = wrap_pos(tr.pos + fwd * 0.70f, kWorldExtent);
                if (const BodyParts* bp = reg.try_get<const BodyParts>(e);
                    bp != nullptr && bp->count > 0u) {
                    for (std::uint8_t i = bp->count; i > 0u; --i) {
                        const BodyPart& part = bp->part[i - 1u];
                        if (part.matId == 0u) continue;
                        muzzlePos = wrap_pos(
                            part.pos + quat_rotate(part.q, vec3{part.half.x + 0.08f, 0.0f, 0.0f}),
                            kWorldExtent);
                        break;
                    }
                }
                const float radiusM = 6.5f + 2.5f * energyScale;
                float d2 = 0.0f;
                if (!light_reaches_view(muzzlePos, radiusM, d2)) continue;
                const std::uint64_t key =
                    (1ull << 56u) | (2ull << 48u) |
                    (static_cast<std::uint64_t>(h) << 40u) |
                    static_cast<std::uint64_t>(entt::to_integral(e));
                push_dyn(1u, key, muzzlePos, radiusM, vec3{1.0f, 0.74f, 0.34f},
                         2.6f * energyScale * fade, d2);
            }
        }
    }

    std::uint32_t dbgTotal = 0, dbgLit = 0, dbgInactive = 0, dbgCulled = 0;
    {
        auto lampView = reg.view<const Transform, const game::PropLight>();
        for (auto e : lampView) {
            const Transform& tr = lampView.get<const Transform>(e);
            if (tr.layer != activeLayer) continue;
            ++dbgTotal;
            const game::PropLight& pl = lampView.get<const game::PropLight>(e);
            if (const auto* ia = reg.try_get<const game::Interactable>(e);
                ia && !ia->active) {
                ++dbgInactive;
                continue;
            }

            const vec3 pos = game::lamp_point(reg, e, tr.pos, pl);
            const float flicker =
                safeNoFlicker
                    ? 1.0f
                    : game::flicker_factor(
                          static_cast<game::FlickerProfile>(pl.flicker), pos,
                          timeSec);

            if (reg.all_of<game::StaticPropTag>(e)) {
                if (pl.slot < lampTable.level.size()) {
                    grid.set_static_intensity(pl.slot,
                                              lampTable.level[pl.slot] * flicker);
                } else {
                    float d2 = 0.0f;
                    if (!light_reaches_view(pos, pl.radiusM, d2)) {
                        ++dbgCulled;
                        continue;
                    }
                    const std::uint8_t tier =
                        is_priority_beacon(pl.lightId) ? 1u : 2u;
                    const std::uint64_t key =
                        (static_cast<std::uint64_t>(tier) << 56u) |
                        static_cast<std::uint64_t>(entt::to_integral(e));
                    push_dyn(tier, key, pos, pl.radiusM, pl.color,
                             pl.intensity * flicker, d2);
                }
            } else {
                float d2 = 0.0f;
                if (!light_reaches_view(pos, pl.radiusM, d2)) {
                    ++dbgCulled;
                    continue;
                }
                const std::uint8_t tier =
                    is_priority_beacon(pl.lightId) ? 1u : 2u;
                const std::uint64_t key =
                    (static_cast<std::uint64_t>(tier) << 56u) |
                    static_cast<std::uint64_t>(entt::to_integral(e));
                push_dyn(tier, key, pos, pl.radiusM, pl.color,
                         pl.intensity * flicker, d2);
            }
            ++dbgLit;
        }
    }

    for (const std::uint32_t s : bakedLightSlots)
        if (s < lampTable.level.size())
            grid.set_static_intensity(s, lampTable.level[s]);

    if (game::kMatMobileEmitterAny) {
        mobileLightsScratch_.clear();
        game::collect_mobile_emitter_lights(mobileEmitterField, camPos,
                                            kFogRadius, mobileLightsScratch_);
        if (mobileLightsScratch_.size() > 12u) {
            mobileMergeScratch_.clear();
            mobileMergeScratch_.reserve(mobileLightsScratch_.size());
            auto q5 = [](float v) noexcept -> std::uint32_t {
                return static_cast<std::uint32_t>(
                    std::clamp(v, 0.0f, 1.0f) * 31.0f + 0.5f) & 31u;
            };
            for (std::uint32_t i = 0; i < mobileLightsScratch_.size(); ++i) {
                const game::BakedLight& ml = mobileLightsScratch_[i];
                const std::uint32_t sx =
                    static_cast<std::uint32_t>(
                        static_cast<int>(std::floor(ml.pos.x * 0.125f))) & 31u;
                const std::uint32_t sy =
                    static_cast<std::uint32_t>(
                        static_cast<int>(std::floor(ml.pos.y * 0.125f))) & 31u;
                const std::uint32_t sz =
                    static_cast<std::uint32_t>(
                        static_cast<int>(std::floor(ml.pos.z * 0.125f))) & 31u;
                const std::uint32_t colKey =
                    q5(ml.color.x) | (q5(ml.color.y) << 5u) |
                    (q5(ml.color.z) << 10u);
                const std::uint32_t cellKey =
                    sx | (sy << 5u) | (sz << 10u) | (colKey << 15u);
                mobileMergeScratch_.emplace_back(cellKey, i);
            }
            std::sort(mobileMergeScratch_.begin(), mobileMergeScratch_.end());
            std::size_t run = 0;
            while (run < mobileMergeScratch_.size()) {
                const std::uint32_t key0 = mobileMergeScratch_[run].first;
                const game::BakedLight& first =
                    mobileLightsScratch_[mobileMergeScratch_[run].second];
                vec3 sumDelta{0.0f, 0.0f, 0.0f};
                vec3 sumCol{0.0f, 0.0f, 0.0f};
                float sumW = 0.0f;
                float maxI = 0.0f;
                float maxR = 0.0f;
                float maxSpan2 = 0.0f;
                std::uint32_t minId = first.id;
                std::uint32_t count = 0u;
                while (run < mobileMergeScratch_.size() &&
                       mobileMergeScratch_[run].first == key0) {
                    const game::BakedLight& ml =
                        mobileLightsScratch_[mobileMergeScratch_[run].second];
                    const vec3 d = wrap_delta3(first.pos, ml.pos, kWorldExtent);
                    const float w = std::max(ml.intensity, 0.01f);
                    sumDelta += d * w;
                    sumCol += ml.color * w;
                    sumW += w;
                    if (ml.intensity > maxI) maxI = ml.intensity;
                    if (ml.radiusM > maxR) maxR = ml.radiusM;
                    const float span2 = dot(d, d);
                    if (span2 > maxSpan2) maxSpan2 = span2;
                    if (ml.id < minId) minId = ml.id;
                    ++count;
                    ++run;
                }
                const float invW = sumW > 0.0f ? (1.0f / sumW) : 0.0f;
                const vec3 pos = wrap_pos(first.pos + sumDelta * invW, kWorldExtent);
                const vec3 col = sumCol * invW;
                const float radiusM =
                    std::min(maxR + 0.5f * std::sqrt(maxSpan2), 18.0f);
                const float boost =
                    count > 1u
                        ? std::min(1.0f + 0.14f * std::log2(static_cast<float>(count)),
                                   1.45f)
                        : 1.0f;
                const float intensity = maxI * boost;
                float d2 = 0.0f;
                if (!light_reaches_view(pos, radiusM, d2)) continue;
                const std::uint64_t key =
                    (3ull << 56u) | static_cast<std::uint64_t>(minId);
                push_dyn(3u, key, pos, radiusM, col, intensity, d2);
            }
        } else {
            for (const game::BakedLight& ml : mobileLightsScratch_) {
                float d2 = 0.0f;
                if (!light_reaches_view(ml.pos, ml.radiusM, d2)) continue;
                const std::uint64_t key =
                    (3ull << 56u) | static_cast<std::uint64_t>(ml.id);
                push_dyn(3u, key, ml.pos, ml.radiusM, ml.color, ml.intensity, d2);
            }
        }
    }

    std::sort(dynCandidatesScratch_.begin(), dynCandidatesScratch_.end(),
              [](const DynLightCandidate& a, const DynLightCandidate& b) {
                  if (a.tier != b.tier) return a.tier < b.tier;
                  if (a.score != b.score) return a.score < b.score;
                  return a.key < b.key;
              });

    prevTopDynCount_ = static_cast<std::uint32_t>(
        std::min<std::size_t>(dynCandidatesScratch_.size(), prevTopDynKeys_.size()));
    for (std::uint32_t i = 0; i < prevTopDynCount_; ++i)
        prevTopDynKeys_[i] = dynCandidatesScratch_[i].key;

    for (const DynLightCandidate& c : dynCandidatesScratch_) {
        if (c.cosOuter > -1.5f)
            grid.add_light(c.pos, c.radiusM, c.color, c.intensity, c.dir,
                           c.cosOuter);
        else
            grid.add_light(c.pos, c.radiusM, c.color, c.intensity);
    }

    giga::presence_note(kLightPresence, lrvTested, lrvPassed);

    static const bool kLightDbg = std::getenv("GIGA_LIGHT_DBG") != nullptr;
    if (kLightDbg) {
        static std::uint32_t frame = 0;
        if ((frame++ % 120u) == 0u) {
            std::fprintf(stderr,
                         "[light-dbg] props total=%u lit=%u inactive=%u culled=%u"
                         " | static=%u total=%u dropped=%u\n",
                         dbgTotal, dbgLit, dbgInactive, dbgCulled,
                         grid.static_count(), grid.active_light_count(),
                         grid.overflow_dropped());
        }
    }
}

void LightBridgeState::floor_light_rebuild(Registry& reg, const World& world,
                                           int floorNumber, LayerId layer) {
    game::rebuild_emitter_field(world, emitterField);
    game::rebuild_mobile_emitter_field(world, mobileEmitterField);
    emitterClusters = {};
    bakedFloorLights =
        game::bake_material_lights(world, emitterField, emitterClusters);
    if (!bakedFloorLights.empty())
        std::fprintf(stderr, "[light-bake] floor %d: %zu emitter clusters\n",
                     floorNumber, bakedFloorLights.size());

    rebuild_static_light_table(reg, layer, true);

    const game::LightCensus lc = game::light_census(reg, layer);
    std::fprintf(stderr,
                 "[свет] этаж %d: навесов света %u (сеть %u), светятся слотом %u (до %u), отпечаток %016llx\n",
                 floorNumber, lc.lights, lc.mains, lc.glowing, lc.maxSlot,
                 static_cast<unsigned long long>(lc.print));
}

} // namespace giga::app
